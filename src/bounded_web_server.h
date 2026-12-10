#pragma once

#include <WebServer.h>

class BoundedWebServer : public WebServer {
public:
  BoundedWebServer(uint16_t port, size_t maxHeaderBytes, size_t maxBodyBytes,
                   uint32_t receiveDeadlineMs);

  void handleClient() override;

private:
  enum class GateState : uint8_t {
    WaitingForHeader,
    WaitingForBody,
    Ready,
  };

  void acceptClient();
  void inspectRequest();
  bool validateHeader(size_t headerBytes, size_t& contentLength);
  void reject(int code, const char* reason);
  void resetGate();

  GateState gateState_ = GateState::WaitingForHeader;
  size_t maxHeaderBytes_ = 0;
  size_t maxBodyBytes_ = 0;
  uint32_t receiveDeadlineMs_ = 0;
  uint32_t acceptedAtMs_ = 0;
  size_t expectedRequestBytes_ = 0;
  char header_[1025] = {};
};
