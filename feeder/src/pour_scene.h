#pragma once
#include "imu_pour.h"
namespace feeder_physics {
struct Particle { float x=0,y=0,vx=0,vy=0; };
struct Stream { float x=0,y=0,vx=0,vy=0,age=0; bool active=false,confirmed=false; };
class Scene {
public:
 static constexpr int kGrains=63;
 Particle particles[kGrains];Stream stream,trails[4];
 bool feed=true,scoop=false,caught=false;float catchAge=0;
 float gx=0,gy=1,waterX=0,waterY=1,rotation=0,waterLevel=0,wave=0,time=0;
 void reset(bool food){
  feed=food;scoop=caught=false;catchAge=0;outlet_=-1;crossed_=false;stream={};
  for(auto& t:trails)t={};for(int i=0;i<kGrains;++i){alive_[i]=true;replenish(i);}
  volume_=.60f;credit_=refill_=rate_=waveVelocity_=normalVx_=normalVy_=0;wave=0;waterX=gx=0;waterY=gy=1;
 }
 static float halfWidth(bool,float y){return y<-30?9:y<-18?9+(y+30)*1.3333f:25;}
 static bool inside(bool food,float x,float y){
  if(y<-54||y>37||fabsf(x)>halfWidth(food,y))return false;
  if(y>29&&fabsf(x)>17){const float dx=fabsf(x)-17,dy=y-29;return dx*dx+dy*dy<=64;}return true;
 }
 float surface(float x)const{return waterLevel+wave*sinf(x*.11f+time*5)-x*waterX;}
 bool wet(float x,float y)const{return volume_>.005f&&y*waterY>=surface(x);}
 bool canOpen()const{return gy<-.02f&&gx*gx+gy*gy>.02f&&(feed?stock()>0:(wet(-7,-52)||wet(0,-52)||wet(7,-52)));}
 int count()const{return feed?kGrains:3;}
 int stock()const{int n=0;for(int i=0;i<count();++i)n+=alive_[i];return n;}
 float fill()const{return feed?stock()/float(kGrains):volume_/.6f;}
 float flow()const{return bound(rate_/(feed?8.f:3.f),0,1);}
 bool hidden(int i)const{return !alive_[i]||(i==outlet_&&stream.active);}
 void beginKeyOutlet(){
  cancelOutlet();for(int i=0;i<count();++i)if(alive_[i]){outlet_=i;break;}
  stream.x=0;stream.y=-55;stream.vx=0;stream.vy=-48;stream.active=true;
 }
 bool requestOutlet(){
  if(outlet_>=0||(stream.active&&!stream.confirmed)||!canOpen()||credit_<1)return false;
  int best=-1;float nearest=1e9;
  for(int i=0;i<count();++i)if(alive_[i]){
   const auto& p=particles[i];if(p.y>-39||fabsf(p.x)>9)continue;
   const float d=fabsf(p.x)+fabsf(p.y+54);if(d<nearest){nearest=d;best=i;}
  }
  if(best<0)return false;
  if(stream.active){int slot=0;for(int i=0;i<4;++i)if(!trails[i].active){slot=i;break;}else if(trails[i].age>trails[slot].age)slot=i;trails[slot]=stream;stream={};}
  outlet_=best;return true;
 }
 void cancelOutlet(){
  if(outlet_>=0&&alive_[outlet_]){auto& p=particles[outlet_];p.y=fmaxf(-51,p.y);containParticle(p);}
  outlet_=-1;crossed_=false;credit_=0;stream={};for(auto& t:trails)t={};
 }
 bool takeCrossing(){bool hit=crossed_;crossed_=false;return hit;}
 void resolve(bool success){
  if(success){if(scoop){caught=true;catchAge=0;}else{if(outlet_>=0)alive_[outlet_]=false;stream.confirmed=true;stream.age=0;}}
  else{if(outlet_>=0){particles[outlet_].y=-50;containParticle(particles[outlet_]);}stream={};credit_=0;}
  outlet_=-1;
 }
 void step(const Pose& pose,float dt,bool releaseAllowed=true){
  dt=bound(dt,0,.035f);time+=dt;gx=pose.x;gy=pose.y;rotation=atan2f(gx,gy);
  if(scoop){catchAge+=dt;auto& p=particles[0];p.vx+=(gx*35-pose.shakeX*40-p.vx*6)*dt;p.vy+=(gy*25-pose.shakeY*40-p.vy*6)*dt;p.x=bound(p.x+p.vx*dt,-10,10);p.y=bound(p.y+p.vy*dt,-8,8);return;}
  // Damped inertia follows gravity; shakes and gravity changes excite the wave.
  normalVx_+=((gx-waterX)*55-normalVx_*8-pose.shakeX*6)*dt;
  normalVy_+=((gy-waterY)*55-normalVy_*8-pose.shakeY*6)*dt;
  waterX=bound(waterX+normalVx_*dt,-1.3f,1.3f);waterY=bound(waterY+normalVy_*dt,-1.3f,1.3f);
  waveVelocity_+=(-wave*32-waveVelocity_*5+pose.shakeX*32+normalVx_*7+normalVy_*3)*dt;
  wave=bound(wave+waveVelocity_*dt,-6,6);
  if(pose.valid&&pose.calibrated&&pose.angle<35){
   volume_=fminf(.6f,volume_+dt*.16f);refill_+=dt;
   const float interval=feed?.045f:.65f;
   while(refill_>=interval){refill_-=interval;int missing=-1;for(int i=0;i<count();++i)if(!alive_[i]){missing=i;break;}if(missing<0){refill_=0;break;}alive_[missing]=true;replenish(missing);}
  }else refill_=0;
  if(!feed){
   const float span=90*fmaxf(.1f,sqrtf(waterX*waterX+waterY*waterY));float lo=-span,hi=span;
   for(int pass=0;pass<7;++pass){float mid=(lo+hi)*.5f;int total=0,filled=0;
    for(int y=-52;y<=36;y+=4)for(int x=-24;x<=24;x+=4)if(inside(false,x,y)){++total;if(x*waterX+y*waterY>=mid)++filled;}
    if(filled>total*volume_)lo=mid;else hi=mid;
   }waterLevel=(lo+hi)*.5f;
  }
  const float out=bound(-gy,0,1);
  float coverage=0;
  if(feed){for(int i=0;i<count();++i)if(alive_[i]&&particles[i].y<-32)coverage+=.10f;coverage=bound(coverage,.12f,1);}
  else for(int x=-7;x<=7;++x)coverage+=wet(x,-52)?1.f/15:0;
  rate_=canOpen()?(feed?(.4f+7.6f*out*out)*coverage:(.25f+2.75f*out)*coverage):0;
  if(releaseAllowed&&canOpen()){
   credit_=fminf(1,credit_+rate_*dt); // No accumulated catch-up commands after ACK delays.
   if(!feed)volume_=fmaxf(0,volume_-rate_*.022f*dt);
  }else credit_=0;
  for(int i=0;i<count();++i){
   if(hidden(i))continue;auto& p=particles[i];const float gravity=feed?180:25;
   p.vx+=(gx*gravity-pose.shakeX*95)*dt;p.vy+=(gy*gravity-pose.shakeY*95)*dt;
   if(!feed){
    p.vx+=(sinf(time*2+i*2)*16-p.vx*2)*dt;p.vy+=(cosf(time*1.7f+i)*8-p.vy*2)*dt;
    if(!wet(p.x,p.y)){p.vx+=gx*100*dt;p.vy+=gy*100*dt;}
    if(releaseAllowed&&canOpen()){
     const float approach=bound((20-p.y)/75,0,1)*flow();
     p.vx+=(-p.x*4-p.vx)*approach*dt*3;
     p.vy+=(-35-75*flow()-p.vy)*approach*dt*3;
    }
   }
   p.x+=p.vx*dt;p.y+=p.vy*dt;
   if(i==outlet_&&!stream.active&&releaseAllowed&&credit_>=1&&canOpen()&&p.y<-55&&fabsf(p.x)<8){
    stream={};stream.x=p.x;stream.y=-55;stream.vx=p.vx;stream.vy=p.vy;stream.active=true;crossed_=true;credit_=0;continue;
   }
   const bool open=i==outlet_&&releaseAllowed&&credit_>=1&&canOpen();
   containParticle(p,open);
   if(feed){p.vx*=expf(-dt*1.1f);p.vy*=expf(-dt*.55f);}
  }
        if(feed){
            // Bounded position-based contacts: real piles instead of overlapping floor dots.
            constexpr float diameter=4.6f;
            for(int pass=0;pass<3;++pass)for(int i=0;i<kGrains;++i){
                if(hidden(i)||i==outlet_)continue;
                auto& a=particles[i];
                for(int j=0;j<i;++j){
                    if(hidden(j)||j==outlet_)continue;
                    auto& b=particles[j];float dx=a.x-b.x,dy=a.y-b.y;
                    if(fabsf(dx)>=diameter||fabsf(dy)>=diameter)continue;
                    float d2=dx*dx+dy*dy;if(d2>=diameter*diameter)continue;
                    if(d2<0.0001f){dx=(i+j)%2?.01f:-.01f;dy=.01f;d2=dx*dx+dy*dy;}
                    const float d=sqrtf(d2),nx=dx/d,ny=dy/d,push=diameter-d;
                    const bool moveA=inside(true,a.x+nx*push*.5f,a.y+ny*push*.5f);
                    const bool moveB=inside(true,b.x-nx*push*.5f,b.y-ny*push*.5f);
                    if(moveA&&moveB){a.x+=nx*push*.5f;a.y+=ny*push*.5f;b.x-=nx*push*.5f;b.y-=ny*push*.5f;}
                    else if(moveA&&inside(true,a.x+nx*push,a.y+ny*push)){a.x+=nx*push;a.y+=ny*push;}
                    else if(moveB&&inside(true,b.x-nx*push,b.y-ny*push)){b.x-=nx*push;b.y-=ny*push;}
                    const float closing=(a.vx-b.vx)*nx+(a.vy-b.vy)*ny;
                    if(closing<0){a.vx-=closing*nx*.5f;a.vy-=closing*ny*.5f;b.vx+=closing*nx*.5f;b.vy+=closing*ny*.5f;}
                }
            }
        }

  advanceStream(stream,dt);for(auto& t:trails)advanceStream(t,dt);
 }
private:
 bool alive_[kGrains]={};int outlet_=-1;bool crossed_=false;
 float volume_=.6f,credit_=0,refill_=0,rate_=0,waveVelocity_=0,normalVx_=0,normalVy_=0;
 void containParticle(Particle& p,bool open=false){
  if(p.y>35){p.y=35;if(p.vy>0)p.vy*=-.15f;}
  const float top=open&&fabsf(p.x)<8?-57.f:-52.f;
  if(p.y<top){p.y=top;if(p.vy<0)p.vy*=-.1f;}
  // Project collisions onto the neck/shoulder normal so gravity can slide
  // contents into the mouth, rather than pulling a chosen particle by a timer.
  for(int n=0;n<3;++n){
   const float width=halfWidth(feed,p.y)-2,side=p.x<0?-1.f:1.f;
   const float excess=fabsf(p.x)-width;
   if(excess<=0)break;
   const float slope=p.y>-30&&p.y<-18?1.3333f:0;
   const float norm=1+slope*slope;p.x-=side*excess/norm;p.y+=slope*excess/norm;
   const float v=(side*p.vx-slope*p.vy)/norm;if(v>0){p.vx-=side*v*1.15f;p.vy+=slope*v*1.15f;}
  }
  p.x=bound(p.x,-halfWidth(feed,p.y)+2,halfWidth(feed,p.y)-2);
  if(p.y>29&&fabsf(p.x)>17)p.x=bound(p.x,-17,17);
 }
 void advanceStream(Stream& s,float dt){if(!s.active||!s.confirmed)return;s.age+=dt;s.vx+=gx*100*dt;s.vy+=gy*100*dt;s.x+=s.vx*dt;s.y+=s.vy*dt;if(s.age>(feed?.65f:.44f))s={};}
 void replenish(int i){auto& p=particles[i];if(feed){p.x=(i%9-4)*5.f;p.y=5+(i/9)*5.f;}else{p.x=float((i*17+7)%39)-19;p.y=float((i*13+11)%35)+1;}p.vx=p.vy=0;}
};
}
