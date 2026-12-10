#pragma once

#include <Arduino.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

class ConfigStore {
public:
  static constexpr int kMaxFish = 17;
  static constexpr size_t kSsidBytes = 32;
  static constexpr size_t kWifiPasswordBytes = 64;
  static constexpr size_t kAdminPasswordBytes = 64;
  static constexpr size_t kHostnameBytes = 31;
  static constexpr size_t kDeviceNameBytes = 96;
  static constexpr size_t kSaltBytes = 16;
  static constexpr size_t kDigestBytes = 32;
  static constexpr size_t kMaxWifiFileBytes = 1536;

  struct WifiConfig {
    uint32_t generation = 0;
    char ssid[kSsidBytes + 1] = {};
    char wifiPassword[kWifiPasswordBytes + 1] = {};
    char hostname[kHostnameBytes + 1] = "holofish";
    char deviceName[kDeviceNameBytes + 1] = {};
    uint32_t kdfIterations = 0;
    uint8_t salt[kSaltBytes] = {};
    uint8_t adminDigest[kDigestBytes] = {};
  };

  struct Settings {
    uint32_t generation = 0;
    bool statusBarEnabled = false;  // Legacy CRC/migration field; aggregate of the two switches in schema 5.
    bool showTime = false;
    bool showWifi = false;
    bool showSeconds = false;
    uint8_t clockScaleQuarter = 6;
    char timezone[32] = "Asia/Shanghai";
    uint8_t fishBody[kMaxFish] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    uint8_t fishFin[kMaxFish] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    bool tiltEnabled = true;
    bool shakeEnabled = true;
    uint32_t micMinimumThreshold = 12000;
    uint16_t micNoiseMultiplierTenths = 70;
    uint16_t micCrestRatioTenths = 28;
    uint32_t micTransientCooldownMs = 500;
    uint16_t micLoudSensitivityTenths = 24;
    uint16_t micBeatSensitivityTenths = 15;
  };

  struct ProvisionRequest {
    uint32_t requestId = 0;
    char ssid[kSsidBytes + 1] = {};
    char wifiPassword[kWifiPasswordBytes + 1] = {};
    char deviceName[kDeviceNameBytes + 1] = {};
  };

  enum class SaveState : uint8_t {
    Idle,
    Pending,
    DerivingPassword,
    Saving,
    Saved,
    Failed,
  };

  enum class SaveError : uint8_t {
    None,
    StorageUnavailable,
    Busy,
    CryptoFailed,
    WriteFailed,
  };

  struct SaveStatus {
    uint32_t requestId = 0;
    SaveState state = SaveState::Idle;
    SaveError error = SaveError::None;
  };

  bool begin(bool sdReady);
  bool loadWifi(WifiConfig& config);
  bool loadSettings(Settings& settings);
  bool queueSettings(const Settings& settings, uint32_t requestId);
  bool consumeSavedSettings(Settings& settings, uint32_t& requestId);
  Settings settingsSnapshot() const;
  SaveStatus settingsStatus() const;
  bool queueProvision(const ProvisionRequest& request);
  bool queueWifi(const WifiConfig& config, uint32_t requestId);
  SaveStatus provisionStatus() const;
  bool consumeSavedWifi(WifiConfig& config, uint32_t& requestId);

  void loadGrowth(uint32_t meals[kMaxFish], uint8_t* fishCount = nullptr, uint8_t* bodies = nullptr, uint8_t* fins = nullptr, uint8_t* species = nullptr);
  void markGrowthDirty(const uint32_t meals[kMaxFish], uint32_t nowMs, uint8_t fishCount = 3, const uint8_t* bodies = nullptr, const uint8_t* fins = nullptr, bool immediate = false, const uint8_t* species = nullptr);
  bool consumeGrowthSaved();
  bool growthPending() const;
  bool sdReady() const { return sdReady_; }
  bool storageReady() const { return task_ && lock_ && (sdReady_ || nvsReady_); }

private:
  enum class CommandType : uint8_t {
    Provision,
    SaveSettings,
    SaveWifi,
  };

  struct Command {
    CommandType type = CommandType::Provision;
    ProvisionRequest provision;
    WifiConfig wifi;
    Settings settings;
    uint32_t requestId = 0;
  };

  struct GrowthPending {
    uint32_t meals[kMaxFish] = {};
    uint8_t fishCount = 3;
    uint8_t bodies[kMaxFish] = {}, fins[kMaxFish] = {}, species[kMaxFish] = {};
    bool immediate = false;
    uint32_t dirtyAtMs = 0;
    uint32_t generation = 0;
  };

  static void taskEntry(void* context);
  void taskLoop();
  void processProvision(ProvisionRequest& request);
  bool saveWifi(const WifiConfig& config);
  bool saveSettingsFile(const Settings& settings);
  bool saveGrowth(const uint32_t meals[kMaxFish], uint8_t fishCount, const uint8_t* bodies, const uint8_t* fins, const uint8_t* species);
  void setSaveStatus(uint32_t requestId, SaveState state, SaveError error);

  bool nvsReady_ = false;
  Preferences nvs_;
  bool sdReady_ = false;
  QueueHandle_t queue_ = nullptr;
  SemaphoreHandle_t lock_ = nullptr;
  TaskHandle_t task_ = nullptr;
  SaveStatus saveStatus_;
  WifiConfig savedWifi_;
  uint32_t savedWifiRequestId_ = 0;
  uint32_t consumedWifiRequestId_ = 0;
  GrowthPending growthPending_;
  uint32_t growthGeneration_ = 0;
  uint32_t growthFirstDirtyMs_ = 0;
  uint32_t growthRetryAtMs_ = 0;
  uint32_t growthSavedGeneration_ = 0;
  uint32_t growthReportedGeneration_ = 0;
  bool provisionBusy_ = false;
  Settings savedSettings_;
  uint32_t savedSettingsRequestId_ = 0;
  uint32_t consumedSettingsRequestId_ = 0;
  bool settingsBusy_ = false;
  SaveStatus settingsSaveStatus_;
  alignas(4) char wifiJsonScratch_[kMaxWifiFileBytes + 1] = {};
  alignas(4) char verifyJsonScratch_[kMaxWifiFileBytes + 1] = {};
};
