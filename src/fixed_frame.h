#pragma once
#include <stdint.h>
namespace fixed_frame {
class Pacer {
public:
 void begin(uint64_t now){next_=now+33333;skipped_=0;}
 bool due(uint64_t now){if(now<next_)return false;const uint64_t n=(now-next_)/33333;skipped_+=n;next_+=(n+1)*33333;return true;}
 uint16_t targetFps()const{return 30;}
 uint64_t takeSkipped(){const auto n=skipped_;skipped_=0;return n;}
private:uint64_t next_=0,skipped_=0;
};
}
