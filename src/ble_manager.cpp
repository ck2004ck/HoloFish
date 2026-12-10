#include "ble_manager.h"

#include <NimBLEDevice.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <vector>
#include <stdio.h>
#include <string.h>

namespace {
constexpr uint16_t kHidServiceUuid = 0x1812;
constexpr uint16_t kScanIntervalMs = 80;
constexpr uint16_t kScanWindowMs = 60;

void copySanitized(char* destination, size_t capacity, const std::string& source) {
  if (!destination || capacity == 0) return;
  size_t output = 0;
  for (size_t input = 0; input < source.size() && output + 1 < capacity; ++input) {
    const uint8_t value = static_cast<uint8_t>(source[input]);
    destination[output++] = (value >= 0x20 && value <= 0x7e) ? static_cast<char>(value) : '?';
  }
  destination[output] = '\0';
}

BleManager::AddressType addressType(uint8_t type) {
  switch (type) {
    case BLE_ADDR_PUBLIC: return BleManager::AddressType::kPublic;
    case BLE_ADDR_RANDOM: return BleManager::AddressType::kRandom;
    case BLE_ADDR_PUBLIC_ID: return BleManager::AddressType::kPublicIdentity;
    case BLE_ADDR_RANDOM_ID: return BleManager::AddressType::kRandomIdentity;
    default: return BleManager::AddressType::kUnknown;
  }
}

bool nativeAddressType(BleManager::AddressType type, uint8_t& native) {
  switch (type) {
    case BleManager::AddressType::kPublic: native = BLE_ADDR_PUBLIC; return true;
    case BleManager::AddressType::kRandom: native = BLE_ADDR_RANDOM; return true;
    case BleManager::AddressType::kPublicIdentity: native = BLE_ADDR_PUBLIC_ID; return true;
    case BleManager::AddressType::kRandomIdentity: native = BLE_ADDR_RANDOM_ID; return true;
    default: return false;
  }
}

uint8_t characteristicFlags(NimBLERemoteCharacteristic* characteristic) {
  uint8_t flags = 0;
  if (characteristic->canRead()) flags |= BleManager::kCharRead;
  if (characteristic->canWrite()) flags |= BleManager::kCharWrite;
  if (characteristic->canWriteNoResponse()) flags |= BleManager::kCharWriteNoResponse;
  if (characteristic->canNotify()) flags |= BleManager::kCharNotify;
  if (characteristic->canIndicate()) flags |= BleManager::kCharIndicate;
  return flags;
}
}  // namespace

class FeederScanCallbacks:public NimBLEAdvertisedDeviceCallbacks {
public:
 std::atomic<bool> found{false};ble_peer::Record selected;
 void onResult(NimBLEAdvertisedDevice* device)override{
  if(found.load()||!device||!device->haveName()||device->getName()!="FishFeeder"||!device->isAdvertisingService(NimBLEUUID(pour::kServiceUuid)))return;
  selected=ble_peer::make(device->getAddress().toString().c_str(),device->getAddressType());
  if(!ble_peer::valid(selected))return;
  found.store(true);NimBLEDevice::getScan()->stop();
 }
};
static FeederScanCallbacks gFeederScan;

BleManager* BleManager::owner_ = nullptr;

class BleManager::ClientCallbacks : public NimBLEClientCallbacks {
public:
  void setManager(BleManager* manager) { manager_ = manager; }
  void onConnect(NimBLEClient*) override {}
  void onDisconnect(NimBLEClient*) override {
    if (manager_) manager_->noteDisconnected();
  }
private:
  BleManager* manager_ = nullptr;
};

static BleManager::ClientCallbacks gClientCallbacks;

