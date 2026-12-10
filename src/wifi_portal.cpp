#include "wifi_portal.h"

#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <mbedtls/platform_util.h>
#include <time.h>
#include <esp_sntp.h>
#include <atomic>

#include <stdio.h>
#include <string.h>

#include "firmware_info.h"
#include "aquarium/growth_stage.h"
#include "web_assets.h"
#include "settings_validation.h"
#include "network_policy.h"

namespace {
const IPAddress kApAddress(192, 168, 4, 1);
const IPAddress kApGateway(192, 168, 4, 1);
const IPAddress kApMask(255, 255, 255, 0);
constexpr uint32_t kStaConnectTimeoutMs = 30000;
std::atomic<uint32_t> ntpSequence{0};
std::atomic<uint8_t> disconnectReason{0};
void timeSyncCallback(struct timeval*) { ntpSequence.fetch_add(1); }
constexpr uint32_t kApStopDelayMs = 5 * 60 * 1000;
constexpr uint32_t kProvisionReplyGraceMs = 1200;
constexpr uint32_t kProvisionCloseGraceMs = 3000;
constexpr uint32_t kOnlineServicesDelayMs = 2500;

class LockGuard {
public:
  explicit LockGuard(SemaphoreHandle_t lock) : lock_(lock) {
    locked_ = lock_ && xSemaphoreTake(lock_, portMAX_DELAY) == pdTRUE;
  }
  ~LockGuard() {
    if (locked_) xSemaphoreGive(lock_);
  }
  bool locked() const { return locked_; }

private:
  SemaphoreHandle_t lock_ = nullptr;
  bool locked_ = false;
};

bool validUtf8(const char* text, size_t maxBytes, bool allowEmpty) {
  const size_t length = strnlen(text, maxBytes + 1);
  if (length > maxBytes || (!allowEmpty && length == 0)) return false;
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(text);
  for (size_t i = 0; i < length;) {
    const uint8_t first = bytes[i++];
    if (first <= 0x7f) {
      if (first < 0x20 || first == 0x7f) return false;
      continue;
    }
    const int count = first >= 0xf0 && first <= 0xf4 ? 3 :
        first >= 0xe0 && first <= 0xef ? 2 : first >= 0xc2 && first <= 0xdf ? 1 : -1;
    if (count < 0 || i + count > length) return false;
    const uint8_t second = bytes[i];
    if ((second & 0xc0) != 0x80 || (first == 0xe0 && second < 0xa0) ||
        (first == 0xed && second >= 0xa0) || (first == 0xf0 && second < 0x90) ||
        (first == 0xf4 && second >= 0x90)) return false;
    for (int index = 0; index < count; ++index) {
      if ((bytes[i++] & 0xc0) != 0x80) return false;
    }
  }
  return true;
}

bool validWifiPassword(const char* password) {
  const size_t length = strlen(password);
  if (length == 0) return true;
  if (length >= 8 && length <= 63) {
    for (size_t i = 0; i < length; ++i) {
      const uint8_t c = static_cast<uint8_t>(password[i]);
      if (c < 0x20 || c > 0x7e) return false;
    }
    return true;
  }
  if (length != 64) return false;
  for (size_t i = 0; i < length; ++i) {
    const char c = password[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
          (c >= 'A' && c <= 'F'))) return false;
  }
  return true;
}

char hexDigit(uint8_t nibble) {
  return nibble < 10 ? static_cast<char>('0' + nibble) : static_cast<char>('a' + nibble - 10);
}

void encodeHex(const uint8_t* data, size_t size, char* output) {
  for (size_t index = 0; index < size; ++index) {
    output[index * 2] = hexDigit(data[index] >> 4);
    output[index * 2 + 1] = hexDigit(data[index] & 0x0f);
  }
  output[size * 2] = '\0';
}

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool decodeHex(const char* text, uint8_t* output, size_t size) {
  if (!text || strlen(text) != size * 2) return false;
  for (size_t index = 0; index < size; ++index) {
    const int high = hexValue(text[index * 2]);
    const int low = hexValue(text[index * 2 + 1]);
    if (high < 0 || low < 0) return false;
    output[index] = static_cast<uint8_t>((high << 4) | low);
  }
  return true;
}

bool constantTimeEqual(const uint8_t* left, const uint8_t* right, size_t size) {
  uint8_t difference = 0;
  for (size_t index = 0; index < size; ++index) difference |= left[index] ^ right[index];
  return difference == 0;
}

bool parseUnsigned(const String& text, uint32_t minimum, uint32_t maximum, uint32_t& value) {
  if (text.length() == 0 || text.length() > 10) return false;
  uint32_t parsed = 0;
  for (size_t index = 0; index < text.length(); ++index) {
    const char digit = text[index];
    if (digit < '0' || digit > '9') return false;
    const uint32_t numeric = static_cast<uint32_t>(digit - '0');
    if (parsed > (UINT32_MAX - numeric) / 10u) return false;
    const uint32_t next = parsed * 10u + numeric;
    parsed = next;
  }
  if (parsed < minimum || parsed > maximum) return false;
  value = parsed;
  return true;
}

bool exactFormFields(WebServer& server, const char* const* names, int count) {
  if (server.args() != count) return false;
  for (int expected = 0; expected < count; ++expected) {
    int matches = 0;
    for (int actual = 0; actual < server.args(); ++actual) {
      if (server.argName(actual) == names[expected]) ++matches;
    }
    if (matches != 1) return false;
  }
  return true;
}

bool appendFormat(char* output, size_t capacity, size_t& used, const char* format, ...) {
  if (used >= capacity) return false;
  va_list args;
  va_start(args, format);
  const int written = vsnprintf(output + used, capacity - used, format, args);
  va_end(args);
  if (written < 0 || static_cast<size_t>(written) >= capacity - used) return false;
  used += written;
  return true;
}

bool escapeJson(const char* input, char* output, size_t capacity) {
  size_t used = 0;
  for (const uint8_t* p = reinterpret_cast<const uint8_t*>(input); *p; ++p) {
    if (*p == '"' || *p == '\\') {
      if (used + 2 >= capacity) return false;
      output[used++] = '\\';
      output[used++] = static_cast<char>(*p);
    } else if (*p < 0x20) {
      if (used + 6 >= capacity) return false;
      const int written = snprintf(output + used, capacity - used, "\\u%04x", *p);
      if (written != 6) return false;
      used += 6;
    } else {
      if (used + 1 >= capacity) return false;
      output[used++] = static_cast<char>(*p);
    }
  }
  output[used] = '\0';
  return true;
}

const char* saveStateName(ConfigStore::SaveState state) {
  switch (state) {
    case ConfigStore::SaveState::Idle: return "idle";
    case ConfigStore::SaveState::Pending: return "pending";
    case ConfigStore::SaveState::DerivingPassword: return "deriving";
    case ConfigStore::SaveState::Saving: return "saving";
    case ConfigStore::SaveState::Saved: return "saved";
    case ConfigStore::SaveState::Failed: return "failed";
  }
  return "failed";
}

const char* saveErrorName(ConfigStore::SaveError error) {
  switch (error) {
    case ConfigStore::SaveError::None: return "none";
    case ConfigStore::SaveError::StorageUnavailable: return "storage_unavailable";
    case ConfigStore::SaveError::Busy: return "busy";
    case ConfigStore::SaveError::CryptoFailed: return "crypto_failed";
    case ConfigStore::SaveError::WriteFailed: return "write_failed";
  }
  return "write_failed";
}
}

bool WifiPortal::begin(ConfigStore& store, RuntimeSnapshotMailbox& runtimeMailbox,
                       BleManager& bleManager, const ConfigStore::WifiConfig* config,
                       const ConfigStore::Settings& settings) {
  store_ = &store;
  runtimeMailbox_ = &runtimeMailbox;
  bleManager_ = &bleManager;
  settings_ = settings;
  if (config) {
    config_ = *config;
    hasConfig_ = true;
  }
  snapshotLock_ = xSemaphoreCreateMutex();
  if (!snapshotLock_) return false;
  // Keep the Arduino default modem power-save policy. WIFI_PS_NONE violates
  // this IDF coex condition when the BLE controller is enabled.
  WiFi.setSleep(WIFI_PS_MIN_MODEM);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);  // One owner: our bounded reconnect state machine.
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) {
    disconnectReason.store(info.wifi_sta_disconnected.reason);
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  const char* headers[] = {"X-HF-CSRF"};
  server_.collectHeaders(headers, 1);
  configureRoutes();
  const BaseType_t created = xTaskCreatePinnedToCore(
      taskEntry, "wifi-portal", 16384, this, 1, &task_, 0);
  if (created != pdPASS) {
    task_ = nullptr;
    mode_ = Mode::Failed;
    publishSnapshot();
    Serial.println("[wifi] portal task create failed");
    return false;
  }
  return true;
}

WifiPortal::Snapshot WifiPortal::snapshot() const {
  Snapshot result;
  LockGuard guard(snapshotLock_);
  if (guard.locked()) result = snapshot_;
  return result;
}

