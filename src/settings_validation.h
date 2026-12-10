#pragma once
#include <stdint.h>

// 255/255 means keep the fish's existing randomly assigned colors.
constexpr bool validFishColorSetting(uint32_t body, uint32_t fin) {
  return (body < 6 && fin < 2) || (body == 255 && fin == 255);
}
static_assert(validFishColorSetting(255, 255), "Unchanged colors must round-trip");
static_assert(validFishColorSetting(5, 1), "Last palette/fin must remain valid");
static_assert(!validFishColorSetting(255, 0), "Do not accept half-unchanged pairs");
static_assert(!validFishColorSetting(6, 0), "Reject out of bounds palette");
