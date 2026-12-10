#include "captive_dns.h"

#include <lwip/def.h>
#include <string.h>

namespace {
constexpr uint16_t kDnsPort = 53;
constexpr size_t kHeaderBytes = 12;
constexpr uint16_t kTypeA = 1;
constexpr uint16_t kClassInternet = 1;
constexpr uint32_t kTtlSeconds = 60;

uint16_t readU16(const uint8_t* data) {
  return static_cast<uint16_t>((data[0] << 8) | data[1]);
}

void writeU16(uint8_t*& output, uint16_t value) {
  *output++ = static_cast<uint8_t>(value >> 8);
  *output++ = static_cast<uint8_t>(value);
}

void writeU32(uint8_t*& output, uint32_t value) {
  *output++ = static_cast<uint8_t>(value >> 24);
  *output++ = static_cast<uint8_t>(value >> 16);
  *output++ = static_cast<uint8_t>(value >> 8);
  *output++ = static_cast<uint8_t>(value);
}
}

bool CaptiveDns::start(const IPAddress& address) {
  stop();
  address_ = address;
  running_ = udp_.begin(kDnsPort) == 1;
  return running_;
}

void CaptiveDns::stop() {
  if (running_) udp_.stop();
  running_ = false;
}

void CaptiveDns::processNextRequest() {
  if (!running_) return;
  const int packetSize = udp_.parsePacket();
  if (packetSize <= 0) return;
  const IPAddress remoteIp = udp_.remoteIP();
  const uint16_t remotePort = udp_.remotePort();
  if (packetSize < static_cast<int>(kHeaderBytes) || packetSize > static_cast<int>(sizeof(packet_))) {
    while (udp_.available() > 0) udp_.read();
    return;
  }
  const int read = udp_.read(packet_, packetSize);
  if (read != packetSize) return;

  const uint16_t flags = readU16(packet_ + 2);
  const uint16_t questions = readU16(packet_ + 4);
  const uint16_t answers = readU16(packet_ + 6);
  const uint16_t authorities = readU16(packet_ + 8);
  const uint16_t additional = readU16(packet_ + 10);
  if ((flags & 0x8000u) != 0 || (flags & 0x7800u) != 0 || questions != 1 ||
      answers != 0 || authorities != 0 || additional != 0) return;

  size_t offset = kHeaderBytes;
  size_t decodedLength = 0;
  while (offset < static_cast<size_t>(packetSize)) {
    const uint8_t labelLength = packet_[offset++];
    if (labelLength == 0) break;
    if (labelLength > 63 || offset + labelLength > static_cast<size_t>(packetSize) ||
        decodedLength + labelLength + 1 > 255) return;
    decodedLength += labelLength + 1;
    offset += labelLength;
  }
  if (offset == kHeaderBytes || offset + 4 > static_cast<size_t>(packetSize) ||
      packet_[offset - 1] != 0 || offset + 4 != static_cast<size_t>(packetSize)) return;
  const size_t questionBytes = offset + 4 - kHeaderBytes;
  const uint16_t queryType = readU16(packet_ + offset);
  const uint16_t queryClass = readU16(packet_ + offset + 2);
  if (queryClass != kClassInternet || (queryType != kTypeA && queryType != 28)) return;

  uint8_t response[512];
  uint8_t* out = response;
  writeU16(out, readU16(packet_));
  writeU16(out, static_cast<uint16_t>(0x8000u | 0x0400u | (flags & 0x0100u)));
  writeU16(out, 1);
  writeU16(out, queryType == kTypeA ? 1 : 0);
  writeU16(out, 0);
  writeU16(out, 0);
  memcpy(out, packet_ + kHeaderBytes, questionBytes);
  out += questionBytes;
  if (queryType == kTypeA) {
    writeU16(out, 0xc00c);
    writeU16(out, kTypeA);
    writeU16(out, kClassInternet);
    writeU32(out, kTtlSeconds);
    writeU16(out, 4);
    *out++ = address_[0];
    *out++ = address_[1];
    *out++ = address_[2];
    *out++ = address_[3];
  }

  udp_.beginPacket(remoteIp, remotePort);
  udp_.write(response, out - response);
  udp_.endPacket();
}
