#pragma once
#include "aquarium.h"
#include "../../shared/pour_protocol.h"
namespace aquarium {
inline pour::Result applyPour(Aquarium& tank, char operation, uint32_t now, uint32_t& lastFeed, uint32_t& lastFish) {
    if (operation == 'F') {
        if (tank.pelletCount() >= 8) return pour::Result::Full;
        if (uint32_t(now-lastFeed) < 400) return pour::Result::Busy;
        if (!tank.shake(kWidth/2.0f)) return pour::Result::Busy;
        lastFeed=now; return pour::Result::Applied;
    }
    if (operation != 'A' && operation != 'R') return pour::Result::Invalid;
    if (operation == 'A' && tank.fishCount() >= 17) return pour::Result::Full;
    if (operation == 'R' && !tank.fishCount()) return pour::Result::Empty;
    if (uint32_t(now-lastFish) < 600) return pour::Result::Busy;
    const bool changed=operation=='A'?tank.addFish():tank.scoopFish();
    if (!changed) return pour::Result::Busy;
    lastFish=now; return pour::Result::Applied;
}
}
