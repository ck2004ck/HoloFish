#pragma once
#include <stdint.h>
#include <string.h>

// Exact damage comparison, not lossy motion detection. No heap/driver dependencies.
namespace frame_transfer {
constexpr int kWidth=240, kHeight=240, kBandHeight=8, kTileWidth=16;
constexpr int kBandPixels=kWidth*kBandHeight, kBands=kHeight/kBandHeight;
constexpr uint32_t kTargetFrameUs=33333;
struct Stats { uint32_t pixels=0, windows=0; };
// Snapshot lives in PSRAM, two small scratch buffers live in internal RAM.
// send(x,y,w,h,rgb) must complete synchronously; failed rectangles stay dirty.
template<class Send>
Stats present(const uint8_t* indexed,const uint16_t* palette,unsigned paletteSize,
              uint8_t* previous,bool& valid,uint8_t* band,uint16_t* rgb,
              int shakeX,int shakeY,int overlayHeight,int refreshBand,Send send) {
    Stats stats;
    if(!indexed||!palette||!paletteSize||!previous||!band||!rgb)return stats;
    if(overlayHeight<0)overlayHeight=0;if(overlayHeight>kHeight)overlayHeight=kHeight;
    bool complete=true;
    for(int by=0;by<kHeight;by+=kBandHeight){
        for(int y=0;y<kBandHeight;++y){
            const int destY=by+y;uint8_t* out=band+y*kWidth;
            if(destY<overlayHeight||(!shakeX&&!shakeY)){
                const uint8_t* source=indexed+destY*kWidth;
                for(int x=0;x<kWidth;++x)out[x]=source[kWidth-1-x];
            }else{
                const int sy=destY-shakeY;
                if(sy<overlayHeight||sy>=kHeight){memset(out,0,kWidth);continue;}
                const uint8_t* source=indexed+sy*kWidth;
                for(int x=0;x<kWidth;++x){const int sx=kWidth-1-x-shakeX;out[x]=sx>=0&&sx<kWidth?source[sx]:0;}
            }
        }
        bool dirty[kWidth/kTileWidth]={};
        for(int tile=0;tile<kWidth/kTileWidth;++tile){
            dirty[tile]=!valid||by/kBandHeight==refreshBand;
            for(int y=0;y<kBandHeight&&!dirty[tile];++y)
                dirty[tile]=memcmp(band+y*kWidth+tile*kTileWidth,previous+(by+y)*kWidth+tile*kTileWidth,kTileWidth)!=0;
        }
        for(int tile=0;tile<kWidth/kTileWidth;){
            if(!dirty[tile]){++tile;continue;}
            const int first=tile++;while(tile<kWidth/kTileWidth&&dirty[tile])++tile;
            const int left=first*kTileWidth,width=(tile-first)*kTileWidth;
            int count=0;
            for(int y=0;y<kBandHeight;++y)for(int x=left;x<left+width;++x){
                const unsigned ink=band[y*kWidth+x];rgb[count++]=palette[ink<paletteSize?ink:0];
            }
            if(!send(left,by,width,kBandHeight,rgb)){complete=false;continue;}
            for(int y=0;y<kBandHeight;++y)memcpy(previous+(by+y)*kWidth+left,band+y*kWidth+left,width);
            stats.pixels+=count;++stats.windows;
        }
    }
    valid=complete;return stats;
}
} // namespace frame_transfer
