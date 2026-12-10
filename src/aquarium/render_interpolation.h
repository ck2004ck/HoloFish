#pragma once
#include "aquarium.h"
#include <math.h>
#include <type_traits>
namespace aquarium {
// Two pointer-free copies, allocated once in PSRAM by the caller. The live tank
// is never changed by rendering. At most one 20ms physics step of visual delay.
class RenderInterpolator {
public:
    void capture(const Aquarium& tank){previous_=tank;valid_=true;}
    const Aquarium& view(const Aquarium& tank,float alpha){
        if(!valid_||!isfinite(alpha)||alpha>=1||previous_.fishRevision_!=tank.fishRevision_||previous_.activeFish_!=tank.activeFish_)return tank;
        if(alpha<0)alpha=0;
        rendered_=tank;
        // Wrapped clocks/respawned particles must not interpolate across a jump.
        if(tank.time_>=previous_.time_&&tank.time_-previous_.time_<0.1f)
            rendered_.time_=mix(previous_.time_,tank.time_,alpha);
        for(int i=0;i<Aquarium::kColumns;++i)
            rendered_.water_.depth[i]=mix(previous_.water_.depth[i],tank.water_.depth[i],alpha);
        for(int i=0;i<tank.activeFish_;++i){
            auto& f=rendered_.fish_[i];const auto& p=previous_.fish_[i];
            if(f.species!=p.species||f.meals!=p.meals||f.body!=p.body||f.fin!=p.fin)continue;
            f.x=mix(p.x,f.x,alpha);f.y=mix(p.y,f.y,alpha);
            f.swimPhase=phase(p.swimPhase,f.swimPhase,alpha);
            f.kickPhase=phase(p.kickPhase,f.kickPhase,alpha);
        }
        for(int i=0;i<Aquarium::kPellets;++i){
            auto& p=rendered_.pellets_[i];const auto& old=previous_.pellets_[i];
            if(p.state==old.state&&p.state!=Aquarium::PelletState::Empty&&p.age>=old.age&&p.age-old.age<0.1f){p.x=mix(old.x,p.x,alpha);p.y=mix(old.y,p.y,alpha);}
        }
        for(int i=0;i<20;++i){
            auto& b=rendered_.bubbles_[i];const auto& p=previous_.bubbles_[i];
            if(fabsf(b.y-p.y)<20&&fabsf(b.x-p.x)<20){b.x=mix(p.x,b.x,alpha);b.y=mix(p.y,b.y,alpha);b.phase=phase(p.phase,b.phase,alpha);}
        }
        for(int i=0;i<16;++i){
            auto& d=rendered_.splashes_[i];const auto& p=previous_.splashes_[i];
            if(d.life&&p.life&&d.life<=p.life){d.x=mix(p.x,d.x,alpha);d.y=mix(p.y,d.y,alpha);}
        }
        for(int i=0;i<6;++i){
            auto& b=rendered_.catchBubbles_[i];const auto& p=previous_.catchBubbles_[i];
            if(b.life>0&&p.life>0&&b.life<=p.life){b.x=mix(p.x,b.x,alpha);b.y=mix(p.y,b.y,alpha);}
        }
        if(tank.event_.kind==previous_.event_.kind&&tank.event_.seed==previous_.event_.seed&&tank.event_.age>=previous_.event_.age)
            rendered_.event_.age=mix(previous_.event_.age,tank.event_.age,alpha);
        if(tank.scoop_.active&&previous_.scoop_.active&&tank.scoop_.age>=previous_.scoop_.age)
            rendered_.scoop_.age=mix(previous_.scoop_.age,tank.scoop_.age,alpha);
        return rendered_;
    }
private:
    Aquarium previous_,rendered_;bool valid_=false;
    static float mix(float a,float b,float t){return a+(b-a)*t;}
    static float phase(float a,float b,float t){return fabsf(b-a)<1?mix(a,b,t):b;}
};
static_assert(std::is_trivially_copyable<Aquarium>::value,"Render snapshots must not own pointers or resources");
} // namespace aquarium
