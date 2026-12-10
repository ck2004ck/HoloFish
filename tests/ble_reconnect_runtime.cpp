#include <NimBLEDevice.h>
#include <Preferences.h>
#include <type_traits>
#define private public
#include "../src/ble_manager.cpp"
#undef private
#include <cstdlib>
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"FAIL BLE %d: %s\n",__LINE__,#x);exit(1);}}while(0)
void handshake(BleManager& m,bool written=true){
 bm().write=written;pour::Frame hello;hello.session=123;
 uint8_t packet[pour::kPacketBytes];pour::encode(hello,packet);
 m.captureNotification(&m.client_->service.command,packet,sizeof(packet),true);
 BleManager::FeederRequest request;CHECK(m.feederTakeRequest(request)&&request.frame.kind==pour::Kind::Hello);
 m.feederReply(request,pour::reply(request.frame,pour::Result::Ready,0));m.serviceFeederReplies();
}
int main(){
 using namespace ble_peer;Retry r;r.begin(0);CHECK(!r.due(1199)&&r.due(1200));r.failed(1200);CHECK(!r.due(3199)&&r.due(3200));r.pause();CHECK(!r.due(100000));r.resume(100000);CHECK(r.due(101200));
 auto record=make("aa:bb:cc:dd:ee:01",1);CHECK(valid(record));for(unsigned i=0;i<sizeof(record);++i){auto copy=record;((uint8_t*)&copy)[i]^=1;CHECK(!valid(copy));}
 CHECK(!valid(make("00:00:00:00:00:00",0)));CHECK(!valid(make("ff:ff:ff:ff:ff:ff",1)));CHECK(!valid(make("aa:bb:cc:dd:ee:01",255)));
 BleManager m;CHECK(m.begin());m.networkBusy_.store(false);
 m.autoConnectFeeder();CHECK(m.client_&&bm().scans==1&&bm().stops==1&&bm().inventories==0);
 CHECK(m.feederLink_.load()&&!m.feederTransportReady()&&!valid(m.rememberedPeer_));
 handshake(m,false);CHECK(!m.feederTransportReady()&&!valid(m.rememberedPeer_));
 handshake(m);CHECK(m.feederTransportReady()&&valid(m.rememberedPeer_)&&Preferences::writes()==1);
 handshake(m);CHECK(Preferences::writes()==1);
 const auto epoch=m.feederEpoch();m.disconnectClient();CHECK(!m.feederTransportReady()&&m.feederEpoch()!=epoch);
 const unsigned scans=bm().scans;m.autoConnectFeeder();CHECK(m.client_&&bm().scans==scans&&bm().connectedType==1);handshake(m);
 // Old-epoch reply cannot write or save anything on a new connection.
 BleManager::FeederRequest stale;stale.epoch=epoch;stale.frame=pour::reply(pour::Frame{},pour::Result::Ready,0);const unsigned writes=bm().writes;
 m.feederReply(stale,stale.frame);m.serviceFeederReplies();CHECK(bm().writes==writes);
 BleManager::Command command;command.requestId=72;m.handleDisconnect(command);CHECK(m.retry_.paused()&&!m.client_);
 m.handleScan(command);CHECK(!m.retry_.paused());
 // New address -> cached direct attempt fails, scan finds replacement, not remembered before HELLO.
 bm().available="aa:bb:cc:dd:ee:02";m.autoConnectFeeder();CHECK(m.client_&&bm().scans==scans+2);CHECK(!strcmp(m.rememberedPeer_.address,"aa:bb:cc:dd:ee:01"));
 handshake(m);CHECK(!strcmp(m.rememberedPeer_.address,"aa:bb:cc:dd:ee:02"));
 Preferences::fail()=true;m.handleForget(command);CHECK(m.working_.requestError==BleManager::Error::kPeerStorageFailed&&valid(m.rememberedPeer_));
 Preferences::fail()=false;m.handleForget(command);CHECK(!valid(m.rememberedPeer_)&&!m.peerStore_.isKey("last")&&m.retry_.paused());
 // Persisted record is reloaded by production begin; bad records are rejected.
 auto stored=make("aa:bb:cc:dd:ee:02",1);m.peerStore_.putBytes("last",&stored,sizeof(stored));
 BleManager::owner_=nullptr;BleManager next;CHECK(next.begin()&&valid(next.rememberedPeer_));next.autoConnectFeeder();CHECK(next.client_&&bm().scans==scans+2);next.disconnectClient();
 stored.crc^=1;m.peerStore_.putBytes("last",&stored,sizeof(stored));BleManager::owner_=nullptr;BleManager corrupt;CHECK(corrupt.begin()&&!valid(corrupt.rememberedPeer_));
 bm().advertised=false;bm().available="";corrupt.autoConnectFeeder();CHECK(!corrupt.client_);
 printf("PASS %u BLE assertions: production manager with local NVS/GATT/RTOS doubles; first discovery early-stop, exact address/type direct reconnect, service-only discovery, HELLO/ACK-only persistence, no repeated flash writes, stale epoch, replacement scan, manual pause/resume, forget/failure, record reload/corruption, bounded retry. No hardware connection-time claim.\n",checks);
}
