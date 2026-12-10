#include "snap_input.h"

#include <driver/i2s.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace {
constexpr i2s_port_t kPort = I2S_NUM_1;
constexpr int kBclk = 3;
constexpr int kWs = 1;
constexpr int kDin = 2;
constexpr int kSampleRate = 22050;
constexpr int kSamples = 256;
constexpr int kSubframeSamples = 64;
constexpr int kPeakHistory = 96;
constexpr uint32_t kCalibrationMs = 1500;
constexpr uint32_t kHealthyWindowMs = 500;
constexpr uint32_t kSequenceMinGapMs = 100;
constexpr uint32_t kSequenceMaxGapMs = 650;
constexpr uint32_t kSequenceSettleMs = 700;
constexpr uint32_t kLoudCooldownMs = 2000;
constexpr float kMinimumNoise = 200.0f;
constexpr float kClipLevel = 8323072.0f;  // About 99.2% of signed 24-bit full scale.

int32_t samples[kSamples];

float maximum(float a, float b) {
  return a > b ? a : b;
}

float minimum(float a, float b) {
  return a < b ? a : b;
}

uint16_t normalized(float value) {
  if (!(value > 0.0f)) return 0;
  if (value >= 1000.0f) return 1000;
  return static_cast<uint16_t>(value + 0.5f);
}

void increment(uint32_t& value) {
  if (value != UINT32_MAX) ++value;
}

MicTuning sanitizeTuning(const MicTuning& requested) {
  MicTuning tuning = requested;
  if (tuning.minimumThreshold < 100) tuning.minimumThreshold = 100;
  if (tuning.minimumThreshold > 2000000UL) tuning.minimumThreshold = 2000000UL;
  if (tuning.noiseMultiplierTenths < 10) tuning.noiseMultiplierTenths = 10;
  if (tuning.noiseMultiplierTenths > 300) tuning.noiseMultiplierTenths = 300;
  if (tuning.crestRatioTenths < 10) tuning.crestRatioTenths = 10;
  if (tuning.crestRatioTenths > 100) tuning.crestRatioTenths = 100;
  if (tuning.transientCooldownMs < 100) tuning.transientCooldownMs = 100;
  if (tuning.transientCooldownMs > 5000) tuning.transientCooldownMs = 5000;
  if (tuning.loudSensitivityTenths < 11) tuning.loudSensitivityTenths = 11;
  if (tuning.loudSensitivityTenths > 100) tuning.loudSensitivityTenths = 100;
  if (tuning.beatSensitivityTenths < 11) tuning.beatSensitivityTenths = 11;
  if (tuning.beatSensitivityTenths > 40) tuning.beatSensitivityTenths = 40;
  return tuning;
}

uint32_t elapsed(uint32_t now, uint32_t then) {
  return now - then;
}
}  // namespace

bool SnapInput::begin() {
  if (task_ != nullptr) return true;

  tuningQueue_ = xQueueCreateStatic(1, sizeof(MicTuning), tuningQueueBuffer_,
                                    &tuningQueueStorage_);
  metricsQueue_ = xQueueCreateStatic(1, sizeof(MicMetrics), metricsQueueBuffer_,
                                     &metricsQueueStorage_);
  if (tuningQueue_ == nullptr || metricsQueue_ == nullptr) {
    Serial.println("[mic] static queue create failed");
    tuningQueue_ = nullptr;
    metricsQueue_ = nullptr;
    return false;
  }

  requestedTuning_ = sanitizeTuning(requestedTuning_);
  xQueueOverwrite(tuningQueue_, &requestedTuning_);
  MicMetrics initialMetrics;
  xQueueOverwrite(metricsQueue_, &initialMetrics);

  i2s_config_t config{};
  config.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_RX);
  config.sample_rate = kSampleRate;
  config.bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT;
  config.channel_format = I2S_CHANNEL_FMT_ONLY_LEFT;
  config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  config.intr_alloc_flags = 2;
  config.dma_buf_count = 8;
  config.dma_buf_len = 128;
  config.use_apll = false;
  config.tx_desc_auto_clear = false;
  config.fixed_mclk = 0;

  i2s_pin_config_t pins{};
  pins.mck_io_num = I2S_PIN_NO_CHANGE;
  pins.bck_io_num = kBclk;
  pins.ws_io_num = kWs;
  pins.data_out_num = I2S_PIN_NO_CHANGE;
  pins.data_in_num = kDin;

  const esp_err_t installed = i2s_driver_install(kPort, &config, 0, nullptr);
  if (installed != ESP_OK) {
    Serial.printf("[mic] install failed=%d\n", installed);
    return false;
  }
  const esp_err_t pinned = i2s_set_pin(kPort, &pins);
  if (pinned != ESP_OK) {
    Serial.printf("[mic] pin failed=%d\n", pinned);
    i2s_driver_uninstall(kPort);
    return false;
  }

  task_ = xTaskCreateStaticPinnedToCore(taskEntry, "snap", kTaskStackBytes, this,
                                        1, taskStack_, &taskStorage_, 0);
  if (task_ == nullptr) {
    i2s_driver_uninstall(kPort);
    Serial.println("[mic] static task create failed");
    return false;
  }
  Serial.println("[mic] calibrating I2S1 BCLK3 WS1 DIN2 22050Hz core0");
  return true;
}