const char* WifiPortal::modeName() const {
  return modeName(snapshot().mode);
}

const char* WifiPortal::modeName(Mode mode) const {
  switch (mode) {
    case Mode::Starting: return "starting";
    case Mode::StaConnecting: return "connecting";
    case Mode::StaOnline: return "online";
    case Mode::ApProvisioning: return "provisioning";
    case Mode::StaOnlineGrace: return "online";
    case Mode::Failed: return "failed";
  }
  return "failed";
}

void WifiPortal::taskEntry(void* context) {
  static_cast<WifiPortal*>(context)->taskLoop();
}

void WifiPortal::taskLoop() {
  esp_fill_random(csrfToken_, sizeof(csrfToken_));
  bootId_ = esp_random();
  if (bootId_ == 0) bootId_ = 1;
  snprintf(apName_, sizeof(apName_), "yu");
  // Credentials are loaded from our committed store on every boot; the
  // Arduino driver persistence is intentionally disabled to avoid a second owner.
  if (hasConfig_) startSta();
  else startAp();
  if (mode_ != Mode::Failed && WiFi.getMode() != WIFI_MODE_NULL) startHttp();

  while (true) {
    serviceSavedConfig();
    serviceStateMachine();
    serviceSettings();
    serviceTelemetry();
    serviceScan();
    serviceTimeSync();
    if (bleManager_) bleManager_->setNetworkBusy(mode_ == Mode::StaConnecting || scanState_ == ScanState::Running || connectQueued_ || onlineServicesPending_);
    if (apActive_) dns_.processNextRequest();
    if (httpActive_) server_.handleClient();
    serviceOnlineServices();
    publishSnapshot();
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

void WifiPortal::configureRoutes() {
  server_.on("/", HTTP_GET, [this]() { handleRoot(); });
  server_.on("/api/networks", HTTP_GET, [this]() { handleNetworks(); });
  server_.on("/api/wifi/connect", HTTP_POST, [this]() { handleWifiConnect(); });
  server_.on("/api/network/status", HTTP_GET, [this]() { handleNetworkStatus(); });
  server_.on("/api/ntp/sync", HTTP_POST, [this]() { handleNtpSync(); });
  server_.on("/api/provision", HTTP_POST, [this]() { handleProvision(); });
  server_.on("/api/provision/complete", HTTP_POST, [this]() { handleProvisionComplete(); });
  server_.on("/api/provision/status", HTTP_GET, [this]() { handleProvisionStatus(); });
  server_.on("/api/dashboard", HTTP_GET, [this]() { handleDashboard(); });
  server_.on("/api/status", HTTP_GET, [this]() { handleStatus(); });
  server_.on("/api/fish", HTTP_GET, [this]() { handleFish(); });
  server_.on("/api/fish/change", HTTP_POST, [this]() { handleFishChange(); });
  server_.on("/api/settings", HTTP_GET, [this]() { handleSettings(); });
  server_.on("/api/settings", HTTP_POST, [this]() { handleSettingsUpdate(); });
  server_.on("/api/ble/status", HTTP_GET, [this]() { handleBleStatus(); });
  server_.on("/api/ble/scan", HTTP_POST, [this]() { handleBleScan(); });
  server_.on("/api/ble/connect", HTTP_POST, [this]() { handleBleConnect(); });
  server_.on("/api/ble/disconnect", HTTP_POST, [this]() { handleBleDisconnect(); });
  server_.on("/api/ble/forget", HTTP_POST, [this]() { handleBleForget(); });
  server_.on("/generate_204", HTTP_GET, [this]() { handleGenerate204(); });
  server_.on("/hotspot-detect.html", HTTP_GET, [this]() { handleHotspotDetect(); });
  server_.on("/ncsi.txt", HTTP_GET, [this]() { handleNcsi(); });
  server_.on("/connecttest.txt", HTTP_GET, [this]() { handleConnectTest(); });
  server_.onNotFound([this]() { handleNotFound(); });
}

void WifiPortal::serviceStateMachine() {
  const uint32_t now = millis();
  if (mode_ == Mode::StaConnecting) {
    if (WiFi.status() == WL_CONNECTED) finishStaConnection();
    else if (static_cast<int32_t>(now - stateDeadlineMs_) >= 0) {
      Serial.printf("[wifi] connect timeout reason=%u; rescue AP, retry in %lus\n",
                    disconnectReason.load(), static_cast<unsigned long>(reconnectDelayMs_ / 1000));
      startAp();
    }
  } else if (mode_ == Mode::StaOnlineGrace) {
    if (WiFi.status() != WL_CONNECTED) startAp();
    else if (static_cast<int32_t>(now - stateDeadlineMs_) >= 0) {
      stopAp();
      mode_ = Mode::StaOnline;
    }
  } else if (mode_ == Mode::ApProvisioning && hasConfig_ &&
             static_cast<int32_t>(now - nextReconnectMs_) >= 0) {
    startSta();
  } else if (mode_ == Mode::StaOnline && WiFi.status() != WL_CONNECTED) {
    Serial.println("[wifi] station disconnected, reconnecting");
    stopMdns();
    startSta();
  }
}

void WifiPortal::serviceSavedConfig() {
  ConfigStore::WifiConfig saved;
  uint32_t requestId = 0;
  if (!store_->consumeSavedWifi(saved, requestId)) return;
  const bool credentialsChanged = !hasConfig_ || strcmp(config_.ssid, saved.ssid) != 0 ||
      strcmp(config_.wifiPassword, saved.wifiPassword) != 0;
  config_ = saved;
  mbedtls_platform_zeroize(&saved, sizeof(saved));
  hasConfig_ = true;
  activeProvisionRequest_ = requestId;
  Serial.printf("[wifi] provision request=%lu committed\n",
                static_cast<unsigned long>(requestId));
  if (credentialsChanged || WiFi.status() != WL_CONNECTED) {
    if (apActive_) {
      // Let the POST response and first progress poll leave before channel changes.
      connectQueued_ = true;
      connectFailed_ = false;
      onlineServicesPending_ = false;
      mode_ = Mode::ApProvisioning;
      nextReconnectMs_ = millis() + kProvisionReplyGraceMs;
    } else startSta();
  } else {
    if (apActive_) stateDeadlineMs_ = millis() + kApStopDelayMs;
    if (mdnsActive_) MDNS.setInstanceName(config_.deviceName);
  }
}

void WifiPortal::serviceScan() {
  if (WiFi.getMode() == WIFI_MODE_NULL || mode_ == Mode::StaConnecting ||
      mode_ == Mode::StaOnlineGrace || connectQueued_ || !scanRequested_) return;
  if (scanState_ == ScanState::Failed) {
    if (static_cast<int32_t>(millis() - scanRetryAtMs_) < 0) return;
    scanState_ = ScanState::Idle;
  }
  if (scanState_ == ScanState::Idle) {
    const int result = WiFi.scanNetworks(true, false, false, 120);
    scanState_ = result == WIFI_SCAN_FAILED ? ScanState::Failed : ScanState::Running;
    if (scanState_ == ScanState::Failed) scanRetryAtMs_ = millis() + 3000;
    return;
  }
  if (scanState_ != ScanState::Running) return;
  const int result = WiFi.scanComplete();
  if (result == WIFI_SCAN_RUNNING) return;
  if (result < 0) {
    scanState_ = ScanState::Failed;
    scanRetryAtMs_ = millis() + 3000;
    return;
  }
  networkCount_ = 0;
  for (int index = 0; index < result && networkCount_ < kMaxNetworks; ++index) {
    const String ssid = WiFi.SSID(index);
    if (ssid.length() == 0 || ssid.length() > ConfigStore::kSsidBytes) continue;
    char ssidHex[ConfigStore::kSsidBytes * 2 + 1];
    for (size_t byte = 0; byte < ssid.length(); ++byte) {
      snprintf(ssidHex + byte * 2, sizeof(ssidHex) - byte * 2, "%02x",
               static_cast<uint8_t>(ssid[byte]));
    }
    bool duplicate = false;
    for (int existing = 0; existing < networkCount_; ++existing) {
      if (strcmp(networks_[existing].ssidHex, ssidHex) == 0) {
        duplicate = true;
        if (WiFi.RSSI(index) > networks_[existing].rssi) {
          networks_[existing].rssi = WiFi.RSSI(index);
          networks_[existing].channel = static_cast<uint8_t>(WiFi.channel(index));
          networks_[existing].secure = WiFi.encryptionType(index) != WIFI_AUTH_OPEN;
        }
        break;
      }
    }
    if (duplicate) continue;
    ScanNetwork& network = networks_[networkCount_++];
    strcpy(network.ssidHex, ssidHex);
    network.rssi = WiFi.RSSI(index);
    network.channel = static_cast<uint8_t>(WiFi.channel(index));
    network.secure = WiFi.encryptionType(index) != WIFI_AUTH_OPEN;
  }
  WiFi.scanDelete();
  scanState_ = ScanState::Ready;
  scanRequested_ = false;
  scanCompletedMs_ = millis();
}

void WifiPortal::startSta() {
  connectQueued_ = false;
  connectFailed_ = false;
  onlineServicesPending_ = false;
  if (bleManager_) bleManager_->setNetworkBusy(true);
  if (!hasConfig_) { startAp(); return; }
  stopMdns();
  if (scanState_ == ScanState::Running) esp_wifi_scan_stop();
  scanState_ = ScanState::Idle;
  WiFi.scanDelete();
  WiFi.disconnect(false, true);
  if (!WiFi.mode(apActive_ ? WIFI_AP_STA : WIFI_STA)) {
    mode_ = Mode::Failed;
    Serial.println("[wifi] station mode start failed");
    return;
  }
  WiFi.setHostname(config_.hostname);
  const esp_err_t psError = esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
  Serial.printf("[wifi] coexistence ps=MIN_MODEM result=%d\n", static_cast<int>(psError));
  WiFi.begin(config_.ssid, config_.wifiPassword);
  ntpPending_ = false;
  mode_ = Mode::StaConnecting;
  stateDeadlineMs_ = millis() + kStaConnectTimeoutMs;
  Serial.println("[wifi] station connecting timeout=30s");
}

void WifiPortal::finishStaConnection() {
  mode_ = apActive_ ? Mode::StaOnlineGrace : Mode::StaOnline;
  if (apActive_) stateDeadlineMs_ = millis() + kApStopDelayMs;
  connectQueued_ = connectFailed_ = false;
  reconnectDelayMs_ = 15000;
  filteredRssi_ = WiFi.RSSI();
  disconnectReason.store(0);
  // IP is ready now. DNS/mDNS/NTP must not hold the provisioning response hostage.
  onlineServicesPending_ = true;
  onlineServicesAtMs_ = millis() + kOnlineServicesDelayMs;
  const IPAddress ip = WiFi.localIP();
  Serial.printf("[wifi] online ip=%u.%u.%u.%u; IP ready before network services\n",
                ip[0], ip[1], ip[2], ip[3]);
}

void WifiPortal::serviceOnlineServices() {
  if (!onlineServicesPending_ || WiFi.status() != WL_CONNECTED ||
      static_cast<int32_t>(millis() - onlineServicesAtMs_) < 0) return;
  onlineServicesPending_ = false;
  if (MDNS.begin(config_.hostname)) {
    MDNS.setInstanceName(config_.deviceName);
    mdnsActive_ = MDNS.addService("http", "tcp", 80);
    if (!mdnsActive_) MDNS.end();
  }
  startTimeSync();
}

void WifiPortal::startAp() {
  connectFailed_ = hasConfig_ && (mode_ == Mode::StaConnecting || mode_ == Mode::StaOnlineGrace);
  connectQueued_ = false;
  onlineServicesPending_ = false;
  if (bleManager_) bleManager_->setNetworkBusy(true);
  stopMdns();
  if (scanState_ == ScanState::Running) esp_wifi_scan_stop();
  WiFi.scanDelete();
  WiFi.disconnect(false, true);
  if (!WiFi.mode(WIFI_AP_STA) || !WiFi.softAPConfig(kApAddress, kApGateway, kApMask)) {
    mode_ = Mode::Failed;
    apActive_ = false;
    Serial.println("[wifi] access point mode start failed");
    return;
  }
  if (!WiFi.softAP(apName_)) {
    mode_ = Mode::Failed;
    apActive_ = false;
    Serial.println("[wifi] access point start failed");
    return;
  }
  dns_.stop();
  if (!dns_.start(kApAddress)) {
    WiFi.softAPdisconnect(true);
    mode_ = Mode::Failed;
    apActive_ = false;
    Serial.println("[wifi] captive dns start failed");
    return;
  }
  apActive_ = true;
  mode_ = Mode::ApProvisioning;
  scanState_ = ScanState::Idle;
  scanRequested_ = true;
  nextReconnectMs_ = millis() + reconnectDelayMs_;
  reconnectDelayMs_ = reconnectDelayMs_ < 150000 ? reconnectDelayMs_ * 2 : 300000;
  Serial.printf("[wifi] provisioning ap=%s ip=192.168.4.1\n", apName_);
}

void WifiPortal::stopAp() {
  if (!apActive_) return;
  dns_.stop();
  WiFi.softAPdisconnect(true);
  apActive_ = false;
  scanState_ = ScanState::Idle;
  networkCount_ = 0;
}

void WifiPortal::startHttp() {
  if (httpActive_ || WiFi.getMode() == WIFI_MODE_NULL) return;
  server_.begin();
  httpActive_ = true;
  Serial.println("[wifi] http listening");
}

void WifiPortal::stopMdns() {
  if (!mdnsActive_) return;
  MDNS.end();
  mdnsActive_ = false;
}

void WifiPortal::publishSnapshot() {
  Snapshot next;
  next.mode = mode_;
  next.apActive = apActive_;
  next.mdnsActive = mdnsActive_;
  next.storageReady = store_ && store_->storageReady();
  const bool online = mode_ == Mode::StaOnline || mode_ == Mode::StaOnlineGrace;
  next.rssi = online ? filteredRssi_ : 0;
  next.showTime = settings_.showTime;
  next.showWifi = settings_.showWifi;
  next.showSeconds = settings_.showSeconds;
  next.clockScaleQuarter = settings_.clockScaleQuarter;
  next.wifiConnected = online;
  next.wifiLevel = !online ? 0 : filteredRssi_ >= -60 ? 3 : filteredRssi_ >= -69 ? 2 : filteredRssi_ >= -78 ? 1 : 0;
  time_t wall = time(nullptr); struct tm local{};
  next.timeValid = wall > 1704067200LL && wall < 4102444800LL && localtime_r(&wall, &local);
  if (next.timeValid) { next.hour = local.tm_hour; next.minute = local.tm_min; next.second = local.tm_sec; }
  next.ip = online ? static_cast<uint32_t>(WiFi.localIP()) :
      apActive_ ? static_cast<uint32_t>(WiFi.softAPIP()) : 0;
  next.minimumHeap = ESP.getMinFreeHeap();
  LockGuard guard(snapshotLock_);
  if (guard.locked()) snapshot_ = next;
}

void WifiPortal::handleStatus() {
  if (!isApRequest() && !isLanRequest()) { sendJson(403, "{\"error\":\"lan_only\"}"); return; }
  RuntimeSnapshot runtime;
  if (!runtimeMailbox_->read(runtime)) { sendJson(503, "{\"error\":\"status_unavailable\"}"); return; }
  if (!writeStatus(response_, sizeof(response_), runtime)) { sendJson(500, "{\"error\":\"response_too_large\"}"); return; }
  sendJson(200, response_);
}

bool WifiPortal::writeStatus(char* response, size_t capacity, const RuntimeSnapshot& runtime) {
  const IPAddress ip = WiFi.localIP();
  time_t nowTime = time(nullptr);
  struct tm timeInfo;
  localtime_r(&nowTime, &timeInfo);
  char clockText[16] = "--:--:--";
  if (nowTime > 1704067200LL && nowTime < 4102444800LL) snprintf(clockText, sizeof(clockText), "%02d:%02d:%02d",
           timeInfo.tm_hour, timeInfo.tm_min, timeInfo.tm_sec);
  char deviceName[ConfigStore::kDeviceNameBytes * 2 + 1];
  if (!escapeJson(config_.deviceName, deviceName, sizeof(deviceName))) {
    return false;
  }
  const uint32_t micAge = static_cast<uint32_t>(runtime.sampledAtMs) - runtime.microphone.sampledAtMs;
  const int written = snprintf(response, capacity,
      "{\"v\":2,\"seq\":%lu,\"uptime\":%lu,\"device\":{\"name\":\"%s\",\"fw\":\"%s\",\"bootId\":%lu,\"resetReason\":%u,\"portalStackFree\":%u},\"perf\":{\"valid\":%s,\"fps10\":%u,\"avgUs\":%lu,\"maxUs\":%lu,\"drawUs\":%lu,\"prepareUs\":%lu,\"transferUs\":%lu,\"transferPermille\":%u,\"targetFps\":%u,\"maxTargetFps\":30,\"adaptive\":false,\"workUs\":%lu,\"drop\":%lu,\"dropTotal\":%llu,\"heap\":%lu,\"heapMin\":%lu,\"largest\":%lu},\"wifi\":{\"state\":\"%s\",\"rssi\":%ld,\"ip\":\"%u.%u.%u.%u\",\"mdns\":%s},\"storage\":{\"ready\":%s,\"backend\":\"%s\"},\"sd\":{\"initialized\":%s},\"mic\":{\"ready\":%s,\"healthy\":%s,\"hz\":22050,\"ageMs\":%lu,\"peak\":%lu,\"rms\":%lu,\"noise\":%lu,\"threshold\":%lu,\"level\":%u,\"music\":%u,\"beat\":%u,\"bpm\":%u,\"snapCount\":%lu,\"loudCount\":%lu,\"clapCount\":%lu,\"clipCount\":%lu,\"readErrors\":%lu,\"shortReads\":%lu},\"events\":{\"current\":%u,\"last\":%u,\"remainingMs\":%lu,\"nextInMs\":%lu,\"started\":%lu,\"completed\":%lu,\"counts\":[%u,%u,%u,%u,%u,%u]},\"clock\":\"%s\"}",
      static_cast<unsigned long>(runtime.sequence),
      static_cast<unsigned long>(runtime.uptimeSeconds), deviceName,
      kFirmwareVersion, static_cast<unsigned long>(bootId_), static_cast<unsigned>(esp_reset_reason()),
      static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)), (runtime.flags & kRuntimePerformanceValid) ? "true" : "false",
      runtime.fpsTenths, static_cast<unsigned long>(runtime.renderAverageUs),
      static_cast<unsigned long>(runtime.renderMaximumUs),
      static_cast<unsigned long>(runtime.renderDrawUs),static_cast<unsigned long>(runtime.renderPrepareUs),
      static_cast<unsigned long>(runtime.renderTransferUs),runtime.transferPermille,runtime.targetFps,static_cast<unsigned long>(runtime.renderWorkUs),
      static_cast<unsigned long>(runtime.droppedFramesWindow),
      static_cast<unsigned long long>(runtime.droppedFramesTotal),
      static_cast<unsigned long>(runtime.heapFreeBytes),
      static_cast<unsigned long>(runtime.heapMinimumBytes),
      static_cast<unsigned long>(runtime.heapLargestBlockBytes), modeName(mode_),
      static_cast<long>(WiFi.RSSI()), ip[0], ip[1], ip[2], ip[3],
      mdnsActive_ ? "true" : "false",
      (runtime.flags & kRuntimeStorageReady) ? "true" : "false",
      store_->sdReady() ? "sd" : "nvs", store_->sdReady() ? "true" : "false",
      runtime.microphone.ready ? "true" : "false",
      runtime.microphone.healthy ? "true" : "false",
      static_cast<unsigned long>(micAge),
      static_cast<unsigned long>(runtime.microphone.peak),
      static_cast<unsigned long>(runtime.microphone.rms),
      static_cast<unsigned long>(runtime.microphone.noise),
      static_cast<unsigned long>(runtime.microphone.threshold),
      runtime.microphone.level, runtime.microphone.music, runtime.microphone.beat,
      runtime.microphone.bpm,
      static_cast<unsigned long>(runtime.microphone.snapCount),
      static_cast<unsigned long>(runtime.microphone.loudCount),
      static_cast<unsigned long>(runtime.microphone.clapCount),
      static_cast<unsigned long>(runtime.microphone.clipCount),
      static_cast<unsigned long>(runtime.microphone.readErrorCount),
      static_cast<unsigned long>(runtime.microphone.shortReadCount),
      runtime.events.current, runtime.events.last,
      static_cast<unsigned long>(runtime.events.remainingMs),
      static_cast<unsigned long>(runtime.events.nextInMs),
      static_cast<unsigned long>(runtime.events.started),
      static_cast<unsigned long>(runtime.events.completed),
      runtime.events.counts[0], runtime.events.counts[1], runtime.events.counts[2],
      runtime.events.counts[3], runtime.events.counts[4], runtime.events.counts[5], clockText);
  if (written < 0 || static_cast<size_t>(written) >= capacity) {
    return false;
  }
  return true;
}