bool BleManager::begin() {
  if (owner_ || commandQueue_ || snapshotQueue_ || task_) return false;
  owner_ = this;
  commandQueue_ = xQueueCreateStatic(kCommandDepth, sizeof(Command), commandQueueStorage_,
                                     &commandQueueControl_);
  snapshotQueue_ = xQueueCreateStatic(1, sizeof(Snapshot), snapshotQueueStorage_,
                                      &snapshotQueueControl_);
  feederQueue_ = xQueueCreateStatic(4, sizeof(FeederRequest), feederCommandStorage_, &feederQueueControl_);
  feederReplyQueue_ = xQueueCreateStatic(1, sizeof(FeederRequest), feederReplyStorage_, &feederReplyControl_);
  if (!commandQueue_ || !snapshotQueue_ || !feederQueue_ || !feederReplyQueue_) {
    working_.state = State::kError;
    working_.error = Error::kQueueCreateFailed;
    if (snapshotQueue_) publish();
    owner_ = nullptr;
    return false;
  }
  // Bootstrap the controller before WifiPortal::begin starts Wi-Fi. Never lazily
  // enable it during an AP/STA transition: IDF 4.4 coexistence can abort there.
  working_.state = State::kStopped;
  Serial.println("[ble] bootstrap before Wi-Fi");
  if (!initializeStack()) {
    setState(State::kStopped, Error::kStackInitFailed);
    owner_ = nullptr;
    Serial.println("[ble] bootstrap unavailable; BLE disabled until next boot");
    return false;
  }
  peerStoreReady_=peerStore_.begin("fish_peer",false);
  if(peerStoreReady_&&peerStore_.getBytesLength("last")==sizeof(rememberedPeer_)){
    ble_peer::Record loaded;
    if(peerStore_.getBytes("last",&loaded,sizeof(loaded))==sizeof(loaded)&&ble_peer::valid(loaded))rememberedPeer_=loaded;
  }
  retry_.begin(millis());
  setState(State::kIdle);
  Serial.println("[ble] bootstrap ready; deferred scanning only");
  const BaseType_t created = xTaskCreatePinnedToCore(taskEntry, "ble_diag", kTaskStackBytes,
                                                     this, 1, &task_, 0);
  if (created != pdPASS) {
    task_ = nullptr;
    setState(State::kError, Error::kTaskCreateFailed);
    owner_ = nullptr;
    return false;
  }
  return true;
}

bool BleManager::enqueue(const Command& command) {
  if (!task_ || !commandQueue_ || xQueueSend(commandQueue_, &command, 0) != pdTRUE) {
    portENTER_CRITICAL(&callbackMux_);
    ++working_.commandDrops;
    portEXIT_CRITICAL(&callbackMux_);
    return false;
  }
  return true;
}

bool BleManager::requestScan(uint32_t requestId) {
  Command command;
  command.requestId = requestId;
  command.type = CommandType::kScan;
  return enqueue(command);
}

bool BleManager::requestConnect(uint32_t requestId, uint32_t generation, uint8_t index) {
  Command command;
  command.requestId = requestId;
  command.generation = generation;
  command.index = index;
  command.type = CommandType::kConnect;
  return enqueue(command);
}

bool BleManager::requestDisconnect(uint32_t requestId) {
  Command command;
  command.requestId = requestId;
  command.type = CommandType::kDisconnect;
  return enqueue(command);
}

bool BleManager::requestForget(uint32_t requestId){Command command;command.requestId=requestId;command.type=CommandType::kForget;return enqueue(command);}

bool BleManager::read(Snapshot& snapshot) const {
  return snapshotQueue_ && xQueuePeek(snapshotQueue_, &snapshot, 0) == pdTRUE;
}

bool BleManager::feederConnected() const {
  Snapshot snapshot;
  return feederLink_.load() && read(snapshot) && (snapshot.flags & kConnected);
}

bool BleManager::feederTakeRequest(FeederRequest& request) {
  while (feederQueue_ && xQueueReceive(feederQueue_, &request, 0) == pdTRUE) {
    if (feederLink_.load() && request.epoch == feederEpoch_.load()) return true;
  }
  return false;
}

