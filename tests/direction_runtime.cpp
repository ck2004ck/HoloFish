// Actual production IMU/scene regression using specific-force sensor readings.
#include <stdio.h>
#include <stdlib.h>
#include <initializer_list>
#include "../feeder/src/pour_scene.h"
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"FAIL direction line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
using namespace feeder_physics;
static ImuFilter upright(){ImuFilter f;for(int i=0;i<100;++i)f.sample(vec(0,1,0),vec(0,0,0),.01f,true);CHECK(f.pose.valid&&f.pose.calibrated);return f;}
static Pose settled(float roll,float pitch=0){
 ImuFilter f=upright();float a=roll*.0174532925f,b=pitch*.0174532925f;
 for(int i=0;i<240;++i)f.sample(vec(-sinf(a),cosf(a)*cosf(b),sinf(b)*cosf(a)),vec(0,0,0),.01f,true);
 CHECK(f.pose.valid);return f.pose;
}
static void direction(){
 for(float angle:{-60.f,-30.f,30.f,60.f}){auto p=settled(angle);CHECK(p.x*sinf(angle*.0174532925f)>0);CHECK(p.y>0);CHECK(fabsf(p.x-sinf(angle*.0174532925f))<.01f);}
 for(float pitch:{-125.f,-100.f,-60.f,60.f,100.f,125.f}){auto p=settled(0,pitch);CHECK(fabsf(p.x)<.001f);CHECK(fabsf(p.y-cosf(pitch*.0174532925f))<.01f);}
 ImuFilter f=upright();f.sample(vec(0,1.5f,0),vec(0,0,0),.01f,true);CHECK(f.pose.shakeY<-.4f);
 ImuFilter flip=upright();for(int i=0;i<8;++i)flip.sample(vec(0,-1,0),vec(0,0,0),.01f,true);CHECK(flip.pose.angle<1);
 flip.sample(vec(NAN,0,0),vec(0,0,0),.01f,true);CHECK(!flip.pose.valid);
 for(int i=0;i<7;++i)flip.sample(vec(0,-1,0),vec(0,0,0),.01f,true);CHECK(flip.pose.angle<1);
 for(int i=0;i<8;++i)flip.sample(vec(0,-1,0),vec(0,0,0),.01f,true);CHECK(flip.pose.angle>175);
 printf("PASS physical left/right gravity, front/back tilt without invented lateral force, and vertical shake sign\n");
}
static unsigned exercise(bool food,const Pose& target){
 Scene s;s.reset(food);Pose rest;for(int i=0;i<100;++i)s.step(rest,.01f);
 unsigned emitted=0;float first=-1;
 for(int t=0;t<20000;t+=10){s.step(target,.01f);s.requestOutlet();if(s.takeCrossing()){++emitted;if(first<0)first=t;CHECK(fabsf(s.stream.x)<(food?22:9));s.resolve(true);}}
 if(!(first>=0&&first<14000))fprintf(stderr,"OUTLET STALL food=%d gx=%.3f gy=%.3f first=%.0f count=%u canOpen=%d water=%.3f\n",food,target.x,target.y,first,emitted,s.canOpen(),s.waterLevel);
 CHECK(first>=0&&first<14000);CHECK(emitted>=1);CHECK(s.stock()==s.count()-int(emitted));return emitted;
}
static void allOutlets(){
 unsigned scenarios=0,total=0;
 for(bool food:{false,true}){
  for(float angle:{-180.f,-165.f,-150.f,-125.f,-110.f,-100.f,100.f,110.f,125.f,150.f,165.f,180.f}){total+=exercise(food,settled(angle));++scenarios;}
  for(float pitch:{-180.f,-150.f,-125.f,-110.f,-100.f,100.f,110.f,125.f,150.f,180.f}){total+=exercise(food,settled(0,pitch));++scenarios;}
 }
 // Upright and exactly face-up/out-of-plane do not open the bottle accidentally.
 Scene s;s.reset(false);Pose face;face.x=face.y=0;for(int i=0;i<100;++i)s.step(face,.01f);CHECK(!s.canOpen()&&!s.requestOutlet());
 printf("PASS %u specific-force roll/pitch + fish/food outlet scenarios, %u successful crossings; no zero-gravity outlet\n",scenarios,total);
}
int main(){direction();allOutlets();printf("PASS %u direction runtime assertions\n",checks);}