void WifiPortal::handleFish() {
  if (!isApRequest() && !isLanRequest()) { sendJson(403, "{\"error\":\"lan_only\"}"); return; }
  RuntimeSnapshot runtime;
  if (!runtimeMailbox_->read(runtime)) { sendJson(503, "{\"error\":\"status_unavailable\"}"); return; }
  if (!writeFish(response_, sizeof(response_), runtime)) { sendJson(500, "{\"error\":\"response_too_large\"}"); return; }
  sendJson(200, response_);
}

void WifiPortal::handleFishChange() {
  if (!isApRequest() && !isLanRequest()) { sendJson(403, "{\"error\":\"lan_only\"}"); return; }
  if (!requireCsrf()) return;
  if (!store_->storageReady()) { sendJson(503,"{\"error\":\"storage_unavailable\"}"); return; }
  static const char* const fields[] = {"requestId", "revision", "index", "action", "bootId", "settingsGeneration"};
  uint32_t id=0, revision=0, index=0, boot=0, generation=0;
  if (!exactFormFields(server_, fields, 6) || !parseUnsigned(server_.arg("requestId"),1,UINT32_MAX,id) ||
      !parseUnsigned(server_.arg("revision"),1,UINT32_MAX,revision) || !parseUnsigned(server_.arg("index"),0,16,index) ||
      !parseUnsigned(server_.arg("bootId"),1,UINT32_MAX,boot) || !parseUnsigned(server_.arg("settingsGeneration"),0,UINT32_MAX,generation) ||
      (server_.arg("action") != "add" && server_.arg("action") != "delete")) {
    sendJson(400, "{\"error\":\"invalid_fish_request\"}"); return;
  }
  RuntimeSnapshot current;
  if (!runtimeMailbox_->read(current)) { sendJson(503,"{\"error\":\"status_unavailable\"}"); return; }
  if (boot != bootId_) { sendJson(409,"{\"error\":\"device_restarted\"}"); return; }
  // The same completed request is read back, never executed again.
  if (current.fishRequestId == id) { sendJson(200,"{\"accepted\":true}"); return; }
  if (runtimeMailbox_->fishBusy() || store_->settingsStatus().state == ConfigStore::SaveState::Pending ||
      store_->settingsStatus().state == ConfigStore::SaveState::Saving) { sendJson(409,"{\"error\":\"busy\"}"); return; }
  if (revision != current.fishRevision || generation != current.settingsGeneration || generation != store_->settingsSnapshot().generation) {
    sendJson(409,"{\"error\":\"stale_roster\"}"); return;
  }
  FishCommand request; request.requestId=id; request.revision=revision; request.settingsGeneration=generation;
  request.index=index; request.add=server_.arg("action")=="add"; request.atMs=millis();
  if (!runtimeMailbox_->queueFish(request)) { sendJson(409,"{\"error\":\"busy\"}"); return; }
  sendJson(202,"{\"accepted\":true}");
}