void BleManager::feederReply(const FeederRequest& request, const pour::Frame& reply) {
  if (!feederReplyQueue_ || !feederLink_.load() || request.epoch != feederEpoch_.load()) return;
  FeederRequest outgoing = request; outgoing.frame = reply;
  xQueueOverwrite(feederReplyQueue_, &outgoing);
}

void BleManager::serviceFeederReplies() {
  FeederRequest outgoing;
  if (!feederReplyQueue_ || xQueueReceive(feederReplyQueue_, &outgoing, 0) != pdTRUE) return;
  if (!feederLink_.load() || outgoing.epoch != feederEpoch_.load() || !ackCharacteristic_ || !client_ || !client_->isConnected()) return;
  uint8_t packet[pour::kPacketBytes]; pour::encode(outgoing.frame, packet);
  // Only the BLE-owner task may touch remote GATT objects; callbacks/main never write.
  const bool written=ackCharacteristic_->writeValue(packet, sizeof(packet), true);
  if(!written)Serial.println("[feeder] ACK write failed; no re-execution");
  else if(outgoing.frame.kind==pour::Kind::Ack&&!outgoing.frame.sequence&&outgoing.frame.result==pour::Result::Ready&&outgoing.epoch==feederEpoch_.load()&&!disconnected_.load()&&client_->isConnected()){
    feederConfirmed_.store(true);retry_.linked();rememberCandidate();publish();
  }
}

void BleManager::taskEntry(void* context) {
  static_cast<BleManager*>(context)->taskLoop();
}

void BleManager::taskLoop() {
  while (true) {
    if (disconnected_) noteDisconnected();
    serviceFeederReplies();
    if (notificationDirty_.exchange(false)) {
      publish();
    }
    Command command;
    if (xQueueReceive(commandQueue_, &command, pdMS_TO_TICKS(10)) == pdTRUE) {
      switch (command.type) {
        case CommandType::kScan: handleScan(command); break;
        case CommandType::kConnect: handleConnect(command); break;
        case CommandType::kDisconnect: handleDisconnect(command); break;
        case CommandType::kForget: handleForget(command); break;
      }
    }
    if(client_&&feederLink_.load()&&!feederConfirmed_.load()&&int32_t(millis()-handshakeDeadline_)>=0){
      disconnectClient();working_.flags&=static_cast<uint8_t>(~kConnected);setState(State::kIdle,Error::kGattDiscoveryFailed);retry_.failed(millis());
    }
    if (!networkBusy_.load() && !client_ && !isBusy(working_.state) && retry_.due(millis())) {
      autoConnectFeeder();if(!client_)retry_.failed(millis());
    }
  }
}

bool BleManager::initializeStack() {
  if (working_.flags & kStackReady) return true;
  if (WiFi.getMode() != WIFI_MODE_NULL) {
    Serial.println("[ble] refusing late controller enable while Wi-Fi is active");
    return false;
  }
  const uint32_t freeBytes = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  const uint32_t largestBlock =
      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (freeBytes < kInitMinimumFreeBytes || largestBlock < kInitMinimumLargestBlockBytes) {
    return false;
  }

  // Boot-only caller, before Wi-Fi exists. NimBLE 1.4.x has an asserting void
  // initializer; memory preflight and strict ordering avoid the known failure path.
  NimBLEDevice::init("");
  if (!NimBLEDevice::getInitialized()) return false;
  NimBLEScan* scan = NimBLEDevice::getScan();
  if (!scan) return false;
  scan->setActiveScan(true);
  scan->setInterval(kScanIntervalMs);
  scan->setWindow(kScanWindowMs);
  scan->setMaxResults(kMaxDevices);
  working_.flags |= kStackReady;
  return true;
}

void BleManager::completeCommand(uint32_t requestId, State state, Error error) {
  working_.completedRequestId = requestId;
  working_.activeRequestId = 0;
  working_.requestError = error;
  // A refused scan/connect is an operation result, NOT a failed existing link.
  if (error == Error::kBusy) { publish(); return; }
  setState(state, error);
}

