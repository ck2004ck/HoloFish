#pragma once

namespace aquarium {
constexpr float kGrowthTransitionSeconds = 1.10f;
constexpr float smoothGrowth(float progress) {
  return progress <= 0 ? 0 : progress >= 1 ? 1 : progress * progress * (3 - 2 * progress);
}
constexpr float growthScale(float fromScale, float secondsRemaining) {
  return fromScale + (1 - fromScale) * smoothGrowth(1 - secondsRemaining / kGrowthTransitionSeconds);
}
static_assert(smoothGrowth(-1) == 0 && smoothGrowth(2) == 1, "bounded easing");
static_assert(smoothGrowth(0.5f) == 0.5f, "smooth midpoint");
static_assert(growthScale(0.5f, kGrowthTransitionSeconds) == 0.5f, "start at old size");
static_assert(growthScale(0.5f, 0) == 1, "finish at full size");
}  // namespace aquarium