bool WifiPortal::writeFish(char* response, size_t capacity, const RuntimeSnapshot& runtime) {
  size_t used = 0;
  if (!appendFormat(response, capacity, used, "{\"v\":3,\"seq\":%lu,\"revision\":%lu,\"settingsGeneration\":%lu,\"requestId\":%lu,\"result\":%u,\"savePending\":%s,\"eaten\":%lu,\"growthThresholds\":[%lu,%lu,%lu],\"fish\":[",
      static_cast<unsigned long>(runtime.sequence), static_cast<unsigned long>(runtime.fishRevision),
      static_cast<unsigned long>(runtime.settingsGeneration), static_cast<unsigned long>(runtime.fishRequestId), runtime.fishResult,
      runtime.fishSavePending ? "true" : "false", static_cast<unsigned long>(runtime.eaten),
      static_cast<unsigned long>(aquarium::kJuvenileAtMeals), static_cast<unsigned long>(aquarium::kAdultAtMeals),
      static_cast<unsigned long>(aquarium::kSparklingAtMeals))) return false;
  const int count = runtime.fishCount > 17 ? 17 : runtime.fishCount;
  for (int i = 0; i < count; ++i) {
    if (!appendFormat(response, capacity, used, "%s{\"id\":%d,\"body\":%u,\"fin\":%u,\"species\":%u,\"meals\":%lu,\"stage\":%u,\"displayStage\":%u,\"progress\":%u}",
        i ? "," : "", i, runtime.fish[i].body, runtime.fish[i].fin, runtime.fish[i].species, static_cast<unsigned long>(runtime.fish[i].meals), runtime.fish[i].stage,
        runtime.fish[i].displayStage, runtime.fish[i].stageProgressPermille)) return false;
  }
  return appendFormat(response, capacity, used, "]}");
}

void WifiPortal::serviceSettings() {
  ConfigStore::Settings saved; uint32_t requestId = 0;
  if (store_->consumeSavedSettings(saved, requestId)) {
    settings_ = saved; settingsRequestId_ = requestId;

  }
}

void WifiPortal::serviceTelemetry() {
  const uint32_t nowMs = millis();
  if (static_cast<int32_t>(nowMs - nextTelemetryMs_) < 0) return;
  nextTelemetryMs_ = nowMs + 1000;
  if (WiFi.status() == WL_CONNECTED) {
    const int32_t sample = WiFi.RSSI();
    filteredRssi_ = filteredRssi_ <= -100 ? sample : (3 * filteredRssi_ + sample) / 4;

  }
}

void WifiPortal::handleSettings() {
  if (!isApRequest() && !isLanRequest()) { sendJson(403, "{\"error\":\"lan_only\"}"); return; }
  if (!writeSettings(response_, sizeof(response_))) { sendJson(500, "{\"error\":\"response_too_large\"}"); return; }
  sendJson(200, response_);
}

