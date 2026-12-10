#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <chrono>
#include "../src/frame_transfer.h"
#include "../src/status_bar.h"
#define private public
#include "../src/aquarium/aquarium.h"
#undef private
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"FAIL transfer line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
using namespace frame_transfer;
struct Harness {
 std::vector<uint8_t> previous=std::vector<uint8_t>(240*240+32,0xcd), band=std::vector<uint8_t>(kBandPixels+32,0xcd);
 std::vector<uint16_t> rgb=std::vector<uint16_t>(kBandPixels+32,0xdead), screen=std::vector<uint16_t>(240*240,0xdead), reference=screen;
 bool valid=false;bool fail=false;unsigned calls=0;
 Stats run(const uint8_t* input,int sx,int sy,int overlay,int refresh){
  calls=0;
  auto stats=present(input,aquarium::kPalette,aquarium::kPaletteSize,previous.data()+16,valid,band.data()+16,rgb.data()+16,sx,sy,overlay,refresh,
   [&](int x,int y,int w,int h,uint16_t* data){
    CHECK(x>=0&&y>=0&&w>0&&h==8&&x+w<=240&&y+h<=240&&w*h<=kBandPixels);
    ++calls;if(fail&&calls==1)return false;
    for(int iy=0;iy<h;++iy)memcpy(screen.data()+(y+iy)*240+x,data+iy*w,w*sizeof(uint16_t));return true;
   });
  CHECK(stats.windows<=450&&stats.pixels<=57600);
  for(int i=0;i<16;++i){CHECK(previous[i]==0xcd&&previous[previous.size()-1-i]==0xcd);CHECK(band[i]==0xcd&&band[band.size()-1-i]==0xcd);CHECK(rgb[i]==0xdead&&rgb[rgb.size()-1-i]==0xdead);}
  if(fail)return stats;
  // Independent v1.1 whole-screen mirrored/shifted reference renderer.
  for(int y=0;y<240;++y)for(int x=0;x<240;++x){int px=239-x-sx,py=y-sy;
   unsigned ink=y<overlay?input[y*240+239-x]:(px>=0&&px<240&&py>=overlay&&py<240?input[py*240+px]:0);
   reference[y*240+x]=aquarium::kPalette[ink<32?ink:0];}
  CHECK(screen==reference);return stats;
 }
};
int main(){
 static_assert(kTargetFrameUs==33333,"30FPS target");
 std::vector<uint8_t> input(57600);Harness h;
 CHECK(h.run(input.data(),0,0,0,-1).pixels==57600);CHECK(h.valid);
 CHECK(h.run(input.data(),0,0,0,-1).pixels==0&&h.calls==0);
 input[100*240+130]=22;CHECK(h.run(input.data(),0,0,0,-1).pixels==128);
 input[100*240+130]=0;CHECK(h.run(input.data(),0,0,0,-1).pixels==128);
 for(int row=0;row<30;++row)CHECK(h.run(input.data(),0,0,0,row).pixels==1920);
 h.fail=true;input[0]=22;h.run(input.data(),0,0,0,-1);CHECK(!h.valid);h.fail=false;CHECK(h.run(input.data(),0,0,0,-1).pixels==57600&&h.valid);
 // Palette-corrupt input does not index outside the palette.
 input[200]=255;h.run(input.data(),0,0,0,-1);input[200]=0;h.run(input.data(),0,0,0,-1);
 uint32_t rng=5;
 for(int frame=0;frame<100;++frame){for(int j=0;j<350;++j){rng=rng*1664525+1013904223;input[(rng>>4)%57600]=rng%32;}
  h.run(input.data(),frame%5-2,(frame/5)%5-2,frame%4==0?0:frame%4==1?12:frame%4==2?18:26,frame%30);}
 for(int count:{0,3,17}){
  aquarium::Aquarium tank;tank.reset(72);while(tank.fishCount()>count)tank.removeFish(0);while(tank.fishCount()<count)tank.addFish();
  for(int i=0;i<count;++i)tank.setSpecies(i,static_cast<aquarium::Species>(i%4));
  Harness real;uint64_t pixels=0;const auto start=std::chrono::steady_clock::now();
  for(int frame=0;frame<180;++frame){
   tank.update(1.f/30,{.12f,-.08f});if(frame%30==0)tank.shake(120);
   if(frame==70)tank.triggerRandomEvent();if(frame==100&&count)tank.scoopFish();
   tank.draw(input.data());aquarium::StatusBarView view;view.showTime=true;view.showWifi=true;view.hour=12;view.minute=frame/60;
   aquarium::drawStatusBar(input.data(),view);int sx=0,sy=0;tank.sceneShake(sx,sy);
   pixels+=real.run(input.data(),sx,sy,18,frame%30).pixels;
  }
  const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
  const double fraction=double(pixels)/(180*57600);
  printf("SCENE count=%d frames=180 pixels=%.1f%% reduction=%.1f%% desktop-test=%lldms (NOT device FPS)\n",count,fraction*100,(1-fraction)*100,(long long)ms);
  CHECK(fraction<.8); // Volume test only; never an ESP32 timing assertion.
 }
 printf("PASS exact v1.1 frame parity: mirror/scene-shake/stable overlay, restored erased pixels, first frame/full resync, rolling refresh, transfer failure, scratch/palette bounds and real 0/3/17-creature simulation\n");
 printf("PASS %u transfer assertions\n",checks);
}
