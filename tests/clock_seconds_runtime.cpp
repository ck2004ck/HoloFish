#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "../src/status_bar.h"
#include "../src/display_policy.h"
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"FAIL seconds %d: %s\n",__LINE__,#x);exit(1);}}while(0)
int main(){
 using namespace aquarium;std::vector<uint8_t> a(57600+32,0xcd),b(a.size(),0xcd);
 for(unsigned scale=4;scale<=12;++scale)for(bool seconds:{false,true})for(bool wifi:{false,true})for(bool valid:{false,true})for(bool time:{false,true}){
  std::fill(a.begin(),a.end(),0xcd);std::fill(b.begin(),b.end(),0xcd);
  StatusBarView v;v.showTime=time;v.showWifi=wifi;v.showSeconds=seconds;v.clockScaleQuarter=scale;v.timeValid=valid;v.hour=23;v.minute=59;v.second=58;v.wifiConnected=true;v.wifiLevel=3;
  drawStatusBar(a.data()+16,v);v.second=59;drawStatusBar(b.data()+16,v);
  CHECK(seconds&&time&&valid?a!=b:a==b);
  const int height=display_policy::barHeight(time,wifi,scale);
  for(int y=0;y<height;++y)for(int x=210;x<240;++x)CHECK(a[16+y*240+x]==b[16+y*240+x]);
  for(int x=0;x<240&&height;++x)CHECK(a[16+(height-1)*240+x]==0);
  for(int i=0;i<16;++i)CHECK(a[i]==0xcd&&b[i]==0xcd&&a[a.size()-1-i]==0xcd&&b[b.size()-1-i]==0xcd);
  for(int i=16+height*240;i<int(a.size())-16;++i)CHECK(a[i]==0xcd&&b[i]==0xcd);
 }
 StatusBarView midnight;midnight.showTime=midnight.showSeconds=midnight.timeValid=true;midnight.hour=23;midnight.minute=59;midnight.second=59;drawStatusBar(a.data()+16,midnight);
 midnight.hour=midnight.minute=midnight.second=0;drawStatusBar(b.data()+16,midnight);CHECK(a!=b);
 printf("PASS %u seconds assertions: nine scales, valid/unset time, independent time/Wi-Fi/seconds, actual second changes, midnight, no separator/overlap, full buffer guards; software only\n",checks);
}