void BleManager::handleScan(const Command& command) {
  if (isBusy(working_.state) || client_) {
    completeCommand(command.requestId, working_.state, Error::kBusy);
    return;
  }
  if (!(working_.flags & kStackReady)) {
    completeCommand(command.requestId, State::kStopped, Error::kStackInitFailed);
    return;
  }
  retry_.resume(millis());
  working_.activeRequestId = command.requestId;
  working_.error = Error::kNone;
  setState(State::kScanning);

  NimBLEScan* scan = NimBLEDevice::getScan();
  if (!scan) {
    completeCommand(command.requestId, State::kIdle, Error::kScanFailed);
    return;
  }
  NimBLEScanResults results = scan->start(kScanSeconds, false);
  uint32_t generation = working_.scanGeneration + 1;
  if (generation == 0) generation = 1;
  working_.scanGeneration = generation;
  working_.deviceCount = 0;
  memset(working_.devices, 0, sizeof(working_.devices));

  const int resultCount = results.getCount();
  for (int resultIndex = 0;
       resultIndex < resultCount && working_.deviceCount < kMaxDevices; ++resultIndex) {
    NimBLEAdvertisedDevice advertised = results.getDevice(resultIndex);
    Device& device = working_.devices[working_.deviceCount];
    const std::string address = advertised.getAddress().toString();
    copySanitized(device.address, sizeof(device.address), address);
    if (advertised.haveName()) {
      copySanitized(device.name, sizeof(device.name), advertised.getName());
      device.flags |= kDeviceHasName;
    }
    device.rssi = static_cast<int16_t>(advertised.getRSSI());
    device.addressType = addressType(advertised.getAddressType());
    if (advertised.haveAppearance()) {
      device.appearance = advertised.getAppearance();
      device.flags |= kDeviceHasAppearance;
    }
    if (advertised.isAdvertisingService(NimBLEUUID(kHidServiceUuid))) {
      device.flags |= kDeviceAdvertisesHid;
    }
    device.generation = generation;
    device.index = working_.deviceCount;
    ++working_.deviceCount;
  }
  scan->clearResults();
  completeCommand(command.requestId, State::kIdle, Error::kNone);
}

void BleManager::handleConnect(const Command& command) {
  if (!(working_.flags & kStackReady) || isBusy(working_.state) || client_) {
    completeCommand(command.requestId, working_.state, Error::kBusy);
    return;
  }
  if (command.generation == 0 || command.generation != working_.scanGeneration) {
    completeCommand(command.requestId, State::kIdle, Error::kStaleSelection);
    return;
  }
  if (command.index >= working_.deviceCount ||
      working_.devices[command.index].generation != command.generation ||
      working_.devices[command.index].index != command.index) {
    completeCommand(command.requestId, State::kIdle, Error::kInvalidSelection);
    return;
  }
  uint8_t nativeType;
  const Device selected = working_.devices[command.index];
  if (!nativeAddressType(selected.addressType, nativeType)) {
    completeCommand(command.requestId, State::kIdle, Error::kInvalidSelection);
    return;
  }

  retry_.resume(millis());
  working_.activeRequestId = command.requestId;
  working_.error = Error::kNone;
  working_.serviceCount = 0;
  working_.characteristicCount = 0;
  working_.notificationCount = 0;
  working_.notificationWriteIndex = 0;
  working_.notificationDrops = 0;
  working_.connectedMtu = 0;
  working_.connectedRssi = 0;
  working_.flags &= static_cast<uint8_t>(~(kConnected | kGattTruncated | kHidServiceFound));
  memset(working_.services, 0, sizeof(working_.services));
  memset(working_.characteristics, 0, sizeof(working_.characteristics));
  memset(working_.notifications, 0, sizeof(working_.notifications));
  setState(State::kConnecting);

  candidatePeer_=ble_peer::make(selected.address,nativeType);
  client_ = NimBLEDevice::createClient(NimBLEAddress(std::string(selected.address), nativeType));
  if (!client_) {
    completeCommand(command.requestId, State::kIdle, Error::kClientCreateFailed);
    return;
  }
  gClientCallbacks.setManager(this);
  client_->setClientCallbacks(&gClientCallbacks, false);
  disconnected_ = false;client_->setConnectTimeout(2);
  const bool connected = client_->connect(false);
  if (!connected || !client_->isConnected()) {
    disconnectClient();
    completeCommand(command.requestId, State::kIdle, Error::kConnectFailed);
    return;
  }

  working_.flags |= kConnected;
  working_.connectedMtu = client_->getMTU();
  working_.connectedRssi = static_cast<int16_t>(client_->getRssi());
  const bool inventoryOk = inventoryGatt();
  completeCommand(command.requestId, State::kConnected, inventoryOk ? Error::kNone : Error::kGattDiscoveryFailed);
}

