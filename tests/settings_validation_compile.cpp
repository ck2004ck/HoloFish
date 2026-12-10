#include "../src/settings_validation.h"
#include <stdint.h>
static_assert(validFishColorSetting(0, 0), "First palette");
static_assert(validFishColorSetting(5, 1), "Last palette");
static_assert(validFishColorSetting(255, 255), "Persisted default");
static_assert(!validFishColorSetting(256, 255), "Overflow");
static_assert(!validFishColorSetting(UINT32_MAX, UINT32_MAX), "Huge values");
static_assert(!validFishColorSetting(255, 1), "Half sentinel");
static_assert(!validFishColorSetting(3, 255), "Half sentinel");
static_assert(!validFishColorSetting(0, 2), "Bad fin");
int main() { return 0; }
