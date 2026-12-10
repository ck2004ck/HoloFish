#define main previousFeederRegressionMain
#include "feeder_runtime.cpp"
#undef main
int main(){
 using namespace feeder_physics;Scene grains;grains.reset(true);EXPECT(grains.count()==63);
 unsigned below=0;for(int i=0;i<grains.count();++i){auto& p=grains.particles[i];EXPECT(Scene::inside(true,p.x,p.y));below+=p.y>0;}
 EXPECT(below==63);Pose rest;for(int i=0;i<300;++i)grains.step(rest,.01f);
 float average=0;for(int i=0;i<grains.count();++i)average+=grains.particles[i].y;
 EXPECT(average/grains.count()>15);EXPECT(!grains.canOpen());
 float low=100,high=-100;unsigned overlap=0;
 for(int i=0;i<grains.count();++i){low=fminf(low,grains.particles[i].y);high=fmaxf(high,grains.particles[i].y);
  for(int j=0;j<i;++j){float dx=grains.particles[i].x-grains.particles[j].x,dy=grains.particles[i].y-grains.particles[j].y;overlap+=dx*dx+dy*dy<9;}}
 printf("PILE height=%.1f severe-overlaps=%u\n",high-low,overlap);EXPECT(high-low>15&&overlap==0);
 M5.Imu.input.accel.y=1;setup();hold(1200);link(true);hold(1700);EXPECT(ready);
 const unsigned before=feedCount;runFor(500,125);hold(18000);
 EXPECT(feedCount>before+14&&sounds(3200)==feedCount);EXPECT(scene.stock()<scene.count());
 unsigned shortGaps=0;for(size_t i=1;i<central.requestTimes.size();++i){auto gap=central.requestTimes[i]-central.requestTimes[i-1];EXPECT(gap>=100);shortGaps+=gap<650;}
 printf("BURST applied=%u short-gaps=%u stock=%u\n",feedCount-before,shortGaps,scene.stock());EXPECT(shortGaps>0);
 runFor(400,0);hold(500);const unsigned stop=central.requests;hold(1500);EXPECT(central.requests==stop);
 central.fullFeed=true;runFor(500,125);hold(2000);const auto fullCount=feedCount;hold(1800);EXPECT(feedCount==fullCount&&sounds(3200)==fullCount);
 central.fullFeed=false;hold(2500);EXPECT(feedCount>fullCount);
 runFor(400,0);hold(500);central.holdReplies=true;M5.BtnA.pressed=true;hold(40);EXPECT(pending);
 unsigned held=central.requests;runFor(400,0);hold(100);EXPECT(central.requests==held);
 central.holdReplies=false;for(auto ack:central.held)central.ack(ack);central.held.clear();hold(400);EXPECT(!pending);
 const auto halted=central.requests;hold(1200);EXPECT(central.requests==halted);
 central.dropNext=true;runFor(400,125);hold(6000);EXPECT(uncertain);const auto lost=central.requests;hold(1500);EXPECT(central.requests==lost);
 runFor(400,0);hold(800);const auto key=feedCount;M5.BtnA.pressed=true;hold(80);EXPECT(feedCount==key+1);
 runFor(400,0);hold(800);central.busyNext=true;
 const auto busyCount=feedCount,busySound=sounds(3200);const int busyStock=scene.stock();M5.BtnA.pressed=true;hold(80);
 EXPECT(!pending&&feedCount==busyCount&&sounds(3200)==busySound&&scene.stock()==busyStock);
 // Rejecting the delayed ACK while upright must not emit queued/catch-up actions.
 const auto busyRequests=central.requests;hold(1000);EXPECT(central.requests==busyRequests);
 printf("PASS dense bottom pile, neck crossings, angle/material-dependent flow, overlapping confirmed grains, bounded/ACK audio, stop/full/recovery/pending/lost ACK, KEY1 remains single\n");
 printf("PASS %u material-flow assertions\n",assertions);
}
