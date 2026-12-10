#include "bounded_web_server.h"

#include <ctype.h>
#include <lwip/sockets.h>
#include <stdlib.h>
#include <string.h>

namespace {
const char* findHeaderEnd(const char* data, size_t length) {
  if (length < 4) return nullptr;
  for (size_t i = 3; i < length; ++i) {
    if (data[i - 3] == '\r' && data[i - 2] == '\n' &&
        data[i - 1] == '\r' && data[i] == '\n') return data + i + 1;
  }
  return nullptr;
}

bool equalHeaderName(const char* start, size_t length, const char* expected) {
  const size_t expectedLength = strlen(expected);
  if (length != expectedLength) return false;
  for (size_t i = 0; i < length; ++i) {
    if (tolower(static_cast<unsigned char>(start[i])) !=
        tolower(static_cast<unsigned char>(expected[i]))) return false;
  }
  return true;
}

bool startsWithIgnoreCase(const char* value, size_t length, const char* prefix) {
  const size_t prefixLength = strlen(prefix);
  if (length < prefixLength) return false;
  for (size_t i = 0; i < prefixLength; ++i) {
    if (tolower(static_cast<unsigned char>(value[i])) !=
        tolower(static_cast<unsigned char>(prefix[i]))) return false;
  }
  return true;
}
}

BoundedWebServer::BoundedWebServer(uint16_t port, size_t maxHeaderBytes,
                                   size_t maxBodyBytes, uint32_t receiveDeadlineMs)
    : WebServer(port),
      maxHeaderBytes_(maxHeaderBytes < sizeof(header_) - 1 ? maxHeaderBytes : sizeof(header_) - 1),
      maxBodyBytes_(maxBodyBytes), receiveDeadlineMs_(receiveDeadlineMs) {}

void BoundedWebServer::handleClient() {
  if (_currentStatus == HC_NONE) acceptClient();
  if (_currentStatus == HC_NONE) return;

  if (gateState_ != GateState::Ready) {
    inspectRequest();
    if (_currentStatus == HC_NONE || gateState_ != GateState::Ready) return;
  }
  WebServer::handleClient();
  if (_currentStatus == HC_NONE) resetGate();
}

void BoundedWebServer::acceptClient() {
  _currentClient = _server.available();
  if (!_currentClient) return;
  _currentStatus = HC_WAIT_READ;
  _statusChange = millis();
  acceptedAtMs_ = _statusChange;
  expectedRequestBytes_ = 0;
  gateState_ = GateState::WaitingForHeader;
}

void BoundedWebServer::inspectRequest() {
  if (!_currentClient.connected()) {
    _currentClient.stop();
    _currentStatus = HC_NONE;
    resetGate();
    return;
  }
  if (millis() - acceptedAtMs_ >= receiveDeadlineMs_) {
    reject(408, "Request Timeout");
    return;
  }

  int available = _currentClient.available();
  if (available <= 0) return;
  if (gateState_ == GateState::WaitingForBody) {
    if (static_cast<size_t>(available) >= expectedRequestBytes_) gateState_ = GateState::Ready;
    return;
  }
  if (static_cast<size_t>(available) > maxHeaderBytes_ + maxBodyBytes_) {
    reject(413, "Payload Too Large");
    return;
  }

  const size_t inspectBytes = static_cast<size_t>(available) < maxHeaderBytes_
      ? static_cast<size_t>(available) : maxHeaderBytes_;
  const int socketFd = _currentClient.fd();
  if (socketFd < 0) {
    reject(400, "Bad Request");
    return;
  }
  const int peeked = recv(socketFd, header_, inspectBytes, MSG_PEEK | MSG_DONTWAIT);
  if (peeked <= 0) return;
  header_[peeked] = '\0';
  const char* headerEnd = findHeaderEnd(header_, peeked);
  if (!headerEnd) {
    if (static_cast<size_t>(peeked) >= maxHeaderBytes_) reject(431, "Request Header Fields Too Large");
    return;
  }

  const size_t headerBytes = headerEnd - header_;
  size_t contentLength = 0;
  if (!validateHeader(headerBytes, contentLength)) return;
  expectedRequestBytes_ = headerBytes + contentLength;
  gateState_ = static_cast<size_t>(available) >= expectedRequestBytes_
      ? GateState::Ready : GateState::WaitingForBody;
}

