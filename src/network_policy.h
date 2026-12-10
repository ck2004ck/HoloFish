#pragma once
#include <stdint.h>

namespace network_policy {
// Give all three upstreams their response window; 30 s could restart before slot 3.
constexpr uint32_t kNtpAttemptTimeoutMs = 45000;
constexpr const char* kTimeServers[] = {"ntp.aliyun.com", "ntp.tencent.com", "pool.ntp.org"};
constexpr uint8_t ntpServerIndex(uint32_t attempt, uint8_t slot) {
  return static_cast<uint8_t>((attempt % 3u + slot % 3u) % 3u);
}
constexpr uint32_t nextNtpRetryMs(uint32_t delay) {
  return delay < 150000u ? delay * 2u : 300000u;
}
}