bool WifiPortal::writeSettings(char* response, size_t capacity) {
  char csrf[33]; encodeHex(csrfToken_, 16, csrf);
  time_t now = time(nullptr);
  const ConfigStore::SaveStatus save = store_->settingsStatus();
  const int written = snprintf(response, capacity,
      "{\"v\":5,\"generation\":%lu,\"statusBarEnabled\":%s,\"showTime\":%s,\"showWifi\":%s,\"showSeconds\":%s,\"clockScaleQuarter\":%u,\"timezone\":\"Asia/Shanghai\",\"timeValid\":%s,\"motion\":{\"tilt\":%s,\"shake\":%s},\"microphone\":{\"minimumThreshold\":%lu,\"noiseMultiplierTenths\":%u,\"crestRatioTenths\":%u,\"transientCooldownMs\":%lu,\"loudSensitivityTenths\":%u,\"beatSensitivityTenths\":%u},\"save\":{\"requestId\":%lu,\"state\":\"%s\",\"error\":\"%s\"},\"csrf\":\"%s\"}",
      static_cast<unsigned long>(settings_.generation), settings_.statusBarEnabled ? "true" : "false",
      settings_.showTime ? "true" : "false", settings_.showWifi ? "true" : "false", settings_.showSeconds ? "true" : "false", settings_.clockScaleQuarter,
      now > 1704067200 ? "true" : "false",
      settings_.tiltEnabled ? "true" : "false", settings_.shakeEnabled ? "true" : "false",
      static_cast<unsigned long>(settings_.micMinimumThreshold), settings_.micNoiseMultiplierTenths,
      settings_.micCrestRatioTenths, static_cast<unsigned long>(settings_.micTransientCooldownMs),
      settings_.micLoudSensitivityTenths, settings_.micBeatSensitivityTenths,
      static_cast<unsigned long>(save.requestId), saveStateName(save.state), saveErrorName(save.error), csrf);
  mbedtls_platform_zeroize(csrf, sizeof(csrf));
  return written > 0 && static_cast<size_t>(written) < capacity;
}

bool WifiPortal::requireCsrf() {
  uint8_t token[16] = {};
  const String header = server_.header("X-HF-CSRF");
  const bool ok = decodeHex(header.c_str(), token, sizeof(token)) &&
      constantTimeEqual(token, csrfToken_, sizeof(token));
  mbedtls_platform_zeroize(token, sizeof(token));
  if (!ok) sendJson(403, "{\"error\":\"csrf_failed\"}");
  return ok;
}

void WifiPortal::handleSettingsUpdate() {
  if ((!isApRequest() && !isLanRequest())) { sendJson(403, "{\"error\":\"lan_only\"}"); return; }
  if (!requireCsrf()) return;
  static const char* const fields[] = {
      "baseGeneration", "showTime", "showWifi", "showSeconds", "clockScaleQuarter", "timezone", "tilt", "shake",
      "micMinimumThreshold", "micNoiseMultiplierTenths", "micCrestRatioTenths",
      "micTransientCooldownMs", "micLoudSensitivityTenths", "micBeatSensitivityTenths",
  };
  if (!exactFormFields(server_, fields, sizeof(fields) / sizeof(fields[0])) ||
      server_.arg("timezone") != "Asia/Shanghai" ||
      (server_.arg("showTime") != "0" && server_.arg("showTime") != "1") ||
      (server_.arg("showWifi") != "0" && server_.arg("showWifi") != "1") ||
      (server_.arg("showSeconds") != "0" && server_.arg("showSeconds") != "1") ||
      (server_.arg("tilt") != "0" && server_.arg("tilt") != "1") ||
      (server_.arg("shake") != "0" && server_.arg("shake") != "1")) {
    sendJson(400, "{\"error\":\"invalid_settings\"}"); return;
  }
  const ConfigStore::Settings current = store_->settingsSnapshot();
  uint32_t baseGeneration = 0;
  if (!parseUnsigned(server_.arg("baseGeneration"), 0, UINT32_MAX, baseGeneration) ||
      baseGeneration != current.generation) {
    sendJson(409, "{\"error\":\"stale_generation\"}"); return;
  }
  ConfigStore::Settings requested = current;
  uint32_t clockScale = 0;
  if (!parseUnsigned(server_.arg("clockScaleQuarter"), 4, 12, clockScale)) {
    sendJson(400, "{\"error\":\"invalid_clock_scale\"}"); return;
  }
  requested.clockScaleQuarter = clockScale;
  requested.showTime = server_.arg("showTime") == "1";
  requested.showWifi = server_.arg("showWifi") == "1";
  requested.showSeconds = server_.arg("showSeconds") == "1";
  requested.statusBarEnabled = requested.showTime || requested.showWifi;
  requested.tiltEnabled = server_.arg("tilt") == "1";
  requested.shakeEnabled = server_.arg("shake") == "1";
  uint32_t minimum = 0, noiseMultiplier = 0, crestRatio = 0, cooldown = 0;
  uint32_t loudSensitivity = 0, beatSensitivity = 0;
  if (!parseUnsigned(server_.arg("micMinimumThreshold"), 100, 2000000, minimum) ||
      !parseUnsigned(server_.arg("micNoiseMultiplierTenths"), 10, 300, noiseMultiplier) ||
      !parseUnsigned(server_.arg("micCrestRatioTenths"), 10, 100, crestRatio) ||
      !parseUnsigned(server_.arg("micTransientCooldownMs"), 100, 5000, cooldown) ||
      !parseUnsigned(server_.arg("micLoudSensitivityTenths"), 11, 100, loudSensitivity) ||
      !parseUnsigned(server_.arg("micBeatSensitivityTenths"), 11, 40, beatSensitivity)) {
    sendJson(400, "{\"error\":\"invalid_settings\"}"); return;
  }
  requested.micMinimumThreshold = minimum;
  requested.micNoiseMultiplierTenths = noiseMultiplier;
  requested.micCrestRatioTenths = crestRatio;
  requested.micTransientCooldownMs = cooldown;
  requested.micLoudSensitivityTenths = loudSensitivity;
  requested.micBeatSensitivityTenths = beatSensitivity;
  const uint32_t requestId = esp_random() ?: 1;
  if (!store_->queueSettings(requested, requestId)) { sendJson(409, "{\"error\":\"busy\"}"); return; }
  char response[80]; snprintf(response, sizeof(response), "{\"requestId\":%lu}", static_cast<unsigned long>(requestId));
  sendJson(202, response);
}

