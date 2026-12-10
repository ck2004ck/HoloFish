#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <type_traits>

struct MicTuning {
  uint32_t minimumThreshold = 12000;
  uint16_t noiseMultiplierTenths = 70;
  uint16_t crestRatioTenths = 28;
  uint32_t transientCooldownMs = 500;
  uint16_t loudSensitivityTenths = 24;
  uint16_t beatSensitivityTenths = 15;
};

struct MicMetrics {
  uint32_t timestampMs = 0;
  float currentRms = 0.0f;
  float currentNoise = 0.0f;
  float currentThreshold = 0.0f;
  float peakHold = 0.0f;
  uint16_t level = 0;
  uint16_t music = 0;
  uint16_t beat = 0;
  uint16_t bpm = 0;
  uint32_t snapCount = 0;
  uint32_t loudCount = 0;
  uint32_t clapCount = 0;
  uint32_t clipCount = 0;
  uint32_t readErrorCount = 0;
  uint32_t shortReadCount = 0;
  uint8_t healthy = 0;
  uint8_t ready = 0;
  uint16_t reserved = 0;
};

static_assert(std::is_trivially_copyable<MicTuning>::value,
              "MicTuning must remain queue-copyable");
static_assert(std::is_trivially_copyable<MicMetrics>::value,
              "MicMetrics must remain queue-copyable");
static_assert(sizeof(MicTuning) <= 32, "MicTuning unexpectedly grew");
static_assert(sizeof(MicMetrics) <= 64, "MicMetrics unexpectedly grew");

class SnapInput {
public:
  bool begin();
  bool consumeSnap();
  bool readMetrics(MicMetrics& metrics) const;
  void setTuning(const MicTuning& tuning);
  bool ready() const;
  void setTelemetry(bool enabled);
  bool telemetry() const;

private:
  static const uint32_t kTaskStackBytes = 6144;

  static void taskEntry(void* context);
  void taskLoop();
  void publishMetrics(const MicMetrics& metrics);

  MicTuning requestedTuning_;
  uint32_t consumedSnapCount_ = 0;
  uint8_t telemetry_ = 0;

  QueueHandle_t tuningQueue_ = nullptr;
  QueueHandle_t metricsQueue_ = nullptr;
  StaticQueue_t tuningQueueStorage_;
  StaticQueue_t metricsQueueStorage_;
  uint8_t tuningQueueBuffer_[sizeof(MicTuning)];
  uint8_t metricsQueueBuffer_[sizeof(MicMetrics)];

  TaskHandle_t task_ = nullptr;
  StaticTask_t taskStorage_;
  StackType_t taskStack_[kTaskStackBytes / sizeof(StackType_t)];
};
