#pragma once
#include <stdint.h>
namespace pour {
constexpr uint32_t kAckTimeoutMs = 1800;
constexpr uint32_t kRequestTtlMs = 300;
constexpr uint32_t kStartStableMs = 150;
constexpr float kStartAngle = 80;
constexpr float kPauseAngle = 60;
constexpr float kResetAngle = 35;
constexpr uint32_t lerpInterval(uint32_t a, uint32_t b, uint32_t t, uint32_t span) {
    return a-(a-b)*(t>span?span:t)/span;
}
constexpr uint32_t intervalMs(bool feed, uint32_t duration) {
    return duration<2000 ? lerpInterval(feed?1000:1400,feed?700:1000,duration,2000) :
        lerpInterval(feed?700:1000,feed?500:700,duration-2000,3000);
}
constexpr bool elapsed(uint32_t now, uint32_t then, uint32_t span) { return uint32_t(now-then)>=span; }
// IMU gating is deliberately separate from transport and rendering.
class Gate {
public:
    void block() { armed_=false; pouring_=false; candidate_=false; started_=0; }
    void update(float angle, bool valid, bool openingDown, uint32_t now) {
        if (!valid) { block(); return; }
        if (angle<kResetAngle) { armed_=true; pouring_=candidate_=false; started_=0; return; }
        if (!armed_) return;
        if (angle<kPauseAngle || !openingDown) { pouring_=candidate_=false; started_=0; return; }
        if (pouring_) return;
        if (angle<kStartAngle) { candidate_=false; return; }
        if (!candidate_) { candidate_=true; candidateAt_=now; }
        if (elapsed(now,candidateAt_,kStartStableMs)) { pouring_=true; started_=now; }
    }
    bool active() const { return pouring_; }
    uint32_t duration(uint32_t now) const { return pouring_?uint32_t(now-started_):0; }
private:
    bool armed_=false,pouring_=false,candidate_=false;
    uint32_t candidateAt_=0,started_=0;
};
}  // namespace pour