void WifiPortal::handleBleStatus() {
  if ((!isApRequest() && !isLanRequest())) { sendJson(403, "{\"error\":\"lan_only\"}"); return; }
  BleManager::Snapshot& snapshot = bleScratch_;
  if (!bleManager_ || !bleManager_->read(snapshot)) {
    sendJson(503, "{\"error\":\"ble_unavailable\"}"); return;
  }
  static char response[4096];
  size_t used = 0;
  if (!appendFormat(response, sizeof(response), used, "{\"v\":2,\"seq\":%lu,\"state\":\"%s\",\"error\":\"%s\",\"requestError\":\"%s\",\"feederReady\":%s,\"remembered\":%s,\"autoPaused\":%s,\"peerSaveFailed\":%s,\"activeRequestId\":%lu,\"completedRequestId\":%lu,\"scanGeneration\":%lu,\"heap\":{\"free\":%lu,\"min\":%lu,\"largest\":%lu},\"connected\":%s,\"rssi\":%d,\"mtu\":%u,\"hid\":%s,\"gattTruncated\":%s,\"devices\":[",
      static_cast<unsigned long>(snapshot.sequence), BleManager::stateName(snapshot.state),
      BleManager::errorName(snapshot.error), BleManager::errorName(snapshot.requestError),
      (BleManager::isConnected(snapshot.state) && bleManager_->feederTransportReady()) ? "true" : "false",
      snapshot.remembered?"true":"false",snapshot.autoPaused?"true":"false",snapshot.peerSaveFailed?"true":"false",
      static_cast<unsigned long>(snapshot.activeRequestId),
      static_cast<unsigned long>(snapshot.completedRequestId), static_cast<unsigned long>(snapshot.scanGeneration),
      static_cast<unsigned long>(snapshot.heapFreeBytes), static_cast<unsigned long>(snapshot.heapMinimumBytes),
      static_cast<unsigned long>(snapshot.heapLargestBlockBytes),
      BleManager::isConnected(snapshot.state) ? "true" : "false", snapshot.connectedRssi,
      snapshot.connectedMtu, (snapshot.flags & BleManager::kHidServiceFound) ? "true" : "false",
      (snapshot.flags & BleManager::kGattTruncated) ? "true" : "false")) {
    sendJson(500, "{\"error\":\"response_too_large\"}"); return;
  }
  for (uint8_t index = 0; index < snapshot.deviceCount; ++index) {
    char name[BleManager::kNameBytes * 2 + 1];
    if (!escapeJson(snapshot.devices[index].name, name, sizeof(name)) ||
        !appendFormat(response, sizeof(response), used, "%s{\"index\":%u,\"name\":\"%s\",\"rssi\":%d,\"appearance\":%u,\"hid\":%s}",
                index ? "," : "", snapshot.devices[index].index, name,
                snapshot.devices[index].rssi, snapshot.devices[index].appearance,
                (snapshot.devices[index].flags & BleManager::kDeviceAdvertisesHid) ? "true" : "false")) {
      sendJson(500, "{\"error\":\"response_too_large\"}"); return;
    }
  }
  if (!appendFormat(response, sizeof(response), used, "],\"services\":[")) { sendJson(500, "{\"error\":\"response_too_large\"}"); return; }
  for (uint8_t index = 0; index < snapshot.serviceCount; ++index) {
    const BleManager::Service& service = snapshot.services[index];
    if (!appendFormat(response, sizeof(response), used, "%s{\"uuid\":\"%s\",\"handle\":%u,\"first\":%u,\"count\":%u}",
                index ? "," : "", service.uuid, service.handle,
                service.firstCharacteristic, service.characteristicCount)) {
      sendJson(500, "{\"error\":\"response_too_large\"}"); return;
    }
  }
  if (!appendFormat(response, sizeof(response), used, "],\"characteristics\":[")) { sendJson(500, "{\"error\":\"response_too_large\"}"); return; }
  for (uint8_t index = 0; index < snapshot.characteristicCount; ++index) {
    const BleManager::Characteristic& characteristic = snapshot.characteristics[index];
    if (!appendFormat(response, sizeof(response), used, "%s{\"uuid\":\"%s\",\"handle\":%u,\"service\":%u,\"flags\":%u}",
                index ? "," : "", characteristic.uuid, characteristic.handle,
                characteristic.serviceIndex, characteristic.flags)) {
      sendJson(500, "{\"error\":\"response_too_large\"}"); return;
    }
  }
  if (!appendFormat(response, sizeof(response), used, "],\"notifications\":[")) { sendJson(500, "{\"error\":\"response_too_large\"}"); return; }
  const uint8_t first = snapshot.notificationCount < BleManager::kMaxNotifications ? 0 : snapshot.notificationWriteIndex;
  for (uint8_t offset = 0; offset < snapshot.notificationCount; ++offset) {
    const BleManager::Notification& notification = snapshot.notifications[(first + offset) % BleManager::kMaxNotifications];
    if (!appendFormat(response, sizeof(response), used, "%s{\"at\":%lu,\"uuid\":\"%s\",\"handle\":%u,\"length\":%u,\"hex\":\"%s\"}",
                offset ? "," : "", static_cast<unsigned long>(notification.timestampMs),
                notification.uuid, notification.handle, notification.length, notification.hexPreview)) {
      sendJson(500, "{\"error\":\"response_too_large\"}"); return;
    }
  }
  if (!appendFormat(response, sizeof(response), used, "],\"notificationDrops\":%lu,\"commandDrops\":%lu}",
              static_cast<unsigned long>(snapshot.notificationDrops),
              static_cast<unsigned long>(snapshot.commandDrops))) {
    sendJson(500, "{\"error\":\"response_too_large\"}"); return;
  }
  sendJson(200, response);
}

void WifiPortal::handleBleScan() {
  if ((!isApRequest() && !isLanRequest())) { sendJson(403, "{\"error\":\"lan_only\"}"); return; }
  if (!requireCsrf()) return;
  if (server_.args() != 0) { sendJson(400, "{\"error\":\"invalid_request\"}"); return; }
  if (mode_ != Mode::StaOnline || scanState_ == ScanState::Running) {
    sendJson(409, "{\"error\":\"wifi_busy\"}"); return;
  }
  const uint32_t requestId = esp_random() ?: 1;
  if (!bleManager_ || !bleManager_->requestScan(requestId)) {
    sendJson(409, "{\"error\":\"busy\"}"); return;
  }
  char response[64]; snprintf(response, sizeof(response), "{\"requestId\":%lu}", static_cast<unsigned long>(requestId));
  sendJson(202, response);
}

void WifiPortal::handleBleConnect() {
  if ((!isApRequest() && !isLanRequest())) { sendJson(403, "{\"error\":\"lan_only\"}"); return; }
  if (!requireCsrf()) return;
  static const char* const fields[] = {"generation", "index"};
  uint32_t generation = 0, index = 0;
  if (!exactFormFields(server_, fields, 2) ||
      !parseUnsigned(server_.arg("generation"), 1, UINT32_MAX, generation) ||
      !parseUnsigned(server_.arg("index"), 0, BleManager::kMaxDevices - 1, index)) {
    sendJson(400, "{\"error\":\"invalid_request\"}"); return;
  }
  const uint32_t requestId = esp_random() ?: 1;
  if (!bleManager_ || !bleManager_->requestConnect(requestId, generation, index)) {
    sendJson(409, "{\"error\":\"busy\"}"); return;
  }
  char response[64]; snprintf(response, sizeof(response), "{\"requestId\":%lu}", static_cast<unsigned long>(requestId));
  sendJson(202, response);
}

void WifiPortal::handleBleDisconnect() {
  if ((!isApRequest() && !isLanRequest())) { sendJson(403, "{\"error\":\"lan_only\"}"); return; }
  if (!requireCsrf()) return;
  if (server_.args() != 0) { sendJson(400, "{\"error\":\"invalid_request\"}"); return; }
  const uint32_t requestId = esp_random() ?: 1;
  if (!bleManager_ || !bleManager_->requestDisconnect(requestId)) {
    sendJson(409, "{\"error\":\"busy\"}"); return;
  }
  char response[64]; snprintf(response, sizeof(response), "{\"requestId\":%lu}", static_cast<unsigned long>(requestId));
  sendJson(202, response);
}

void WifiPortal::handleBleForget() {
  if(!isApRequest()&&!isLanRequest()){sendJson(403,"{\"error\":\"lan_only\"}");return;}
  if(!requireCsrf())return;
  if(server_.args()!=0){sendJson(400,"{\"error\":\"invalid_request\"}");return;}
  const uint32_t requestId=esp_random()?:1;
  if(!bleManager_||!bleManager_->requestForget(requestId)){sendJson(409,"{\"error\":\"busy\"}");return;}
  char response[64];snprintf(response,sizeof(response),"{\"requestId\":%lu}",static_cast<unsigned long>(requestId));sendJson(202,response);
}

void WifiPortal::handleRoot() {
  if (isApRequest()) {
    server_.sendHeader("Cache-Control", "no-store");
    // Reloads after a phone channel change must resume provisioning, not change UI.
    server_.send_P(200, PSTR("text/html; charset=utf-8"), kProvisionPage);
  } else if (isLanRequest()) {
    server_.sendHeader("Cache-Control", "no-store");
    server_.sendHeader("Content-Security-Policy", "default-src 'self'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; img-src 'self' data:; object-src 'none'; base-uri 'none'; frame-ancestors 'none'");
    server_.sendHeader("X-Content-Type-Options", "nosniff");
    server_.sendHeader("X-Frame-Options", "DENY");
    server_.sendHeader("Referrer-Policy", "no-referrer");
    server_.send_P(200, PSTR("text/html; charset=utf-8"), kDashboardPage);
  } else {
    sendJson(503, "{\"error\":\"network_unavailable\"}");
  }
}

void WifiPortal::handleNetworks() {
  if (!isApRequest() && !isLanRequest()) {
    sendJson(403, "{\"error\":\"forbidden\"}");
    return;
  }
  if (!scanRequested_ && (scanState_ != ScanState::Ready || millis() - scanCompletedMs_ > 30000)) {
    scanRequested_ = true; scanState_ = ScanState::Idle;
  }
  char response[1900];
  char* out = response;
  size_t remaining = sizeof(response);
  const char* state = scanState_ == ScanState::Ready ? "ready" :
      scanState_ == ScanState::Failed ? "error" : "scanning";
  int written = snprintf(out, remaining, "{\"state\":\"%s\",\"networks\":[", state);
  if (written < 0 || static_cast<size_t>(written) >= remaining) return;
  out += written;
  remaining -= written;
  int emitted = 0;
  for (int index = 0; index < networkCount_; ++index) {
    char item[180];
    const int itemLength = snprintf(item, sizeof(item),
        "{\"ssidHex\":\"%s\",\"rssi\":%ld,\"channel\":%u,\"secure\":%s}",
        networks_[index].ssidHex, static_cast<long>(networks_[index].rssi),
        networks_[index].channel, networks_[index].secure ? "true" : "false");
    const size_t needed = itemLength > 0 ? static_cast<size_t>(itemLength) +
        (emitted ? 1 : 0) + 3 : remaining;
    if (itemLength <= 0 || static_cast<size_t>(itemLength) >= sizeof(item) || needed > remaining) break;
    if (emitted) { *out++ = ','; --remaining; }
    memcpy(out, item, itemLength);
    out += itemLength;
    remaining -= itemLength;
    ++emitted;
  }
  if (remaining >= 3) {
    memcpy(out, "]}", 3);
    server_.send(200, "application/json; charset=utf-8", response);
  }
}

