#include <Arduino.h>
#include "../shared/pour_policy.h"
#include "display_policy.h"
#include "frame_transfer.h"
#include "fixed_frame.h"
#include "aquarium/render_interpolation.h"
#include <new>
#include <Arduino_GFX_Library.h>
#include <WiFi.h>
#include <time.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <mbedtls/platform_util.h>
#include <string.h>

#include "aquarium/aquarium.h"
#include "aquarium/pour_actions.h"
#include "ble_manager.h"
#include "config_store.h"
#include "firmware_info.h"
#include "imu_input.h"
#include "runtime_snapshot.h"
#include "snap_input.h"
#include "status_bar.h"
#include "wifi_portal.h"

namespace {


constexpr int kSclk = 11;
constexpr int kMosi = 8;
constexpr int kCs = 9;
constexpr int kDc = 10;
constexpr int kRst = 12;
constexpr int kLedPin = 7;
constexpr uint32_t kPhysicsPeriodUs = 20000;

constexpr uint32_t kSnapshotPeriodMs = 250;

Arduino_DataBus* bus = new Arduino_ESP32SPI(kDc, kCs, kSclk, kMosi, -1, 0, false);
Arduino_ST7789* gfx = new Arduino_ST7789(bus, kRst, 0, false, 240, 240, 0, 0, 0, 0);

aquarium::Aquarium tank;
aquarium::RenderInterpolator* renderHistory=nullptr;
fixed_frame::Pacer framePacer;
uint64_t otherWorkUs=0,workUsTotal=0;uint32_t lastWorkUs=0;
ConfigStore configStore;
SnapInput snapInput;
ImuInput imuInput;
aquarium::MotionInput motionInput;
WifiPortal wifiPortal;
RuntimeSnapshotMailbox runtimeMailbox;
BleManager bleManager;
bool sdReady = false;
uint8_t indexedFrame[aquarium::kWidth * aquarium::kHeight];
uint16_t* rgbFrame = nullptr;
uint8_t* previousFrame = nullptr;
alignas(4) uint8_t transferBand[frame_transfer::kBandPixels];
bool previousFrameValid=false;
uint32_t refreshBand=0;
uint64_t drawUsTotal=0, prepareUsTotal=0, transferUsTotal=0, sentPixelsTotal=0;
uint32_t lastDrawUs=0,lastPrepareUs=0,lastTransferUs=0;
uint16_t lastTransferPermille=1000;

uint64_t nextPhysicsUs = 0;

uint64_t statsStartUs = 0;
uint32_t frames = 0;
uint32_t droppedFrames = 0;
uint32_t maxRenderUs = 0;
uint64_t totalRenderUs = 0;
uint64_t totalDroppedFrames = 0;
uint32_t snapshotSequence = 0;
uint32_t nextSnapshotMs = 0;
uint16_t lastFpsTenths = 0;
uint32_t lastAverageRenderUs = 0;
uint32_t lastMaximumRenderUs = 0;
uint32_t lastDroppedFramesWindow = 0;
bool performanceValid = false;
aquarium::StatusBarView statusBarView;
ConfigStore::Settings appliedSettings;
MicMetrics latestMic;
uint32_t appliedSettingsGeneration = 0;
uint32_t handledSnapCount = 0;
uint32_t handledGestureCount = 0;
uint32_t lastImuSampleMs = 0;
uint32_t handledLoudCount = 0;
uint32_t handledClapCount = 0;
bool tiltEnabled = true;
bool shakeEnabled = true;
uint32_t fishRequestId = 0;
uint8_t fishResult = 0;
bool rosterChanged = false;

void turnOffBottomLeds() {
  pinMode(kLedPin, OUTPUT);
  digitalWrite(kLedPin, LOW);
}

void printGrowth() {
  Serial.print("[growth]");
  for (int i = 0; i < tank.fishCount(); ++i) {
    Serial.printf(" fish%d=%lu/stage%u", i,
                  static_cast<unsigned long>(tank.meals(i)),
                  static_cast<unsigned>(tank.stage(i)));
  }
  Serial.println();
}

void triggerFeed(const char* source) {
  const bool fed = tank.shake(aquarium::kWidth / 2.0f);
  if (fed) Serial.printf("[feed] source=%s released=1\n", source);
}

MicTuning microphoneTuning(const ConfigStore::Settings& settings) {
  MicTuning tuning;
  tuning.minimumThreshold = settings.micMinimumThreshold;
  tuning.noiseMultiplierTenths = settings.micNoiseMultiplierTenths;
  tuning.crestRatioTenths = settings.micCrestRatioTenths;
  tuning.transientCooldownMs = settings.micTransientCooldownMs;
  tuning.loudSensitivityTenths = settings.micLoudSensitivityTenths;
  tuning.beatSensitivityTenths = settings.micBeatSensitivityTenths;
  return tuning;
}

void applySettings(const ConfigStore::Settings& settings) {
  appliedSettings = settings;
  appliedSettingsGeneration = settings.generation;
  tiltEnabled = settings.tiltEnabled;
  shakeEnabled = settings.shakeEnabled;
  statusBarView.showTime = settings.showTime;
  statusBarView.showWifi = settings.showWifi;
  statusBarView.showSeconds = settings.showSeconds;
  statusBarView.clockScaleQuarter = settings.clockScaleQuarter;
  snapInput.setTuning(microphoneTuning(settings));
}

uint32_t roundedMetric(float value) {
  if (!(value > 0)) return 0;
  if (value >= static_cast<float>(UINT32_MAX)) return UINT32_MAX;
  return static_cast<uint32_t>(value + 0.5f);
}

void publishRuntimeSnapshot() {
  RuntimeSnapshot snapshot;
  snapshot.sampledAtMs = esp_timer_get_time() / 1000;
  snapshot.droppedFramesTotal = totalDroppedFrames;
  snapshot.sequence = ++snapshotSequence;
  snapshot.settingsGeneration = appliedSettingsGeneration;
  if (snapshot.sequence == 0) snapshot.sequence = ++snapshotSequence;
  snapshot.uptimeSeconds = snapshot.sampledAtMs / 1000;
  snapshot.eaten = tank.eaten();
  snapshot.fishRevision = tank.fishRevision(); snapshot.fishRequestId = fishRequestId; snapshot.fishResult = fishResult;
  snapshot.fishSavePending = configStore.growthPending();
  snapshot.fishCount = static_cast<uint8_t>(tank.fishCount());
  snapshot.renderDrawUs=lastDrawUs;snapshot.renderPrepareUs=lastPrepareUs;snapshot.renderTransferUs=lastTransferUs;
  snapshot.transferPermille=lastTransferPermille;snapshot.targetFps=framePacer.targetFps();
  snapshot.renderWorkUs=lastWorkUs;
  snapshot.renderAverageUs = lastAverageRenderUs;
  snapshot.renderMaximumUs = lastMaximumRenderUs;
  snapshot.droppedFramesWindow = lastDroppedFramesWindow;
  snapshot.heapFreeBytes = ESP.getFreeHeap();
  snapshot.heapMinimumBytes = ESP.getMinFreeHeap();
  snapshot.heapLargestBlockBytes = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  for (int index = 0; index < tank.fishCount(); ++index) {
    snapshot.fish[index].meals = tank.meals(index);
    snapshot.fish[index].species = static_cast<uint8_t>(tank.species(index));
    snapshot.fish[index].body = tank.fishColors(index).bodyPalette; snapshot.fish[index].fin = tank.fishColors(index).finVariant;
    const aquarium::GrowthStage stage = tank.stage(index);
    snapshot.fish[index].stage = static_cast<uint8_t>(stage);
    snapshot.fish[index].displayStage = static_cast<uint8_t>(tank.displayStage(index));
    snapshot.fish[index].stageProgressPermille =
        aquarium::stageProgressPermille(snapshot.fish[index].meals);
  }
  const aquarium::AquariumEventStatus events = tank.eventStatus();
  snapshot.events.current = static_cast<uint8_t>(events.current);
  snapshot.events.last = static_cast<uint8_t>(events.last);
  snapshot.events.remainingMs = events.remainingMs;
  snapshot.events.nextInMs = events.nextInMs;
  snapshot.events.started = events.started;
  snapshot.events.completed = events.completed;
  memcpy(snapshot.events.counts, events.counts, sizeof(events.counts));
  MicMetrics mic;
  if (snapInput.readMetrics(mic)) {
    latestMic = mic;
    snapshot.microphone.sampledAtMs = mic.timestampMs;
    snapshot.microphone.peak = roundedMetric(mic.peakHold);
    snapshot.microphone.rms = roundedMetric(mic.currentRms);
    snapshot.microphone.noise = roundedMetric(mic.currentNoise);
    snapshot.microphone.threshold = roundedMetric(mic.currentThreshold);
    snapshot.microphone.snapCount = mic.snapCount;
    snapshot.microphone.loudCount = mic.loudCount;
    snapshot.microphone.clapCount = mic.clapCount;
    snapshot.microphone.clipCount = mic.clipCount;
    snapshot.microphone.readErrorCount = mic.readErrorCount;
    snapshot.microphone.shortReadCount = mic.shortReadCount;
    snapshot.microphone.level = mic.level;
    snapshot.microphone.music = mic.music;
    snapshot.microphone.beat = mic.beat;
    snapshot.microphone.bpm = mic.bpm;
    snapshot.microphone.healthy = mic.healthy;
    snapshot.microphone.ready = mic.ready;
  }
  snapshot.fpsTenths = lastFpsTenths;
  if (configStore.storageReady()) snapshot.flags |= kRuntimeStorageReady;
  if (snapInput.ready()) snapshot.flags |= kRuntimeMicrophoneReady;
  if (performanceValid) snapshot.flags |= kRuntimePerformanceValid;
  runtimeMailbox.publish(snapshot);
}

uint32_t renderFrame() {
  if (!rgbFrame || !previousFrame) return 0;
  const uint64_t start = esp_timer_get_time();
  const float alpha=start>=nextPhysicsUs?1.0f:1.0f-float(nextPhysicsUs-start)/kPhysicsPeriodUs;
  const aquarium::Aquarium& view=renderHistory?renderHistory->view(tank,alpha):tank;
  view.draw(indexedFrame);
  aquarium::drawStatusBar(indexedFrame, statusBarView);
  const uint64_t drawn=esp_timer_get_time();
  int shakeX=0,shakeY=0;view.sceneShake(shakeX,shakeY);
  const int overlayHeight=display_policy::barHeight(statusBarView.showTime,statusBarView.showWifi,statusBarView.clockScaleQuarter);
  uint32_t transferUs=0;
  const auto stats=frame_transfer::present(indexedFrame,aquarium::kPalette,aquarium::kPaletteSize,
      previousFrame,previousFrameValid,transferBand,rgbFrame,shakeX,shakeY,overlayHeight,
      refreshBand++%frame_transfer::kBands,
      [&](int x,int y,int width,int height,uint16_t* rgb){
        const uint64_t begin=esp_timer_get_time();
        gfx->startWrite();gfx->writeAddrWindow(x,y,width,height);
        gfx->writePixels(rgb,width*height);gfx->endWrite();
        transferUs+=static_cast<uint32_t>(esp_timer_get_time()-begin);
        return true; // Synchronous Arduino_GFX transport has no per-write error result.
      });
  const uint32_t elapsed=esp_timer_get_time()-start;
  drawUsTotal+=drawn-start;transferUsTotal+=transferUs;
  prepareUsTotal+=elapsed-static_cast<uint32_t>(drawn-start)-transferUs;
  sentPixelsTotal+=stats.pixels;
  return elapsed;
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(250);
  Serial.println();
  Serial.printf("cyber-aquarium standalone v%s\n", kFirmwareVersion);
  Serial.printf("reset_reason=%d heap=%u\n", static_cast<int>(esp_reset_reason()), ESP.getFreeHeap());

  turnOffBottomLeds();
  // Replace the 115200-byte RGB framebuffer with a 3840-byte internal strip.
  // History in PSRAM is indexed (57600 bytes), not RGB; allocations happen once.
  rgbFrame=static_cast<uint16_t*>(heap_caps_malloc(frame_transfer::kBandPixels*sizeof(uint16_t),MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
  previousFrame=static_cast<uint8_t*>(heap_caps_malloc(aquarium::kWidth*aquarium::kHeight,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
  if(!rgbFrame||!previousFrame){
    Serial.println("[display] transfer buffer allocation failed");
    while(true)delay(1000);
  }
  void* renderMemory=heap_caps_malloc(sizeof(aquarium::RenderInterpolator),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  if(renderMemory)renderHistory=new(renderMemory) aquarium::RenderInterpolator();
  else Serial.println("[display] interpolation unavailable; showing live physics state");
  memset(previousFrame,0,aquarium::kWidth*aquarium::kHeight);
  Serial.printf("[display] differential 16x8 fixed=30Hz SPI=40MHz free_psram=%u\n",ESP.getFreePsram());
  gfx->begin(40000000);
  gfx->fillScreen(BLACK);
  tank.reset(esp_random());

  sdReady = false;  // 不用 TF 卡，改用 NVS 持久化
  configStore.begin(sdReady);
  uint32_t saved[ConfigStore::kMaxFish] = {};
  uint8_t savedFishCount = 3, savedBodies[17], savedFins[17], savedSpecies[17];
  configStore.loadGrowth(saved, &savedFishCount, savedBodies, savedFins, savedSpecies);
  while (tank.fishCount() < savedFishCount) if (!tank.addFish()) break;
  while (tank.fishCount() > savedFishCount) tank.removeFish(tank.fishCount() - 1);
  tank.setMeals(saved, ConfigStore::kMaxFish);
  ConfigStore::Settings settings;
  configStore.loadSettings(settings);
  snapInput.setTuning(microphoneTuning(settings));
  snapInput.begin();
  imuInput.begin();
  applySettings(settings);
  for (int i = 0; i < tank.fishCount(); ++i) if (savedBodies[i] < 6 && savedFins[i] < 2) tank.setFishColors(i, {savedBodies[i], savedFins[i]});

  for(int i=0;i<tank.fishCount();++i) tank.setSpecies(i,static_cast<aquarium::Species>(savedSpecies[i]));

  runtimeMailbox.begin();
  if (!bleManager.begin()) Serial.println("[ble] manager unavailable");
  ConfigStore::WifiConfig wifiConfig;
  const bool hasWifi = configStore.loadWifi(wifiConfig);
  if (!wifiPortal.begin(configStore, runtimeMailbox, bleManager, hasWifi ? &wifiConfig : nullptr, settings)) {
    Serial.println("[wifi] portal unavailable");
  }
  mbedtls_platform_zeroize(&wifiConfig, sizeof(wifiConfig));
  const uint64_t now = esp_timer_get_time();
  nextPhysicsUs = now + kPhysicsPeriodUs;
  framePacer.begin(now);
  statsStartUs = now;
  renderFrame();
  printGrowth();
  nextSnapshotMs = millis();
  publishRuntimeSnapshot();
  Serial.println("commands: f=feed, s=status, m=mic telemetry");
  Serial.printf("APP_READY aquarium-v%s\n", kFirmwareVersion);
}

void loop() {
  uint64_t now = esp_timer_get_time();
  uint64_t workMarkUs=now;

  ImuSnapshot imu;
  aquarium::Tilt tilt = {};
  const bool gotImu = imuInput.read(imu);
  if (gotImu && imu.ready && millis() - imu.sampledAtMs < 250) {
    const aquarium::Acceleration acceleration = {imu.ax, imu.ay, imu.az};
    if (imu.sampledAtMs != lastImuSampleMs) {
      const uint32_t elapsedMs = lastImuSampleMs ? imu.sampledAtMs - lastImuSampleMs : 10;
      lastImuSampleMs = imu.sampledAtMs;
      motionInput.sample((elapsedMs > 100 ? 100 : elapsedMs) * 0.001f, acceleration);
    }
    if (imu.gestureCount != handledGestureCount) {
      handledGestureCount = imu.gestureCount;
      if (shakeEnabled) triggerFeed("shake");
    }
    if (tiltEnabled) tilt = motionInput.tilt();
  }

  MicMetrics mic;
  if (snapInput.readMetrics(mic)) latestMic = mic;
  const uint32_t micAge = millis() - latestMic.timestampMs;
  if (latestMic.ready && latestMic.healthy && micAge < 500) {
    const float level = latestMic.level * 0.001f;
    const float music = latestMic.music * 0.001f;
    const float beat = latestMic.beat * 0.001f;
    tank.setAmbience({(1.0f - level) * (1.0f - 0.65f * music), music, beat});
    if (handledSnapCount != latestMic.snapCount) {
      handledSnapCount = latestMic.snapCount;
      triggerFeed("snap");
    }
    if (handledLoudCount != latestMic.loudCount) {
      handledLoudCount = latestMic.loudCount;
      tank.triggerVisualEffect(aquarium::VisualEffect::Startle,
                               0.45f + 0.55f * level);
    }
    if (handledClapCount != latestMic.clapCount) {
      handledClapCount = latestMic.clapCount;
      tank.triggerVisualEffect(aquarium::VisualEffect::Clap, 1.0f);
    }
  } else {
    tank.setAmbience({0.65f, 0, 0});
    handledSnapCount = latestMic.snapCount;
    handledLoudCount = latestMic.loudCount;
    handledClapCount = latestMic.clapCount;
  }
  int physicsSteps = 0;
  while (now >= nextPhysicsUs && physicsSteps < 5) {
    if(renderHistory)renderHistory->capture(tank);
    tank.update(kPhysicsPeriodUs * 0.000001f, tilt);
    nextPhysicsUs += kPhysicsPeriodUs;
    ++physicsSteps;
  }
  if (now >= nextPhysicsUs) nextPhysicsUs = now + kPhysicsPeriodUs;

  while (Serial.available() > 0) {
    const char command = Serial.read();
    if (command == 'f' || command == 'F') triggerFeed("serial");
    else if (command == 's' || command == 'S') printGrowth();
    else if (command == 'm' || command == 'M') {
      snapInput.setTelemetry(!snapInput.telemetry());
      Serial.printf("[mic] telemetry=%d\n", snapInput.telemetry());
    }
  }

  FishCommand fishCommand;
  if (runtimeMailbox.takeFish(fishCommand)) {
    fishRequestId = fishCommand.requestId;
    if (uint32_t(millis() - fishCommand.atMs) > 3000) fishResult = 5;
    else if (fishCommand.revision != tank.fishRevision() || fishCommand.settingsGeneration != appliedSettingsGeneration) fishResult = 2;
    else if (fishCommand.add) fishResult = tank.addFish() ? 1 : 3;
    else fishResult = tank.removeFish(fishCommand.index) ? 1 : 4;
    if (fishResult == 1) rosterChanged = true;
    nextSnapshotMs = 0;
  }

  static pour::Receiver feederReceiver;
  static uint32_t receiverEpoch = 0, lastPourFeedMs = 0, lastPourFishMs = 0;
  BleManager::FeederRequest request;
  if (bleManager.feederTakeRequest(request)) {
    if (request.epoch != receiverEpoch) {
      feederReceiver.reset(); receiverEpoch = request.epoch;
      lastPourFeedMs = millis() - 1000; lastPourFishMs = millis() - 1000;
    }
    pour::Frame response;
    if (request.frame.kind == pour::Kind::Hello ||
        uint32_t(millis() - request.receivedAtMs) <= pour::kRequestTtlMs) {
      if (feederReceiver.prepare(request.frame, response)) {
        const bool feed = request.frame.operation == 'F';
        const uint32_t nowMs = millis();
        const pour::Result result = aquarium::applyPour(tank, request.frame.operation, nowMs, lastPourFeedMs, lastPourFishMs);
        if (!feed && result == pour::Result::Applied) rosterChanged = true;
        response = feederReceiver.finish(request.frame, result, feed ? tank.pelletCount() : tank.fishCount());
        Serial.printf("[pour] seq=%lu op=%c result=%u count=%u\n", static_cast<unsigned long>(request.frame.sequence), request.frame.operation, unsigned(result), response.count);
      }
    }
    // Expired queued requests are never executed. The feeder stops on ACK timeout.
    if (response.kind == pour::Kind::Ack) bleManager.feederReply(request, response);
  }

  if (tank.consumeGrowthDirty()) {
    uint32_t values[ConfigStore::kMaxFish] = {}; uint8_t bodies[17] = {}, fins[17] = {}, species[17] = {};
    for (int i = 0; i < ConfigStore::kMaxFish; ++i) {
      values[i] = tank.meals(i); bodies[i] = tank.fishColors(i).bodyPalette; fins[i] = tank.fishColors(i).finVariant; species[i] = static_cast<uint8_t>(tank.species(i));
    }
    configStore.markGrowthDirty(values, millis(), tank.fishCount(), bodies, fins, rosterChanged, species);
    rosterChanged = false;
  }
  if (configStore.consumeGrowthSaved()) Serial.println("[growth] saved to storage");

  now = esp_timer_get_time();
  if (framePacer.due(now)) {
    const uint64_t skipped=framePacer.takeSkipped();
    droppedFrames+=skipped;totalDroppedFrames+=skipped;
    otherWorkUs+=now-workMarkUs;
    const uint32_t renderUs = renderFrame();
    workMarkUs=esp_timer_get_time();
    workUsTotal+=renderUs+otherWorkUs;otherWorkUs=0;
    totalRenderUs += renderUs;
    if (renderUs > maxRenderUs) maxRenderUs = renderUs;
    ++frames;
  }

  now = esp_timer_get_time();
  if (now - statsStartUs >= 5000000) {
    const uint64_t elapsedUs = now - statsStartUs;
    const float fps = frames * 1000000.0f / elapsedUs;
    const uint32_t avgRenderUs = frames ? totalRenderUs / frames : 0;
    lastFpsTenths = static_cast<uint16_t>(fps * 10.0f + 0.5f);
    lastWorkUs=frames?workUsTotal/frames:0;workUsTotal=0;
    lastDrawUs=frames?drawUsTotal/frames:0;lastPrepareUs=frames?prepareUsTotal/frames:0;
    lastTransferUs=frames?transferUsTotal/frames:0;
    lastTransferPermille=frames?static_cast<uint16_t>(sentPixelsTotal*1000/(uint64_t(frames)*aquarium::kWidth*aquarium::kHeight)):0;
    lastAverageRenderUs = avgRenderUs;
    lastMaximumRenderUs = maxRenderUs;
    lastDroppedFramesWindow = droppedFrames;
    performanceValid = true;
    time_t nowTime = time(nullptr);
    struct tm timeInfo;
    localtime_r(&nowTime, &timeInfo);
    Serial.printf("[time] epoch=%lld %02d-%02d %02d:%02d:%02d\n",
                  static_cast<long long>(nowTime), timeInfo.tm_mon + 1, timeInfo.tm_mday,
                  timeInfo.tm_hour, timeInfo.tm_min, timeInfo.tm_sec);
    Serial.printf("[perf] fps=%.1f avg=%uus max=%uus drop=%lu total_drop=%llu heap=%u min_heap=%u largest=%u wifi=%s eaten=%lu\n",
                  fps, avgRenderUs, maxRenderUs,
                  static_cast<unsigned long>(droppedFrames),
                  static_cast<unsigned long long>(totalDroppedFrames), ESP.getFreeHeap(),
                  ESP.getMinFreeHeap(), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                  wifiPortal.modeName(), static_cast<unsigned long>(tank.eaten()));
    Serial.printf("[render] draw=%lu prepare=%lu transfer=%lu pixels=%u/1000 target=%u adaptive=0\n",
       static_cast<unsigned long>(lastDrawUs),static_cast<unsigned long>(lastPrepareUs),static_cast<unsigned long>(lastTransferUs),lastTransferPermille,framePacer.targetFps());
    drawUsTotal=prepareUsTotal=transferUsTotal=sentPixelsTotal=0;
    frames = droppedFrames = maxRenderUs = 0;
    totalRenderUs = 0;
    statsStartUs = now;
  }

  const uint32_t nowMs = millis();
  static uint32_t nextSettingsCheckMs = 0;
  if (static_cast<int32_t>(nowMs - nextSettingsCheckMs) >= 0) {
    nextSettingsCheckMs = nowMs + 200;
    const ConfigStore::Settings committed = configStore.settingsSnapshot();
    if (committed.generation != 0 && committed.generation != appliedSettingsGeneration) {
      applySettings(committed);
      Serial.printf("[settings] applied generation=%lu\n",
                    static_cast<unsigned long>(committed.generation));
    }
  }
  if (static_cast<int32_t>(nowMs - nextSnapshotMs) >= 0) {
    nextSnapshotMs = nowMs + kSnapshotPeriodMs;
    publishRuntimeSnapshot();
    const WifiPortal::Snapshot portal = wifiPortal.snapshot();
    statusBarView.showTime = portal.showTime;
    statusBarView.showWifi = portal.showWifi;
    statusBarView.showSeconds = portal.showSeconds;
    statusBarView.clockScaleQuarter = portal.clockScaleQuarter;
    statusBarView.timeValid = portal.timeValid;
    statusBarView.wifiConnected = portal.wifiConnected;
    statusBarView.hour = portal.hour;
    statusBarView.minute = portal.minute;
    statusBarView.second = portal.second;
    statusBarView.wifiLevel = portal.wifiLevel;
  }

  otherWorkUs+=esp_timer_get_time()-workMarkUs;
  delay(1);
}
