#include "../src/network_policy.h"
using namespace network_policy;
static_assert(kNtpAttemptTimeoutMs == 45000, "Full three-server window");
static_assert(ntpServerIndex(0, 0) == 0 && ntpServerIndex(0, 1) == 1 && ntpServerIndex(0, 2) == 2, "Initial order");
static_assert(ntpServerIndex(1, 0) == 1 && ntpServerIndex(1, 1) == 2 && ntpServerIndex(1, 2) == 0, "Rotate first failure");
static_assert(ntpServerIndex(2, 0) == 2 && ntpServerIndex(2, 1) == 0 && ntpServerIndex(2, 2) == 1, "Rotate second failure");
static_assert(ntpServerIndex(3, 0) == 0, "Rotation wraps");
static_assert(ntpServerIndex(UINT32_MAX, 2) < 3, "Counter boundary is bounded");
static_assert(nextNtpRetryMs(15000) == 30000 && nextNtpRetryMs(120000) == 240000, "Backoff");
static_assert(nextNtpRetryMs(240000) == 300000 && nextNtpRetryMs(300000) == 300000, "Capped retry");
int main() { return 0; }
