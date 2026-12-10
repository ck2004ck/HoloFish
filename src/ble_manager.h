#pragma once

#include <Arduino.h>
#include "../shared/pour_protocol.h"
#include <atomic>
#include <Preferences.h>
#include "ble_peer.h"
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <type_traits>

class NimBLEClient;
class NimBLERemoteCharacteristic;

class BleManager {
public:
  static constexpr uint8_t kMaxDevices = 8;
  static constexpr uint8_t kMaxServices = 12;
  static constexpr uint8_t kMaxCharacteristics = 24;
  static constexpr uint8_t kMaxNotifications = 8;
  static constexpr uint8_t kNotificationPreviewBytes = 16;
  static constexpr uint8_t kNameBytes = 32;
  static constexpr uint8_t kAddressBytes = 18;
  static constexpr uint8_t kUuidBytes = 37;
  static constexpr uint32_t kScanSeconds = 4;

  enum class State : uint8_t {
    kStopped,
    kIdle,
    kScanning,
    kConnecting,
    kConnected,
    kDisconnecting,
    kError,
  };

  enum class Error : uint8_t {
    kNone,
    kAlreadyStarted,
    kQueueCreateFailed,
    kTaskCreateFailed,
    kStackInitFailed,
    kBusy,
    kStaleSelection,
    kInvalidSelection,
    kScanFailed,
    kClientCreateFailed,
    kConnectFailed,
    kDisconnected,
    kGattDiscoveryFailed,
    kPeerStorageFailed,
  };

  enum class AddressType : uint8_t {
    kPublic = 0,
    kRandom = 1,
    kPublicIdentity = 2,
    kRandomIdentity = 3,
    kUnknown = 0xff,
  };

  enum DeviceFlag : uint8_t {
    kDeviceHasName = 1u << 0,
    kDeviceHasAppearance = 1u << 1,
    kDeviceAdvertisesHid = 1u << 2,
  };

  enum CharacteristicFlag : uint8_t {
    kCharRead = 1u << 0,
    kCharWrite = 1u << 1,
    kCharWriteNoResponse = 1u << 2,
    kCharNotify = 1u << 3,
    kCharIndicate = 1u << 4,
    kCharSubscribed = 1u << 5,
  };

  enum SnapshotFlag : uint8_t {
    kStackReady = 1u << 0,
    kConnected = 1u << 1,
    kGattTruncated = 1u << 2,
    kHidServiceFound = 1u << 3,
  };

  struct Device {
    char name[kNameBytes] = {};
    char address[kAddressBytes] = {};
    uint32_t generation = 0;
    int16_t rssi = 0;
    uint16_t appearance = 0;
    uint8_t index = 0;
    AddressType addressType = AddressType::kUnknown;
    uint8_t flags = 0;
  };

  struct Service {
    char uuid[kUuidBytes] = {};
    uint16_t handle = 0;
    uint8_t firstCharacteristic = 0;
    uint8_t characteristicCount = 0;
  };

  struct Characteristic {
    char uuid[kUuidBytes] = {};
    uint16_t handle = 0;
    uint8_t serviceIndex = 0;
    uint8_t flags = 0;
  };

  struct Notification {
    uint32_t timestampMs = 0;
    char uuid[kUuidBytes] = {};
    uint16_t handle = 0;
    uint16_t length = 0;
    uint8_t previewLength = 0;
    uint8_t isNotify = 0;
    char hexPreview[kNotificationPreviewBytes * 2 + 1] = {};
  };

  struct Snapshot {
    uint32_t sequence = 0;
    uint32_t updatedAtMs = 0;
    uint32_t completedRequestId = 0;
    uint32_t activeRequestId = 0;
    uint32_t scanGeneration = 0;
    uint32_t notificationDrops = 0;
    uint32_t commandDrops = 0;
    uint32_t heapFreeBytes = 0;
    uint32_t heapMinimumBytes = 0;
    uint32_t heapLargestBlockBytes = 0;
    Device devices[kMaxDevices];
    Service services[kMaxServices];
    Characteristic characteristics[kMaxCharacteristics];
    Notification notifications[kMaxNotifications];
    uint16_t connectedMtu = 0;
    int16_t connectedRssi = 0;
    bool remembered=false,autoPaused=false,peerSaveFailed=false;
    uint8_t deviceCount = 0;
    uint8_t serviceCount = 0;
    uint8_t characteristicCount = 0;
    uint8_t notificationCount = 0;
    uint8_t notificationWriteIndex = 0;
    State state = State::kStopped;
    Error error = Error::kNone;
    Error requestError = Error::kNone;
    uint8_t flags = 0;
  };

  BleManager() = default;
  ~BleManager() = default;
  BleManager(const BleManager&) = delete;
  BleManager& operator=(const BleManager&) = delete;