bool BleManager::inventoryGatt() {
  if (!client_ || !client_->isConnected()) return false;
  if(inventoryFeeder())return true;
  if (!client_->discoverAttributes()) return false;
  std::vector<NimBLERemoteService*>* services = client_->getServices();
  if (!services) return false;
  subscribedCount_ = 0;
  ackCharacteristic_ = nullptr;
  bool commandSubscribed = false;

  for (auto serviceIt = services->begin(); serviceIt != services->end(); ++serviceIt) {
    if (working_.serviceCount >= kMaxServices) {
      working_.flags |= kGattTruncated;
      break;
    }
    NimBLERemoteService* remoteService = *serviceIt;
    if (!remoteService) continue;
    const uint8_t serviceIndex = working_.serviceCount;
    Service& service = working_.services[serviceIndex];
    copySanitized(service.uuid, sizeof(service.uuid), remoteService->getUUID().toString());
    service.handle = 0;  // NimBLE-Arduino 1.4.2 does not expose service handles.
    service.firstCharacteristic = working_.characteristicCount;
    if (remoteService->getUUID().equals(NimBLEUUID(kHidServiceUuid))) {
      working_.flags |= kHidServiceFound;
    }
    ++working_.serviceCount;

    std::vector<NimBLERemoteCharacteristic*>* characteristics =
        remoteService->getCharacteristics(true);
    if (!characteristics) continue;
    for (auto characteristicIt = characteristics->begin();
         characteristicIt != characteristics->end(); ++characteristicIt) {
      if (working_.characteristicCount >= kMaxCharacteristics) {
        working_.flags |= kGattTruncated;
        break;
      }
      NimBLERemoteCharacteristic* remoteCharacteristic = *characteristicIt;
      if (!remoteCharacteristic) continue;
      const uint8_t characteristicIndex = working_.characteristicCount;
      Characteristic& characteristic = working_.characteristics[characteristicIndex];
      copySanitized(characteristic.uuid, sizeof(characteristic.uuid),
                    remoteCharacteristic->getUUID().toString());
      characteristic.handle = remoteCharacteristic->getHandle();
      characteristic.serviceIndex = serviceIndex;
      characteristic.flags = characteristicFlags(remoteCharacteristic);
      const bool feederService = remoteService->getUUID() == NimBLEUUID(pour::kServiceUuid);
      if (feederService && remoteCharacteristic->getUUID() == NimBLEUUID(pour::kAckUuid) && remoteCharacteristic->canWrite())
        ackCharacteristic_ = remoteCharacteristic;
      if ((characteristic.flags & (kCharNotify | kCharIndicate)) &&
          subscribedCount_ < kMaxCharacteristics) {
        const bool useNotification = (characteristic.flags & kCharNotify) != 0;
        subscribed_[subscribedCount_] = remoteCharacteristic;
        subscribedSnapshotIndex_[subscribedCount_] = characteristicIndex;
        ++subscribedCount_;
        const bool subscribed = remoteCharacteristic->subscribe(
            useNotification, notificationCallback, true);
        if (!subscribed) {
          subscribed_[--subscribedCount_] = nullptr;
          characteristic.flags &= static_cast<uint8_t>(~kCharSubscribed);
        } else {
          characteristic.flags |= kCharSubscribed;
          if (feederService && remoteCharacteristic->getUUID() == NimBLEUUID(pour::kCommandUuid)) commandSubscribed = true;
        }
        if (!client_ || !client_->isConnected()) return false;
      }
      ++working_.characteristicCount;
      ++service.characteristicCount;
    }
  }
  const bool connected = client_ && client_->isConnected();
  if (connected && commandSubscribed && ackCharacteristic_) {
    feederEpoch_.fetch_add(1);
    feederLink_.store(true);feederConfirmed_.store(false);handshakeDeadline_=millis()+4000;
    Serial.println("[feeder] protocol v2 transport ready");
  }
  return connected;
}

