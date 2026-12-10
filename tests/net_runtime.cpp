// Runs production controller/Gate/Scene/UI; hardware and BLE are local doubles.
#define main previousFeederRegressionMain
#include "feeder_runtime.cpp"
#undef main
void upright(){runFor(500,0);hold(900);}
void scoopKey(unsigned duration){M5.BtnA.down=true;M5.BtnA.pressed=true;hold(duration);}
void releaseKey(){M5.BtnA.down=false;hold(40);}
void gateChecks(){
 EXPECT(pour::operationValid('R'));pour::Frame f;f.kind=pour::Kind::Request;f.operation='R';f.session=1;f.sequence=1;
 uint8_t bytes[pour::kPacketBytes];pour::encode(f,bytes);pour::Frame out;EXPECT(pour::decode(bytes,sizeof(bytes),out));
 auto ack=pour::reply(f,pour::Result::Empty,0);pour::encode(ack,bytes);EXPECT(pour::decode(bytes,sizeof(bytes),out)&&out.result==pour::Result::Empty);
}
int main(int argc,char**){
 gateChecks();saveFrames=argc>1;M5.Imu.input.accel.y=1;setup();hold(1200);link(true);hold(1700);EXPECT(ready);
 M5.BtnB.pressed=true;hold(700);EXPECT(!feed&&!scoop);M5.BtnB.pressed=true;hold(700);EXPECT(scoop&&scene.scoop);dumpFrame("net-upright");
 const auto initial=central.requests;
 // No posture can automatically remove a fish: upright, either roll, pitch or inverted.
 for(float angle:{129.f,131.f,145.f,-145.f,180.f,0.f}){runFor(200,angle);hold(1600);}
 for(float angle:{145.f,-145.f,180.f,0.f}){pitchFor(200,angle);hold(1600);}
 EXPECT(central.requests==initial&&scoopCount==0&&!gate.active()&&central.fishTotal==3);
 M5.Imu.fresh=false;releaseKey();scoopKey(1100);EXPECT(central.requests==initial+1&&scoopCount==1&&scene.caught);dumpFrame("net-caught");hold(2000);EXPECT(central.requests==initial+1);releaseKey();
 // Empty result is not latched permanently in manual-only scoop. Retry after adding fish.
 central.fishTotal=0;const auto noSound=sounds(1500);scoopKey(1100);releaseKey();EXPECT(scoopEmpty&&!protocolFault&&sounds(1500)==noSound);
 central.fishTotal=3;const auto beforeRetry=central.requests;scoopKey(1100);releaseKey();EXPECT(central.requests==beforeRetry+1&&scoopCount==2&&!scoopEmpty);
 const auto empty=central.requests;
 // Long press works without IMU, short press never removes; held key never repeats.
 upright();M5.Imu.fresh=false;central.fishTotal=3;releaseKey();scoopKey(650);releaseKey();EXPECT(central.requests==empty);
 scoopKey(1100);EXPECT(central.requests==empty+1&&scoopCount==3);hold(3000);EXPECT(central.requests==empty+1);releaseKey();
 // A held key inherited from another mode must be released before scoop can arm.
 selectMode(true);M5.BtnA.down=true;M5.BtnB.pressed=true;hold(100);M5.BtnB.pressed=true;hold(1200);EXPECT(scoop);const auto inherited=central.requests;hold(1400);EXPECT(central.requests==inherited);
 releaseKey();scoopKey(1100);EXPECT(central.requests==inherited+1);releaseKey();
 // Pending KEY2 cannot discard a removal or change mode. Duplicate ACK no sound.
 central.holdReplies=true;hold(500);scoopKey(1000);EXPECT(pending&&scoop);const auto waiting=central.requests;
 M5.BtnB.pressed=true;hold(100);EXPECT(pending&&scoop&&central.requests==waiting);
 central.holdReplies=false;const auto old=central.held.back();for(auto ack:central.held)central.ack(ack);central.held.clear();hold(100);const auto done=scoopCount,sounded=sounds(1500);
 central.ack(old);hold(100);EXPECT(scoopCount==done&&sounds(1500)==sounded);releaseKey();
 // Lost removal ACK never replays or sounds, even while the key is held.
 central.fishTotal=3;central.dropNext=true;hold(500);scoopKey(3000);EXPECT(uncertain&&!pending);const auto lost=central.requests;hold(2500);EXPECT(central.requests==lost&&scoopCount==done);releaseKey();
 link(false);hold(60);scoopKey(1200);EXPECT(central.requests==lost);releaseKey();
 // Rotation of the net frame is never driven by IMU; catch stays bounded.
 feeder_physics::Scene net;net.reset(false);net.scoop=true;net.particles[0].x=net.particles[0].y=0;net.resolve(true);
 feeder_physics::Pose pose;pose.x=.8f;pose.y=-.6f;pose.shakeX=1;pose.shakeY=-1;
 for(int i=0;i<500;++i){net.step(pose,.02f);EXPECT(fabsf(net.particles[0].x)<=10&&fabsf(net.particles[0].y)<=8);}
 ui.draw(net,true,true,false,"test",scoopCount,0);EXPECT(lgfx::LovyanGFX::lastVesselAngle()==0);
 printf("PASS KEY1-only scoop, NO angle trigger; empty retry after add; KEY1 800ms/no-repeat; inherited hold; pending mode; duplicate/lost ACK; offline; fixed net\n");
 printf("PASS %u net/controller assertions; simulated %u ms, %u requests\n",assertions,millis(),central.requests);
}
