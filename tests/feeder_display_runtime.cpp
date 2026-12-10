#include <M5Unified.h>
#define private public
#include "../feeder/src/feeder_ui.h"
#undef private
#include <cstdlib>
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"FAIL feeder display %d: %s\n",__LINE__,#x);exit(1);}}while(0)
int main(){
 uint64_t total=0;unsigned frames=0;
 for(int mode=0;mode<3;++mode){
  FeederUi ui;ui.begin();feeder_physics::Scene scene;scene.reset(mode==0);scene.scoop=mode==2;
  feeder_physics::Pose pose;pose.valid=pose.calibrated=true;
  hostSentPixels()=0;
  for(int f=0;f<360;++f){
   const float angle=f*.013f;pose.x=sinf(angle);pose.y=cosf(angle);pose.angle=acosf(pose.y)*57.2957795f;pose.shakeX=sinf(f*.1f)*.2f;
   scene.step(pose,.016667f,true);
   if(!scene.scoop)scene.requestOutlet();
   if(scene.takeCrossing())scene.resolve(true);
   if(scene.scoop&&f==80)scene.resolve(true);
   if(f==110)M5.Power.level=5;
   if(f==180)M5.Power.charging=true;
   delay(17);ui.draw(scene,f>20,f>40,f>100,"显示测试",f/80,f/360.f);
   CHECK(M5.Display.pixels==ui.frame_.pixels);
   CHECK(M5.Display.clipX==0&&M5.Display.clipY==0&&M5.Display.clipW==135&&M5.Display.clipH==240);
   CHECK(lgfx::LovyanGFX::lastVesselAngle()==0);
  }
  const uint64_t sent=hostSentPixels();total+=sent;frames+=360;
  printf("SCENE mode=%d frames=360 transmitted=%.1f%% of whole-frame pixels (local doubles, NOT device FPS)\n",mode,sent*100./(360*135*240));
 }
 // Optional history allocation failure degrades to the old full-frame path.
 hostSpriteCreates()=0;hostFailSpriteNumber()=2;
 FeederUi fallback;fallback.begin();CHECK(fallback.buffered_&&!fallback.historyReady_);
 feeder_physics::Scene scene;scene.reset(true);hostSentPixels()=0;
 fallback.draw(scene,true,true,false,"回退测试",0,0);
 CHECK(M5.Display.pixels==fallback.frame_.pixels&&hostSentPixels()==135*240);
 // Even complete screen-buffer allocation failure retains the original direct path.
 hostSpriteCreates()=0;hostFailSpriteNumber()=1;
 FeederUi direct;direct.begin();CHECK(!direct.buffered_&&!direct.historyReady_);
 direct.draw(scene,false,false,false,"内存不足",0,0);
 hostFailSpriteNumber()=0;
 printf("PASS %u assertions: 1080 production UI frames reconstructed exactly, three modes, mouth/trails/catch, clip restoration, fixed vessel, memory-failure fallbacks; software only\n",checks);
}
