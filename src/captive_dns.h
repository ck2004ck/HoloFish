#pragma once

#include <Arduino.h>
#include <WiFiUdp.h>

class CaptiveDns {
public:
  bool start(const IPAddress& address);
  void stop();
  void processNextRequest();

private:
  WiFiUDP udp_;
  IPAddress address_;
  bool running_ = false;
  uint8_t packet_[512] = {};
};
