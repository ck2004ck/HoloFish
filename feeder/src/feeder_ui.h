#pragma once
#include <M5Unified.h>
#include "pour_scene.h"
#include "display_refresh.h"

// Allocated once, no per-frame sprites or strings. RGB565 film is pre-blended.
class FeederUi {
public:
    void begin(){
        frame_.setColorDepth(16);frame_.setPsram(true);
        buffered_=frame_.createSprite(M5.Display.width(),M5.Display.height())!=nullptr;
        history_.setColorDepth(16);history_.setPsram(true);
        historyReady_=buffered_&&history_.createSprite(M5.Display.width(),M5.Display.height())!=nullptr;
        // Wait for destination DMA before reusing the frame, even if the driver
        // chooses an asynchronous transport internally. No library modifications.
        vessel_.setColorDepth(16);vessel_.setPivot(48,56);
        vesselReady_=vessel_.createSprite(96,112)!=nullptr;vessel_.setPivot(48,56);
        // Both fixed convex silhouettes are cached once, not scanned per pixel.
        for(int food=0;food<2;++food)for(int y=-55;y<=42;++y){
            int left=37,right=-37;
            for(int x=-36;x<=36;++x)if(feeder_physics::Scene::inside(food!=0,x,y)){if(x<left)left=x;right=x;}
            left_[food][y+55]=left;right_[food][y+55]=right;
        }
        for(int i=0;i<16;++i){float light=i/15.0f;waterPalette_[i]=rgb(13,93-22*light,139-25*light);}
        Serial.printf("[ui] pixel-pour frame=%d vessel=%d\n",buffered_,vesselReady_);
    }
    void draw(const feeder_physics::Scene& scene,bool online,bool ready,bool active,const char* status,uint32_t completed,float speed){
        pollBattery();auto& out=buffered_?static_cast<lgfx::LovyanGFX&>(frame_):static_cast<lgfx::LovyanGFX&>(M5.Display);
        const int w=out.width(),h=out.height();const float s=fminf(w/135.0f,h/240.0f);
        backdrop(out);
        topBar(out,online,ready);
        text(out,scene.scoop?"捞鱼":scene.feed?"喂食":"放鱼",w/2,h*0.14f,scene.feed?kOrange:kAqua,2);
        text(out,status,w/2,h*0.29f,ready?kMuted:kCoral,1);
        const float cx=w*0.50f,cy=h*(2.0f/3.0f);
        out.fillEllipse(w/2,h*0.84f,32*s,3*s,kShadow);
        if(scene.scoop){
            // Fixed pixel net frame. Only its catch and droplets follow gravity.
            const int nx=cx,ny=cy-15*s;
            out.fillEllipse(nx,ny,25*s,24*s,kShadow);
            for(int i=-18;i<=18;i+=6){
                const int span=int(sqrtf(fmaxf(0,24*24-i*i)));
                out.drawLine(nx+i*s,ny-span*s,nx+i*s,ny+span*s,kLine);
                out.drawLine(nx-span*s,ny+i*s,nx+span*s,ny+i*s,kLine);
            }
            out.drawEllipse(nx,ny,25*s,24*s,kAqua);out.drawEllipse(nx,ny,26*s,25*s,kMuted);
            out.fillRoundRect(nx-3*s,ny+25*s,6*s,33*s,2*s,kMuted);
            out.drawLine(nx-1*s,ny+28*s,nx-1*s,ny+52*s,kCream);
            if(scene.caught){
                const auto& fish=scene.particles[0];littleFish(out,nx+fish.x*s,ny+fish.y*s,kOrange,0.95f*s,fish.vx<0);
                if(scene.catchAge<0.8f)for(int i=0;i<5;++i){
                    const float t=scene.catchAge+i*0.09f;
                    out.fillCircle(nx+(i-2)*7*s+scene.gx*t*10*s,ny+(28+t*20)*s,s,kAqua);
                }
            }
        }else if(vesselReady_){
            vessel_.fillSprite(kKey);
            const int shape=scene.feed?1:0;
            const uint16_t film=blend(kBg,scene.feed?rgb(235,226,201):rgb(124,220,239),scene.feed?42:28);
            float surface[53];
            if(!scene.feed)for(int x=-26;x<=26;++x)
                surface[x+26]=scene.surface(x);
            for(int y=-54;y<=37;++y){
                const int left=left_[shape][y+55],right=right_[shape][y+55];
                if(left>right)continue;
                if(scene.feed){vessel_.drawFastHLine(48+left,56+y,right-left+1,film);continue;}
                int run=left;uint16_t previous=film;
                for(int x=left;x<=right;++x){
                    uint16_t color=film;const float depth=y*scene.waterY-surface[x+26];
                    if(depth>=0){
                        int shade=int(depth*(16.0f/70));if(shade>15)shade=15;
                        color=depth<1.3f?kAqua:waterPalette_[shade];
                    }
                    if(x==left)previous=color;
                    else if(color!=previous){vessel_.drawFastHLine(48+run,56+y,x-run,previous);run=x;previous=color;}
                }
                vessel_.drawFastHLine(48+run,56+y,right-run+1,previous);
            }
            for(int i=0;i<scene.count();++i){
                if(scene.hidden(i))continue;const auto& p=scene.particles[i];
                if(scene.feed){
                    const uint16_t c=blend((i%3)?kOrange:kBrown,rgb(232,231,215),45);
                    vessel_.fillCircle(48+p.x,56+p.y,2,c);
                    vessel_.drawPixel(47+p.x,55+p.y,kCream);
                }else littleFish(vessel_,48+p.x,56+p.y,i==0?kOrange:i==1?kCoral:kAqua,0.65f,p.vx<0);
            }
            // Keep every fish fin/grain inside the glass/film silhouette.
            for(int y=-55;y<=42;++y){
                const int left=left_[shape][y+55],right=right_[shape][y+55];
                if(left>right){vessel_.drawFastHLine(12,56+y,73,kKey);continue;}
                if(left>-36)vessel_.drawFastHLine(12,56+y,left+36,kKey);
                if(right<36)vessel_.drawFastHLine(49+right,56+y,36-right,kKey);
            }
            // Fixed translucent narrow-neck bottle in both modes. Warm film for food.
            const uint16_t edge=scene.feed?kCream:kAqua;
            vessel_.fillEllipse(48,3,10,3,kBg);vessel_.drawEllipse(48,3,10,3,edge);
            vessel_.drawLine(38,3,38,25,kMuted);vessel_.drawLine(58,3,58,25,kMuted);
            vessel_.drawLine(38,25,23,39,kMuted);vessel_.drawLine(58,25,73,39,kMuted);
            vessel_.drawLine(23,39,23,84,kMuted);vessel_.drawLine(73,39,73,84,kMuted);
            vessel_.drawRoundRect(23,74,51,21,8,kMuted);
            vessel_.drawLine(28,42,28,68,kCream);vessel_.drawLine(31,42,31,56,kCream);
            if(!scene.feed)for(int i=0;i<5;++i){float by=31+fmodf(scene.time*9+i*11,48),bx=35+(i*7)%22;
                if(scene.wet(bx-48,by-56))vessel_.drawCircle(bx,by,1,kAqua);
            }
            // The vessel stays attached to the display; only its contents follow the IMU.
            if(fabsf(s-1)<0.001f)vessel_.pushSprite(&out,int(cx)-48,int(cy)-56,kKey);
            else vessel_.pushRotateZoom(&out,cx,cy,0,s,s,kKey);
        }else text(out,"显示内存不足",w/2,cy,kCoral,1);
        if(!scene.scoop&&!scene.feed&&active&&ready&&scene.canOpen()){
            // Fixed bottle mouth, with the escaping water following measured gravity.
            const float mouthX=cx,mouthY=cy-54*s;
            for(int i=0;i<9;++i){
                const float t=fmodf(scene.time*1.8f+i/9.0f,1.0f);
                const float x=mouthX+scene.gx*11*t*t*s;
                const float y=mouthY+(-18*t+scene.gy*11*t*t)*s;
                if(y>=h*0.36f)out.fillCircle(x,y,(i%3)?1:2,kAqua);
            }
        }
        if(!scene.scoop&&scene.stream.active&&cy+scene.stream.y*s>=h*0.36f){
            const auto& p=scene.stream;const int x=cx+p.x*s,y=cy+p.y*s;
            if(scene.feed){
                // Purely visual trailing crumbs; one confirmed real grain is one meal.
                for(int i=3;i>=1;--i){
                    float t=i*0.024f;
                    int tx=x-p.vx*t*s,ty=y-p.vy*t*s;
                    if(ty>=h*0.36f)out.fillCircle(tx,ty,(i==1?1.3f:0.8f)*s,p.confirmed?kBrown:kMuted);
                }
                out.fillCircle(x,y,2*s,p.confirmed?kOrange:kMuted);out.drawPixel(x-s,y-s,kCream);
            }
            else{
                littleFish(out,x,y,p.confirmed?kOrange:kMuted,0.80f*s,p.vx<0);
                for(int i=1;i<=3;++i)out.fillCircle(x-i*2*s,y-i*5*s,1.4f*s,kAqua);
            }
        }
        if(scene.feed&&!scene.scoop)for(const auto& p:scene.trails)if(p.active&&p.confirmed){
            const int x=cx+p.x*s,y=cy+p.y*s;
            if(y>=h*0.36f){out.fillCircle(x,y,2*s,kOrange);out.drawPixel(x-s,y-s,kCream);}
        }
        char count[48];snprintf(count,sizeof(count),scene.scoop?"已捞出 %lu 条":scene.feed?"已投放 %lu 粒":"已放入 %lu 条",static_cast<unsigned long>(completed));
        text(out,count,w/2,h*0.87f,kInk,1);
        if(active&&!scene.scoop){out.fillRect(20,h-9,w-40,3,kLine);out.fillRect(20,h-9,(w-40)*feeder_physics::bound(speed,0,1),3,scene.feed?kOrange:kAqua);}
        if(buffered_)present();
    }
private:
    enum:uint16_t{kBg=0x08e5,kLine=0x1a89,kShadow=0x0884,kInk=0xf79b,kMuted=0x8d36,kAqua=0x5ef6,kOrange=0xfe6e,kBrown=0xa305,kCoral=0xfbae,kCream=0xff59,kKey=0xf81f};
    M5Canvas frame_{&M5.Display},vessel_{&M5.Display},history_{&M5.Display};
    bool historyReady_=false,historyValid_=false;uint32_t refreshBand_=0;
    int8_t left_[2][98]={},right_[2][98]={};
    uint16_t waterPalette_[16]={};
    bool buffered_=false,vesselReady_=false,powerRead_=false,charging_=false;
    int battery_=-1;uint32_t batteryAt_=0;
    void present(){
        if(!historyReady_){frame_.pushSprite(0,0);M5.Display.waitDMA();return;}
        const int h=frame_.height(),w=frame_.width();
        const size_t stride=frame_.bufferLength()/h,historyStride=history_.bufferLength()/h;
        const auto stats=feeder_display::present(frame_.getBuffer(),history_.getBuffer(),w,h,
            stride,historyStride,historyValid_,refreshBand_++%((h+feeder_display::kBandHeight-1)/feeder_display::kBandHeight),
            [&](int y,int rows){
                M5.Display.setClipRect(0,y,w,rows);
                frame_.pushSprite(0,0); // Native M5GFX color conversion and clipping.
                M5.Display.waitDMA(); // Destination owns the outstanding transfer.
                return true; // Driver has no per-write error result; not panel readback.
            });
        (void)stats;M5.Display.clearClipRect();
    }
    static uint16_t rgb(int r,int g,int b){return ((r&248)<<8)|((g&252)<<3)|(b>>3);}
    static uint16_t blend(uint16_t bg,uint16_t film,unsigned alpha){
        const unsigned inv=255-alpha;
        return (((((bg>>11)&31)*inv+((film>>11)&31)*alpha)/255)<<11)|
               (((((bg>>5)&63)*inv+((film>>5)&63)*alpha)/255)<<5)|
               (((bg&31)*inv+(film&31)*alpha)/255);
    }
    static void backdrop(lgfx::LovyanGFX& out){
        const int w=out.width(),h=out.height();out.fillScreen(kBg);
        // One uniform sea colour. Static pixel scenery, no RGB565 gradient seams.
        for(int side=0;side<2;++side){
            const int x=side?w-9:9,dir=side?-1:1;
            out.drawLine(x,h-23,x+dir*2,h-62,kLine);
            for(int j=0;j<4;++j){const int y=h-30-j*8;
                out.fillEllipse(x+dir*5,y-3,4,2,kLine);
                out.drawLine(x,y,x-dir*5,y-7,kAqua);
            }
            out.fillCircle(x,h-23,3,kLine);
            out.drawCircle(x+dir*8,101,2,kLine);out.drawCircle(x+dir*2,84,1,kMuted);
        }
        for(int i=0;i<9;++i){const int x=(i*37+5)%w,y=h-18+(i%3)*3;out.drawPixel(x,y,kMuted);}
        // Tiny cream shell at the seafloor; decorations stay outside the bottle.
        out.fillEllipse(w-23,h-22,5,3,kCream);out.drawLine(w-26,h-24,w-23,h-21,kCoral);
    }
    void pollBattery(){uint32_t now=millis();if(powerRead_&&uint32_t(now-batteryAt_)<5000)return;
        powerRead_=true;batteryAt_=now;battery_=M5.Power.getBatteryLevel();charging_=M5.Power.isCharging();}
    static void text(lgfx::LovyanGFX& out,const char* value,int x,int y,uint16_t c,int size){
        out.setFont(&fonts::efontCN_16);out.setTextSize(size);out.setTextColor(c);out.drawCenterString(value,x,y);}
    static void littleFish(lgfx::LovyanGFX& out,int x,int y,uint16_t c,float s,bool left){
        const int facing=left?-1:1;
        out.fillEllipse(x,y,6*s,3*s,c);
        out.fillTriangle(x-facing*5*s,y,x-facing*10*s,y-4*s,x-facing*10*s,y+4*s,c);
        out.drawPixel(x+facing*3*s,y-s,kInk);out.drawPixel(x+facing*4*s,y-s,kBg);
    }
    void topBar(lgfx::LovyanGFX& out,bool online,bool ready){
        out.fillCircle(9,12,3,ready?kAqua:kCoral);out.setFont(&fonts::Font0);out.setTextSize(1);out.setTextColor(kMuted);out.drawString("HoloFish",17,8);
        const int bx=out.width()-44;
        const uint16_t c=charging_?kAqua:battery_>=0&&battery_<=20?kCoral:kInk;
        out.drawRoundRect(bx,4,36,16,4,c);out.fillRect(bx+36,9,2,6,c);
        if(battery_>=0&&battery_<=100)out.fillRect(bx+4,17,28*battery_/100,1,c);
        char percentage[6];
        if(battery_>=0&&battery_<=100)snprintf(percentage,sizeof(percentage),"%d%%",battery_);
        else snprintf(percentage,sizeof(percentage),"--%%");
        out.setFont(&fonts::Font0);out.setTextSize(1);out.setTextColor(kInk);
        out.drawCenterString(percentage,bx+18,7);
    }
};