void WifiPortal::handleWifiConnect() {
  if (!isApRequest() && !isLanRequest()) { sendJson(403, "{\"error\":\"forbidden\"}"); return; }
  if (!requireCsrf()) return;
  static const char* const fields[] = {"ssid", "pass", "name"};
  ConfigStore::WifiConfig requested = config_;
  bool duplicate = false; int found = 0;
  if (!hasConfig_ || !exactFormFields(server_, fields, 3) ||
      !copyArg("ssid", requested.ssid, sizeof(requested.ssid), false, duplicate, found) ||
      !copyArg("pass", requested.wifiPassword, sizeof(requested.wifiPassword), true, duplicate, found) ||
      !copyArg("name", requested.deviceName, sizeof(requested.deviceName), false, duplicate, found) ||
      duplicate || !validUtf8(requested.ssid, ConfigStore::kSsidBytes, false) ||
      !validUtf8(requested.deviceName, ConfigStore::kDeviceNameBytes, false) ||
      !validWifiPassword(requested.wifiPassword)) {
    mbedtls_platform_zeroize(&requested, sizeof(requested));
    sendJson(400, "{\"error\":\"invalid_wifi_config\"}"); return;
  }
  uint32_t requestId = esp_random(); if (!requestId) requestId = 1;
  const bool queued = store_->queueWifi(requested, requestId);
  mbedtls_platform_zeroize(&requested, sizeof(requested));
  if (!queued) { sendJson(409, "{\"error\":\"busy_or_storage_unavailable\"}"); return; }
  char response[100];
  snprintf(response, sizeof(response), "{\"state\":\"pending\",\"requestId\":%lu}", static_cast<unsigned long>(requestId));
  sendJson(202, response);
}

void WifiPortal::handleNtpSync() {
  if (!isApRequest() && !isLanRequest()) { sendJson(403, "{\"error\":\"forbidden\"}"); return; }
  if (!requireCsrf()) return;
  if (WiFi.status() != WL_CONNECTED) { sendJson(409, "{\"error\":\"wifi_offline\"}"); return; }
  if (ntpPending_) { sendJson(202, "{\"state\":\"syncing\"}"); return; }
  if (lastNtpSync_ && time(nullptr) - lastNtpSync_ < 10) {
    sendJson(429, "{\"error\":\"retry_later\"}"); return;
  }
  startTimeSync();
  sendJson(202, "{\"state\":\"syncing\"}");
}

void WifiPortal::handleProvision() {
  if (!requireCsrf()) return;
  if (hasConfig_ && mode_ != Mode::ApProvisioning) {
    sendJson(403, "{\"error\":\"provisioning_locked\"}");
    return;
  }
  if (!isApRequest()) {
    sendJson(403, "{\"error\":\"provisioning_only\"}");
    return;
  }
  if (!store_->storageReady()) {
    sendJson(507, "{\"error\":\"storage_unavailable\"}");
    return;
  }
  ConfigStore::ProvisionRequest request;
  int responseCode = 400;
  const char* message = "invalid_request";
  if (!validateProvision(request, responseCode, message)) {
    char response[96];
    snprintf(response, sizeof(response), "{\"error\":\"%s\"}", message);
    sendJson(responseCode, response);
    mbedtls_platform_zeroize(&request, sizeof(request));
    return;
  }
  request.requestId = esp_random();
  if (request.requestId == 0) request.requestId = 1;
  if (!store_->queueProvision(request)) {
    sendJson(409, "{\"error\":\"busy\"}");
    mbedtls_platform_zeroize(&request, sizeof(request));
    return;
  }
  activeProvisionRequest_ = request.requestId;
  char response[128];
  snprintf(response, sizeof(response),
           "{\"protocol\":1,\"bootId\":%lu,\"requestId\":%lu,\"state\":\"pending\"}",
           static_cast<unsigned long>(bootId_),
           static_cast<unsigned long>(request.requestId));
  sendJson(202, response);
  mbedtls_platform_zeroize(&request, sizeof(request));
}

void WifiPortal::handleProvisionStatus() {
  if (!isApRequest() && !isLanRequest()) { sendJson(403, "{\"error\":\"lan_only\"}"); return; }
  const ConfigStore::SaveStatus status = store_->provisionStatus();
  const bool online = WiFi.status() == WL_CONNECTED &&
      (mode_ == Mode::StaOnline || mode_ == Mode::StaOnlineGrace);
  // Never label the rescue AP's 192.168.4.1 as the newly assigned station IP.
  const IPAddress ip = online ? WiFi.localIP() : IPAddress();
  char response[640];
  const uint32_t nowMs = millis();
  const uint32_t remaining = mode_ == Mode::StaOnlineGrace &&
      static_cast<int32_t>(stateDeadlineMs_ - nowMs) > 0 ? stateDeadlineMs_ - nowMs : 0;
  const int written = snprintf(response, sizeof(response),
      "{\"protocol\":1,\"bootId\":%lu,\"requestId\":%lu,\"activeRequestId\":%lu,\"configGeneration\":%lu,\"storageReady\":%s,\"save\":\"%s\",\"error\":\"%s\",\"network\":\"%s\",\"ap\":%s,\"online\":%s,\"ip\":\"%u.%u.%u.%u\",\"connectPending\":%s,\"connectFailed\":%s,\"apRemainingMs\":%lu}",
      static_cast<unsigned long>(bootId_), static_cast<unsigned long>(status.requestId),
      static_cast<unsigned long>(activeProvisionRequest_), static_cast<unsigned long>(hasConfig_ ? config_.generation : 0),
      store_->storageReady() ? "true" : "false", saveStateName(status.state), saveErrorName(status.error),
      modeName(mode_), apActive_ ? "true" : "false", online ? "true" : "false", ip[0], ip[1], ip[2], ip[3],
      connectQueued_ ? "true" : "false", connectFailed_ ? "true" : "false", static_cast<unsigned long>(remaining));
  if (written < 0 || static_cast<size_t>(written) >= sizeof(response)) { sendJson(500, "{\"error\":\"response_too_large\"}"); return; }
  sendJson(200, response);
}

void WifiPortal::handleProvisionComplete() {
  if (!isApRequest() && !isLanRequest()) { sendJson(403, "{\"error\":\"lan_only\"}"); return; }
  if (!requireCsrf()) return;
  static const char* const fields[] = {"requestId"};
  uint32_t generation = 0;
  if (!exactFormFields(server_, fields, 1) || !parseUnsigned(server_.arg("requestId"), 1, UINT32_MAX, generation)) {
    sendJson(400, "{\"error\":\"invalid_request\"}"); return;
  }
  if (!hasConfig_ || config_.generation != generation || WiFi.status() != WL_CONNECTED ||
      (mode_ != Mode::StaOnline && mode_ != Mode::StaOnlineGrace)) {
    sendJson(409, "{\"error\":\"connection_not_confirmed\"}"); return;
  }
  if (apActive_) { mode_ = Mode::StaOnlineGrace; stateDeadlineMs_ = millis() + kProvisionCloseGraceMs; }
  sendJson(200, "{\"state\":\"closing\",\"closeAfterMs\":3000}");
  Serial.println("[wifi] user acknowledged station IP; AP closes in 3s");
}

void WifiPortal::handleGenerate204() {
  if (isApRequest()) sendRedirect();
  else server_.send(204, "text/plain", "");
}

void WifiPortal::handleHotspotDetect() {
  if (isApRequest()) sendRedirect();
  else server_.send(200, "text/html", "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>");
}

void WifiPortal::handleNcsi() {
  if (isApRequest()) sendRedirect();
  else server_.send(200, "text/plain", "Microsoft NCSI");
}

void WifiPortal::handleConnectTest() {
  if (isApRequest()) sendRedirect();
  else server_.send(200, "text/plain", "Microsoft Connect Test");
}

void WifiPortal::handleNotFound() {
  if (isApRequest() && server_.method() == HTTP_GET) sendRedirect();
  else if (server_.method() == HTTP_POST || server_.method() == HTTP_PUT ||
           server_.method() == HTTP_PATCH || server_.method() == HTTP_DELETE) {
    sendJson(405, "{\"error\":\"method_not_allowed\"}");
  } else {
    sendJson(404, "{\"error\":\"not_found\"}");
  }
}

void WifiPortal::sendJson(int code, const char* json) {
  server_.sendHeader("Cache-Control", "no-store");
  server_.send(code, "application/json; charset=utf-8", json);
}

void WifiPortal::sendRedirect() {
  server_.sendHeader("Location", "http://192.168.4.1/", true);
  server_.send(302, "text/plain", "HoloFish provisioning");
}

