#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <type_traits>
#include <atomic>

struct FishStatusSnapshot {
  uint32_t meals = 0;
  uint16_t stageProgressPermille = 0;
  uint8_t stage = 0;
  uint8_t displayStage = 0;
  uint8_t body = 0, fin = 0, species = 0;
};

struct EventStatusSnapshot {
  uint32_t remainingMs = 0;
  uint32_t nextInMs = 0;
  uint32_t started = 0;
  uint32_t completed = 0;
  uint16_t counts[6] = {};
  uint8_t current = 0;
  uint8_t last = 0;
};

struct MicrophoneStatusSnapshot {
  uint32_t sampledAtMs = 0;
  uint32_t peak = 0;
  uint32_t rms = 0;
  uint32_t noise = 0;
  uint32_t threshold = 0;
  uint32_t snapCount = 0;
  uint32_t loudCount = 0;
  uint32_t clapCount = 0;
  uint32_t clipCount = 0;
  uint32_t readErrorCount = 0;
  uint32_t shortReadCount = 0;
  uint16_t level = 0;
  uint16_t music = 0;
  uint16_t beat = 0;
  uint16_t bpm = 0;
  uint8_t healthy = 0;
  uint8_t ready = 0;
};

struct RuntimeSnapshot {
  uint64_t sampledAtMs = 0;
  uint64_t droppedFramesTotal = 0;
  uint32_t sequence = 0;
  uint32_t uptimeSeconds = 0;
  uint32_t settingsGeneration = 0;
  uint32_t eaten = 0;
  uint32_t fishRevision = 0, fishRequestId = 0;
  uint8_t fishResult = 0;  // 1 applied, 2 stale, 3 full, 4 invalid, 5 expired
  bool fishSavePending = false;
  uint32_t renderDrawUs=0,renderPrepareUs=0,renderTransferUs=0;
  uint32_t renderWorkUs=0;
  uint16_t transferPermille=0,targetFps=30;
  uint32_t renderAverageUs = 0;
  uint32_t renderMaximumUs = 0;
  uint32_t droppedFramesWindow = 0;
  uint32_t heapFreeBytes = 0;
  uint32_t heapMinimumBytes = 0;
  uint32_t heapLargestBlockBytes = 0;
  FishStatusSnapshot fish[17];
  EventStatusSnapshot events;
  MicrophoneStatusSnapshot microphone;
  uint16_t fpsTenths = 0;
  uint8_t fishCount = 0;
  uint8_t flags = 0;
};

enum RuntimeSnapshotFlag : uint8_t {
  kRuntimeStorageReady = 1u << 0,
  kRuntimeMicrophoneReady = 1u << 1,
  kRuntimePerformanceValid = 1u << 2,
};

static_assert(std::is_standard_layout<RuntimeSnapshot>::value, "Runtime snapshot must be standard layout");
static_assert(std::is_trivially_copyable<RuntimeSnapshot>::value, "Runtime snapshot must be copyable");

struct FishCommand {
  uint32_t requestId = 0, revision = 0, settingsGeneration = 0, atMs = 0;
  uint8_t index = 0;
  bool add = false;
};

class RuntimeSnapshotMailbox {
public:
  void begin();
  void publish(const RuntimeSnapshot& snapshot);
  bool read(RuntimeSnapshot& snapshot) const;
  bool queueFish(const FishCommand& request);
  bool takeFish(FishCommand& request);
  bool fishBusy() const { return fishBusy_.load(); }

private:
  uint32_t completedFish_ = 0;  // animation owner only
  std::atomic<bool> fishBusy_{false};
  StaticQueue_t fishControl_{};
  alignas(FishCommand) uint8_t fishStorage_[sizeof(FishCommand)] = {};
  QueueHandle_t fishQueue_ = nullptr;
  StaticQueue_t queueControl_{};
  alignas(RuntimeSnapshot) uint8_t queueStorage_[sizeof(RuntimeSnapshot)] = {};
  QueueHandle_t queue_ = nullptr;
};
