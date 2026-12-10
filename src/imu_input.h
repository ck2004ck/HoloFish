#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

struct ImuSnapshot {
  uint32_t sampledAtMs = 0;
  float ax = 0;
  float ay = 0;
  float az = -1;
  float gx = 0;
  float gy = 0;
  float gz = 0;
  uint32_t errorCount = 0;
  uint32_t gestureCount = 0;
  uint8_t address = 0;
  uint8_t revision = 0;
  uint8_t gesture = 0;
  bool ready = false;
};

class ImuInput {
public:
  bool begin();
  bool read(ImuSnapshot& snapshot) const;

private:
  static void taskEntry(void* context);
  void taskLoop();
  bool initialize();
  bool readReg(uint8_t reg, uint8_t& value);
  bool writeReg(uint8_t reg, uint8_t value);
  bool readSample(ImuSnapshot& snapshot);

  StaticQueue_t queueControl_{};
  alignas(ImuSnapshot) uint8_t queueStorage_[sizeof(ImuSnapshot)] = {};
  QueueHandle_t queue_ = nullptr;
  TaskHandle_t task_ = nullptr;
  uint8_t address_ = 0;
  uint8_t revision_ = 0;
};
