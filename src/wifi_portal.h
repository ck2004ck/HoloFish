#pragma once

#include <Arduino.h>
#include <time.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "ble_manager.h"
#include "bounded_web_server.h"
#include "captive_dns.h"
#include "config_store.h"
#include "runtime_snapshot.h"

class WifiPortal {
public:
  enum class Mode : uint8_t {
    Starting,
    StaConnecting,
    StaOnline,
    ApProvisioning,
    StaOnlineGrace,
    Failed,
  };

  struct Snapshot {
    Mode mode = Mode::Starting;
    bool apActive = false;
    bool mdnsActive = false;
    bool storageReady = false;
    int32_t rssi = 0;
    uint32_t ip = 0;
    uint32_t minimumHeap = 0;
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

  bool begin(ConfigStore& store, RuntimeSnapshotMailbox& runtimeMailbox, BleManager& bleManager,
             const ConfigStore::WifiConfig* config, const ConfigStore::Settings& settings);
  Snapshot snapshot() const;
  const char* modeName() const;
  const char* modeName(Mode mode) const;

private:
  static constexpr int kMaxNetworks = 12;

  struct ScanNetwork {
    char ssidHex[ConfigStore::kSsidBytes * 2 + 1] = {};
    int32_t rssi = 0;
    uint8_t channel = 0;
    bool secure = false;
  };

  enum class ScanState : uint8_t {
    Idle,
    Running,
    Ready,
    Failed,
  };

  static void taskEntry(void* context);
  void taskLoop();
  void configureRoutes();
  void serviceStateMachine();
  void serviceSavedConfig();
  void serviceScan();
  void startSta();
  void finishStaConnection();
  void serviceOnlineServices();
  void startAp();
  void stopAp();
  void startHttp();
  void stopMdns();
  void publishSnapshot();

  void handleRoot();
  void handleStatus();
  void handleFish();
  void handleFishChange();
  void handleSettings();
  void handleSettingsUpdate();
  void handleBleStatus();
  void handleBleScan();
  void handleBleConnect();
  void handleBleDisconnect();
  void handleBleForget();
  void serviceSettings();
  void serviceTelemetry();
  void serviceTimeSync();
  void startTimeSync();
  void handleNetworkStatus();
  void handleNetworks();
  void handleWifiConnect();
  void handleNtpSync();
  void handleProvision();
  void handleProvisionStatus();
  void handleProvisionComplete();
  void handleGenerate204();
  void handleHotspotDetect();
  void handleNcsi();
  void handleConnectTest();
  void handleNotFound();
  void sendJson(int code, const char* json);
  void sendRedirect();

  bool validateProvision(ConfigStore::ProvisionRequest& request,
                         int& responseCode, const char*& message);
  bool copyArg(const char* name, char* destination, size_t capacity,
               bool allowEmpty, bool& duplicate, int& foundFields);
  bool isApRequest();
  bool isLanRequest();
  bool requireCsrf();
  void handleDashboard();
  bool writeStatus(char* response, size_t capacity, const RuntimeSnapshot& runtime);
  bool writeFish(char* response, size_t capacity, const RuntimeSnapshot& runtime);
  bool writeSettings(char* response, size_t capacity);
  bool writeNetworkStatus(char* response, size_t capacity);

  ConfigStore* store_ = nullptr;
  RuntimeSnapshotMailbox* runtimeMailbox_ = nullptr;
  BleManager* bleManager_ = nullptr;
  ConfigStore::WifiConfig config_;
  bool hasConfig_ = false;
  BoundedWebServer server_{80, 1024, 768, 1500};
  CaptiveDns dns_;
  SemaphoreHandle_t snapshotLock_ = nullptr;
  TaskHandle_t task_ = nullptr;
  Snapshot snapshot_;
  Mode mode_ = Mode::Starting;
  bool httpActive_ = false;
  bool apActive_ = false;
  bool mdnsActive_ = false;
  uint32_t stateDeadlineMs_ = 0;
  bool connectQueued_ = false;
  bool connectFailed_ = false;
  bool onlineServicesPending_ = false;
  uint32_t onlineServicesAtMs_ = 0;
  uint32_t bootId_ = 0;
  uint32_t activeProvisionRequest_ = 0;
  ScanState scanState_ = ScanState::Idle;
  ScanNetwork networks_[kMaxNetworks];
  int networkCount_ = 0;
  uint32_t scanRetryAtMs_ = 0;
  char apName_[20] = {};
  ConfigStore::Settings settings_;
  uint32_t settingsRequestId_ = 0;
  uint32_t nextTelemetryMs_ = 0;
  int32_t filteredRssi_ = -100;
  bool ntpPending_ = false;
  bool ntpTimedOut_ = false;
  uint32_t ntpObservedSequence_ = 0;
  uint32_t ntpAttempts_ = 0;
  uint32_t ntpDeadlineMs_ = 0;
  uint32_t nextNtpAttemptMs_ = 0;
  uint32_t ntpRetryMs_ = 15000;
  time_t lastNtpSync_ = 0;
  uint32_t nextReconnectMs_ = 0;
  uint32_t reconnectDelayMs_ = 15000;
  bool scanRequested_ = false;
  uint32_t scanCompletedMs_ = 0;
  uint8_t csrfToken_[16] = {};
  // Single HTTP task owns these fixed buffers. No per-poll heap or large stack buffers.
  char response_[8192] = {};
  BleManager::Snapshot bleScratch_;
};
