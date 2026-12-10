#include "config_store.h"
#include "settings_validation.h"
#include "display_policy.h"

#include <FS.h>
#include <SD_MMC.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <cJSON.h>
#include <mbedtls/platform_util.h>

#include <stddef.h>
#include <initializer_list>
#include <stdio.h>
#include <string.h>


namespace {
constexpr char kDirectory[] = "/aquarium";
constexpr char kWifiPath[] = "/aquarium/wifi.json";
constexpr char kWifiTempPath[] = "/aquarium/wifi.tmp";
constexpr char kWifiBackupPath[] = "/aquarium/wifi.bak";
constexpr uint32_t kWifiSchemaVersion = 1;
constexpr char kWifiFormat[] = "holofish-wifi";
constexpr char kSettingsPath[] = "/aquarium/settings.json";
constexpr char kSettingsTempPath[] = "/aquarium/settings.tmp";
constexpr char kSettingsBackupPath[] = "/aquarium/settings.bak";
constexpr char kKdfName[] = "pbkdf2-hmac-sha256";

constexpr char kGrowthPath[] = "/aquarium/growth.dat";
constexpr char kGrowthTempPath[] = "/aquarium/growth.tmp";
constexpr char kGrowthBackupPath[] = "/aquarium/growth.bak";
constexpr uint32_t kGrowthMagic = 0x41514647;  // "AQFG"
constexpr uint16_t kGrowthVersion = 5;
constexpr uint32_t kGrowthCommitDelayMs = 7000;

struct __attribute__((packed)) GrowthRecordV1 {
  uint32_t magic;
  uint16_t version;
  uint16_t meals[ConfigStore::kMaxFish];
  uint32_t crc;
};

struct __attribute__((packed)) GrowthRecordV3 {
  uint32_t magic;
  uint16_t version;
  uint8_t fishCount;
  uint32_t meals[ConfigStore::kMaxFish];
  uint32_t crc;
};

static_assert(sizeof(GrowthRecordV1) == 44, "Unexpected growth v1 layout");
static_assert(sizeof(GrowthRecordV3) == 79, "Unexpected growth v2 layout");

struct __attribute__((packed)) GrowthRecordV4 {
  uint32_t magic;
  uint16_t version;
  uint8_t fishCount;
  uint32_t meals[ConfigStore::kMaxFish];
  uint8_t bodies[ConfigStore::kMaxFish], fins[ConfigStore::kMaxFish];
  uint32_t crc;
};
static_assert(sizeof(GrowthRecordV4) == 113, "Unexpected growth v4 layout");

struct __attribute__((packed)) GrowthRecord {
  uint32_t magic;
  uint16_t version;
  uint8_t fishCount;
  uint32_t meals[ConfigStore::kMaxFish];
  uint8_t bodies[ConfigStore::kMaxFish], fins[ConfigStore::kMaxFish], species[ConfigStore::kMaxFish];
  uint32_t crc;
};
static_assert(sizeof(GrowthRecord) == 130, "Unexpected growth v5 layout");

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

uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t size) {
  while (size--) {
    crc ^= *data++;
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc >> 1) ^ (0xedb88320u & -(static_cast<int32_t>(crc & 1)));
    }
  }
  return crc;
}

uint32_t crc32(const uint8_t* data, size_t size) {
  return ~crc32Update(0xffffffffu, data, size);
}

void crcField(uint32_t& crc, const void* data, size_t size) {
  const uint16_t length = static_cast<uint16_t>(size);
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&length), sizeof(length));
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(data), size);
}

uint32_t settingsCrcV1(const ConfigStore::Settings& settings) {
  uint32_t crc = 0xffffffffu;
  const uint32_t schema = 1;
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&schema), sizeof(schema));
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&settings.generation), sizeof(settings.generation));
  const uint8_t enabled = settings.statusBarEnabled ? 1 : 0;
  crc = crc32Update(crc, &enabled, sizeof(enabled));
  crcField(crc, settings.timezone, strlen(settings.timezone));
  return ~crc;
}

uint32_t settingsCrcV2(const ConfigStore::Settings& settings) {
  uint32_t crc = 0xffffffffu;
  const uint32_t schema = 2;
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&schema), sizeof(schema));
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&settings.generation), sizeof(settings.generation));
  const uint8_t enabled = settings.statusBarEnabled ? 1 : 0;
  crc = crc32Update(crc, &enabled, sizeof(enabled));
  crcField(crc, settings.timezone, strlen(settings.timezone));
  crc = crc32Update(crc, settings.fishBody, sizeof(settings.fishBody));
  crc = crc32Update(crc, settings.fishFin, sizeof(settings.fishFin));
  const uint8_t motion[] = {static_cast<uint8_t>(settings.tiltEnabled), static_cast<uint8_t>(settings.shakeEnabled)};
  crc = crc32Update(crc, motion, sizeof(motion));
  return ~crc;
}

uint32_t settingsCrc(const ConfigStore::Settings& settings) {
  uint32_t crc = 0xffffffffu;
  const uint32_t schema = 3;
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&schema), sizeof(schema));
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&settings.generation), sizeof(settings.generation));
  const uint8_t enabled = settings.statusBarEnabled ? 1 : 0;
  crc = crc32Update(crc, &enabled, sizeof(enabled));
  crcField(crc, settings.timezone, strlen(settings.timezone));
  crc = crc32Update(crc, settings.fishBody, sizeof(settings.fishBody));
  crc = crc32Update(crc, settings.fishFin, sizeof(settings.fishFin));
  const uint8_t motion[] = {static_cast<uint8_t>(settings.tiltEnabled), static_cast<uint8_t>(settings.shakeEnabled)};
  crc = crc32Update(crc, motion, sizeof(motion));
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&settings.micMinimumThreshold), sizeof(settings.micMinimumThreshold));
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&settings.micNoiseMultiplierTenths), sizeof(settings.micNoiseMultiplierTenths));
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&settings.micCrestRatioTenths), sizeof(settings.micCrestRatioTenths));
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&settings.micTransientCooldownMs), sizeof(settings.micTransientCooldownMs));
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&settings.micLoudSensitivityTenths), sizeof(settings.micLoudSensitivityTenths));
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&settings.micBeatSensitivityTenths), sizeof(settings.micBeatSensitivityTenths));
  return ~crc;
}

// Preserve the schema 3/4 CRC byte-for-byte for existing saved settings.
uint32_t settingsCrcV5(const ConfigStore::Settings& settings) {
  uint32_t crc = ~settingsCrc(settings);
  const uint8_t extension[] = {5, static_cast<uint8_t>(settings.showTime), static_cast<uint8_t>(settings.showWifi)};
  return ~crc32Update(crc, extension, sizeof(extension));
}

uint32_t settingsCrcV6(const ConfigStore::Settings& settings) {
  uint32_t crc = ~settingsCrcV5(settings);
  const uint8_t extension[] = {6, settings.clockScaleQuarter};
  return ~crc32Update(crc, extension, sizeof(extension));
}

// Schema 7 adds only the optional seconds switch; all older CRCs are frozen.
uint32_t settingsCrcV7(const ConfigStore::Settings& settings) {
  uint32_t crc = ~settingsCrcV6(settings);
  const uint8_t extension[] = {7, static_cast<uint8_t>(settings.showSeconds)};
  return ~crc32Update(crc, extension, sizeof(extension));
}

uint32_t wifiCrc(const ConfigStore::WifiConfig& config) {
  uint32_t crc = 0xffffffffu;
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&kWifiSchemaVersion),
                    sizeof(kWifiSchemaVersion));
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&config.generation),
                    sizeof(config.generation));
  crcField(crc, config.ssid, strlen(config.ssid));
  crcField(crc, config.wifiPassword, strlen(config.wifiPassword));
  crcField(crc, config.hostname, strlen(config.hostname));
  crcField(crc, config.deviceName, strlen(config.deviceName));
  crc = crc32Update(crc, reinterpret_cast<const uint8_t*>(&config.kdfIterations),
                    sizeof(config.kdfIterations));
  crc = crc32Update(crc, config.salt, sizeof(config.salt));
  crc = crc32Update(crc, config.adminDigest, sizeof(config.adminDigest));
  return ~crc;
}

