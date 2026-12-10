#pragma once
#include <stdint.h>
namespace display_policy {
struct Options { bool showTime; bool showWifi; };
constexpr Options fromLegacy(bool enabled) { return {enabled, enabled}; }
constexpr bool validScale(unsigned q) { return q >= 4 && q <= 12; }
constexpr int glyphWidth(unsigned q) { return (5 * q + 3) / 4; }
constexpr int glyphHeight(unsigned q) { return (7 * q + 3) / 4; }
constexpr int advance(unsigned q) { return (6 * q + 3) / 4; }
constexpr int clockWidth(unsigned q, bool seconds = false) { return (seconds ? 7 : 4) * advance(q) + glyphWidth(q); }
constexpr int barHeight(bool time, bool wifi, unsigned q = 6) { return time ? glyphHeight(q) + 5 : wifi ? 12 : 0; }
constexpr int kClockY = 2;
}  // namespace display_policy
