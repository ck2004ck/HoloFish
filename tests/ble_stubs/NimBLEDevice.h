#pragma once
#include <Arduino.h>
#include <string>
#include <vector>
constexpr uint8_t BLE_ADDR_PUBLIC=0,BLE_ADDR_RANDOM=1,BLE_ADDR_PUBLIC_ID=2,BLE_ADDR_RANDOM_ID=3;
class NimBLEUUID{std::string s;public:NimBLEUUID(const char* p):s(p){}NimBLEUUID(uint16_t n):s(std::to_string(n)){}std::string toString()const{return s;}bool equals(const NimBLEUUID& r)const{return s==r.s;}bool operator==(const NimBLEUUID& r)const{return s==r.s;}};
class NimBLEAddress{std::string s;uint8_t t=0;public:NimBLEAddress(){}NimBLEAddress(std::string a,uint8_t type=0):s(a),t(type){}std::string toString()const{return s;}uint8_t getType()const{return t;}};
struct BleMock {std::string available="aa:bb:cc:dd:ee:01";bool advertised=true,service=true,subscribe=true,write=true;unsigned scans=0,stops=0,connects=0,inventories=0,writes=0;uint8_t connectedType=255;};inline BleMock& bm(){static BleMock m;return m;}
class NimBLEClient;class NimBLERemoteService;class NimBLERemoteCharacteristic;
using Notify=void(*)(NimBLERemoteCharacteristic*,uint8_t*,size_t,bool);
class NimBLEClientCallbacks{public:virtual ~NimBLEClientCallbacks(){}virtual void onConnect(NimBLEClient*){}virtual void onDisconnect(NimBLEClient*){}};
class NimBLERemoteCharacteristic{public:std::string uuid;NimBLERemoteService* svc;bool notify;Notify callback=nullptr;NimBLERemoteCharacteristic(std::string u,NimBLERemoteService* s,bool n):uuid(u),svc(s),notify(n){}
 bool canRead(){return true;}bool canWrite(){return !notify;}bool canWriteNoResponse(){return false;}bool canNotify(){return notify;}bool canIndicate(){return false;}uint16_t getHandle(){return notify?10:11;}NimBLEUUID getUUID(){return NimBLEUUID(uuid.c_str());}NimBLERemoteService* getRemoteService(){return svc;}
 bool subscribe(bool,Notify c,bool){callback=c;return bm().subscribe;}bool writeValue(uint8_t*,size_t,bool){++bm().writes;return bm().write;}
};
class NimBLERemoteService{public:NimBLERemoteCharacteristic command,ack;std::vector<NimBLERemoteCharacteristic*> chars;
 NimBLERemoteService():command("beb5483e-36e1-4688-b7f5-ea07361b26a8",this,true),ack("beb5483e-36e1-4688-b7f5-ea07361b26a9",this,false),chars{&command,&ack}{}
 NimBLEUUID getUUID(){return NimBLEUUID("4fafc201-1fb5-459e-8fcc-c5c9c331914b");}uint16_t getStartHandle(){return 1;}
 NimBLERemoteCharacteristic* getCharacteristic(const char* uuid){return command.uuid==uuid?&command:ack.uuid==uuid?&ack:nullptr;}
 std::vector<NimBLERemoteCharacteristic*>* getCharacteristics(bool){return &chars;}
};
class NimBLEClient{public:NimBLEAddress peer;bool linked=false;NimBLERemoteService service;std::vector<NimBLERemoteService*> services;NimBLEClient(NimBLEAddress a):peer(a),services{&service}{}
 void setClientCallbacks(NimBLEClientCallbacks*,bool){}void setConnectTimeout(uint8_t){}bool connect(bool){++bm().connects;bm().connectedType=peer.getType();return linked=peer.toString()==bm().available;}
 bool isConnected(){return linked;}void disconnect(){linked=false;}uint16_t getMTU(){return 23;}int getRssi(){return -50;}
 bool discoverAttributes(){++bm().inventories;return true;}std::vector<NimBLERemoteService*>* getServices(){return &services;}
 NimBLERemoteService* getService(const char*){return bm().service?&service:nullptr;}
};
class NimBLEAdvertisedDevice{public:bool haveName(){return true;}std::string getName(){return "FishFeeder";}NimBLEAddress getAddress(){return NimBLEAddress(bm().available,1);}uint8_t getAddressType(){return 1;}int getRSSI(){return -50;}bool haveAppearance(){return false;}uint16_t getAppearance(){return 0;}bool isAdvertisingService(NimBLEUUID u){return u==NimBLEUUID("4fafc201-1fb5-459e-8fcc-c5c9c331914b");}};
class NimBLEAdvertisedDeviceCallbacks{public:virtual void onResult(NimBLEAdvertisedDevice*){}};
class NimBLEScanResults{public:int getCount(){return bm().advertised?1:0;}NimBLEAdvertisedDevice getDevice(int){return {};}};
class NimBLEScan{NimBLEAdvertisedDeviceCallbacks* callback=nullptr;public:void setActiveScan(bool){}void setInterval(unsigned){}void setWindow(unsigned){}void setMaxResults(unsigned){}void setAdvertisedDeviceCallbacks(NimBLEAdvertisedDeviceCallbacks* c,bool){callback=c;}
 NimBLEScanResults start(unsigned,bool){++bm().scans;if(bm().advertised&&callback){NimBLEAdvertisedDevice d;callback->onResult(&d);}return {};}
 bool stop(){++bm().stops;return true;}void clearResults(){}
};
class NimBLEDevice{public:static void init(const char*){}static bool getInitialized(){return true;}static NimBLEScan* getScan(){static NimBLEScan s;return &s;}static NimBLEClient* createClient(NimBLEAddress a){return new NimBLEClient(a);}static void deleteClient(NimBLEClient* c){delete c;}};