bool SnapInput::consumeSnap() {
  MicMetrics metrics;
  if (!readMetrics(metrics)) return false;
  if (metrics.snapCount <= consumedSnapCount_) return false;
  ++consumedSnapCount_;
  return true;
}

bool SnapInput::readMetrics(MicMetrics& metrics) const {
  if (metricsQueue_ == nullptr) return false;
  return xQueuePeek(metricsQueue_, &metrics, 0) == pdTRUE;
}

void SnapInput::setTuning(const MicTuning& tuning) {
  requestedTuning_ = sanitizeTuning(tuning);
  if (tuningQueue_ != nullptr) xQueueOverwrite(tuningQueue_, &requestedTuning_);
}

bool SnapInput::ready() const {
  MicMetrics metrics;
  return readMetrics(metrics) && metrics.ready != 0;
}

void SnapInput::setTelemetry(bool enabled) {
  __atomic_store_n(&telemetry_, enabled ? 1 : 0, __ATOMIC_RELAXED);
}

bool SnapInput::telemetry() const {
  return __atomic_load_n(&telemetry_, __ATOMIC_RELAXED) != 0;
}

void SnapInput::publishMetrics(const MicMetrics& metrics) {
  if (metricsQueue_ != nullptr) xQueueOverwrite(metricsQueue_, &metrics);
}

void SnapInput::taskEntry(void* context) {
  static_cast<SnapInput*>(context)->taskLoop();
}

