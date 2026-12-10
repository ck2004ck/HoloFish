#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <vector>
#include "../shared/pour_protocol.h"
#include "../shared/pour_policy.h"
#include "../feeder/src/pour_scene.h"
#include "../src/status_bar.h"
#include "../src/display_policy.h"
#define private public
#include "../src/aquarium/aquarium.h"
#undef private
static unsigned checks=0;
#define CHECK(x) do {++checks;if(!(x)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
void codec(){
    for(uint32_t i=1;i<=2048;++i){
        pour::Frame f;f.kind=pour::Kind::Request;f.operation=i%2?'F':'A';f.session=0x12340000+i;f.sequence=i;
        uint8_t b[pour::kPacketBytes];pour::encode(f,b);pour::Frame copy;
        CHECK(pour::decode(b,sizeof(b),copy));CHECK(copy.session==f.session&&copy.sequence==i&&copy.operation==f.operation);
        CHECK(!pour::decode(b,sizeof(b)-1,copy));b[1]=1;CHECK(!pour::decode(b,sizeof(b),copy));
    }
    pour::Receiver receiver;pour::Frame hello,response;hello.session=31;
    CHECK(!receiver.prepare(hello,response)&&response.kind==pour::Kind::Ack&&response.result==pour::Result::Ready);
    int executions=0;
    for(uint32_t i=1;i<=500;++i){
        pour::Frame request;request.kind=pour::Kind::Request;request.session=31;request.sequence=i;request.operation=i%2?'F':'A';
        CHECK(receiver.prepare(request,response));++executions;
        auto result=i%7?pour::Result::Applied:pour::Result::Full;
        receiver.finish(request,result,i%18);
        for(int duplicate=0;duplicate<4;++duplicate){CHECK(!receiver.prepare(request,response));CHECK(response.result==result&&response.sequence==i);}
        CHECK(!receiver.prepare(hello,response)); // duplicate HELLO must not reset sequence history
        CHECK(!receiver.prepare(request,response));
    }
    CHECK(executions==500);
    hello.session=99;response=pour::Frame{};CHECK(!receiver.prepare(hello,response)&&response.kind!=pour::Kind::Ack);
    receiver.reset();CHECK(!receiver.prepare(hello,response)&&response.result==pour::Result::Ready);
    printf("PASS codec, strict framing, duplicate suppression and session isolation\n");
}
void policy(){
    pour::Gate gate;gate.update(120,true,true,1000);gate.update(120,true,true,2000);CHECK(!gate.active());
    gate.update(0,true,false,2100);gate.update(90,true,true,2200);gate.update(90,true,true,2349);CHECK(!gate.active());
    gate.update(90,true,true,2350);CHECK(gate.active());gate.update(70,true,true,2400);CHECK(gate.active());
    CHECK(gate.duration(4350)==2000);gate.update(59,true,false,4400);CHECK(!gate.active());
    gate.update(85,true,true,4500);gate.update(85,true,true,4650);CHECK(gate.active());
    gate.update(85,false,true,4700);CHECK(!gate.active());gate.update(85,true,true,5000);CHECK(!gate.active());
    gate.update(0,true,false,5100);gate.update(79,true,true,5200);gate.update(79,true,true,6000);CHECK(!gate.active());
    CHECK(pour::elapsed(25,UINT32_MAX-25,50));
    for(bool feed:{false,true}){
        unsigned previous=9999;for(unsigned t=0;t<100000;t+=13){unsigned interval=pour::intervalMs(feed,t);
            CHECK(interval<=previous&&interval>=(feed?500:700));previous=interval;}
        CHECK(pour::intervalMs(feed,0)==(feed?1000:1400));CHECK(pour::intervalMs(feed,5000)==(feed?500:700));
    }
    printf("PASS upright arming, hysteresis, stop, monotonic acceleration and time wrap\n");
}
void imu(){
    using namespace feeder_physics;
    ImuFilter f;for(int i=0;i<100;++i)f.sample(vec(0,0,1),vec(0,0,0),0.01f,true);
    CHECK(f.pose.calibrated&&f.pose.valid&&f.pose.angle<1);
    for(int i=0;i<20;++i)f.sample(vec(1.5f,0,1),vec(0,0,0),0.01f,true);
    CHECK(f.pose.angle<1&&fabsf(f.pose.shakeX)>1);
    for(int i=1;i<=200;++i){float angle=i*0.9f*0.0174532925f;f.sample(vec(sinf(angle),0,cosf(angle)),vec(0,-90,0),0.01f,true);}
    CHECK(f.pose.valid&&f.pose.angle>175);
    f.sample(vec(NAN,0,1),vec(0,0,0),0.01f,true);CHECK(!f.pose.valid);
    f.sample(vec(0,0,0),vec(0,0,0),0.01f,true);CHECK(!f.pose.valid);
    f.sample(vec(0,0,1),vec(0,0,0),NAN,true);CHECK(!f.pose.valid);
    printf("PASS real production IMU calibration, gyro tilt, shake rejection and invalid samples\n");
}
void scenes(){
    using namespace feeder_physics;
    for(bool feed:{false,true}){
        Scene scene;scene.reset(feed);Pose pose;pose.valid=true;pose.calibrated=true;
        for(int i=0;i<100;++i)scene.step(pose,0.01f);
        CHECK(!scene.requestOutlet());pose.angle=125;pose.x=sinf(125*0.0174532925f);pose.y=cosf(125*0.0174532925f);
        unsigned emitted=0,next=0;float first=-1;
        for(unsigned t=0;t<15000;t+=10){
            scene.requestOutlet();
            scene.step(pose,0.01f);
            if(scene.takeCrossing()){if(first<0)first=t;CHECK(!scene.takeCrossing());++emitted;scene.resolve(true);}
            for(int i=0;i<scene.count();++i)CHECK(isfinite(scene.particles[i].x)&&isfinite(scene.particles[i].y));
        }
        printf("SCENE %s first=%.0fms emitted=%u\n",feed?"feed":"fish",first,emitted);
        CHECK(first>=0&&first<3500);CHECK(emitted>=(feed?10:3));CHECK(scene.stock()==scene.count()-int(emitted));
        scene.cancelOutlet();CHECK(!scene.takeCrossing());CHECK(!scene.stream.active);
        scene.requestOutlet();scene.resolve(false);CHECK(!scene.stream.active);
    }
    printf("PASS actual particle/liquid simulation, mouth crossing, sustained flow and cancellation\n");
}
void aquariumChecks(){
    using namespace aquarium;Aquarium tank;tank.reset(42);
    auto& fish=tank.fish_[0];fish.x=120;fish.y=120;fish.vx=fish.vy=0;fish.target=0;fish.biteSide=1;
    auto& pellet=tank.pellets_[0];pellet.state=Aquarium::PelletState::Wet;pellet.x=fish.x+fish.radius;pellet.y=fish.y;
    pellet.vx=pellet.vy=0;const auto before=tank.meals(0);tank.swim(0,Aquarium::Steering{});
    CHECK(tank.meals(0)==before+1&&tank.eaten()==1&&tank.bites_[0].remaining>0);
    tank.fish_[1].target=0;tank.swim(1,Aquarium::Steering{});CHECK(tank.eaten()==1);
    std::vector<uint8_t> pixels(240*240+32,0xCD),without(240*240);
    tank.draw(pixels.data()+16);const auto flash=tank.bites_[0];tank.bites_[0].remaining=0;tank.draw(without.data());tank.bites_[0]=flash;
    int changed=0;for(int y=110;y<131;++y)for(int x=110;x<150;++x)if(pixels[16+y*240+x]!=without[y*240+x])++changed;
    CHECK(changed>0);
    for(int q=4;q<=12;++q)for(bool showTime:{false,true})for(bool showWifi:{false,true}){
        memset(pixels.data(),0xCD,pixels.size());StatusBarView view;view.showTime=showTime;view.showWifi=showWifi;view.clockScaleQuarter=q;view.timeValid=true;view.hour=23;view.minute=59;
        drawStatusBar(pixels.data()+16,view);
        for(int i=0;i<16;++i)CHECK(pixels[i]==0xCD&&pixels[pixels.size()-1-i]==0xCD);
        int h=display_policy::barHeight(showTime,showWifi,q);
        if(h)for(int x=0;x<240;++x)CHECK(pixels[16+(h-1)*240+x]==0); // no separator
        else for(size_t i=16;i<pixels.size()-16;++i)CHECK(pixels[i]==0xCD);
    }
    for(int i=0;i<17-3;++i)CHECK(tank.addFish());CHECK(!tank.addFish()&&tank.fishCount()==17);
    tank.reset(77);for(int tick=0;tick<3600;++tick){
        if(tick%30==0)tank.shake(120);tank.update(1.0f/60,{0,0});
        CHECK(tank.pelletCount()<=8);
        uint32_t meals=0;for(int i=0;i<tank.fishCount();++i)meals+=tank.meals(i);CHECK(meals==tank.eaten());
        int sx,sy;tank.sceneShake(sx,sy);CHECK(abs(sx)<=2&&abs(sy)<=2);
        if(tick%20==0){tank.draw(pixels.data()+16);for(int i=0;i<16;++i)CHECK(pixels[i]==0xCD&&pixels[pixels.size()-1-i]==0xCD);}
    }
    CHECK(tank.eaten()>0);printf("PASS actual aquarium mouth flash, no double meal, 60s growth/render simulation and all clock scales\n");
}
int main(){codec();policy();imu();scenes();aquariumChecks();printf("PASS %u runtime assertions\n",checks);return 0;}