bool BoundedWebServer::validateHeader(size_t headerBytes, size_t& contentLength) {
  const char* lineEnd = strstr(header_, "\r\n");
  if (!lineEnd || static_cast<size_t>(lineEnd - header_) >= headerBytes) {
    reject(400, "Bad Request");
    return false;
  }
  const char* firstSpace = static_cast<const char*>(memchr(header_, ' ', lineEnd - header_));
  const char* secondSpace = firstSpace ? static_cast<const char*>(
      memchr(firstSpace + 1, ' ', lineEnd - firstSpace - 1)) : nullptr;
  if (!firstSpace || !secondSpace || secondSpace == firstSpace + 1 ||
      static_cast<size_t>(lineEnd - secondSpace) < 9 ||
      memcmp(secondSpace + 1, "HTTP/1.", 7) != 0) {
    reject(400, "Bad Request");
    return false;
  }
  const size_t methodLength = firstSpace - header_;
  const bool knownMethod = (methodLength == 3 && memcmp(header_, "GET", 3) == 0) ||
      (methodLength == 4 && memcmp(header_, "POST", 4) == 0) ||
      (methodLength == 3 && memcmp(header_, "PUT", 3) == 0) ||
      (methodLength == 5 && memcmp(header_, "PATCH", 5) == 0) ||
      (methodLength == 6 && memcmp(header_, "DELETE", 6) == 0) ||
      (methodLength == 4 && memcmp(header_, "HEAD", 4) == 0) ||
      (methodLength == 7 && memcmp(header_, "OPTIONS", 7) == 0);
  if (!knownMethod) {
    reject(405, "Method Not Allowed");
    return false;
  }
  const bool hasBodyMethod = (methodLength == 4 && memcmp(header_, "POST", 4) == 0) ||
      (methodLength == 3 && memcmp(header_, "PUT", 3) == 0) ||
      (methodLength == 5 && memcmp(header_, "PATCH", 5) == 0) ||
      (methodLength == 6 && memcmp(header_, "DELETE", 6) == 0);

  bool hasLength = false;
  bool urlEncoded = false;
  bool transferEncoding = false;
  contentLength = 0;
  const char* cursor = lineEnd + 2;
  const char* requestEnd = header_ + headerBytes;
  while (cursor + 2 <= requestEnd && !(cursor[0] == '\r' && cursor[1] == '\n')) {
    const char* end = strstr(cursor, "\r\n");
    if (!end || end >= requestEnd) {
      reject(400, "Bad Request");
      return false;
    }
    const char* colon = static_cast<const char*>(memchr(cursor, ':', end - cursor));
    if (!colon) {
      reject(400, "Bad Request");
      return false;
    }
    const char* value = colon + 1;
    while (value < end && (*value == ' ' || *value == '\t')) ++value;
    const size_t nameLength = colon - cursor;
    const size_t valueLength = end - value;
    if (equalHeaderName(cursor, nameLength, "Content-Length")) {
      if (hasLength || valueLength == 0 || valueLength > 10) {
        reject(400, "Bad Request");
        return false;
      }
      for (size_t i = 0; i < valueLength; ++i) {
        if (value[i] < '0' || value[i] > '9') { reject(400, "Bad Request"); return false; }
      }
      char number[11];
      memcpy(number, value, valueLength);
      number[valueLength] = '\0';
      char* numberEnd = nullptr;
      const unsigned long parsed = strtoul(number, &numberEnd, 10);
      if (!numberEnd || *numberEnd != '\0') {
        reject(400, "Bad Request");
        return false;
      }
      contentLength = parsed;
      hasLength = true;
    } else if (equalHeaderName(cursor, nameLength, "Transfer-Encoding")) {
      transferEncoding = true;
    } else if (equalHeaderName(cursor, nameLength, "Content-Type")) {
      urlEncoded = startsWithIgnoreCase(value, valueLength,
                                         "application/x-www-form-urlencoded");
      if (startsWithIgnoreCase(value, valueLength, "multipart/")) {
        reject(415, "Unsupported Media Type");
        return false;
      }
    }
    cursor = end + 2;
  }

  if (transferEncoding || contentLength > maxBodyBytes_) {
    reject(413, "Payload Too Large");
    return false;
  }
  // Empty action POSTs (e.g. NTP sync) need no Content-Type. Nonempty bodies do.
  if (hasBodyMethod && contentLength != 0 && !urlEncoded) {
    reject(415, "Unsupported Media Type");
    return false;
  }
  if (!hasBodyMethod && contentLength != 0) {
    reject(400, "Bad Request");
    return false;
  }
  return true;
}

void BoundedWebServer::reject(int code, const char* reason) {
  char response[192];
  const int length = snprintf(response, sizeof(response),
      "HTTP/1.1 %d %s\r\nConnection: close\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: %u\r\n\r\n%s",
      code, reason, static_cast<unsigned>(strlen(reason)), reason);
  if (length > 0) _currentClient.write(reinterpret_cast<const uint8_t*>(response), length);
  _currentClient.stop();
  _currentStatus = HC_NONE;
  resetGate();
}

void BoundedWebServer::resetGate() {
  gateState_ = GateState::WaitingForHeader;
  acceptedAtMs_ = 0;
  expectedRequestBytes_ = 0;
  header_[0] = '\0';
}
