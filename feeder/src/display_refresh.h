#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace feeder_display {
constexpr uint32_t kFramePeriodUs=16667; // 60 Hz target; never fake completed frames.
constexpr uint32_t kControlPeriodMs=8;   // Preserve the original input/physics cadence.
constexpr int kBandHeight=8;
class FramePacer {
public:
    bool due(uint32_t now){
        if(!started_){started_=true;next_=now+kFramePeriodUs;return true;}
        if(static_cast<int32_t>(now-next_)<0)return false;
        const uint32_t missed=(now-next_)/kFramePeriodUs;
        skipped_+=missed;next_+=(missed+1)*kFramePeriodUs;
        return true; // No catch-up burst after a slow frame.
    }
    uint32_t skipped()const{return skipped_;}
private:
    uint32_t next_=0,skipped_=0;bool started_=false;
};
struct Stats {uint32_t pixels=0,windows=0;};
// Compare raw 16-bit sprite storage, preserving its byte order. send(y,h)
// must synchronously present those rows through the original sprite API.
// Padding is not a pixel; independent strides and partial last bands are valid.
template<class Send>
Stats present(const void* current,void* previous,int width,int height,
              size_t sourceStride,size_t historyStride,bool& valid,
              int refreshBand,Send send){
    Stats result;
    const size_t rowBytes=width>0?size_t(width)*2:0;
    if(!current||!previous||width<=0||height<=0||sourceStride<rowBytes||historyStride<rowBytes){valid=false;return result;}
    const auto* src=static_cast<const uint8_t*>(current);
    auto* dst=static_cast<uint8_t*>(previous);
    auto dirty=[&](int y){
        if(!valid||y/kBandHeight==refreshBand)return true;
        const int end=y+kBandHeight<height?y+kBandHeight:height;
        for(int row=y;row<end;++row)
            if(memcmp(src+row*sourceStride,dst+row*historyStride,rowBytes))return true;
        return false;
    };
    bool complete=true;
    for(int y=0;y<height;){
        if(!dirty(y)){y+=kBandHeight;continue;}
        const int first=y;y+=kBandHeight;
        while(y<height&&dirty(y))y+=kBandHeight;
        const int end=y<height?y:height;
        if(!send(first,end-first)){complete=false;continue;}
        for(int row=first;row<end;++row)memcpy(dst+row*historyStride,src+row*sourceStride,rowBytes);
        result.pixels+=width*(end-first);++result.windows;
    }
    valid=complete;return result;
}
} // namespace feeder_display
