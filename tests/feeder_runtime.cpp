// Executes the real feeder setup()/loop() with local sensor/BLE/display doubles.
#include "../feeder/src/main.cpp"
#include <stdlib.h>
static unsigned assertions=0;
#define EXPECT(x) do{++assertions;if(!(x)){fprintf(stderr,"FAIL feeder line %d: %s (t=%u msg=%s)\n",__LINE__,#x,millis(),message);exit(1);}}while(0)
struct Central {
 pour::Receiver receiver;unsigned seen=0,requests=0,appliedFeed=0,appliedFish=0,fishTotal=3;
 bool fullFeed=false,dropNext=false,holdReplies=false,busyNext=false;std::vector<pour::Frame> held;
 std::vector<uint32_t> requestTimes;
 void ack(const pour::Frame& response){
  BLECharacteristic characteristic;uint8_t packet[pour::kPacketBytes];pour::encode(response,packet);
  characteristic.setValue(packet,sizeof(packet));AckCallbacks callbacks;static_cast<BLECharacteristicCallbacks*>(&callbacks)->onWrite(&characteristic);
 }
 void service(){
  while(seen<commandCharacteristic->notifications.size()){
   const auto& packet=commandCharacteristic->notifications[seen++];pour::Frame request,response;
   EXPECT(pour::decode(packet.data(),packet.size(),request));
   if(receiver.prepare(request,response)){
    ++requests;requestTimes.push_back(millis());pour::Result result=pour::Result::Applied;
    if(busyNext){busyNext=false;result=pour::Result::Busy;}else if(request.operation=='F'){if(fullFeed)result=pour::Result::Full;else ++appliedFeed;}
    else if(request.operation=='R'){if(!fishTotal)result=pour::Result::Empty;else --fishTotal;}
    else {if(fishTotal>=17)result=pour::Result::Full;else{++fishTotal;++appliedFish;}}
    response=receiver.finish(request,result,request.operation=='F'?0:fishTotal);
    if(dropNext){dropNext=false;continue;}
   }
   if(response.kind==pour::Kind::Ack){if(holdReplies)held.push_back(response);else ack(response);}
  }
 }
} central;
static float sensorAngle=0;
static bool pitchMode=false;
static bool saveFrames=false;
void dumpFrame(const char* name){
 if(!saveFrames)return;
 std::string base=std::string(".tools/preview/")+name;
 FILE* f=fopen((base+".ppm").c_str(),"wb");EXPECT(f);fprintf(f,"P6\n135 240\n255\n");
 for(uint16_t c:M5.Display.pixels){unsigned char rgb[]={static_cast<unsigned char>(((c>>11)&31)*255/31),static_cast<unsigned char>(((c>>5)&63)*255/63),static_cast<unsigned char>((c&31)*255/31)};fwrite(rgb,1,3,f);}fclose(f);
 f=fopen((base+".txt").c_str(),"wb");EXPECT(f);
 for(const auto& l:M5.Display.labels)fprintf(f,"%d\t%d\t%d\t%d\t%u\t%d\t%s\n",l.x,l.y,l.size,l.tiny,l.color,l.center,l.value.c_str());fclose(f);
}
void driveFor(unsigned duration,float target,bool pitch){
 pitchMode=pitch;
 const uint32_t start=millis();const float from=sensorAngle;const float rate=duration?((target-from)*1000.0f/duration):0;
 while(uint32_t(millis()-start)<duration){
  const float t=std::min(1.0f,float(millis()-start)/duration);sensorAngle=from+(target-from)*t;
  const float rad=sensorAngle*0.0174532925f;
  M5.Imu.input.accel.x=pitch?0:-sinf(rad);M5.Imu.input.accel.y=cosf(rad);M5.Imu.input.accel.z=pitch?sinf(rad):0;
  M5.Imu.input.gyro.z=pitch?0:-rate;M5.Imu.input.gyro.x=pitch?-rate:0;M5.Imu.input.gyro.y=0;
  loop();central.service();
 }
 sensorAngle=target;
}
void runFor(unsigned ms,float target){driveFor(ms,target,false);}
void pitchFor(unsigned ms,float target){driveFor(ms,target,true);}
void hold(unsigned ms){driveFor(ms,sensorAngle,pitchMode);}
void selectMode(bool food){for(int i=0;i<3&&(feed!=food||scoop);++i){M5.BtnB.pressed=true;hold(80);}EXPECT(feed==food&&!scoop);}
unsigned sounds(unsigned frequency){unsigned n=0;for(auto t:M5.Buzzer.tones)if(t.frequency==frequency)++n;return n;}
void link(bool up){ServerCallbacks callbacks;auto* base=static_cast<BLEServerCallbacks*>(&callbacks);if(up)base->onConnect(nullptr);else base->onDisconnect(nullptr);}
void fixedUiChecks(){
 FeederUi display;display.begin();feeder_physics::Scene contents;contents.reset(false);
 for(float angle:{0.0f,1.57f,2.18f,3.14f,-2.18f}){
  contents.gx=sinf(angle);contents.gy=cosf(angle);contents.rotation=angle;
  display.draw(contents,true,true,false,"test",0,0);
  EXPECT(lgfx::LovyanGFX::lastVesselAngle()==0);
 }
 for(int level:{0,5,80,100,-1}){
  M5.Power.level=level;hostTime()+=5001;display.draw(contents,true,true,false,"test",0,0);
  bool found=false;char text[6];if(level<0)snprintf(text,sizeof(text),"--%%");else snprintf(text,sizeof(text),"%d%%",level);
  for(const auto& l:M5.Display.labels)if(l.value==text){found=true;EXPECT(l.center&&l.tiny&&l.x==109&&l.y==7);}
  EXPECT(found);
  // Rounded corner is not painted; the straight top edge still exists.
  EXPECT(M5.Display.pixels[4*135+91]!=0xf79b);
  EXPECT(M5.Display.pixels[4*135+109]==0xf79b||(level>=0&&level<=20));
 }
 M5.Power.level=80;
 for(bool food:{false,true}){
  contents.reset(food);contents.beginKeyOutlet();contents.resolve(true);
  display.draw(contents,true,true,false,"test",0,0);const auto visible=M5.Display.pixels;
  contents.stream.active=false;display.draw(contents,true,true,false,"test",0,0);
  unsigned changes=0;for(int y=87;y<124;++y)for(int x=45;x<90;++x)if(visible[y*135+x]!=M5.Display.pixels[y*135+x])++changes;
  printf("OUTLET food=%d changes=%u y=%.1f\n",food,changes,contents.stream.y);EXPECT(changes>5); // The mouth and escaping fish/food are not clipped away.
 }
 EXPECT(M5.Speaker.tones.empty());
 printf("PASS fixed vessel at five attitudes; rounded battery with 0/5/80/100/unknown percentages; no PCM playback\n");
}
void captureOutlet(const char* name){
 for(unsigned t=0;t<6000;t+=8){hold(8);bool fresh=scene.stream.active&&scene.stream.confirmed&&scene.stream.age<.06f;
  for(const auto& t:scene.trails)fresh|=t.active&&t.confirmed&&t.age<.06f;
  if(fresh){hold(32);dumpFrame(name);return;}}
 EXPECT(false);
}
void controllerDirections(){
 runFor(500,0);hold(650);const unsigned beforeFeed=feedCount;runFor(500,-125);hold(2000);
 EXPECT(feedCount>beforeFeed&&filter.pose.x<-.7f);captureOutlet("feed-left");runFor(500,0);hold(650);
 M5.BtnB.pressed=true;hold(650);EXPECT(!feed);central.fishTotal=3;const unsigned beforeFish=fishCount;
 runFor(500,-125);for(int i=0;i<1400&&fishCount==beforeFish;++i)hold(8);EXPECT(fishCount>beforeFish);captureOutlet("fish-left");runFor(500,0);hold(650);
 for(float pitch:{125.f,-125.f}){
  central.fishTotal=3;const unsigned count=fishCount;pitchFor(500,pitch);for(int i=0;i<1400&&fishCount==count;++i)hold(8);
  EXPECT(fishCount>count&&fabsf(filter.pose.x)<.05f);captureOutlet(pitch>0?"fish-front":"fish-back");pitchFor(500,0);hold(2600);
 }
 EXPECT(sounds(2000)==fishCount&&sounds(3200)==feedCount);
 selectMode(true);hold(650);
 printf("PASS actual controller leftward feed/fish and forward/backward fish tilt; confirmed outlet visibility\n");
}
void key1Checks(){
 M5.Imu.fresh=false;filter=feeder_physics::ImuFilter{};central.fishTotal=3;central.fullFeed=false;
 for(bool wantFeed:{true,false}){
  selectMode(wantFeed);
  hold(500);const unsigned before=central.requests,count=wantFeed?feedCount:fishCount,sound=sounds(wantFeed?3200:2000);
  M5.BtnA.pressed=true;hold(80); // allow the next 33ms UI frame after asynchronous ACK
  EXPECT(central.requests==before+1);EXPECT((wantFeed?feedCount:fishCount)==count+1);
  EXPECT(sounds(wantFeed?3200:2000)==sound+1);EXPECT(!manual&&!pending&&scene.stream.active&&scene.stream.confirmed);
  bool shown=false;for(const auto& label:M5.Display.labels)if(label.value=="倒入成功")shown=true;EXPECT(shown);
  dumpFrame(wantFeed?"key1-feed":"key1-fish");
  M5.BtnA.pressed=true;hold(40);EXPECT(central.requests==before+1);hold(650);EXPECT(central.requests==before+1);
 }
 // Full fish and failed ACKs never produce successful counts or sounds.
 central.fishTotal=17;const unsigned fullCount=fishCount,fullSound=sounds(2000);M5.BtnA.pressed=true;hold(80);
 EXPECT(fishFull&&fishCount==fullCount&&sounds(2000)==fullSound);hold(500);
 M5.BtnA.pressed=true;const unsigned fullRequests=central.requests;hold(80);EXPECT(central.requests==fullRequests);
 selectMode(true);hold(650);
 central.dropNext=true;const unsigned lost=central.requests,lostCount=feedCount,lostSound=sounds(3200);M5.BtnA.pressed=true;hold(2100);
 EXPECT(uncertain&&!pending&&!manual&&central.requests==lost+1);EXPECT(feedCount==lostCount&&sounds(3200)==lostSound);
 M5.BtnA.pressed=true;hold(600);EXPECT(central.requests==lost+1);
 link(false);hold(80);M5.BtnA.pressed=true;hold(80);EXPECT(central.requests==lost+1);
 link(true);central.receiver.reset();hold(1600);EXPECT(ready&&!uncertain&&!filter.pose.calibrated);
 // A pending key action cannot be duplicated or silently discarded by KEY2.
 central.holdReplies=true;M5.BtnA.pressed=true;hold(40);EXPECT(pending&&manual);const unsigned held=central.requests;
 M5.BtnA.pressed=true;M5.BtnB.pressed=true;hold(40);EXPECT(feed&&pending&&central.requests==held);
 central.holdReplies=false;for(auto response:central.held)central.ack(response);central.held.clear();hold(80);
 EXPECT(!pending&&!manual&&feedCount==lostCount+1&&sounds(3200)==lostSound+1);
 printf("PASS KEY1 feed/fish without calibrated/fresh IMU; one press/one action; cooldown, full, timeout, offline, pending KEY2 and confirmation-only feedback\n");
}
int main(int argc,char**){
 saveFrames=argc>1;M5.Imu.input.accel.y=1;setup();hold(1000);EXPECT(filter.pose.calibrated);
 link(true);hold(1600);EXPECT(ready);dumpFrame("feed-upright");
 const unsigned baseline=central.requests;runFor(500,75);hold(700);EXPECT(central.requests==baseline);runFor(500,0);hold(650);
 runFor(500,125);hold(8000);for(int i=0;i<100&&pending;++i)hold(8);EXPECT(feedCount>=6&&feedCount==central.appliedFeed);EXPECT(sounds(3200)==feedCount);dumpFrame("feed-tilted");
 for(size_t i=1;i<central.requestTimes.size();++i)EXPECT(central.requestTimes[i]-central.requestTimes[i-1]>=100);
 runFor(500,0);hold(500);const unsigned stopped=central.requests;hold(1500);EXPECT(central.requests==stopped);
 // Full food: rejected actions never sound or count. Availability resumes without replay.
 central.fullFeed=true;const unsigned noFood=feedCount,noSound=sounds(3200);runFor(500,125);hold(2500);
 EXPECT(feedCount==noFood&&sounds(3200)==noSound);central.fullFeed=false;hold(2200);EXPECT(feedCount>noFood);
 runFor(500,0);hold(650);
 // Drop one successful ACK: no automatic retransmission or continuing while held.
 central.dropNext=true;const unsigned beforeDrop=central.requests;runFor(500,125);hold(6500);
 EXPECT(uncertain&&!pending&&central.requests==beforeDrop+1);const unsigned noReplay=central.requests;hold(1500);EXPECT(central.requests==noReplay);
 runFor(500,0);hold(500);EXPECT(!uncertain);
 const unsigned singleBefore=central.appliedFeed;M5.BtnA.pressed=true;hold(3200);EXPECT(central.appliedFeed==singleBefore+1&&!manual);hold(1000);EXPECT(central.appliedFeed==singleBefore+1);
 // B is still blocked until physical upright. Fish full at 17 stops repeated commands.
 M5.BtnB.pressed=true;hold(650);EXPECT(!feed);dumpFrame("fish-upright");runFor(500,125);hold(4000);dumpFrame("fish-tilted");hold(6000);
 for(int cycle=0;cycle<5&&!fishFull;++cycle){runFor(500,0);hold(2600);runFor(500,150);hold(7000);}
 EXPECT(central.fishTotal==17&&fishFull&&fishCount==14&&sounds(2000)==fishCount);
 const unsigned atFull=central.requests;hold(2000);EXPECT(central.requests==atFull);
 selectMode(true);hold(1500);EXPECT(feed&&central.requests==atFull);runFor(500,0);hold(650);
 // Old-session acknowledgements may not confirm a new connection or replay an action.
 central.holdReplies=true;M5.BtnA.pressed=true;hold(40);EXPECT(pending);
 link(false);hold(100);const unsigned detached=central.requests;EXPECT(!ready&&!pending);link(true);central.receiver.reset();central.holdReplies=false;hold(1600);
 EXPECT(ready&&central.requests==detached);const unsigned soundBefore=sounds(3200);
 for(auto response:central.held)central.ack(response);central.held.clear();hold(1200);EXPECT(sounds(3200)==soundBefore&&central.requests==detached);
 runFor(500,0);hold(650);M5.Imu.fresh=false;runFor(500,125);hold(800);EXPECT(central.requests==detached);M5.Imu.fresh=true;
 controllerDirections();
 key1Checks();
 fixedUiChecks();
 printf("PASS actual feeder controller: confirmation-only audio, continuous tilt, full capacity, A/B, timeout, disconnect, old ACK and invalid IMU\n");
 printf("PASS %u feeder runtime assertions; simulated %u ms, %u requests\n",assertions,millis(),central.requests);
 return 0;
}