void SnapInput::taskLoop() {
  MicTuning tuning;
  MicMetrics metrics;

  float dc = 0.0f;
  float noise = 400.0f;
  float fastEnvelope = 0.0f;
  float slowEnvelope = 0.0f;
  float previousSubframeRms = 0.0f;
  float beatEnvelope = 0.0f;
  float calibrationNoise = 0.0f;
  uint32_t calibrationBlocks = 0;
  uint32_t calibrationStartedMs = 0;
  bool calibrationStarted = false;
  uint32_t lastGoodReadMs = 0;
  uint32_t readyAtMs = 0;
  uint32_t lastTelemetryMs = 0;
  uint32_t lastSnapMs = 0;
  uint32_t lastLoudMs = 0;
  uint32_t lastTransientMs = 0;

  bool transientActive = false;
  uint32_t transientStartedMs = 0;
  float transientPeak = 0.0f;
  float transientRms = 0.0f;
  uint16_t transientEnergeticSamples = 0;
  uint8_t transientEnergeticSubframes = 0;

  uint8_t loudFrames = 0;
  bool loudLatched = false;

  uint8_t sequenceCount = 0;
  uint32_t sequenceLastMs = 0;

  uint32_t lastBeatMs = 0;
  uint16_t beatIntervals[6] = {};
  uint8_t beatIntervalCount = 0;
  uint8_t beatIntervalNext = 0;
  float rhythmConfidence = 0.0f;
  uint16_t bpm = 0;

  float peakValues[kPeakHistory] = {};
  uint32_t peakTimes[kPeakHistory] = {};
  uint8_t peakNext = 0;

  while (true) {
    MicTuning queuedTuning;
    if (xQueueReceive(tuningQueue_, &queuedTuning, 0) == pdTRUE) {
      tuning = sanitizeTuning(queuedTuning);
    }

    size_t bytesRead = 0;
    const esp_err_t result = i2s_read(kPort, samples, sizeof(samples), &bytesRead,
                                      pdMS_TO_TICKS(100));
    const uint32_t now = millis();
    metrics.timestampMs = now;

    if (result != ESP_OK) {
      increment(metrics.readErrorCount);
      memset(samples, 0, sizeof(samples));
      metrics.healthy = elapsed(now, lastGoodReadMs) <= kHealthyWindowMs ? 1 : 0;
      publishMetrics(metrics);
      continue;
    }
    if (bytesRead != sizeof(samples)) increment(metrics.shortReadCount);

    int count = static_cast<int>(bytesRead / sizeof(samples[0]));
    if (count > kSamples) count = kSamples;
    const int processCount = count - (count % kSubframeSamples);
    if (processCount < kSubframeSamples) {
      // The I2S block is the only raw-audio storage, including error paths.
      memset(samples, 0, sizeof(samples));
      metrics.healthy = elapsed(now, lastGoodReadMs) <= kHealthyWindowMs ? 1 : 0;
      publishMetrics(metrics);
      continue;
    }
    lastGoodReadMs = now;

    // Clear the unread and incomplete-subframe tail.
    if (processCount < kSamples) {
      memset(samples + processCount, 0,
             (kSamples - processCount) * sizeof(samples[0]));
    }

    float blockSquares = 0.0f;
    float blockPeak = 0.0f;
    for (int i = 0; i < processCount; ++i) {
      const float value = static_cast<float>(samples[i] >> 8);
      dc += 0.0025f * (value - dc);
      const float high = value - dc;
      samples[i] = static_cast<int32_t>(high);
      const float magnitude = fabsf(high);
      blockSquares += high * high;
      if (magnitude > blockPeak) blockPeak = magnitude;
      if (magnitude >= kClipLevel) increment(metrics.clipCount);
    }
    const float blockRms = sqrtf(blockSquares / static_cast<float>(processCount));

    if (!calibrationStarted) {
      calibrationStartedMs = now;
      calibrationStarted = true;
    }
    if (metrics.ready == 0) {
      if (calibrationBlocks == 0) {
        calibrationNoise = blockRms;
      } else {
        const float alpha = blockRms < calibrationNoise ? 0.12f : 0.025f;
        calibrationNoise += alpha * (blockRms - calibrationNoise);
      }
      ++calibrationBlocks;
      noise = maximum(kMinimumNoise, calibrationNoise);
      fastEnvelope = blockRms;
      slowEnvelope = blockRms;
      previousSubframeRms = blockRms;
      if (elapsed(now, calibrationStartedMs) >= kCalibrationMs && calibrationBlocks >= 32) {
        metrics.ready = 1;
        readyAtMs = now;
        Serial.printf("[mic] ready noise=%.0f threshold=%.0f\n", noise,
                      maximum(static_cast<float>(tuning.minimumThreshold),
                              noise * tuning.noiseMultiplierTenths * 0.1f));
      }
    }

    const float threshold = maximum(static_cast<float>(tuning.minimumThreshold),
                                    noise * tuning.noiseMultiplierTenths * 0.1f);
    const float crestRatio = tuning.crestRatioTenths * 0.1f;
    const float loudRatio = tuning.loudSensitivityTenths * 0.1f;
    const float beatRatio = tuning.beatSensitivityTenths * 0.1f;
    const int subframes = processCount / kSubframeSamples;

    if (metrics.ready != 0) {
      for (int frame = 0; frame < subframes; ++frame) {
        float frameSquares = 0.0f;
        float framePeak = 0.0f;
        uint16_t energeticSamples = 0;
        const int first = frame * kSubframeSamples;
        for (int i = first; i < first + kSubframeSamples; ++i) {
          const float magnitude = fabsf(static_cast<float>(samples[i]));
          frameSquares += static_cast<float>(samples[i]) * samples[i];
          if (magnitude > framePeak) framePeak = magnitude;
          if (magnitude > threshold) ++energeticSamples;
        }
        const float frameRms = sqrtf(frameSquares / kSubframeSamples);
        const float previousFast = fastEnvelope;
        const float fastAlpha = frameRms > fastEnvelope ? 0.55f : 0.20f;
        fastEnvelope += fastAlpha * (frameRms - fastEnvelope);
        slowEnvelope += 0.012f * (frameRms - slowEnvelope);

        const bool energetic = energeticSamples >= 2 &&
            framePeak > threshold &&
            framePeak > frameRms * crestRatio;
        const bool sharpRise = frameRms > maximum(previousSubframeRms * 1.30f,
                                                   slowEnvelope * 1.25f) &&
                               fastEnvelope > previousFast * 1.18f;

        if (!transientActive && energetic && sharpRise) {
          transientActive = true;
          transientStartedMs = now;
          transientPeak = framePeak;
          transientRms = frameRms;
          transientEnergeticSamples = energeticSamples;
          transientEnergeticSubframes = 1;
        } else if (transientActive) {
          if (energetic) {
            if (transientEnergeticSubframes != UINT8_MAX) ++transientEnergeticSubframes;
            const uint32_t total = transientEnergeticSamples + energeticSamples;
            transientEnergeticSamples = total > UINT16_MAX ? UINT16_MAX : total;
          }
          if (framePeak > transientPeak) transientPeak = framePeak;
          if (frameRms > transientRms) transientRms = frameRms;

          const bool decayed = frameRms < transientRms * 0.55f &&
                               framePeak < transientPeak * 0.70f;
          const bool expired = elapsed(now, transientStartedMs) > 90;
          if (decayed || expired) {
            const uint32_t refractory = minimum(180.0f,
                maximum(90.0f, tuning.transientCooldownMs * 0.25f));
            const bool qualified = decayed && transientEnergeticSubframes >= 2 &&
                transientEnergeticSamples >= 4 &&
                elapsed(now, lastTransientMs) >= refractory;
            if (qualified) {
              lastTransientMs = now;

              if (sequenceCount == 0) {
                sequenceCount = 1;
                sequenceLastMs = now;
              } else {
                const uint32_t gap = elapsed(now, sequenceLastMs);
                if (gap >= kSequenceMinGapMs && gap <= kSequenceMaxGapMs &&
                    sequenceCount < 3) {
                  ++sequenceCount;
                  sequenceLastMs = now;
                } else {
                  if (sequenceCount >= 2) {
                    increment(metrics.clapCount);
                  } else if (elapsed(now, lastSnapMs) >= tuning.transientCooldownMs) {
                    increment(metrics.snapCount);
                    lastSnapMs = now;
                  }
                  sequenceCount = 1;
                  sequenceLastMs = now;
                }
              }
            }
            transientActive = false;
          }
        }

        const float loudFloor = maximum(maximum(noise * loudRatio,
                                                threshold * 0.45f),
                                        threshold / maximum(1.5f, crestRatio) * 1.15f);
        const bool loudNow = frameRms > loudFloor && fastEnvelope > loudFloor &&
                             fastEnvelope > slowEnvelope * maximum(1.55f, loudRatio * 0.85f);
        if (loudNow) {
          if (loudFrames != UINT8_MAX) ++loudFrames;
          if (!loudLatched && loudFrames >= 4 && elapsed(now, readyAtMs) >= 2000 &&
              elapsed(now, lastLoudMs) >= kLoudCooldownMs) {
            increment(metrics.loudCount);
            lastLoudMs = now;
            loudLatched = true;
          }
        } else {
          loudFrames = 0;
          if (fastEnvelope < loudFloor * 0.72f) loudLatched = false;
        }

        const float beatFloor = maximum(noise * 1.65f, 600.0f);
        const bool beatOnset = fastEnvelope > beatFloor &&
                               fastEnvelope > slowEnvelope * beatRatio &&
                               frameRms > previousSubframeRms * 1.12f &&
                               previousFast <= slowEnvelope * beatRatio;
        if (beatOnset && elapsed(now, lastBeatMs) >= 250) {
          if (lastBeatMs != 0) {
            const uint32_t interval = elapsed(now, lastBeatMs);
            if (interval <= 1500) {
              beatIntervals[beatIntervalNext] = static_cast<uint16_t>(interval);
              beatIntervalNext = (beatIntervalNext + 1) % 6;
              if (beatIntervalCount < 6) ++beatIntervalCount;

              float mean = 0.0f;
              for (uint8_t i = 0; i < beatIntervalCount; ++i) mean += beatIntervals[i];
              mean /= beatIntervalCount;
              float variance = 0.0f;
              for (uint8_t i = 0; i < beatIntervalCount; ++i) {
                const float difference = beatIntervals[i] - mean;
                variance += difference * difference;
              }
              variance /= beatIntervalCount;
              const float variation = mean > 0.0f ? sqrtf(variance) / mean : 1.0f;
              const float sampleConfidence = minimum(1.0f, beatIntervalCount / 4.0f);
              rhythmConfidence = maximum(0.0f, 1.0f - variation * 3.0f) *
                                 sampleConfidence;
              float measuredBpm = mean > 0.0f ? 60000.0f / mean : 0.0f;
              while (measuredBpm < 60.0f && measuredBpm > 0.0f) measuredBpm *= 2.0f;
              while (measuredBpm > 180.0f) measuredBpm *= 0.5f;
              bpm = static_cast<uint16_t>(measuredBpm + 0.5f);
            } else {
              beatIntervalCount = 0;
              beatIntervalNext = 0;
              rhythmConfidence = 0.0f;
              bpm = 0;
            }
          }
          lastBeatMs = now;
          const float onsetStrength = minimum(1.0f,
              (fastEnvelope / maximum(slowEnvelope, beatFloor) - 1.0f) /
              maximum(0.1f, beatRatio - 1.0f));
          beatEnvelope = maximum(beatEnvelope,
                                 onsetStrength * (0.35f + 0.65f * rhythmConfidence));
        }
        beatEnvelope *= 0.94f;

        if (!transientActive && framePeak < threshold * 0.75f) {
          const float noiseAlpha = frameRms < noise ? 0.010f : 0.0010f;
          noise += noiseAlpha * (frameRms - noise);
          if (noise < kMinimumNoise) noise = kMinimumNoise;
        }
        previousSubframeRms = frameRms;
      }

      if (sequenceCount != 0 && elapsed(now, sequenceLastMs) > kSequenceSettleMs) {
        if (sequenceCount >= 2) {
          increment(metrics.clapCount);
        } else if (elapsed(now, lastSnapMs) >= tuning.transientCooldownMs) {
          increment(metrics.snapCount);
          lastSnapMs = now;
        }
        sequenceCount = 0;
      }
    }

    peakValues[peakNext] = blockPeak;
    peakTimes[peakNext] = now;
    peakNext = (peakNext + 1) % kPeakHistory;
    float peakHold = blockPeak;
    for (int i = 0; i < kPeakHistory; ++i) {
      if (elapsed(now, peakTimes[i]) <= 1000 && peakValues[i] > peakHold) {
        peakHold = peakValues[i];
      }
    }

    const float rmsReference = maximum(noise * 4.0f, threshold / maximum(crestRatio, 1.0f));
    const float levelValue = 1000.0f * blockRms / maximum(1.0f, rmsReference);
    const float musicRatio = slowEnvelope / maximum(noise, kMinimumNoise);
    const float musicValue = 1000.0f * (musicRatio - 1.15f) / 3.0f;

    // Do not retain PCM after extracting this block's aggregate features.
    memset(samples, 0, processCount * sizeof(samples[0]));

    metrics.currentRms = blockRms;
    metrics.currentNoise = noise;
    metrics.currentThreshold = maximum(static_cast<float>(tuning.minimumThreshold),
                                       noise * tuning.noiseMultiplierTenths * 0.1f);
    metrics.peakHold = peakHold;
    metrics.level = normalized(levelValue);
    metrics.music = normalized(musicValue);
    metrics.beat = normalized(beatEnvelope * 1000.0f);
    metrics.bpm = (beatIntervalCount >= 2 &&
                   elapsed(now, lastBeatMs) <= 3000) ? bpm : 0;
    metrics.healthy = elapsed(now, lastGoodReadMs) <= kHealthyWindowMs ? 1 : 0;
    publishMetrics(metrics);

    if (telemetry() && elapsed(now, lastTelemetryMs) >= 1000) {
      lastTelemetryMs = now;
      Serial.printf(
          "[mic] rms=%.0f noise=%.0f threshold=%.0f peak1s=%.0f "
          "level=%u music=%u beat=%u bpm=%u snap=%lu loud=%lu clap=%lu "
          "clip=%lu readerr=%lu short=%lu healthy=%u ready=%u\n",
          metrics.currentRms, metrics.currentNoise, metrics.currentThreshold,
          metrics.peakHold, metrics.level, metrics.music, metrics.beat, metrics.bpm,
          static_cast<unsigned long>(metrics.snapCount),
          static_cast<unsigned long>(metrics.loudCount),
          static_cast<unsigned long>(metrics.clapCount),
          static_cast<unsigned long>(metrics.clipCount),
          static_cast<unsigned long>(metrics.readErrorCount),
          static_cast<unsigned long>(metrics.shortReadCount), metrics.healthy,
          metrics.ready);
    }
  }
}
