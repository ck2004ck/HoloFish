#pragma once
#include "M5Unified.h"
struct BLECharacteristic;
struct BLECharacteristicCallbacks {virtual ~BLECharacteristicCallbacks(){}virtual void onWrite(BLECharacteristic*){}};
struct BLECharacteristic {
 enum {PROPERTY_NOTIFY=1,PROPERTY_READ=2,PROPERTY_WRITE=4};
 std::vector<uint8_t> value;std::vector<std::vector<uint8_t>> notifications;BLECharacteristicCallbacks* callbacks=nullptr;
 void setValue(uint8_t* p,size_t n){value.assign(p,p+n);}void notify(){notifications.push_back(value);}
 void addDescriptor(void*){}void setCallbacks(BLECharacteristicCallbacks* c){callbacks=c;}
 std::string getValue(){return std::string(value.begin(),value.end());}
};
struct BLEServer;
struct BLEServerCallbacks{virtual ~BLEServerCallbacks(){}virtual void onConnect(BLEServer*){}virtual void onDisconnect(BLEServer*){}};
struct BLEService {BLECharacteristic* createCharacteristic(const char*,unsigned){return new BLECharacteristic;}void start(){}};
struct BLEServer {BLEServerCallbacks* callbacks=nullptr;void setCallbacks(BLEServerCallbacks* c){callbacks=c;}BLEService* createService(const char*){return new BLEService;}};
struct BLEAdvertising {void addServiceUUID(const char*){}void start(){}};
struct BLEDevice {static void init(const char*){}static BLEServer* createServer(){return new BLEServer;}static BLEAdvertising* getAdvertising(){static BLEAdvertising a;return &a;}static void startAdvertising(){}};
