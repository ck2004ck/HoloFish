// Production controller, simulated rapid hand movement; not a hardware measurement.
#define main previousFeederRegressionMain
#include "feeder_runtime.cpp"
#undef main
void fastPour(bool food,float target){
 hold(80);selectMode(food);runFor(500,0);hold(1000);central.fishTotal=3;fishFull=false;
 const auto before=food?feedCount:fishCount;
 runFor(120,target);hold(5000);
 printf("FAST mode=%s valid=%d angle=%.1f active=%d count=%u message=%s\n",food?"feed":"fish",filter.pose.valid,filter.pose.angle,gate.active(),(food?feedCount:fishCount)-before,message);
 EXPECT((food?feedCount:fishCount)>before);
}
int main(){M5.Imu.input.accel.y=1;setup();hold(1200);link(true);hold(1700);EXPECT(ready);for(bool food:{true,false})for(float angle:{125.f,-125.f})fastPour(food,angle);printf("PASS rapid turns in both directions: ordinary feed/fish resume without the beta5 motion latch\n");}