void BleManager::handleDisconnect(const Command& command) {
  retry_.pause();
  working_.activeRequestId = command.requestId;
  setState(State::kDisconnecting);
  disconnectClient();
  working_.flags &= static_cast<uint8_t>(~kConnected);
  completeCommand(command.requestId, State::kIdle, Error::kNone);
}

bool BleManager::inventoryFeeder(){
 auto* service=client_->getService(pour::kServiceUuid);if(!service)return false;
 auto* command=service->getCharacteristic(pour::kCommandUuid);auto* ack=service->getCharacteristic(pour::kAckUuid);
 if(!command||!ack||!command->canNotify()||!ack->canWrite())return false;
 if(!command->subscribe(true,notificationCallback,true)||!client_->isConnected())return false;
 ackCharacteristic_=ack;subscribedCount_=1;subscribed_[0]=command;subscribedSnapshotIndex_[0]=0;
 working_.serviceCount=1;working_.characteristicCount=2;
 auto& svc=working_.services[0];svc={};copySanitized(svc.uuid,sizeof(svc.uuid),service->getUUID().toString());svc.handle=0; // NimBLE 1.4 keeps service handles private; UUID identifies this service.
 svc.characteristicCount=2;
 NimBLERemoteCharacteristic* chars[]={command,ack};
 for(int i=0;i<2;++i){auto& c=working_.characteristics[i];c={};copySanitized(c.uuid,sizeof(c.uuid),chars[i]->getUUID().toString());c.handle=chars[i]->getHandle();c.flags=characteristicFlags(chars[i]);if(i==0)c.flags|=kCharSubscribed;}
 feederEpoch_.fetch_add(1);feederLink_.store(true);feederConfirmed_.store(false);handshakeDeadline_=millis()+4000;
 return true;
}
void BleManager::rememberCandidate(){
 if(!ble_peer::valid(candidatePeer_))return;
 if(ble_peer::valid(rememberedPeer_)&&!memcmp(&rememberedPeer_,&candidatePeer_,sizeof(candidatePeer_)))return;
 ble_peer::Record verify;working_.peerSaveFailed=true;
 if(peerStoreReady_&&peerStore_.putBytes("last",&candidatePeer_,sizeof(candidatePeer_))==sizeof(candidatePeer_)&&peerStore_.getBytes("last",&verify,sizeof(verify))==sizeof(verify)&&ble_peer::valid(verify)&&!memcmp(&verify,&candidatePeer_,sizeof(verify))){rememberedPeer_=verify;working_.peerSaveFailed=false;}
}
void BleManager::handleForget(const Command& command){
 retry_.pause();disconnectClient();working_.flags&=static_cast<uint8_t>(~kConnected);
 bool ok=peerStoreReady_&&(!peerStore_.isKey("last")||peerStore_.remove("last"));
 if(ok){rememberedPeer_={};candidatePeer_={};working_.peerSaveFailed=false;}
 completeCommand(command.requestId,State::kIdle,ok?Error::kNone:Error::kPeerStorageFailed);
}
bool BleManager::connectFeeder(const ble_peer::Record& peer){
 if(!ble_peer::valid(peer))return false;
 candidatePeer_=peer;working_.serviceCount=working_.characteristicCount=working_.notificationCount=working_.notificationWriteIndex=0;
 working_.flags&=static_cast<uint8_t>(~(kConnected|kGattTruncated|kHidServiceFound));
 setState(State::kConnecting);client_=NimBLEDevice::createClient(NimBLEAddress(std::string(peer.address),peer.type));
 if(!client_){setState(State::kIdle,Error::kClientCreateFailed);return false;}
 gClientCallbacks.setManager(this);client_->setClientCallbacks(&gClientCallbacks,false);client_->setConnectTimeout(2);disconnected_=false;
 if(!client_->connect(false)||!client_->isConnected()||!inventoryFeeder()){
   disconnectClient();setState(State::kIdle,Error::kConnectFailed);return false;
 }
 working_.flags|=kConnected;working_.connectedMtu=client_->getMTU();working_.connectedRssi=client_->getRssi();
 setState(State::kConnected);return true;
}
void BleManager::autoConnectFeeder() {
 if(!(working_.flags&kStackReady))return;
 if(ble_peer::valid(rememberedPeer_)&&connectFeeder(rememberedPeer_))return;
 if(networkBusy_.load())return;
 auto* scan=NimBLEDevice::getScan();if(!scan)return;
 setState(State::kScanning);gFeederScan.found.store(false);scan->setAdvertisedDeviceCallbacks(&gFeederScan,false);
 scan->start(2,false);scan->setAdvertisedDeviceCallbacks(nullptr,false);
 const bool found=gFeederScan.found.load();const auto peer=gFeederScan.selected;scan->clearResults();
 if(found){connectFeeder(peer);return;}
 setState(State::kIdle);
}

