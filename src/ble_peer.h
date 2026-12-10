#pragma once
#include <stdint.h>
#include <string.h>
namespace ble_peer {
struct Record {uint8_t version=1,type=0;char address[18]={};uint32_t crc=0;};
static_assert(sizeof(Record)==24,"Stable peer storage layout");
inline uint32_t checksum(const Record& r){uint32_t c=0xffffffff;const auto* p=reinterpret_cast<const uint8_t*>(&r);for(int i=0;i<20;++i){c^=p[i];for(int b=0;b<8;++b)c=(c>>1)^(0xedb88320u&-(int32_t(c&1)));}return ~c;}
inline bool addressValid(const char* p){bool nonzero=false,notff=false;for(int i=0;i<17;++i){const char c=p[i];if(i%3==2){if(c!=':')return false;}else{if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return false;nonzero|=c!='0';notff|=c!='f'&&c!='F';}}return p[17]==0&&nonzero&&notff;}
inline bool valid(const Record& r){return r.version==1&&r.type<=3&&addressValid(r.address)&&r.crc==checksum(r);}
inline Record make(const char* address,uint8_t type){Record r;if(address&&strlen(address)==17){memcpy(r.address,address,18);r.type=type;r.crc=checksum(r);}return r;}
class Retry {
public:
 void begin(uint32_t now){next_=now+1200;paused_=false;failures_=0;}
 bool due(uint32_t now)const{return !paused_&&int32_t(now-next_)>=0;}
 void failed(uint32_t now){const uint32_t waits[]={2000,5000,10000,30000};next_=now+waits[failures_];if(failures_<3)++failures_;}
 void linked(){failures_=0;}
 void disconnected(uint32_t now){next_=now+1000;}
 void pause(){paused_=true;}
 void resume(uint32_t now){paused_=false;failures_=0;next_=now+1200;}
 bool paused()const{return paused_;}
private:uint32_t next_=0;uint8_t failures_=0;bool paused_=false;
};
}
