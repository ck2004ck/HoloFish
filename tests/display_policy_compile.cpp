#include "../src/display_policy.h"
using namespace display_policy;
static_assert(!fromLegacy(false).showTime && !fromLegacy(false).showWifi,"Old off");
static_assert(fromLegacy(true).showTime && fromLegacy(true).showWifi,"Old on");
static_assert(barHeight(false,false)==0 && barHeight(false,true)==12,"Independent display");
static_assert(barHeight(true,false)==16 && barHeight(true,true)==16,"Default height");
static_assert(validScale(4)&&validScale(12)&&!validScale(3)&&!validScale(13),"Scale limits");
static_assert(glyphWidth(6)==8&&glyphHeight(6)==11&&clockWidth(6)==44,"Default scale");
static_assert(kClockY+glyphHeight(12)<barHeight(true,false,12),"Maximum font fits");
static_assert((240+clockWidth(12))/2<214,"No Wi-Fi overlap even at 3x");
static_assert(clockWidth(12,true)==141 && (240+clockWidth(12,true))/2<214,"Seconds fit without Wi-Fi overlap at 3x");
int main(){return 0;}