bool WifiPortal::validateProvision(ConfigStore::ProvisionRequest& request,
                                   int& responseCode, const char*& message) {
  if (server_.args() != 3) {
    message = "invalid_fields";
    return false;
  }
  bool duplicate = false;
  int foundFields = 0;
  if (!copyArg("ssid", request.ssid, sizeof(request.ssid), false, duplicate, foundFields) ||
      !copyArg("wifi", request.wifiPassword, sizeof(request.wifiPassword), true, duplicate, foundFields) ||
      !copyArg("name", request.deviceName, sizeof(request.deviceName), false, duplicate, foundFields) ||
      duplicate || foundFields != server_.args()) {
    message = duplicate ? "duplicate_field" : "invalid_fields";
    return false;
  }
  if (!validUtf8(request.ssid, ConfigStore::kSsidBytes, false) ||
      !validUtf8(request.deviceName, ConfigStore::kDeviceNameBytes, false) ||
      !validWifiPassword(request.wifiPassword)) {
    message = "invalid_value";
    return false;
  }
  responseCode = 202;
  message = "accepted";
  return true;
}

bool WifiPortal::copyArg(const char* name, char* destination, size_t capacity,
                         bool allowEmpty, bool& duplicate, int& foundFields) {
  int found = 0;
  String value;
  for (int index = 0; index < server_.args(); ++index) {
    if (server_.argName(index) == name) {
      ++found;
      ++foundFields;
      value = server_.arg(index);
    }
  }
  if (found > 1) duplicate = true;
  if (found != 1 || strlen(value.c_str()) != value.length() || value.length() >= capacity || (!allowEmpty && value.length() == 0)) return false;
  memcpy(destination, value.c_str(), value.length() + 1);
  if (value.length()) mbedtls_platform_zeroize(value.begin(), value.length());
  return true;
}

bool WifiPortal::isApRequest() {
  return apActive_ && server_.client().localIP() == kApAddress;
}

bool WifiPortal::isLanRequest() {
  const bool online = mode_ == Mode::StaOnline || mode_ == Mode::StaOnlineGrace;
  return hasConfig_ && online && WiFi.status() == WL_CONNECTED &&
      server_.client().localIP() == WiFi.localIP() &&
      (static_cast<uint32_t>(server_.client().remoteIP()) & static_cast<uint32_t>(WiFi.subnetMask())) ==
      (static_cast<uint32_t>(WiFi.localIP()) & static_cast<uint32_t>(WiFi.subnetMask()));
}

void WifiPortal::startTimeSync() {
  // Both the boot/reconnect path and manual button share this non-blocking
  // operation. Never reset an in-progress automatic attempt or run offline.
  if (WiFi.status() != WL_CONNECTED || ntpPending_) return;
  ntpObservedSequence_ = ntpSequence.load();
  ntpPending_ = true; ntpTimedOut_ = false;
  ntpDeadlineMs_ = millis() + network_policy::kNtpAttemptTimeoutMs;
  sntp_set_time_sync_notification_cb(timeSyncCallback);
  const uint32_t attempt = ntpAttempts_++;
  const char* first = network_policy::kTimeServers[network_policy::ntpServerIndex(attempt, 0)];
  const char* second = network_policy::kTimeServers[network_policy::ntpServerIndex(attempt, 1)];
  const char* third = network_policy::kTimeServers[network_policy::ntpServerIndex(attempt, 2)];
  configTzTime("CST-8", first, second, third);
  Serial.printf("[ntp] attempt=%lu servers=%s,%s,%s timeout=45s timezone=UTC+8\n",
                static_cast<unsigned long>(ntpAttempts_), first, second, third);
  Serial.printf("[ntp] gateway=%s dns0=%s dns1=%s rssi=%ld\n",
                WiFi.gatewayIP().toString().c_str(), WiFi.dnsIP(0).toString().c_str(),
                WiFi.dnsIP(1).toString().c_str(), static_cast<long>(WiFi.RSSI()));
}

void WifiPortal::serviceTimeSync() {
  if (connectQueued_ || onlineServicesPending_) return;
  const uint32_t now = millis();
  if (WiFi.status() != WL_CONNECTED) { ntpPending_ = false; return; }
  const uint32_t sequence = ntpSequence.load();
  if (sequence != ntpObservedSequence_) {
    ntpObservedSequence_ = sequence;
    const time_t wall = time(nullptr);
    if (wall > 1704067200LL && wall < 4102444800LL) {
      lastNtpSync_ = wall; ntpPending_ = ntpTimedOut_ = false;
      ntpRetryMs_ = 15000; nextNtpAttemptMs_ = now + 6 * 60 * 60 * 1000;
      Serial.printf("[ntp] synchronized epoch=%lld\n", static_cast<long long>(wall));
    }
  }
  if (ntpPending_ && static_cast<int32_t>(now - ntpDeadlineMs_) >= 0) {
    ntpPending_ = false; ntpTimedOut_ = true;
    nextNtpAttemptMs_ = now + ntpRetryMs_;
    ntpRetryMs_ = network_policy::nextNtpRetryMs(ntpRetryMs_);
    Serial.println("[ntp] timeout; check internet, DNS and UDP/123; retry scheduled");
  }
  if (!ntpPending_ && static_cast<int32_t>(now - nextNtpAttemptMs_) >= 0) startTimeSync();
}

void WifiPortal::handleNetworkStatus() {
  if (!isApRequest() && !isLanRequest()) { sendJson(403, "{\"error\":\"lan_only\"}"); return; }
  if (!writeNetworkStatus(response_, sizeof(response_))) { sendJson(500, "{\"error\":\"response_too_large\"}"); return; }
  sendJson(200, response_);
}

bool WifiPortal::writeNetworkStatus(char* response, size_t capacity) {
  const ConfigStore::SaveStatus save = store_->provisionStatus();
  const IPAddress ip = WiFi.localIP();
  const time_t wall = time(nullptr);
  const bool valid = wall > 1704067200LL && wall < 4102444800LL;
  const int written = snprintf(response, capacity,
      "{\"state\":\"%s\",\"connected\":%s,\"autoConnect\":%s,\"autoTimeSync\":true,\"disconnectReason\":%u,\"configGeneration\":%lu,\"ip\":\"%u.%u.%u.%u\",\"save\":\"%s\",\"saveError\":\"%s\",\"requestId\":%lu,\"timeValid\":%s,\"ntp\":\"%s\",\"lastSync\":%lld,\"epoch\":%lld,\"timezone\":\"Asia/Shanghai\",\"ntpAttempts\":%lu,\"ntpTimeoutMs\":%lu,\"gateway\":\"%s\",\"dns\":\"%s\",\"psMode\":%u}",
      modeName(mode_), WiFi.status() == WL_CONNECTED ? "true" : "false",
      hasConfig_ ? "true" : "false", disconnectReason.load(),
      static_cast<unsigned long>(hasConfig_ ? config_.generation : 0),
      ip[0], ip[1], ip[2], ip[3], saveStateName(save.state), saveErrorName(save.error),
      static_cast<unsigned long>(save.requestId), valid ? "true" : "false",
      ntpPending_ ? "syncing" : ntpTimedOut_ ? "timeout" : lastNtpSync_ ? "synced" : "waiting",
      static_cast<long long>(lastNtpSync_), static_cast<long long>(wall),
      static_cast<unsigned long>(ntpAttempts_), static_cast<unsigned long>(network_policy::kNtpAttemptTimeoutMs),
      WiFi.gatewayIP().toString().c_str(), WiFi.dnsIP(0).toString().c_str(), static_cast<unsigned>(WiFi.getSleep()));
  return written > 0 && static_cast<size_t>(written) < capacity;
}

void WifiPortal::handleDashboard() {
  if (!isApRequest() && !isLanRequest()) { sendJson(403, "{\"error\":\"lan_only\"}"); return; }
  RuntimeSnapshot runtime;
  if (!runtimeMailbox_->read(runtime)) { sendJson(503, "{\"error\":\"status_unavailable\"}"); return; }
  size_t used = 0;
  bool ok = appendFormat(response_, sizeof(response_), used, "{\"status\":");
  if (ok) ok = writeStatus(response_ + used, sizeof(response_) - used, runtime);
  if (ok) used += strlen(response_ + used);
  if (ok) ok = appendFormat(response_, sizeof(response_), used, ",\"fish\":");
  if (ok) ok = writeFish(response_ + used, sizeof(response_) - used, runtime);
  if (ok) used += strlen(response_ + used);
  if (ok) ok = appendFormat(response_, sizeof(response_), used, ",\"settings\":");
  if (ok) ok = writeSettings(response_ + used, sizeof(response_) - used);
  if (ok) used += strlen(response_ + used);
  if (ok) ok = appendFormat(response_, sizeof(response_), used, ",\"network\":");
  if (ok) ok = writeNetworkStatus(response_ + used, sizeof(response_) - used);
  if (ok) used += strlen(response_ + used);
  if (ok) ok = appendFormat(response_, sizeof(response_), used, ",\"appliedGeneration\":%lu}",
      static_cast<unsigned long>(runtime.settingsGeneration));
  if (!ok) { sendJson(500, "{\"error\":\"response_too_large\"}"); return; }
  sendJson(200, response_);
}
