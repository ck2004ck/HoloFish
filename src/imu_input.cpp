#include "imu_input.h"

#include <Wire.h>
#include <math.h>

namespace {
constexpr int kSda = 4;
constexpr int kScl = 5;
constexpr uint8_t kAddresses[] = {0x6b, 0x6a};
constexpr uint8_t kWhoAmI = 0x00;
constexpr uint8_t kRevision = 0x01;
constexpr uint8_t kCtrl1 = 0x02;
constexpr uint8_t kCtrl2 = 0x03;
constexpr uint8_t kCtrl3 = 0x04;
constexpr uint8_t kCtrl7 = 0x08;
constexpr uint8_t kData = 0x35;
constexpr uint8_t kStatus0 = 0x2e;
constexpr uint8_t kTimestamp = 0x30;
}

bool ImuInput::begin() {
  queue_ = xQueueCreateStatic(1, sizeof(ImuSnapshot), queueStorage_, &queueControl_);
  if (!queue_) return false;
  Wire.begin(kSda, kScl, 400000);
  Wire.setTimeOut(20);
  const BaseType_t created = xTaskCreatePinnedToCore(taskEntry, "imu", 4096, this, 2, &task_, 0);
  return created == pdPASS;
}

bool ImuInput::read(ImuSnapshot& snapshot) const {
  return queue_ && xQueuePeek(queue_, &snapshot, 0) == pdTRUE;
}

bool ImuInput::readReg(uint8_t reg, uint8_t& value) {
  Wire.beginTransmission(address_);
  Wire.write(reg);
  if (Wire.endTransmission(true) != 0) return false;
  if (Wire.requestFrom(address_, static_cast<uint8_t>(1)) != 1 || !Wire.available()) return false;
  value = Wire.read();
  return true;
}

bool ImuInput::writeReg(uint8_t reg, uint8_t value) {
  Wire.beginTransmission(address_);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission(true) == 0;
}

bool ImuInput::initialize() {
  for (uint8_t address : kAddresses) {
    address_ = address;
    uint8_t who = 0;
    if (readReg(kWhoAmI, who) && who == 0x05) break;
    address_ = 0;
  }
  if (!address_) return false;
  if (!readReg(kRevision, revision_) || !writeReg(0x60, 0xb0)) return false;
  vTaskDelay(pdMS_TO_TICKS(20));
  if (!writeReg(kCtrl1, 0x40) ||
      !writeReg(kCtrl7, 0x00)) return false;
  vTaskDelay(pdMS_TO_TICKS(2));
  if (!writeReg(kCtrl2, 0x23) || !writeReg(kCtrl3, 0x43) || !writeReg(0x06, 0x00) ||
      !writeReg(kCtrl7, 0x03)) return false;
  vTaskDelay(pdMS_TO_TICKS(160));
  uint8_t ctrl1 = 0, ctrl2 = 0, ctrl3 = 0, ctrl7 = 0;
  return readReg(kCtrl1, ctrl1) && readReg(kCtrl2, ctrl2) &&
      readReg(kCtrl3, ctrl3) && readReg(kCtrl7, ctrl7) &&
      ctrl1 == 0x40 && ctrl2 == 0x23 && ctrl3 == 0x43 && ctrl7 == 0x03;
}

bool ImuInput::readSample(ImuSnapshot& snapshot) {
  uint8_t data[12];
  Wire.beginTransmission(address_);
  Wire.write(kData);
  if (Wire.endTransmission(false) != 0 ||
      Wire.requestFrom(address_, static_cast<uint8_t>(12), static_cast<uint8_t>(true)) != 12) return false;
  for (int index = 0; index < 12; ++index) {
    if (!Wire.available()) return false;
    data[index] = Wire.read();
  }
  auto signedWord = [&](int offset) {
    return static_cast<int16_t>(data[offset] | (data[offset + 1] << 8));
  };
  const float rawAx = signedWord(0) / 4096.0f;
  const float rawAy = signedWord(2) / 4096.0f;
  const float rawAz = signedWord(4) / 4096.0f;
  snapshot.ax = rawAy;
  snapshot.ay = rawAx;
  snapshot.az = -rawAz;
  snapshot.gx = signedWord(8) / 64.0f;
  snapshot.gy = signedWord(6) / 64.0f;
  snapshot.gz = -signedWord(10) / 64.0f;
  snapshot.sampledAtMs = millis();
  snapshot.address = address_;
  snapshot.revision = revision_;
  snapshot.ready = true;
  return true;
}

void ImuInput::taskEntry(void* context) {
  static_cast<ImuInput*>(context)->taskLoop();
}

void ImuInput::taskLoop() {
  ImuSnapshot snapshot;
  float gravityX = 0, gravityY = 0, gravityZ = -1;
  float previousLinear = 0;
  int reversals = 0;
  uint32_t lastReversalMs = 0;
  uint32_t lastShakeMs = 0;
  uint32_t retryAtMs = 0;
  while (true) {
    const uint32_t now = millis();
    if (!snapshot.ready && static_cast<int32_t>(now - retryAtMs) >= 0) {
      snapshot.ready = initialize();
      if (!snapshot.ready) retryAtMs = now + 5000;
      else Serial.printf("[imu] ready addr=0x%02x rev=0x%02x SDA4 SCL5 400kHz\n", address_, revision_);
    }
    ImuSnapshot sample = snapshot;
    if (snapshot.ready && readSample(sample)) {
      gravityX += 0.025f * (sample.ax - gravityX);
      gravityY += 0.025f * (sample.ay - gravityY);
      gravityZ += 0.025f * (sample.az - gravityZ);
      const float lx = sample.ax - gravityX;
      const float ly = sample.ay - gravityY;
      const float lz = sample.az - gravityZ;
      const float magnitude = sqrtf(lx * lx + ly * ly + lz * lz);
      const float signedImpulse = fabsf(ly) > fabsf(lx) ? ly : lx;
      if (magnitude > 0.42f && signedImpulse * previousLinear < 0 && now - lastReversalMs >= 35) {
        ++reversals;
        lastReversalMs = now;
      }
      if (now - lastReversalMs > 280) reversals = 0;
      if (reversals >= 2 && now - lastShakeMs >= 700) {
        sample.gesture = 1;
        ++sample.gestureCount;
        lastShakeMs = now;
        reversals = 0;
      } else sample.gesture = 0;
      previousLinear = signedImpulse;
      snapshot.ax = sample.ax;
      snapshot.ay = sample.ay;
      snapshot.az = sample.az;
      snapshot.gx = sample.gx;
      snapshot.gy = sample.gy;
      snapshot.gz = sample.gz;
      snapshot.sampledAtMs = sample.sampledAtMs;
      snapshot.address = sample.address;
      snapshot.revision = sample.revision;
      snapshot.ready = true;
      snapshot.gesture = sample.gesture;
      snapshot.gestureCount = sample.gestureCount;
      xQueueOverwrite(queue_, &snapshot);
    } else if (snapshot.ready) {
      ++snapshot.errorCount;
      if (now - snapshot.sampledAtMs > 250) {
        snapshot.ready = false;
        address_ = 0;
        retryAtMs = now + 5000;
        xQueueOverwrite(queue_, &snapshot);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