  bool begin();
  bool requestScan(uint32_t requestId);
  bool requestConnect(uint32_t requestId, uint32_t generation, uint8_t index);
  bool requestDisconnect(uint32_t requestId);
  bool requestForget(uint32_t requestId);
  bool read(Snapshot& snapshot) const;
  bool feederConnected() const;
  bool feederTransportReady() const { return feederConfirmed_.load(); }
  void setNetworkBusy(bool busy) { networkBusy_.store(busy); }
  struct FeederRequest {
    pour::Frame frame;
    uint32_t epoch = 0;
    uint32_t receivedAtMs = 0;
  };
  bool feederTakeRequest(FeederRequest& request);
  void feederReply(const FeederRequest& request, const pour::Frame& reply);
  uint32_t feederEpoch() const { return feederEpoch_.load(); }

  static bool isBusy(State state);
  static bool isConnected(State state);
  static const char* stateName(State state);
  static const char* errorName(Error error);

public:
  class ClientCallbacks;

private:
  enum class CommandType : uint8_t { kScan, kConnect, kDisconnect, kForget };
  struct Command {
    uint32_t requestId = 0;
    uint32_t generation = 0;
    uint8_t index = 0;
    CommandType type = CommandType::kScan;
  };

  static constexpr uint8_t kCommandDepth = 4;
  static constexpr uint32_t kTaskStackBytes = 8192;
  static constexpr uint32_t kInitMinimumFreeBytes = 45000;
  static constexpr uint32_t kInitMinimumLargestBlockBytes = 24000;

  static void taskEntry(void* context);
  void taskLoop();
  bool enqueue(const Command& command);
  bool initializeStack();
  void completeCommand(uint32_t requestId, State state, Error error = Error::kNone);
  void handleScan(const Command& command);
  void handleConnect(const Command& command);
  void handleDisconnect(const Command& command);
  void autoConnectFeeder();
  void disconnectClient();
  bool inventoryGatt();
  bool inventoryFeeder();
  bool connectFeeder(const ble_peer::Record& peer);
  void handleForget(const Command& command);
  void rememberCandidate();
  Preferences peerStore_;
  bool peerStoreReady_=false;
  ble_peer::Record rememberedPeer_,candidatePeer_;
  ble_peer::Retry retry_;
  uint32_t handshakeDeadline_=0;
  std::atomic<bool> feederConfirmed_{false};
  void publish(bool refreshHeap = true);
  void serviceFeederReplies();
  void setState(State state, Error error = Error::kNone);
  void noteDisconnected();
  void captureNotification(NimBLERemoteCharacteristic* characteristic,
                           const uint8_t* data, size_t length, bool isNotify);

  static BleManager* owner_;
  static void notificationCallback(NimBLERemoteCharacteristic* characteristic,
                                   uint8_t* data, size_t length, bool isNotify);

  StaticQueue_t commandQueueControl_{};
  alignas(Command) uint8_t commandQueueStorage_[kCommandDepth * sizeof(Command)] = {};
  QueueHandle_t commandQueue_ = nullptr;
  StaticQueue_t snapshotQueueControl_{};
  alignas(Snapshot) uint8_t snapshotQueueStorage_[sizeof(Snapshot)] = {};
  QueueHandle_t snapshotQueue_ = nullptr;
  StaticQueue_t feederQueueControl_{};
  alignas(FeederRequest) uint8_t feederCommandStorage_[4 * sizeof(FeederRequest)] = {};
  StaticQueue_t feederReplyControl_{};
  alignas(FeederRequest) uint8_t feederReplyStorage_[sizeof(FeederRequest)] = {};
  QueueHandle_t feederReplyQueue_ = nullptr;
  NimBLERemoteCharacteristic* ackCharacteristic_ = nullptr;
  std::atomic<uint32_t> feederEpoch_{1};
  QueueHandle_t feederQueue_ = nullptr;
  TaskHandle_t task_ = nullptr;
  NimBLEClient* client_ = nullptr;
  Snapshot working_{};
  NimBLERemoteCharacteristic* subscribed_[kMaxCharacteristics] = {};
  uint8_t subscribedSnapshotIndex_[kMaxCharacteristics] = {};
  uint8_t subscribedCount_ = 0;
  std::atomic<bool> disconnected_{false};
  std::atomic<bool> notificationDirty_{false};
  std::atomic<bool> networkBusy_{true};
  std::atomic<bool> feederLink_{false};

  portMUX_TYPE callbackMux_ = portMUX_INITIALIZER_UNLOCKED;
};

static_assert(std::is_standard_layout<BleManager::Snapshot>::value,
              "BLE snapshot must be standard layout");
static_assert(std::is_trivially_copyable<BleManager::Snapshot>::value,
              "BLE snapshot must be trivially copyable");
static_assert(sizeof(BleManager::Device) <= 64, "BLE device record grew unexpectedly");
static_assert(sizeof(BleManager::Service) <= 44, "BLE service record grew unexpectedly");
static_assert(sizeof(BleManager::Characteristic) <= 44,
              "BLE characteristic record grew unexpectedly");
static_assert(sizeof(BleManager::Notification) <= 88,
              "BLE notification record grew unexpectedly");
static_assert(sizeof(BleManager::Snapshot) <= 4096, "BLE snapshot must remain tightly bounded");
