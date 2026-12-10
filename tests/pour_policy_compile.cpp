#include "../shared/pour_protocol.h"
#include "../shared/pour_policy.h"
static_assert(pour::kPacketBytes<=20,"Default MTU");
static_assert(pour::intervalMs(true,0)==1000 && pour::intervalMs(true,2000)==700 && pour::intervalMs(true,5000)==500,"Feed acceleration");
static_assert(pour::intervalMs(false,0)==1400 && pour::intervalMs(false,2000)==1000 && pour::intervalMs(false,5000)==700,"Fish acceleration");
static_assert(pour::intervalMs(true,UINT32_MAX)==500,"No overflow on long held tilt");
static_assert(pour::elapsed(25,UINT32_MAX-25,50),"Millis wrap");
int main(){return 0;}
