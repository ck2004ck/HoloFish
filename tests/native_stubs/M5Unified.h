#pragma once
// Host-only surface/transport doubles. Never used by PlatformIO firmware builds.
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <vector>
#include <string>
#include <deque>
#include <algorithm>
inline uint32_t& hostTime(){static uint32_t time=0;return time;}
inline uint32_t millis(){return hostTime();}
inline uint32_t micros(){return hostTime()*1000u;}
inline void delay(unsigned ms){hostTime()+=ms;}
inline uint32_t& hostFrameDelayMs(){static uint32_t cost=0;return cost;}
struct HostSerial {void begin(unsigned){} template<class... T> void printf(const char*,T...){} void println(const char*){}};
static HostSerial Serial;
struct StaticQueue_t{};
struct HostQueue {unsigned depth,size;std::deque<std::vector<uint8_t>> items;};
using QueueHandle_t=HostQueue*;
constexpr int pdTRUE=1,pdFALSE=0;
inline QueueHandle_t xQueueCreateStatic(unsigned depth,unsigned size,uint8_t*,StaticQueue_t*){auto* q=new HostQueue;q->depth=depth;q->size=size;return q;}
inline int xQueueSend(QueueHandle_t q,const void* item,unsigned){if(q->items.size()>=q->depth)return pdFALSE;const auto* p=static_cast<const uint8_t*>(item);q->items.emplace_back(p,p+q->size);return pdTRUE;}
inline int xQueueReceive(QueueHandle_t q,void* item,unsigned){if(q->items.empty())return pdFALSE;memcpy(item,q->items.front().data(),q->size);q->items.pop_front();return pdTRUE;}
inline void xQueueReset(QueueHandle_t q){q->items.clear();}
namespace fonts {static int Font0,efontCN_16;}
inline unsigned& hostSpriteCreates(){static unsigned n=0;return n;}
inline unsigned& hostFailSpriteNumber(){static unsigned n=0;return n;}
namespace lgfx {
struct Label {std::string value;int x,y,size;uint16_t color;bool center,tiny;};
class LovyanGFX {
public:
 int w=135,h=240,pivotX=0,pivotY=0,textSize=1;uint16_t textColor=0xffff;bool tiny=false;
 static float& lastVesselAngle(){static float a=999;return a;}
 std::vector<uint16_t> pixels;std::vector<Label> labels;
 LovyanGFX(){pixels.resize(w*h);}
 int clipX=0,clipY=0,clipW=135,clipH=240;
 void* getBuffer(){return pixels.data();}uint32_t bufferLength()const{return pixels.size()*2;}
 void setClipRect(int x,int y,int width,int height){clipX=x;clipY=y;clipW=width;clipH=height;}
 void clearClipRect(){clipX=clipY=0;clipW=w;clipH=h;}void waitDMA(){}
 int width()const{return w;}int height()const{return h;}
 void setColorDepth(int){}void setPsram(bool){}void setPivot(int x,int y){pivotX=x;pivotY=y;}
 void* createSprite(int width,int height){if(++hostSpriteCreates()==hostFailSpriteNumber())return nullptr;w=width;h=height;pixels.assign(w*h,0);return pixels.data();}
 void fillScreen(uint16_t c){std::fill(pixels.begin(),pixels.end(),c);labels.clear();}void fillSprite(uint16_t c){fillScreen(c);}
 void drawPixel(int x,int y,uint16_t c){if(x>=0&&x<w&&y>=0&&y<h)pixels[y*w+x]=c;}
 void fillRect(int x,int y,int width,int height,uint16_t c){for(int j=std::max(y,0);j<std::min(y+height,h);++j)for(int i=std::max(x,0);i<std::min(x+width,w);++i)drawPixel(i,j,c);}
 void drawFastHLine(int x,int y,int width,uint16_t c){fillRect(x,y,width,1,c);}
 void drawLine(int x0,int y0,int x1,int y1,uint16_t c){int dx=abs(x1-x0),sx=x0<x1?1:-1,dy=-abs(y1-y0),sy=y0<y1?1:-1,error=dx+dy;
  for(;;){drawPixel(x0,y0,c);if(x0==x1&&y0==y1)break;int e=error*2;if(e>=dy){error+=dy;x0+=sx;}if(e<=dx){error+=dx;y0+=sy;}}}
 void drawRect(int x,int y,int width,int height,uint16_t c){drawFastHLine(x,y,width,c);drawFastHLine(x,y+height-1,width,c);fillRect(x,y,1,height,c);fillRect(x+width-1,y,1,height,c);}
 void fillEllipse(int x,int y,int rx,int ry,uint16_t c){if(rx<=0||ry<=0)return;for(int j=-ry;j<=ry;++j)for(int i=-rx;i<=rx;++i)if(float(i*i)/(rx*rx)+float(j*j)/(ry*ry)<=1)drawPixel(x+i,y+j,c);}
 void drawEllipse(int x,int y,int rx,int ry,uint16_t c){for(int a=0;a<360;++a){float t=a*0.0174532925f;drawPixel(int(lroundf(x+rx*cosf(t))),int(lroundf(y+ry*sinf(t))),c);}}
 void fillCircle(int x,int y,int r,uint16_t c){fillEllipse(x,y,r,r,c);}void drawCircle(int x,int y,int r,uint16_t c){drawEllipse(x,y,r,r,c);}
 void fillRoundRect(int x,int y,int width,int height,int r,uint16_t c){
  fillRect(x+r,y,width-2*r,height,c);fillRect(x,y+r,width,height-2*r,c);
  fillCircle(x+r,y+r,r,c);fillCircle(x+width-r-1,y+r,r,c);fillCircle(x+r,y+height-r-1,r,c);fillCircle(x+width-r-1,y+height-r-1,r,c);
 }
 void drawRoundRect(int x,int y,int width,int height,int r,uint16_t c){
  drawLine(x+r,y,x+width-r-1,y,c);drawLine(x+r,y+height-1,x+width-r-1,y+height-1,c);
  drawLine(x,y+r,x,y+height-r-1,c);drawLine(x+width-1,y+r,x+width-1,y+height-r-1,c);
  for(int a=0;a<90;++a){float t=a*0.0174532925f;int dx=lroundf(r*cosf(t)),dy=lroundf(r*sinf(t));
   drawPixel(x+r-dx,y+r-dy,c);drawPixel(x+width-r-1+dx,y+r-dy,c);drawPixel(x+r-dx,y+height-r-1+dy,c);drawPixel(x+width-r-1+dx,y+height-r-1+dy,c);}}
 void fillTriangle(int ax,int ay,int bx,int by,int cx,int cy,uint16_t c){int minx=std::min({ax,bx,cx}),maxx=std::max({ax,bx,cx}),miny=std::min({ay,by,cy}),maxy=std::max({ay,by,cy});
  for(int y=miny;y<=maxy;++y)for(int x=minx;x<=maxx;++x){int a=(x-ax)*(by-ay)-(y-ay)*(bx-ax),b=(x-bx)*(cy-by)-(y-by)*(cx-bx),d=(x-cx)*(ay-cy)-(y-cy)*(ax-cx);if((a>=0&&b>=0&&d>=0)||(a<=0&&b<=0&&d<=0))drawPixel(x,y,c);}}
 void setFont(const int* font){tiny=font==&fonts::Font0;}void setTextSize(int size){textSize=size;}void setTextColor(uint16_t c){textColor=c;}
 void drawCenterString(const char* s,int x,int y){labels.push_back({s,x,y,textSize,textColor,true,tiny});}
 void drawString(const char* s,int x,int y){labels.push_back({s,x,y,textSize,textColor,false,tiny});}
 void pushRotateZoom(LovyanGFX* out,float x,float y,float degrees,float sx,float sy,uint16_t key){
  lastVesselAngle()=degrees;float a=degrees*0.0174532925f,c=cosf(a),s=sinf(a);int reach=std::max(w,h)*std::max(sx,sy);
  for(int py=std::max(0,int(y-reach));py<std::min(out->h,int(y+reach));++py)for(int px=std::max(0,int(x-reach));px<std::min(out->w,int(x+reach));++px){
   int lx=int(lroundf(((px-x)*c+(py-y)*s)/sx+pivotX)),ly=int(lroundf((-(px-x)*s+(py-y)*c)/sy+pivotY));
   if(lx>=0&&lx<w&&ly>=0&&ly<h&&pixels[ly*w+lx]!=key)out->drawPixel(px,py,pixels[ly*w+lx]);}}
};
}
namespace m5 {class IMU_Class {public:
 enum{sensor_mask_accel=1,sensor_mask_gyro=2};struct V{float x=0,y=0,z=0;};struct imu_data_t{V accel,gyro;};imu_data_t input;bool fresh=true;unsigned mask=3,readCostMs=0;
 unsigned update(){delay(readCostMs);return fresh?mask:0;}void getImuData(imu_data_t* data){*data=input;}
};}
struct HostButton {bool pressed=false,down=false;bool isPressed(){return down;}bool wasPressed(){bool p=pressed;pressed=false;return p;}};
struct HostTone {uint32_t at;unsigned frequency,duration;};
struct HostSpeaker {std::vector<HostTone> tones;bool begin(){return true;}void setVolume(unsigned){}void tone(unsigned f,unsigned ms){tones.push_back({millis(),f,ms});}bool playRaw(const int16_t*,size_t samples,unsigned,bool,unsigned,int,bool){tones.push_back({millis(),samples<=400?2300u:920u,unsigned(samples/16)});return true;}void stop(){}};
struct HostBuzzer {std::vector<HostTone> tones;bool isEnabled(){return true;}bool tone(unsigned f,unsigned ms){tones.push_back({millis(),f,ms});return true;}void stop(){}};
struct HostPower {int level=80;bool charging=false;int getBatteryLevel(){return level;}bool isCharging(){return charging;}};
struct HostM5 {lgfx::LovyanGFX Display;m5::IMU_Class Imu;HostButton BtnA,BtnB;HostSpeaker Speaker;HostBuzzer Buzzer;HostPower Power;struct Config{bool internal_mic=true,internal_spk=true;};Config config(){return Config{};}void begin(Config){}void update(){}};
static HostM5 M5;
inline uint64_t& hostSentPixels(){static uint64_t n=0;return n;}
inline std::vector<uint16_t>& hostIntendedScreen(){static std::vector<uint16_t> p;return p;}
class M5Canvas:public lgfx::LovyanGFX {public:M5Canvas(lgfx::LovyanGFX*){}void pushSprite(lgfx::LovyanGFX* out,int x,int y,uint16_t key){
 lgfx::LovyanGFX::lastVesselAngle()=0;
 for(int py=0;py<h;++py)for(int px=0;px<w;++px)if(pixels[py*w+px]!=key)out->drawPixel(x+px,y+py,pixels[py*w+px]);
 }void pushSprite(int,int){
 hostIntendedScreen()=pixels;M5.Display.labels=labels;
 const auto& d=M5.Display;
 for(int y=std::max(0,d.clipY);y<std::min(h,d.clipY+d.clipH);++y)
  for(int x=std::max(0,d.clipX);x<std::min(w,d.clipX+d.clipW);++x){M5.Display.pixels[y*w+x]=pixels[y*w+x];++hostSentPixels();}
 delay((hostFrameDelayMs()*std::min(h,d.clipH)+h-1)/h);}};
