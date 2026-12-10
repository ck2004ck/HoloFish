// Finite material/angle-driven approximate physics, not a hardware throughput benchmark.
#include "../feeder/src/pour_scene.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
using namespace feeder_physics;
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"FAIL material %d: %s\n",__LINE__,#x);exit(1);}}while(0)
Pose poseAt(float angle,bool pitch=false){Pose p;p.valid=p.calibrated=true;p.angle=fabsf(angle);p.x=pitch?0:sinf(angle*.0174532925f);p.y=cosf(angle*.0174532925f);return p;}
unsigned simulate(bool food,float angle,bool pitch=false){
 Scene s;s.reset(food);const auto rest=poseAt(0),tilt=poseAt(angle,pitch);
 for(int i=0;i<100;++i)s.step(rest,.01f,false);
 unsigned n=0;int before=s.stock();
 for(int t=0;t<15000;t+=8){s.step(tilt,.008f,true);s.requestOutlet();
  if(s.takeCrossing()){CHECK(s.stock()==before);s.resolve(true);++n;CHECK(s.stock()==--before);}
  CHECK(s.stock()+int(n)==s.count());CHECK(isfinite(s.wave)&&isfinite(s.waterLevel));
  for(int i=0;i<s.count();++i)if(!s.hidden(i)){const auto& p=s.particles[i];CHECK(isfinite(p.x)&&isfinite(p.y));CHECK(Scene::inside(food,p.x,p.y)||(p.y>=-57&&p.y<=-52&&fabsf(p.x)<8));}
 }
 printf("FLOW food=%d angle=%.0f pitch=%d applied=%u stock=%d\n",food,angle,pitch,n,s.stock());return n;
}
void refill(bool food){
 Scene s;s.reset(food);Pose rest=poseAt(0),tilt=poseAt(150);
 // Manual output is independent of physical tilt and remains single even when visually empty.
 for(int i=0;i<s.count();++i){s.beginKeyOutlet();s.resolve(true);}CHECK(s.stock()==0);
 s.beginKeyOutlet();s.resolve(true);CHECK(s.stock()==0);
 for(int i=0;i<500;++i)s.step(tilt,.01f,false);CHECK(s.stock()==0);
 auto bad=rest;bad.valid=false;for(int i=0;i<500;++i)s.step(bad,.01f,false);CHECK(s.stock()==0);
 s.step(rest,.01f,false);CHECK(s.stock()==0);for(int i=0;i<100;++i)s.step(rest,.01f,false);
 CHECK(s.stock()>0&&s.stock()<s.count());for(int i=0;i<500;++i)s.step(rest,.01f,false);CHECK(s.stock()==s.count());
 // Reject/timeout/cancel never consume stock.
 s.beginKeyOutlet();s.resolve(false);CHECK(s.stock()==s.count());s.beginKeyOutlet();s.cancelOutlet();CHECK(s.stock()==s.count());
 // While awaiting a reply the opening cannot generate another event or drain stock.
 for(int i=0;i<500;++i){s.step(tilt,.01f,false);CHECK(!s.requestOutlet()&&!s.takeCrossing());}CHECK(s.stock()==s.count());
 // No accumulated burst after a long pending pause; credit must start again.
 s.step(tilt,.008f,true);CHECK(!s.requestOutlet()&&!s.takeCrossing());
 for(int i=0;i<3000;++i){s.step(tilt,.008f,true);s.requestOutlet();if(s.takeCrossing()){const int stock=s.stock();s.resolve(false);CHECK(s.stock()==stock);break;}}
 CHECK(s.stock()==s.count());
 printf("PASS %s finite stock, success-only debit, gradual upright-only refill, invalid/refused/paused conservation and no credit backlog\n",food?"food":"fish");
}
int main(){
 for(bool food:{false,true}){
  unsigned shallow=0,medium=0,deep=0;
  for(float sign:{-1.f,1.f}){
   auto a=simulate(food,sign*100),b=simulate(food,sign*120),c=simulate(food,sign*150),d=simulate(food,sign*180);
   CHECK(a>0&&b>=a&&c>=b&&d>=c);if(sign>0){shallow=a;medium=b;deep=c;}
  }
  if(food)CHECK(deep>medium&&medium>shallow);
  CHECK(simulate(food,150,true)>0&&simulate(food,-150,true)>0);
  for(float angle:{0.f,35.f,80.f,85.f,90.f}){Scene s;s.reset(food);auto p=poseAt(angle);for(int i=0;i<300;++i){s.step(p,.01f,true);CHECK(!s.requestOutlet()&&!s.takeCrossing());}}
  refill(food);
 }
 Scene s;s.reset(false);auto p=poseAt(45);s.step(p,.01f,false);CHECK(fabsf(s.waterX-p.x)>.1f);
 p.shakeX=1;for(int i=0;i<20;++i)s.step(p,.01f,false);CHECK(fabsf(s.wave)>.1f);p.shakeX=0;
 for(int i=0;i<1000;++i)s.step(p,.01f,false);CHECK(fabsf(s.wave)<.01f);CHECK(fabsf(s.waterX-p.x)<.01f);
 printf("PASS damped water-normal lag, shake wave and settled decay; %u material assertions, offline only\n",checks);
}