void BleManager::disconnectClient() {
  feederConfirmed_.store(false);
  feederLink_.store(false);
  feederEpoch_.fetch_add(1);
  ackCharacteristic_ = nullptr;
  NimBLEClient* client = client_;
  if (client && client->isConnected()) client->disconnect();
  client_ = nullptr;
  if (client) NimBLEDevice::deleteClient(client);
  subscribedCount_ = 0;
  memset(subscribed_, 0, sizeof(subscribed_));
  memset(subscribedSnapshotIndex_, 0, sizeof(subscribedSnapshotIndex_));
  disconnected_ = false;
}

void BleManager::noteDisconnected() {
  feederConfirmed_.store(false);
  feederLink_.store(false);  // Cancel queued actions immediately, not on the next task tick.
  feederEpoch_.fetch_add(1);
  if (xTaskGetCurrentTaskHandle() != task_) {
    disconnected_ = true;
    return;
  }
  disconnected_ = false;
  retry_.disconnected(millis());
  ackCharacteristic_ = nullptr;
  if (!client_) return;
  NimBLEClient* client = client_;
  client_ = nullptr;
  NimBLEDevice::deleteClient(client);
  subscribedCount_ = 0;
  memset(subscribed_, 0, sizeof(subscribed_));
  working_.flags &= static_cast<uint8_t>(~kConnected);
  if (working_.state == State::kDisconnecting) return;
  working_.activeRequestId = 0;
  setState(State::kIdle, Error::kDisconnected);
}

void BleManager::notificationCallback(NimBLERemoteCharacteristic* characteristic,
                                      uint8_t* data, size_t length, bool isNotify) {
  BleManager* owner = owner_;
  if (owner) owner->captureNotification(characteristic, data, length, isNotify);
}

