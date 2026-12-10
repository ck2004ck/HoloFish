#pragma once
#include <stdint.h>

namespace feeder_motion {
constexpr uint32_t kDurationMs = 1460;
constexpr uint32_t kFramePeriodMs = 33;
constexpr float ease(float value) {
    return value <= 0 ? 0 : value >= 1 ? 1 : value * value * (3 - 2 * value);
}
constexpr float pourAmount(uint32_t elapsed) {
    return elapsed < 430 ? ease(elapsed / 430.0f) :
           elapsed < 1040 ? 1 : 1 - ease((elapsed - 1040) / 420.0f);
}
constexpr float angleAt(uint32_t elapsed) {
    return elapsed < 180 ? -8 * ease(elapsed / 180.0f) :
           elapsed < 430 ? -8 + 126 * ease((elapsed - 180) / 250.0f) :
           elapsed < 1040 ? 118 : 118 * (1 - ease((elapsed - 1040) / 420.0f));
}
constexpr uint32_t particleBirth(unsigned index) { return 420 + index * 76; }
constexpr unsigned kParticleCount = 7;
constexpr uint32_t kParticleLifeMs = 420;
static_assert(angleAt(0) == 0 && angleAt(kDurationMs) == 0, "upright at both ends");
static_assert(angleAt(430) == 118 && angleAt(1040) == 118, "stable pouring pose");
static_assert(particleBirth(kParticleCount - 1) + kParticleLifeMs < kDurationMs, "particles finish before reset");
}  // namespace feeder_motion
