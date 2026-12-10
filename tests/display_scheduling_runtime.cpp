#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <cmath>
#include "../src/fixed_frame.h"
#include "../feeder/src/display_refresh.h"
#define private public
#include "../src/aquarium/aquarium.h"
#undef private
#include "../src/aquarium/render_interpolation.h"
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"FAIL display line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
void pacing(){
 feeder_display::FramePacer p;CHECK(p.due(0));CHECK(!p.due(16666));CHECK(p.due(16667));
 CHECK(p.due(100000));CHECK(p.skipped()==3);CHECK(!p.due(100000));CHECK(p.due(100002));
 feeder_display::FramePacer wrap;const uint32_t start=0xffffe000;
 CHECK(wrap.due(start));CHECK(!wrap.due(start+16666));CHECK(wrap.due(start+16667));
 feeder_display::FramePacer ideal;unsigned frames=0;
 for(uint32_t t=0;t<10000000;t+=1000)if(ideal.due(t))++frames;
 CHECK(frames==600&&ideal.skipped()==0);
 printf("PASS feeder 60Hz deadlines, wrap, slow-frame skip/no catch-up and independent ideal-clock 600 frames/10s (NOT device FPS)\n");
 using fixed_frame::Pacer;Pacer a;a.begin(0);CHECK(a.targetFps()==30);
 CHECK(!a.due(33332));CHECK(a.due(33333));CHECK(!a.due(33333));
 uint64_t now=33333;
 for(uint32_t work:{0u,7000u,18000u,40000u,100000u}){
  for(int i=0;i<5000;++i){now+=1000;if(a.due(now))now+=work;CHECK(a.targetFps()==30);}
 }
 const uint64_t stuck=now+1000000;CHECK(a.due(stuck));CHECK(a.takeSkipped()>10);CHECK(!a.due(stuck));
 Pacer ideal30;ideal30.begin(0);unsigned n=0;for(uint64_t t=0;t<10000000;t+=1000)if(ideal30.due(t))++n;
 CHECK(n==299);CHECK(ideal30.targetFps()==30);
 printf("PASS aquarium fixed30 deadlines under all loads, no promotion/catch-up, skipped deadlines (NOT device FPS)\n");
}
void bands(){
 constexpr int W=135,H=239,S=W*2+6,T=W*2+10;
 std::vector<uint8_t> src(S*H+32,0xab),hist(T*H+32,0xcd),screen(W*H*2,0xef);
 for(int y=0;y<H;++y)for(int x=0;x<W*2;++x)src[16+y*S+x]=0;
 bool valid=false,fail=false;unsigned calls=0;
 auto run=[&](int refresh){calls=0;return feeder_display::present(src.data()+16,hist.data()+16,W,H,S,T,valid,refresh,[&](int y,int h){
  CHECK(y>=0&&h>0&&y+h<=H);++calls;if(fail&&calls==1)return false;
  for(int row=y;row<y+h;++row)memcpy(screen.data()+row*W*2,src.data()+16+row*S,W*2);return true;});};
 CHECK(run(-1).pixels==W*H&&calls==1&&valid);CHECK(run(-1).pixels==0);
 src[16+20*S+3]=0x12;CHECK(run(-1).pixels==W*8);src[16+20*S+3]=0;CHECK(run(-1).pixels==W*8);
 uint64_t swept=0;for(int b=0;b<30;++b)swept+=run(b).pixels;CHECK(swept==W*H);
 uint32_t rand=123;
 for(int f=0;f<500;++f){
  for(int n=0;n<30;++n){rand=rand*1664525+1013904223;int y=(rand>>5)%H;rand=rand*1664525+1013904223;src[16+y*S+rand%(W*2)]=rand>>24;}
  run(f%30);
  for(int y=0;y<H;++y){CHECK(!memcmp(screen.data()+y*W*2,src.data()+16+y*S,W*2));CHECK(!memcmp(hist.data()+16+y*T,src.data()+16+y*S,W*2));
   for(int x=W*2;x<T;++x)CHECK(hist[16+y*T+x]==0xcd);}
 }
 src[16]^=1;fail=true;run(-1);CHECK(!valid);fail=false;CHECK(run(-1).pixels==W*H&&valid);
 for(int i=0;i<16;++i)CHECK(hist[i]==0xcd&&hist[hist.size()-1-i]==0xcd&&src[i]==0xab&&src[src.size()-1-i]==0xab);
 feeder_display::present(nullptr,hist.data(),W,H,S,T,valid,0,[](int,int){return true;});CHECK(!valid);
 printf("PASS raw RGB565 byte-preserving differential bands, merged windows, odd dimensions/padded strides, erasure, rolling refresh, failed-write resync, 500 randomized screens and guards\n");
}
void interpolation(){
 using namespace aquarium;Aquarium tank;RenderInterpolator r;std::vector<uint8_t> current(kWidth*kHeight),endpoint(current.size()),mid(current.size());
 CHECK(&r.view(tank,.5f)==&tank);r.capture(tank);const Aquarium before=tank;tank.update(.02f,{.1f,.05f});
 std::vector<unsigned char> live(sizeof(tank));memcpy(live.data(),&tank,sizeof(tank));
 const auto& v=r.view(tank,.5f);
 CHECK(fabsf(v.fish_[0].x-(before.fish_[0].x+tank.fish_[0].x)*.5f)<.0001f);
 CHECK(fabsf(v.water_.depth[10]-(before.water_.depth[10]+tank.water_.depth[10])*.5f)<.0001f);
 CHECK(v.eaten()==tank.eaten()&&v.meals(0)==tank.meals(0)&&v.fishRevision()==tank.fishRevision());
 v.draw(mid.data());CHECK(!memcmp(live.data(),&tank,sizeof(tank)));tank.draw(current.data());r.view(tank,1).draw(endpoint.data());CHECK(current==endpoint);
 CHECK(&r.view(tank,NAN)==&tank);tank.addFish();CHECK(&r.view(tank,.5f)==&tank);
 r.capture(tank);tank.removeFish(0);CHECK(&r.view(tank,.5f)==&tank);
 // Changes requiring immediate feedback are never resurrected/interpolated.
 r.capture(tank);tank.fish_[0].meals++;tank.fish_[0].x+=10;tank.pellets_[0].state=Aquarium::PelletState::Wet;tank.pellets_[0].x=100;tank.pellets_[0].y=30;
 const auto& changed=r.view(tank,0);CHECK(changed.fish_[0].x==tank.fish_[0].x&&changed.meals(0)==tank.meals(0));CHECK(changed.pellets_[0].y==30);
 unsigned unique=0;uint64_t pixels=0;
 for(int i=0;i<600;++i){
  if(i%3!=2){r.capture(tank);tank.update(.02f,{.2f*std::sin(i*.03f),0});}
  const auto& scene=r.view(tank,(i%3)*.4f);scene.draw(mid.data());
  if(mid!=endpoint)++unique;endpoint=mid;
  CHECK(scene.fishCount()==tank.fishCount()&&scene.eaten()==tank.eaten());
 }
 CHECK(unique>300);
 printf("PASS read-only visual interpolation, exact live endpoint, roster/growth/pellet discontinuities, unchanged live bytes, 600 rendered frames (%u changing images); gameplay remains50Hz\n",unique);
}
int main(){pacing();bands();interpolation();printf("PASS %u display scheduling/transfer/interpolation assertions; software only\n",checks);}
