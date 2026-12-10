#pragma once

#include <Arduino.h>

namespace aquarium {

struct StatusBarView {
  bool showTime = false;
  bool showWifi = false;
  bool showSeconds = false;
  uint8_t clockScaleQuarter = 6;
  bool timeValid = false;
  bool wifiConnected = false;
  uint8_t hour = 0;
  uint8_t minute = 0;
  uint8_t second = 0;
  uint8_t wifiLevel = 0;
};

void drawStatusBar(uint8_t* pixels, const StatusBarView& view);

}  // namespace aquarium
