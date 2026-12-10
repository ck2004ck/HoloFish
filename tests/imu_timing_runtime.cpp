// Fresh sensor packets with deliberately slow display/I2C scheduling, not hardware performance measurements.
#define main previousFeederRegressionMain
#include "feeder_runtime.cpp"
#undef main
void filterGapChecks(){
 using namespace feeder_physics;
 for(float dt:{.12f,.2f,.5f,2.f}){
  ImuFilter f;for(int i=0;i<100;++i)f.sample(vec(0,1,0),vec(0,0,0),.01f,true);
  const float a=125*.0174532925f;f.sample(vec(-sinf(a),cosf(a),0),vec(0,0,-360),dt,true);
  EXPECT(f.pose.valid&&f.recoveredGap&&f.accelOnly&&fabsf(f.pose.angle-125)<.01f);
 }
 ImuFilter f;for(int i=0;i<10;++i)f.sample(vec(0,1,0),vec(0,0,0),2,true);EXPECT(!f.pose.calibrated);
 for(int i=0;i<30;++i)f.sample(vec(0,1,0),vec(0,0,0),2,true);EXPECT(f.pose.calibrated);
 f.sample(vec(0,1.8f,0),vec(0,0,0),.2f,true);EXPECT(!f.pose.valid&&f.error==ImuFilter::Error::GapMotion);
 f.sample(vec(NAN,1,0),vec(0,0,0),.01f,true);EXPECT(!f.pose.valid&&f.error==ImuFilter::Error::BadAccel);
 f.sample(vec(0,1,0),vec(NAN,0,0),.01f,true);EXPECT(!f.pose.valid&&f.error==ImuFilter::Error::BadGyro);
 f.sample(vec(0,1,0),vec(NAN,0,0),.01f,true,false);EXPECT(f.pose.valid&&f.accelOnly);
 f.sample(vec(0,1,0),vec(0,0,0),.2f,false);EXPECT(!f.pose.valid&&f.error==ImuFilter::Error::MissingSample);
 printf("PASS gap recovery uses fresh near-1g acceleration, never stale gyro extrapolation; calibration credit bounded; bad/stale data rejected\n");
}
void exerciseFish(unsigned displayCost,unsigned readCost,unsigned mask){
 hostFrameDelayMs()=0;M5.Imu.readCostMs=0;M5.Imu.mask=3;M5.Imu.fresh=true;
 runFor(500,0);hold(2600);central.fishTotal=3;fishFull=false;
 hostFrameDelayMs()=displayCost;M5.Imu.readCostMs=readCost;M5.Imu.mask=mask;
 const unsigned before=fishCount;runFor(500,125);hold(6500);
 printf("TIMING display=%ums read=%ums mask=%u valid=%d fish=%u accelOnly=%d\n",displayCost,readCost,mask,filter.pose.valid,fishCount-before,filter.accelOnly);
 EXPECT(filter.pose.valid&&fishCount>before);
}
int main(){
 filterGapChecks();M5.Imu.input.accel.y=1;setup();hold(1000);EXPECT(filter.pose.calibrated);link(true);hold(1600);EXPECT(ready);
 M5.BtnB.pressed=true;hold(400);EXPECT(!feed);
 for(unsigned cost:{40u,80u,120u,200u})exerciseFish(cost,0,3);
 exerciseFish(120,0,1); // Acceleration keeps updating while gyro flags stop.
 exerciseFish(80,60,3); // Read timestamp must be taken after I2C completes.
 const unsigned stopped=central.requests;M5.Imu.mask=2;hold(1300);EXPECT(central.requests==stopped);
 bool staleShown=false;for(const auto& label:M5.Display.labels)if(label.value=="IMU 暂无新数据")staleShown=true;EXPECT(staleShown);
 M5.Imu.mask=0;hold(500);EXPECT(central.requests==stopped);
 M5.Imu.mask=3;M5.Imu.input.accel.y=0; // driveFor will supply proper vectors; inject a NaN directly for a loop.
 M5.Imu.input.accel.x=NAN;delay(8);loop();central.service();EXPECT(!filter.pose.valid&&filter.error==feeder_physics::ImuFilter::Error::BadAccel);
 hold(1300);EXPECT(central.requests==stopped); // Recovery while still tilted must not auto-resume.
 exerciseFish(120,0,3);
 // Missing sensors never prevent an explicit KEY1 operation or fake automatic data.
 central.fishTotal=3;fishFull=false;M5.Imu.mask=0;hold(1200);const unsigned keyBefore=central.requests,keyCount=fishCount;
 M5.BtnA.pressed=true;hold(500);EXPECT(central.requests==keyBefore+1&&fishCount==keyCount+1);
 // A genuine very long acquisition gap blocks auto until upright, not a hidden error.
 M5.Imu.mask=3;hostFrameDelayMs()=0;M5.Imu.readCostMs=600;const unsigned paused=central.requests;hold(2200);EXPECT(central.requests==paused&&!gate.active());
 hostFrameDelayMs()=0;M5.Imu.readCostMs=0;
 printf("PASS slow display + separate sensor rates + I2C latency + real stale/invalid data + recovery re-arm + KEY1 independence\n");
 printf("PASS %u timing/controller assertions; simulated %u ms, %u requests\n",assertions,millis(),central.requests);
}