void BleManager::captureNotification(NimBLERemoteCharacteristic* characteristic,
                                     const uint8_t* data, size_t length, bool isNotify) {
  if (!characteristic || (!data && length)) return;
  bool commandDropped = false;
  if (feederLink_.load() && feederQueue_ &&
      characteristic->getUUID() == NimBLEUUID(pour::kCommandUuid) &&
      characteristic->getRemoteService()->getUUID() == NimBLEUUID(pour::kServiceUuid)) {
    FeederRequest request;
    if (pour::decode(data, length, request.frame) && request.frame.kind != pour::Kind::Ack) {
      request.epoch = feederEpoch_.load(); request.receivedAtMs = millis();
      commandDropped = xQueueSend(feederQueue_, &request, 0) != pdTRUE;
    }
  }
  Notification notification;
  notification.timestampMs = millis();
  const std::string uuid = characteristic->getUUID().toString();
  copySanitized(notification.uuid, sizeof(notification.uuid), uuid);
  notification.handle = characteristic->getHandle();
  notification.length = length > UINT16_MAX ? UINT16_MAX : static_cast<uint16_t>(length);
  notification.previewLength = length > kNotificationPreviewBytes
      ? kNotificationPreviewBytes : static_cast<uint8_t>(length);
  notification.isNotify = isNotify ? 1 : 0;
  for (uint8_t index = 0; index < notification.previewLength; ++index) {
    snprintf(notification.hexPreview + index * 2,
             sizeof(notification.hexPreview) - index * 2, "%02x", data[index]);
  }

  portENTER_CRITICAL(&callbackMux_);
  if (commandDropped) ++working_.commandDrops;
  const uint8_t slot = working_.notificationWriteIndex;
  working_.notifications[slot] = notification;
  working_.notificationWriteIndex = (slot + 1) % kMaxNotifications;
  if (working_.notificationCount < kMaxNotifications) ++working_.notificationCount;
  else ++working_.notificationDrops;
  notificationDirty_ = true;
  portEXIT_CRITICAL(&callbackMux_);
}

void BleManager::publish(bool refreshHeap) {
  working_.remembered=ble_peer::valid(rememberedPeer_);working_.autoPaused=retry_.paused();
  portENTER_CRITICAL(&callbackMux_);
  if (refreshHeap) {
    working_.heapFreeBytes = ESP.getFreeHeap();
    working_.heapMinimumBytes = ESP.getMinFreeHeap();
    working_.heapLargestBlockBytes =
        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  }
  working_.updatedAtMs = millis();
  ++working_.sequence;
  if (working_.sequence == 0) ++working_.sequence;
  Snapshot copy = working_;
  portEXIT_CRITICAL(&callbackMux_);
  if (snapshotQueue_) xQueueOverwrite(snapshotQueue_, &copy);
}

void BleManager::setState(State state, Error error) {
  working_.state = state;
  working_.error = error;
  publish();
}

bool BleManager::isBusy(State state) {
  return state == State::kScanning || state == State::kConnecting ||
         state == State::kDisconnecting;
}

bool BleManager::isConnected(State state) {
  return state == State::kConnected;
}

const char* BleManager::stateName(State state) {
  switch (state) {
    case State::kStopped: return "stopped";
    case State::kIdle: return "idle";
    case State::kScanning: return "scanning";
    case State::kConnecting: return "connecting";
    case State::kConnected: return "connected";
    case State::kDisconnecting: return "disconnecting";
    case State::kError: return "error";
  }
  return "unknown";
}

const char* BleManager::errorName(Error error) {
  switch (error) {
    case Error::kNone: return "none";
    case Error::kAlreadyStarted: return "already_started";
    case Error::kQueueCreateFailed: return "queue_create_failed";
    case Error::kTaskCreateFailed: return "task_create_failed";
    case Error::kStackInitFailed: return "stack_init_failed";
    case Error::kBusy: return "busy";
    case Error::kStaleSelection: return "stale_selection";
    case Error::kInvalidSelection: return "invalid_selection";
    case Error::kScanFailed: return "scan_failed";
    case Error::kClientCreateFailed: return "client_create_failed";
    case Error::kConnectFailed: return "connect_failed";
    case Error::kDisconnected: return "disconnected";
    case Error::kGattDiscoveryFailed: return "gatt_discovery_failed";
    case Error::kPeerStorageFailed: return "peer_storage_failed";
  }
  return "unknown";
}