bool isContinuation(uint8_t byte) {
  return (byte & 0xc0u) == 0x80u;
}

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
    if (first >= 0xc2 && first <= 0xdf) {
      if (i >= length || !isContinuation(bytes[i++])) return false;
      continue;
    }
    if (first >= 0xe0 && first <= 0xef) {
      if (i + 1 >= length) return false;
      const uint8_t second = bytes[i++];
      const uint8_t third = bytes[i++];
      if (!isContinuation(second) || !isContinuation(third)) return false;
      if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0)) return false;
      continue;
    }
    if (first >= 0xf0 && first <= 0xf4) {
      if (i + 2 >= length) return false;
      const uint8_t second = bytes[i++];
      const uint8_t third = bytes[i++];
      const uint8_t fourth = bytes[i++];
      if (!isContinuation(second) || !isContinuation(third) || !isContinuation(fourth)) return false;
      if ((first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) return false;
      continue;
    }
    return false;
  }
  return true;
}

bool validHostname(const char* hostname) {
  const size_t length = strnlen(hostname, ConfigStore::kHostnameBytes + 1);
  if (length == 0 || length > ConfigStore::kHostnameBytes || hostname[0] == '-' ||
      hostname[length - 1] == '-') return false;
  for (size_t i = 0; i < length; ++i) {
    const char c = hostname[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
  }
  return true;
}

bool validWifiConfig(const ConfigStore::WifiConfig& config) {
  const size_t ssidLength = strnlen(config.ssid, sizeof(config.ssid));
  const size_t passwordLength = strnlen(config.wifiPassword, sizeof(config.wifiPassword));
  if (ssidLength == 0 || ssidLength > ConfigStore::kSsidBytes ||
      passwordLength > ConfigStore::kWifiPasswordBytes ||
      !validUtf8(config.ssid, ConfigStore::kSsidBytes, false) ||
      !validUtf8(config.deviceName, ConfigStore::kDeviceNameBytes, false) ||
      !validHostname(config.hostname)) return false;
  if (config.kdfIterations != 0 && (config.kdfIterations < 10000 || config.kdfIterations > 1000000)) return false;
  return true;
}

char hexDigit(uint8_t nibble) {
  return nibble < 10 ? static_cast<char>('0' + nibble) : static_cast<char>('a' + nibble - 10);
}

void encodeHex(const uint8_t* data, size_t size, char* output) {
  for (size_t i = 0; i < size; ++i) {
    output[i * 2] = hexDigit(data[i] >> 4);
    output[i * 2 + 1] = hexDigit(data[i] & 0x0f);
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
  if (strlen(text) != size * 2) return false;
  for (size_t i = 0; i < size; ++i) {
    const int high = hexValue(text[i * 2]);
    const int low = hexValue(text[i * 2 + 1]);
    if (high < 0 || low < 0) return false;
    output[i] = static_cast<uint8_t>((high << 4) | low);
  }
  return true;
}

size_t jsonEscapedLength(const char* text) {
  size_t length = 0;
  for (const uint8_t* p = reinterpret_cast<const uint8_t*>(text); *p; ++p) {
    if (*p == '"' || *p == '\\') length += 2;
    else if (*p < 0x20) length += 6;
    else ++length;
  }
  return length;
}

bool appendText(char* output, size_t capacity, size_t& used, const char* text) {
  const size_t length = strlen(text);
  if (used + length >= capacity) return false;
  memcpy(output + used, text, length);
  used += length;
  output[used] = '\0';
  return true;
}

bool appendJsonString(char* output, size_t capacity, size_t& used, const char* text) {
  if (used + jsonEscapedLength(text) + 2 >= capacity) return false;
  output[used++] = '"';
  for (const uint8_t* p = reinterpret_cast<const uint8_t*>(text); *p; ++p) {
    switch (*p) {
      case '"': output[used++] = '\\'; output[used++] = '"'; break;
      case '\\': output[used++] = '\\'; output[used++] = '\\'; break;
      case '\b': output[used++] = '\\'; output[used++] = 'b'; break;
      case '\f': output[used++] = '\\'; output[used++] = 'f'; break;
      case '\n': output[used++] = '\\'; output[used++] = 'n'; break;
      case '\r': output[used++] = '\\'; output[used++] = 'r'; break;
      case '\t': output[used++] = '\\'; output[used++] = 't'; break;
      default:
        if (*p < 0x20) {
          snprintf(output + used, capacity - used, "\\u%04x", *p);
          used += 6;
        } else {
          output[used++] = static_cast<char>(*p);
        }
    }
  }
  output[used++] = '"';
  output[used] = '\0';
  return true;
}

bool serializeWifi(const ConfigStore::WifiConfig& config, char* output,
                   size_t capacity, size_t& length) {
  char saltHex[ConfigStore::kSaltBytes * 2 + 1];
  char digestHex[ConfigStore::kDigestBytes * 2 + 1];
  char numbers[256];
  encodeHex(config.salt, sizeof(config.salt), saltHex);
  encodeHex(config.adminDigest, sizeof(config.adminDigest), digestHex);
  const uint32_t checksum = wifiCrc(config);

  size_t used = 0;
  output[0] = '\0';
  if (!appendText(output, capacity, used, "{\"format\":\"holofish-wifi\",\"schemaVersion\":1,\"generation\":")) return false;
  int formatted = snprintf(numbers, sizeof(numbers), "%lu,\"ssid\":",
                           static_cast<unsigned long>(config.generation));
  if (formatted < 0 || static_cast<size_t>(formatted) >= sizeof(numbers) ||
      !appendText(output, capacity, used, numbers) ||
      !appendJsonString(output, capacity, used, config.ssid) ||
      !appendText(output, capacity, used, ",\"wifiPassword\":") ||
      !appendJsonString(output, capacity, used, config.wifiPassword) ||
      !appendText(output, capacity, used, ",\"hostname\":") ||
      !appendJsonString(output, capacity, used, config.hostname) ||
      !appendText(output, capacity, used, ",\"deviceName\":") ||
      !appendJsonString(output, capacity, used, config.deviceName)) return false;
  formatted = snprintf(numbers, sizeof(numbers),
                       ",\"admin\":{\"kdf\":\"%s\",\"iterations\":%lu,\"saltHex\":\"%s\",\"digestHex\":\"%s\"},\"crc32\":\"%08lx\"}\n",
                       kKdfName, static_cast<unsigned long>(config.kdfIterations), saltHex,
                       digestHex, static_cast<unsigned long>(checksum));
  if (formatted < 0 || static_cast<size_t>(formatted) >= sizeof(numbers) ||
      !appendText(output, capacity, used, numbers)) return false;
  length = used;
  return true;
}

int objectSize(const cJSON* object) {
  int count = 0;
  for (const cJSON* child = object ? object->child : nullptr; child; child = child->next) ++count;
  return count;
}

bool copyJsonString(const cJSON* object, const char* name,
                    char* output, size_t capacity) {
  const cJSON* item = cJSON_GetObjectItemCaseSensitive(object, name);
  if (!cJSON_IsString(item) || !item->valuestring) return false;
  const size_t length = strlen(item->valuestring);
  if (length >= capacity) return false;
  memcpy(output, item->valuestring, length + 1);
  return true;
}

bool uniqueObjectKeys(const cJSON* object) {
  for (const cJSON* item = object ? object->child : nullptr; item; item = item->next) {
    if (!item->string) return false;
    for (const cJSON* other = item->next; other; other = other->next) {
      if (other->string && strcmp(item->string, other->string) == 0) return false;
    }
  }
  return true;
}

bool exactUnsigned(const cJSON* object, const char* name, uint32_t& value) {
  const cJSON* item = cJSON_GetObjectItemCaseSensitive(object, name);
  if (!cJSON_IsNumber(item) || item->valuedouble < 0.0 ||
      item->valuedouble > static_cast<double>(UINT32_MAX)) return false;
  const uint32_t converted = static_cast<uint32_t>(item->valuedouble);
  if (item->valuedouble != static_cast<double>(converted)) return false;
  value = converted;
  return true;
}

bool parseWifi(char* json, size_t length, ConfigStore::WifiConfig& config) {
  const char* parseEnd = nullptr;
  cJSON* root = cJSON_ParseWithLengthOpts(json, length + 1, &parseEnd, true);
  if (!root || !cJSON_IsObject(root) || !parseEnd || parseEnd != json + length ||
      objectSize(root) != 9 || !uniqueObjectKeys(root)) {
    cJSON_Delete(root);
    return false;
  }

  ConfigStore::WifiConfig parsed;
  char format[20] = {};
  char kdf[28] = {};
  char saltHex[ConfigStore::kSaltBytes * 2 + 1] = {};
  char digestHex[ConfigStore::kDigestBytes * 2 + 1] = {};
  char crcHex[9] = {};
  uint32_t schemaVersion = 0;
  uint32_t generation = 0;
  uint32_t iterations = 0;
  const cJSON* admin = cJSON_GetObjectItemCaseSensitive(root, "admin");

  const bool ok = copyJsonString(root, "format", format, sizeof(format)) &&
      strcmp(format, kWifiFormat) == 0 &&
      exactUnsigned(root, "schemaVersion", schemaVersion) &&
      schemaVersion == kWifiSchemaVersion &&
      exactUnsigned(root, "generation", generation) && generation > 0 &&
      copyJsonString(root, "ssid", parsed.ssid, sizeof(parsed.ssid)) &&
      copyJsonString(root, "wifiPassword", parsed.wifiPassword, sizeof(parsed.wifiPassword)) &&
      copyJsonString(root, "hostname", parsed.hostname, sizeof(parsed.hostname)) &&
      copyJsonString(root, "deviceName", parsed.deviceName, sizeof(parsed.deviceName)) &&
      cJSON_IsObject(admin) && objectSize(admin) == 4 && uniqueObjectKeys(admin) &&
      copyJsonString(admin, "kdf", kdf, sizeof(kdf)) && strcmp(kdf, kKdfName) == 0 &&
      exactUnsigned(admin, "iterations", iterations) &&
      copyJsonString(admin, "saltHex", saltHex, sizeof(saltHex)) &&
      copyJsonString(admin, "digestHex", digestHex, sizeof(digestHex)) &&
      copyJsonString(root, "crc32", crcHex, sizeof(crcHex));
  cJSON_Delete(root);
  if (!ok) return false;

  parsed.generation = generation;
  parsed.kdfIterations = iterations;
  uint8_t expectedCrc[4] = {};
  if (!decodeHex(saltHex, parsed.salt, sizeof(parsed.salt)) ||
      !decodeHex(digestHex, parsed.adminDigest, sizeof(parsed.adminDigest)) ||
      !decodeHex(crcHex, expectedCrc, sizeof(expectedCrc)) ||
      !validWifiConfig(parsed)) return false;
  const uint32_t fileCrc = (static_cast<uint32_t>(expectedCrc[0]) << 24) |
      (static_cast<uint32_t>(expectedCrc[1]) << 16) |
      (static_cast<uint32_t>(expectedCrc[2]) << 8) | expectedCrc[3];
  if (fileCrc != wifiCrc(parsed)) return false;
  config = parsed;
  return true;
}

bool parseSettings(char* json, size_t length, ConfigStore::Settings& settings) {
  const char* parseEnd = nullptr;
  cJSON* root = cJSON_ParseWithLengthOpts(json, length + 1, &parseEnd, true);
  if (!root || !cJSON_IsObject(root) || parseEnd != json + length || !uniqueObjectKeys(root)) {
    cJSON_Delete(root); return false;
  }
  char format[24] = {}, timezone[32] = {}, crcHex[9] = {};
  uint32_t schema = 0, generation = 0;
  const cJSON* display = cJSON_GetObjectItemCaseSensitive(root, "display");
  const cJSON* time = cJSON_GetObjectItemCaseSensitive(root, "time");
  const cJSON* enabled = cJSON_IsObject(display) ? cJSON_GetObjectItemCaseSensitive(display, "statusBarEnabled") : nullptr;
  bool ok = copyJsonString(root, "format", format, sizeof(format)) &&
      strcmp(format, "holofish-settings") == 0 && exactUnsigned(root, "schemaVersion", schema) &&
      exactUnsigned(root, "generation", generation) && generation > 0 && cJSON_IsObject(display) &&
      objectSize(display) == (schema == 7 ? 5 : schema == 6 ? 4 : schema == 5 ? 3 : 1) && uniqueObjectKeys(display) && cJSON_IsBool(enabled) && cJSON_IsObject(time) && objectSize(time) == 1 &&
      copyJsonString(time, "zone", timezone, sizeof(timezone)) && strcmp(timezone, "Asia/Shanghai") == 0 &&
      copyJsonString(root, "crc32", crcHex, sizeof(crcHex));
  ConfigStore::Settings parsed;
  if (schema <= 3) {
    memset(parsed.fishBody, 0, sizeof(parsed.fishBody));
    memset(parsed.fishFin, 0, sizeof(parsed.fishFin));
    memset(parsed.fishBody, 0xff, 6); memset(parsed.fishFin, 0xff, 6);
  }
  parsed.generation = generation;
  parsed.statusBarEnabled = cJSON_IsTrue(enabled);
  const auto legacyDisplay = display_policy::fromLegacy(parsed.statusBarEnabled);
  parsed.showTime = legacyDisplay.showTime;
  parsed.showWifi = legacyDisplay.showWifi;
  if (schema >= 5 && schema <= 7) {
    const cJSON* showTime = cJSON_GetObjectItemCaseSensitive(display, "showTime");
    const cJSON* showWifi = cJSON_GetObjectItemCaseSensitive(display, "showWifi");
    parsed.showTime = cJSON_IsTrue(showTime);
    parsed.showWifi = cJSON_IsTrue(showWifi);
    ok = ok && cJSON_IsBool(showTime) && cJSON_IsBool(showWifi) &&
        parsed.statusBarEnabled == (parsed.showTime || parsed.showWifi);
  }
  if (schema >= 6 && schema <= 7) {
    uint32_t scale = 0;
    ok = ok && exactUnsigned(display, "clockScaleQuarter", scale) && display_policy::validScale(scale);
    parsed.clockScaleQuarter = scale;
  }
  if (schema == 7) {
    const cJSON* seconds=cJSON_GetObjectItemCaseSensitive(display,"showSeconds");
    ok=ok&&cJSON_IsBool(seconds);parsed.showSeconds=cJSON_IsTrue(seconds);
  }
  strcpy(parsed.timezone, timezone);
  if (schema == 1) {
    ok = ok && objectSize(root) == 6;
  } else if (schema >= 2 && schema <= 7) {
    const cJSON* aquarium = cJSON_GetObjectItemCaseSensitive(root, "aquarium");
    const cJSON* colors = cJSON_IsObject(aquarium) ? cJSON_GetObjectItemCaseSensitive(aquarium, "fishColors") : nullptr;
    const cJSON* motion = cJSON_GetObjectItemCaseSensitive(root, "motion");
    const cJSON* tilt = cJSON_IsObject(motion) ? cJSON_GetObjectItemCaseSensitive(motion, "tilt") : nullptr;
    const cJSON* shake = cJSON_IsObject(motion) ? cJSON_GetObjectItemCaseSensitive(motion, "shake") : nullptr;
    ok = ok && objectSize(root) == (schema >= 3 ? 9 : 8) && cJSON_IsObject(aquarium) && objectSize(aquarium) == 1 &&
        cJSON_IsArray(colors) && cJSON_GetArraySize(colors) == (schema >= 4 ? ConfigStore::kMaxFish : 3) && cJSON_IsObject(motion) &&
        objectSize(motion) == 2 && cJSON_IsBool(tilt) && cJSON_IsBool(shake);
    for (int index = 0; ok && index < (schema >= 4 ? ConfigStore::kMaxFish : 3); ++index) {
      const cJSON* color = cJSON_GetArrayItem(colors, index);
      uint32_t body = 0, fin = 0;
      ok = cJSON_IsObject(color) && objectSize(color) == 2 && uniqueObjectKeys(color) &&
          exactUnsigned(color, "bodyPalette", body) &&
          exactUnsigned(color, "finVariant", fin) &&
          (validFishColorSetting(body, fin) && (schema >= 4 || body != 255));
      parsed.fishBody[index] = body; parsed.fishFin[index] = fin;
    }
    parsed.tiltEnabled = cJSON_IsTrue(tilt);
    parsed.shakeEnabled = cJSON_IsTrue(shake);
    if (schema >= 3) {
      const cJSON* microphone = cJSON_GetObjectItemCaseSensitive(root, "microphone");
      uint32_t minimum = 0, noiseMultiplier = 0, crestRatio = 0, cooldown = 0;
      uint32_t loudSensitivity = 0, beatSensitivity = 0;
      ok = ok && cJSON_IsObject(microphone) && objectSize(microphone) == 6 &&
          uniqueObjectKeys(microphone) &&
          exactUnsigned(microphone, "minimumThreshold", minimum) && minimum >= 100 && minimum <= 2000000 &&
          exactUnsigned(microphone, "noiseMultiplierTenths", noiseMultiplier) && noiseMultiplier >= 10 && noiseMultiplier <= 300 &&
          exactUnsigned(microphone, "crestRatioTenths", crestRatio) && crestRatio >= 10 && crestRatio <= 100 &&
          exactUnsigned(microphone, "transientCooldownMs", cooldown) && cooldown >= 100 && cooldown <= 5000 &&
          exactUnsigned(microphone, "loudSensitivityTenths", loudSensitivity) && loudSensitivity >= 11 && loudSensitivity <= 100 &&
          exactUnsigned(microphone, "beatSensitivityTenths", beatSensitivity) && beatSensitivity >= 11 && beatSensitivity <= 40;
      parsed.micMinimumThreshold = minimum;
      parsed.micNoiseMultiplierTenths = noiseMultiplier;
      parsed.micCrestRatioTenths = crestRatio;
      parsed.micTransientCooldownMs = cooldown;
      parsed.micLoudSensitivityTenths = loudSensitivity;
      parsed.micBeatSensitivityTenths = beatSensitivity;
    }
  } else ok = false;
  cJSON_Delete(root);
  if (!ok) return false;
  uint8_t crcBytes[4];
  if (!decodeHex(crcHex, crcBytes, sizeof(crcBytes))) return false;
  const uint32_t fileCrc = (uint32_t(crcBytes[0]) << 24) | (uint32_t(crcBytes[1]) << 16) |
      (uint32_t(crcBytes[2]) << 8) | crcBytes[3];
  const uint32_t computed = schema == 1 ? settingsCrcV1(parsed) :
      schema == 2 ? settingsCrcV2(parsed) : schema == 7 ? settingsCrcV7(parsed) : schema == 6 ? settingsCrcV6(parsed) : schema == 5 ? settingsCrcV5(parsed) : settingsCrc(parsed);
  if (fileCrc != computed) return false;
  settings = parsed;
  return true;
}

bool serializeSettings(const ConfigStore::Settings& settings, char* output, size_t capacity, size_t& length) {
  const int prefix = snprintf(output, capacity,
      "{\"format\":\"holofish-settings\",\"schemaVersion\":7,\"generation\":%lu,\"display\":{\"statusBarEnabled\":%s,\"showTime\":%s,\"showWifi\":%s,\"clockScaleQuarter\":%u,\"showSeconds\":%s},\"time\":{\"zone\":\"Asia/Shanghai\"},\"aquarium\":{\"fishColors\":[",
      static_cast<unsigned long>(settings.generation), settings.statusBarEnabled ? "true" : "false",
      settings.showTime ? "true" : "false", settings.showWifi ? "true" : "false", settings.clockScaleQuarter, settings.showSeconds ? "true" : "false");
  if (prefix < 0 || static_cast<size_t>(prefix) >= capacity) return false;
  size_t used = prefix;
  for (int index = 0; index < ConfigStore::kMaxFish; ++index) {
    char item[64];
    snprintf(item, sizeof(item), "%s{\"bodyPalette\":%u,\"finVariant\":%u}",
             index ? "," : "", settings.fishBody[index], settings.fishFin[index]);
    if (!appendText(output, capacity, used, item)) return false;
  }
  if (!appendText(output, capacity, used, "]}")) return false;
  const int written = snprintf(output + used, capacity - used,
      ",\"motion\":{\"tilt\":%s,\"shake\":%s},\"microphone\":{\"minimumThreshold\":%lu,\"noiseMultiplierTenths\":%u,\"crestRatioTenths\":%u,\"transientCooldownMs\":%lu,\"loudSensitivityTenths\":%u,\"beatSensitivityTenths\":%u},\"crc32\":\"%08lx\"}\n",
      settings.tiltEnabled ? "true" : "false",
      settings.shakeEnabled ? "true" : "false",
      static_cast<unsigned long>(settings.micMinimumThreshold), settings.micNoiseMultiplierTenths,
      settings.micCrestRatioTenths, static_cast<unsigned long>(settings.micTransientCooldownMs),
      settings.micLoudSensitivityTenths, settings.micBeatSensitivityTenths,
      static_cast<unsigned long>(settingsCrcV7(settings)));
  if (written < 0 || static_cast<size_t>(written) >= capacity - used) return false;
  length = used + written;
  return true;
}

bool readSettingsFile(const char* path, ConfigStore::Settings& settings, char* scratch, size_t capacity) {
  File file = SD_MMC.open(path, FILE_READ); if (!file) return false;
  const size_t size = file.size(); if (size == 0 || size >= capacity) { file.close(); return false; }
  const size_t read = file.read(reinterpret_cast<uint8_t*>(scratch), size); file.close();
  if (read != size) return false; scratch[size] = '\0';
  const bool ok = parseSettings(scratch, size, settings); mbedtls_platform_zeroize(scratch, capacity); return ok;
}

bool writeSettingsFile(const char* path, const ConfigStore::Settings& settings, char* scratch, size_t capacity) {
  size_t length = 0; if (!serializeSettings(settings, scratch, capacity, length)) return false;
  File file = SD_MMC.open(path, FILE_WRITE, true); if (!file) return false;
  const bool written = file.write(reinterpret_cast<const uint8_t*>(scratch), length) == length;
  file.flush(); file.close(); mbedtls_platform_zeroize(scratch, capacity); return written;
}

bool readWifiFile(const char* path, ConfigStore::WifiConfig& config,
                  char* scratch, size_t capacity) {
  mbedtls_platform_zeroize(scratch, capacity);
  File file = SD_MMC.open(path, FILE_READ);
  if (!file) return false;
  const size_t size = file.size();
  if (size == 0 || size >= capacity) {
    file.close();
    return false;
  }
  const size_t read = file.read(reinterpret_cast<uint8_t*>(scratch), size);
  file.close();
  if (read != size) {
    mbedtls_platform_zeroize(scratch, capacity);
    return false;
  }
  scratch[size] = '\0';
  const bool parsed = parseWifi(scratch, size, config);
  mbedtls_platform_zeroize(scratch, capacity);
  return parsed;
}

bool writeWifiFile(const char* path, const ConfigStore::WifiConfig& config,
                   char* scratch, size_t capacity) {
  mbedtls_platform_zeroize(scratch, capacity);
  size_t length = 0;
  if (!serializeWifi(config, scratch, capacity, length)) {
    mbedtls_platform_zeroize(scratch, capacity);
    return false;
  }
  File file = SD_MMC.open(path, FILE_WRITE, true);
  if (!file) {
    mbedtls_platform_zeroize(scratch, capacity);
    return false;
  }
  const bool written = file.write(reinterpret_cast<const uint8_t*>(scratch), length) == length;
  file.flush();
  file.close();
  mbedtls_platform_zeroize(scratch, capacity);
  return written;
}

template <typename Record>
bool validGrowthRecord(const Record& record, uint16_t version) {
  return record.magic == kGrowthMagic && record.version == version &&
      record.crc == crc32(reinterpret_cast<const uint8_t*>(&record), offsetof(Record, crc));
}

bool decodeGrowth(const uint8_t* bytes, size_t size, uint32_t meals[ConfigStore::kMaxFish], uint8_t* fishCount, uint8_t* bodies = nullptr, uint8_t* fins = nullptr, uint8_t* species = nullptr) {
  if (bodies) memset(bodies, 255, ConfigStore::kMaxFish);
  if (fins) memset(fins, 255, ConfigStore::kMaxFish);
  if (species) memset(species, 0, ConfigStore::kMaxFish);
  if (size == sizeof(GrowthRecordV3)) {
    GrowthRecordV3 old{}; memcpy(&old, bytes, size);
    if (!validGrowthRecord(old, 3) || old.fishCount < 3 || old.fishCount > ConfigStore::kMaxFish) return false;
    memcpy(meals, old.meals, sizeof(old.meals)); if (fishCount) *fishCount = old.fishCount; return true;
  }
  if (size == sizeof(GrowthRecordV4)) {
    GrowthRecordV4 old{}; memcpy(&old,bytes,size);
    if (!validGrowthRecord(old,4) || old.fishCount > ConfigStore::kMaxFish) return false;
    for(unsigned i=0;i<old.fishCount;++i) if(old.bodies[i]>=6 || old.fins[i]>1) return false;
    memcpy(meals,old.meals,sizeof(old.meals));
    if(bodies) memcpy(bodies,old.bodies,ConfigStore::kMaxFish);
    if(fins) memcpy(fins,old.fins,ConfigStore::kMaxFish);
    if(fishCount) *fishCount=old.fishCount;
    return true; // All legacy occupants remain fish, never re-randomized.
  }
  if (size == sizeof(GrowthRecord)) {
    GrowthRecord record{}; memcpy(&record, bytes, size);
    if (!validGrowthRecord(record, kGrowthVersion) || record.fishCount > ConfigStore::kMaxFish) return false;
    for (unsigned i = 0; i < record.fishCount; ++i) if (record.bodies[i] >= 6 || record.fins[i] > 1 || record.species[i] > 3) return false;
    memcpy(meals, record.meals, sizeof(record.meals));
    if (bodies) memcpy(bodies, record.bodies, ConfigStore::kMaxFish);
    if (fins) memcpy(fins, record.fins, ConfigStore::kMaxFish);
    if (species) memcpy(species, record.species, ConfigStore::kMaxFish);
    if (fishCount) *fishCount = record.fishCount;
    return true;
  }
  // Legacy v1/v2 records may have 3, 6 or 17 slots.
  if (size < 10 || size > 78) return false;
  uint32_t magic = 0, checksum = 0; uint16_t version = 0;
  memcpy(&magic, bytes, 4); memcpy(&version, bytes + 4, 2); memcpy(&checksum, bytes + size - 4, 4);
  if (magic != kGrowthMagic || (version != 1 && version != 2) || checksum != crc32(bytes, size - 4)) return false;
  const size_t width = version == 1 ? 2 : 4;
  const size_t count = (size - 10) / width;
  if ((size - 10) % width || (count != 3 && count != 6 && count != 17)) return false;
  memset(meals, 0, sizeof(uint32_t) * ConfigStore::kMaxFish);
  uint8_t active = 3;
  for (size_t i = 0; i < count; ++i) {
    memcpy(&meals[i], bytes + 6 + i * width, width);
    if (meals[i] && i >= active) active = i + 1;
  }
  if (fishCount) *fishCount = active;
  return true;
}

bool readGrowthFile(const char* path, uint32_t meals[ConfigStore::kMaxFish], uint8_t* fishCount = nullptr, uint8_t* bodies = nullptr, uint8_t* fins = nullptr, uint8_t* species = nullptr) {
  File file = SD_MMC.open(path, FILE_READ);
  if (!file || file.size() > sizeof(GrowthRecord)) return false;
  const size_t size = file.size();
  uint8_t bytes[sizeof(GrowthRecord)] = {};
  const size_t got = file.read(bytes, size); file.close();
  return got == size && decodeGrowth(bytes, size, meals, fishCount, bodies, fins, species);
}

}  // namespace

bool ConfigStore::begin(bool sdReady) {
  sdReady_ = sdReady;
  nvsReady_ = nvs_.begin("aquarium", false);
  if (!sdReady_ && !nvsReady_) return false;
  lock_ = xSemaphoreCreateMutex();
  queue_ = xQueueCreate(1, sizeof(Command));
  if (!lock_ || !queue_) {
    if (queue_) vQueueDelete(queue_);
    if (lock_) vSemaphoreDelete(lock_);
    queue_ = nullptr;
    lock_ = nullptr;
    Serial.println("[storage] synchronization create failed");
    return false;
  }
  const BaseType_t created = xTaskCreatePinnedToCore(
      taskEntry, "storage", 16384, this, 1, &task_, 0);
  if (created != pdPASS) {
    task_ = nullptr;
    vQueueDelete(queue_);
    vSemaphoreDelete(lock_);
    queue_ = nullptr;
    lock_ = nullptr;
    Serial.println("[storage] worker create failed");
    return false;
  }
  return true;
}

bool ConfigStore::loadWifi(WifiConfig& config) {
  if (!sdReady_) {
    const size_t length = nvs_.getBytesLength("wifi_v1");
    if (!nvsReady_ || !length || length >= sizeof(wifiJsonScratch_)) return false;
    const size_t got = nvs_.getBytes("wifi_v1", wifiJsonScratch_, length);
    wifiJsonScratch_[length] = '\0';
    const bool ok = got == length && parseWifi(wifiJsonScratch_, length, config);
    mbedtls_platform_zeroize(wifiJsonScratch_, sizeof(wifiJsonScratch_));
    return ok;
  }
  WifiConfig loaded;
  if (readWifiFile(kWifiPath, loaded, wifiJsonScratch_, sizeof(wifiJsonScratch_))) {
    config = loaded;
    mbedtls_platform_zeroize(&loaded, sizeof(loaded));
    return true;
  }
  const char* recovery = nullptr;
  if (readWifiFile(kWifiTempPath, loaded, wifiJsonScratch_, sizeof(wifiJsonScratch_))) recovery = kWifiTempPath;
  else if (readWifiFile(kWifiBackupPath, loaded, wifiJsonScratch_, sizeof(wifiJsonScratch_))) recovery = kWifiBackupPath;
  if (!recovery) return false;

  if (SD_MMC.exists(kWifiPath)) {
    // recovery may itself be wifi.bak: never delete/overwrite that verified source.
    SD_MMC.remove(kWifiPath);
  }
  if (!SD_MMC.rename(recovery, kWifiPath) || !readWifiFile(kWifiPath, config, wifiJsonScratch_, sizeof(wifiJsonScratch_))) {
    config = loaded;
  }
  mbedtls_platform_zeroize(&loaded, sizeof(loaded));
  Serial.println("[storage] recovered wifi configuration");
  return true;
}

bool ConfigStore::loadSettings(Settings& settings) {
  settings = {};
  if (!sdReady_) {
    const size_t length = nvs_.getBytesLength("settings_v4");
    if (!nvsReady_ || !length || length >= sizeof(wifiJsonScratch_)) return false;
    if (nvs_.getBytes("settings_v4", wifiJsonScratch_, length) != length) return false;
    wifiJsonScratch_[length] = '\0';
    if (!parseSettings(wifiJsonScratch_, length, settings)) return false;
    LockGuard guard(lock_);
    if (guard.locked()) savedSettings_ = settings;
    return true;
  }
  if (readSettingsFile(kSettingsPath, settings, wifiJsonScratch_, sizeof(wifiJsonScratch_))) {
    LockGuard guard(lock_); if (guard.locked()) savedSettings_ = settings;
    return true;
  }
  const char* recovery = readSettingsFile(kSettingsTempPath, settings, wifiJsonScratch_, sizeof(wifiJsonScratch_)) ? kSettingsTempPath :
      readSettingsFile(kSettingsBackupPath, settings, wifiJsonScratch_, sizeof(wifiJsonScratch_)) ? kSettingsBackupPath : nullptr;
  if (!recovery) return false;
  if (SD_MMC.exists(kSettingsPath)) SD_MMC.remove(kSettingsPath);
  if (!SD_MMC.rename(recovery, kSettingsPath)) return false;
  LockGuard guard(lock_); if (guard.locked()) savedSettings_ = settings;
  return true;
}

bool ConfigStore::queueSettings(const Settings& settings, uint32_t requestId) {
  if (!storageReady()) return false;
  {
    LockGuard guard(lock_);
    if (!guard.locked() || settingsBusy_ || settings.generation != savedSettings_.generation) return false;
    settingsBusy_ = true;
    settingsSaveStatus_.requestId = requestId;
    settingsSaveStatus_.state = SaveState::Pending;
    settingsSaveStatus_.error = SaveError::None;
  }
  Command command; command.type = CommandType::SaveSettings; command.settings = settings;
  command.settings.generation = requestId; command.requestId = requestId;
  if (xQueueSend(queue_, &command, 0) == pdTRUE) return true;
  LockGuard guard(lock_);
  if (guard.locked()) {
    settingsBusy_ = false;
    settingsSaveStatus_.state = SaveState::Failed;
    settingsSaveStatus_.error = SaveError::Busy;
  }
  return false;
}

ConfigStore::Settings ConfigStore::settingsSnapshot() const {
  LockGuard guard(lock_);
  return savedSettings_;
}

ConfigStore::SaveStatus ConfigStore::settingsStatus() const {
  SaveStatus status;
  if (!lock_) return status;
  LockGuard guard(lock_);
  if (guard.locked()) status = settingsSaveStatus_;
  return status;
}

bool ConfigStore::consumeSavedSettings(Settings& settings, uint32_t& requestId) {
  LockGuard guard(lock_);
  if (!guard.locked() || !savedSettingsRequestId_ ||
      savedSettingsRequestId_ == consumedSettingsRequestId_) return false;
  settings = savedSettings_; requestId = savedSettingsRequestId_;
  consumedSettingsRequestId_ = requestId; return true;
}

bool ConfigStore::queueWifi(const WifiConfig& config, uint32_t requestId) {
  if (!storageReady() || !validWifiConfig(config)) return false;
  {
    LockGuard guard(lock_);
    if (!guard.locked() || provisionBusy_) return false;
    provisionBusy_ = true;
    saveStatus_.requestId = requestId; saveStatus_.state = SaveState::Pending; saveStatus_.error = SaveError::None;
  }
  Command command;
  command.type = CommandType::SaveWifi;
  command.wifi = config;
  command.wifi.generation = requestId;
  command.requestId = requestId;
  const bool queued = xQueueSend(queue_, &command, 0) == pdTRUE;
  mbedtls_platform_zeroize(&command, sizeof(command));
  if (!queued) {
    LockGuard guard(lock_);
    provisionBusy_ = false;
    saveStatus_.requestId = requestId; saveStatus_.state = SaveState::Failed; saveStatus_.error = SaveError::Busy;
  }
  return queued;
}

bool ConfigStore::queueProvision(const ProvisionRequest& request) {
  if (!storageReady() || !queue_) return false;
  {
    LockGuard guard(lock_);
    if (!guard.locked() || provisionBusy_) return false;
    provisionBusy_ = true;
    saveStatus_.requestId = request.requestId;
    saveStatus_.state = SaveState::Pending;
    saveStatus_.error = SaveError::None;
  }

  Command command;
  command.type = CommandType::Provision;
  command.provision = request;
  const bool queued = xQueueSend(queue_, &command, 0) == pdTRUE;
  mbedtls_platform_zeroize(&command, sizeof(command));
  if (queued) return true;

  LockGuard guard(lock_);
  if (guard.locked()) {
    provisionBusy_ = false;
    saveStatus_.state = SaveState::Failed;
    saveStatus_.error = SaveError::Busy;
  }
  return false;
}

ConfigStore::SaveStatus ConfigStore::provisionStatus() const {
  SaveStatus status;
  if (!lock_) return status;
  LockGuard guard(lock_);
  if (guard.locked()) status = saveStatus_;
  return status;
}

bool ConfigStore::consumeSavedWifi(WifiConfig& config, uint32_t& requestId) {
  LockGuard guard(lock_);
  if (!guard.locked() || savedWifiRequestId_ == 0 ||
      savedWifiRequestId_ == consumedWifiRequestId_) return false;
  config = savedWifi_;
  requestId = savedWifiRequestId_;
  consumedWifiRequestId_ = savedWifiRequestId_;
  mbedtls_platform_zeroize(&savedWifi_, sizeof(savedWifi_));
  return true;
}

void ConfigStore::loadGrowth(uint32_t meals[kMaxFish], uint8_t* fishCount, uint8_t* bodies, uint8_t* fins, uint8_t* species) {
  if (bodies) memset(bodies, 255, kMaxFish);
  if (fins) memset(fins, 255, kMaxFish);
  if (species) memset(species, 0, kMaxFish);
  if (fishCount) *fishCount = 3;
  memset(meals, 0, sizeof(uint32_t) * kMaxFish);
  if (!sdReady_) {
    uint8_t bytes[sizeof(GrowthRecord)] = {};
    // Newest valid snapshot wins. A damaged newer key can recover an older valid record.
    for (const char* key : {"growth_v5", "growth_v4", "growth_v3", "growth_v2"}) {
      const size_t size=nvs_.getBytesLength(key);
      if(nvsReady_ && size && size<=sizeof(bytes) && nvs_.getBytes(key,bytes,size)==size &&
         decodeGrowth(bytes,size,meals,fishCount,bodies,fins,species)) return;
    }
    // Import the previous unversioned NVS counts (3, 6 or 17 fish).
    const size_t oldSize = nvs_.getBytesLength("growth");
    if (nvsReady_ && (oldSize == 12 || oldSize == 24 || oldSize == sizeof(uint32_t) * kMaxFish)) {
      nvs_.getBytes("growth", meals, oldSize);
      if (fishCount) for (int i = 3; i < kMaxFish; ++i) if (meals[i]) *fishCount = i + 1;
    }
    return;
  }
  if (readGrowthFile(kGrowthPath, meals, fishCount, bodies, fins, species)) return;
  const char* recovery = readGrowthFile(kGrowthTempPath, meals, fishCount, bodies, fins, species) ? kGrowthTempPath :
      readGrowthFile(kGrowthBackupPath, meals, fishCount, bodies, fins, species) ? kGrowthBackupPath : nullptr;
  if (!recovery) return;
  const bool fromBackup = strcmp(recovery, kGrowthBackupPath) == 0;
  if (fromBackup) {
    if (SD_MMC.exists(kGrowthPath)) SD_MMC.remove(kGrowthPath);
  } else if (SD_MMC.exists(kGrowthPath)) {
    if (SD_MMC.exists(kGrowthBackupPath)) SD_MMC.remove(kGrowthBackupPath);
    if (!SD_MMC.rename(kGrowthPath, kGrowthBackupPath)) return;
  }
  if (!SD_MMC.rename(recovery, kGrowthPath)) return;
  uint32_t verified[kMaxFish] = {};
  if (!readGrowthFile(kGrowthPath, verified) || memcmp(verified, meals, sizeof(verified)) != 0) return;
  Serial.println("[growth] recovered persisted meals");
}

void ConfigStore::markGrowthDirty(const uint32_t meals[kMaxFish], uint32_t nowMs, uint8_t fishCount, const uint8_t* bodies, const uint8_t* fins, bool immediate, const uint8_t* species) {
  if (!storageReady()) return;
  LockGuard guard(lock_);
  if (!guard.locked()) return;
  if (growthPending_.generation == growthSavedGeneration_) growthFirstDirtyMs_ = nowMs;
  memcpy(growthPending_.meals, meals, sizeof(growthPending_.meals));
  growthPending_.fishCount = fishCount;
  for (int i = 0; i < kMaxFish; ++i) { growthPending_.bodies[i] = bodies ? bodies[i] : i % 6; growthPending_.fins[i] = fins ? fins[i] : 0; growthPending_.species[i] = species ? species[i] : 0; }
  growthPending_.immediate = growthPending_.immediate || immediate;
  growthPending_.dirtyAtMs = nowMs;
  growthPending_.generation = ++growthGeneration_;
}

bool ConfigStore::growthPending() const {
  LockGuard guard(lock_);
  return !guard.locked() || growthPending_.generation != growthSavedGeneration_;
}

bool ConfigStore::consumeGrowthSaved() {
  LockGuard guard(lock_);
  if (!guard.locked() || growthSavedGeneration_ == 0 ||
      growthSavedGeneration_ == growthReportedGeneration_) return false;
  growthReportedGeneration_ = growthSavedGeneration_;
  return true;
}

void ConfigStore::taskEntry(void* context) {
  static_cast<ConfigStore*>(context)->taskLoop();
}

void ConfigStore::taskLoop() {
  while (true) {
    Command command;
    if (xQueueReceive(queue_, &command, pdMS_TO_TICKS(100)) == pdTRUE) {
      if (command.type == CommandType::Provision) processProvision(command.provision);
      else if (command.type == CommandType::SaveWifi) {
        setSaveStatus(command.requestId, SaveState::Saving, SaveError::None);
        const bool saved = saveWifi(command.wifi);
        LockGuard guard(lock_);
        if (guard.locked()) {
          if (saved) { savedWifi_ = command.wifi; savedWifiRequestId_ = command.requestId; }
          saveStatus_.requestId = command.requestId;
          saveStatus_.state = saved ? SaveState::Saved : SaveState::Failed;
          saveStatus_.error = saved ? SaveError::None : SaveError::WriteFailed;
          provisionBusy_ = false;
        }
      }
      else if (command.type == CommandType::SaveSettings) {
        {
          LockGuard guard(lock_);
          if (guard.locked()) settingsSaveStatus_.state = SaveState::Saving;
        }
        const uint32_t startedMs = millis();
        const bool saved = saveSettingsFile(command.settings);
        Serial.printf("[settings] save request=%lu ok=%d ms=%lu heap=%u stack_free=%u\n",
                      static_cast<unsigned long>(command.requestId), saved,
                      static_cast<unsigned long>(millis() - startedMs), ESP.getFreeHeap(),
                      static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
        LockGuard guard(lock_);
        if (guard.locked()) {
          if (saved) {
            savedSettings_ = command.settings;
            savedSettingsRequestId_ = command.requestId;
            settingsSaveStatus_.state = SaveState::Saved;
            settingsSaveStatus_.error = SaveError::None;
          } else {
            settingsSaveStatus_.state = SaveState::Failed;
            settingsSaveStatus_.error = SaveError::WriteFailed;
          }
          settingsBusy_ = false;
        }
      }
      mbedtls_platform_zeroize(&command, sizeof(command));
    }

    GrowthPending pending;
    bool shouldSave = false;
    {
      LockGuard guard(lock_);
      if (guard.locked() && growthPending_.generation != 0 &&
          growthPending_.generation != growthSavedGeneration_ &&
          (!growthRetryAtMs_ || static_cast<int32_t>(millis() - growthRetryAtMs_) >= 0) &&
          (growthPending_.immediate || millis() - growthPending_.dirtyAtMs >= kGrowthCommitDelayMs ||
           millis() - growthFirstDirtyMs_ >= 30000)) {
        pending = growthPending_;
        shouldSave = true;
      }
    }
    if (shouldSave) {
      const bool saved = saveGrowth(pending.meals, pending.fishCount, pending.bodies, pending.fins, pending.species);
      growthRetryAtMs_ = saved ? 0 : millis() + 5000;
      if (!saved) continue;
      LockGuard guard(lock_);
      if (guard.locked() && pending.generation > growthSavedGeneration_) {
        growthSavedGeneration_ = pending.generation;
        if (growthPending_.generation == pending.generation) growthPending_.immediate = false;
        if (growthPending_.generation != pending.generation) growthFirstDirtyMs_ = millis();
      }
    }
  }
}

void ConfigStore::processProvision(ProvisionRequest& request) {
  // LAN-open mode. Preserve legacy fields/CRC for disk compatibility only.
  // No management password or password derivation is used by this firmware.
  WifiConfig config;
  config.generation = request.requestId;
  strncpy(config.ssid, request.ssid, sizeof(config.ssid) - 1);
  strncpy(config.wifiPassword, request.wifiPassword, sizeof(config.wifiPassword) - 1);
  strncpy(config.deviceName, request.deviceName, sizeof(config.deviceName) - 1);
  config.kdfIterations = 0;
  setSaveStatus(request.requestId, SaveState::Saving, SaveError::None);
  if (!saveWifi(config)) {
    mbedtls_platform_zeroize(request.wifiPassword, sizeof(request.wifiPassword));
    setSaveStatus(request.requestId, SaveState::Failed, SaveError::WriteFailed);
    {
      LockGuard guard(lock_);
      if (guard.locked()) provisionBusy_ = false;
    }
    mbedtls_platform_zeroize(&config, sizeof(config));
    return;
  }

  {
    LockGuard guard(lock_);
    if (guard.locked()) {
      savedWifi_ = config;
      savedWifiRequestId_ = request.requestId;
      saveStatus_.requestId = request.requestId;
      saveStatus_.state = SaveState::Saved;
      saveStatus_.error = SaveError::None;
      provisionBusy_ = false;
    }
  }
  mbedtls_platform_zeroize(request.wifiPassword, sizeof(request.wifiPassword));
  Serial.printf("[storage] wifi configuration saved stack_free=%u\n",
                static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
  mbedtls_platform_zeroize(&config, sizeof(config));
}

bool ConfigStore::saveSettingsFile(const Settings& settings) {
  if (!sdReady_) {
    size_t length = 0;
    if (!nvsReady_ || !serializeSettings(settings, wifiJsonScratch_, sizeof(wifiJsonScratch_), length)) return false;
    if (nvs_.putBytes("settings_v4", wifiJsonScratch_, length) != length) return false;
    // Exact read-back avoids a second cJSON tree while the fish keep rendering.
    return nvs_.getBytesLength("settings_v4") == length &&
        nvs_.getBytes("settings_v4", verifyJsonScratch_, length) == length &&
        memcmp(wifiJsonScratch_, verifyJsonScratch_, length) == 0;
  }
  SD_MMC.mkdir(kDirectory);
  if (SD_MMC.exists(kSettingsTempPath)) SD_MMC.remove(kSettingsTempPath);
  if (!writeSettingsFile(kSettingsTempPath, settings, wifiJsonScratch_, sizeof(wifiJsonScratch_))) return false;
  Settings verified;
  if (!readSettingsFile(kSettingsTempPath, verified, wifiJsonScratch_, sizeof(wifiJsonScratch_)) ||
      verified.generation != settings.generation) return false;
  if (SD_MMC.exists(kSettingsBackupPath)) SD_MMC.remove(kSettingsBackupPath);
  const bool hadFinal = SD_MMC.exists(kSettingsPath);
  if (hadFinal && !SD_MMC.rename(kSettingsPath, kSettingsBackupPath)) return false;
  if (!SD_MMC.rename(kSettingsTempPath, kSettingsPath)) {
    if (hadFinal) SD_MMC.rename(kSettingsBackupPath, kSettingsPath);
    return false;
  }
  return readSettingsFile(kSettingsPath, verified, wifiJsonScratch_, sizeof(wifiJsonScratch_)) &&
      verified.generation == settings.generation;
}

bool ConfigStore::saveWifi(const WifiConfig& config) {
  if (!validWifiConfig(config)) return false;
  if (!sdReady_) {
    size_t length = 0;
    bool ok = nvsReady_ && serializeWifi(config, wifiJsonScratch_, sizeof(wifiJsonScratch_), length);
    if (ok) ok = nvs_.putBytes("wifi_v1", wifiJsonScratch_, length) == length;
    if (ok) ok = nvs_.getBytesLength("wifi_v1") == length &&
        nvs_.getBytes("wifi_v1", verifyJsonScratch_, length) == length &&
        memcmp(wifiJsonScratch_, verifyJsonScratch_, length) == 0;
    mbedtls_platform_zeroize(verifyJsonScratch_, sizeof(verifyJsonScratch_));
    mbedtls_platform_zeroize(wifiJsonScratch_, sizeof(wifiJsonScratch_));
    return ok;
  }
  Serial.printf("[storage] save begin stack_free=%u heap=%u largest=%u integrity=%d\n",
                static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
                heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                heap_caps_check_integrity_all(false));
  SD_MMC.mkdir(kDirectory);
  if (SD_MMC.exists(kWifiTempPath) && !SD_MMC.remove(kWifiTempPath)) return false;
  if (!writeWifiFile(kWifiTempPath, config, wifiJsonScratch_, sizeof(wifiJsonScratch_))) return false;
  Serial.printf("[storage] temp written stack_free=%u heap=%u integrity=%d\n",
                static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
                heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                heap_caps_check_integrity_all(false));
  WifiConfig verified;
  if (!readWifiFile(kWifiTempPath, verified, wifiJsonScratch_, sizeof(wifiJsonScratch_)) || verified.generation != config.generation) {
    mbedtls_platform_zeroize(&verified, sizeof(verified));
    SD_MMC.remove(kWifiTempPath);
    return false;
  }
  mbedtls_platform_zeroize(&verified, sizeof(verified));
  Serial.printf("[storage] temp verified stack_free=%u heap=%u integrity=%d\n",
                static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
                heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                heap_caps_check_integrity_all(false));

  if (SD_MMC.exists(kWifiBackupPath) && !SD_MMC.remove(kWifiBackupPath)) return false;
  const bool hadFinal = SD_MMC.exists(kWifiPath);
  if (hadFinal && !SD_MMC.rename(kWifiPath, kWifiBackupPath)) return false;
  if (!SD_MMC.rename(kWifiTempPath, kWifiPath)) {
    if (hadFinal) SD_MMC.rename(kWifiBackupPath, kWifiPath);
    return false;
  }
  WifiConfig committed;
  if (!readWifiFile(kWifiPath, committed, wifiJsonScratch_, sizeof(wifiJsonScratch_)) || committed.generation != config.generation) {
    mbedtls_platform_zeroize(&committed, sizeof(committed));
    SD_MMC.remove(kWifiPath);
    if (hadFinal) SD_MMC.rename(kWifiBackupPath, kWifiPath);
    return false;
  }
  mbedtls_platform_zeroize(&committed, sizeof(committed));
  Serial.printf("[storage] final verified stack_free=%u heap=%u integrity=%d\n",
                static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
                heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                heap_caps_check_integrity_all(false));
  return true;
}

bool ConfigStore::saveGrowth(const uint32_t meals[kMaxFish], uint8_t fishCount, const uint8_t* bodies, const uint8_t* fins, const uint8_t* species) {
  if (fishCount > kMaxFish) return false;
  GrowthRecord record{};
  record.magic = kGrowthMagic; record.version = kGrowthVersion; record.fishCount = fishCount;
  memcpy(record.meals, meals, sizeof(record.meals));
  memcpy(record.bodies, bodies, sizeof(record.bodies)); memcpy(record.fins, fins, sizeof(record.fins));
  memcpy(record.species, species, sizeof(record.species));
  for(unsigned i=0;i<fishCount;++i) if(record.bodies[i]>=6 || record.fins[i]>1 || record.species[i]>3) return false;
  record.crc = crc32(reinterpret_cast<const uint8_t*>(&record), offsetof(GrowthRecord, crc));
  if (!sdReady_) {
    if (!nvsReady_ || nvs_.putBytes("growth_v5", &record, sizeof(record)) != sizeof(record)) return false;
    GrowthRecord verified{};
    return nvs_.getBytes("growth_v5", &verified, sizeof(verified)) == sizeof(verified) && memcmp(&record, &verified, sizeof(record)) == 0;
  }
  auto verify = [&](const char* path) {
    File file = SD_MMC.open(path, FILE_READ); GrowthRecord got{};
    return file && file.size() == sizeof(got) && file.read(reinterpret_cast<uint8_t*>(&got), sizeof(got)) == sizeof(got) && memcmp(&got, &record, sizeof(got)) == 0;
  };
  SD_MMC.mkdir(kDirectory);
  if (SD_MMC.exists(kGrowthTempPath) && !SD_MMC.remove(kGrowthTempPath)) return false;
  File file = SD_MMC.open(kGrowthTempPath, FILE_WRITE, true);
  if (!file) return false;
  const bool written = file.write(reinterpret_cast<const uint8_t*>(&record), sizeof(record)) == sizeof(record);
  file.flush(); file.close();
  if (!written || !verify(kGrowthTempPath)) return false;
  if (SD_MMC.exists(kGrowthBackupPath) && !SD_MMC.remove(kGrowthBackupPath)) return false;
  const bool hadFinal = SD_MMC.exists(kGrowthPath);
  if (hadFinal && !SD_MMC.rename(kGrowthPath, kGrowthBackupPath)) return false;
  if (!SD_MMC.rename(kGrowthTempPath, kGrowthPath)) {
    if (hadFinal) SD_MMC.rename(kGrowthBackupPath, kGrowthPath);
    return false;
  }
  if (!verify(kGrowthPath)) {
    SD_MMC.remove(kGrowthPath); if (hadFinal) SD_MMC.rename(kGrowthBackupPath, kGrowthPath); return false;
  }
  return true;
}

void ConfigStore::setSaveStatus(uint32_t requestId, SaveState state, SaveError error) {
  LockGuard guard(lock_);
  if (!guard.locked()) return;
  saveStatus_.requestId = requestId;
  saveStatus_.state = state;
  saveStatus_.error = error;
}
