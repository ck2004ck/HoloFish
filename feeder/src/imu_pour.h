#pragma once
#include <math.h>
#include <stdint.h>

namespace feeder_physics {
inline float bound(float v,float a,float b){return fmaxf(a,fminf(b,v));}
struct Vec { float x=0,y=0,z=0; };
inline Vec vec(float x,float y,float z){Vec v;v.x=x;v.y=y;v.z=z;return v;}
inline float dot(Vec a,Vec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline float length(Vec v){return sqrtf(dot(v,v));}
inline Vec normalized(Vec v){float n=length(v);return n>0.001f?vec(v.x/n,v.y/n,v.z/n):vec(0,0,1);}
struct Pose { float x=0,y=1,angle=0,shakeX=0,shakeY=0; bool valid=false,calibrated=false; };
class ImuFilter {
public:
    enum class Error:uint8_t { None, MissingSample, BadTiming, BadAccel, BadGyro, GapMotion };
    Pose pose;
    Error error=Error::None;
    bool recoveredGap=false,accelOnly=false;
    void sample(Vec accel,Vec gyro,float dt,bool fresh,bool gyroFresh=true){
        pose.valid=false;error=Error::None;recoveredGap=false;accelOnly=false;
        if(!fresh){oppositeStable_=0;error=Error::MissingSample;return;}
        if(!isfinite(dt)||dt<=0){oppositeStable_=0;error=Error::BadTiming;return;}
        if(!isfinite(accel.x)||!isfinite(accel.y)||!isfinite(accel.z)){
            oppositeStable_=0;error=Error::BadAccel;return;
        }
        const float norm=length(accel);
        if(norm<0.25f||norm>3.0f){oppositeStable_=0;error=Error::BadAccel;return;}
        float rate=0;
        if(gyroFresh){
            if(!isfinite(gyro.x)||!isfinite(gyro.y)||!isfinite(gyro.z)||!isfinite(rate=length(gyro))||rate>1500){
                oppositeStable_=0;error=Error::BadGyro;return;
            }
        }
        // A long interval is a scheduling gap, not proof that the just-read
        // accelerometer sample is bad. Do NOT extrapolate the last gyro over it.
        recoveredGap=dt>0.1f;accelOnly=recoveredGap||!gyroFresh;
        if(accelOnly&&(norm<0.65f||norm>1.35f)){
            oppositeStable_=0;error=Error::GapMotion;return;
        }
        const Vec a=normalized(accel);
        if(!pose.calibrated){
            if(norm<0.88f||norm>1.12f||rate>12){stable_=0;sum_=Vec{};return;}
            if(stable_>0&&dot(a,normalized(sum_))<0.995f){stable_=0;sum_=Vec{};}
            sum_.x+=a.x;sum_.y+=a.y;sum_.z+=a.z;stable_+=fminf(dt,0.02f);
            if(stable_<0.65f)return;
            base_=g_=normalized(sum_);
            Vec axis=fabsf(base_.x)<0.8f?vec(1,0,0):vec(0,1,0);
            const float parallel=dot(axis,base_);
            right_=normalized(vec(axis.x-parallel*base_.x,axis.y-parallel*base_.y,axis.z-parallel*base_.z));
            pose.calibrated=true;
        }
        if(accelOnly){
            // Fresh, near-1g acceleration can safely restore current gravity.
            // This also handles different accel/gyro output rates without
            // treating a stale gyro value as a fresh rotation measurement.
            g_=a;oppositeStable_=0;
        }else{
            const float k=0.0174532925f;
            Vec w=vec(gyro.x*k,gyro.y*k,gyro.z*k),old=g_;
            g_=normalized(vec(old.x-(w.y*old.z-w.z*old.y)*dt,
                              old.y-(w.z*old.x-w.x*old.z)*dt,
                              old.z-(w.x*old.y-w.y*old.x)*dt));
            // Accelerometer only corrects drift near 1 g; gyro bridges real shakes.
            if(norm>0.65f&&norm<1.35f){
                // Normalized linear blending alone cannot recover from exactly
                // opposite vectors after a missed fast flip. Confirm a stationary
                // opposite reading for 120ms before recovering to the accelerometer.
                if(dot(g_,a)<-0.95f&&rate<12)oppositeStable_+=dt;else oppositeStable_=0;
                if(oppositeStable_>=0.12f){g_=a;oppositeStable_=0;}
                else{
                    const float blend=1-expf(-dt/0.24f);
                    g_=normalized(vec(g_.x+(a.x-g_.x)*blend,g_.y+(a.y-g_.y)*blend,g_.z+(a.z-g_.z)*blend));
                }
            }else oppositeStable_=0;
        }
        const float vertical=bound(dot(g_,base_),-1,1),horizontal=dot(g_,right_);
        // Accelerometers report support/specific force, not downward gravity.
        // Display-right is the projected sensor +X axis; display-down is -base.
        // Do not fold pitch (out of the screen) into an invented sideways force.
        pose.x=-horizontal;pose.y=vertical;
        pose.angle=acosf(vertical)*57.29578f;
        pose.shakeX=bound(dot(accel,right_)-horizontal,-1.6f,1.6f);
        pose.shakeY=bound(vertical-dot(accel,base_),-1.6f,1.6f);
        pose.valid=true;
    }
private:
    Vec base_,right_,g_,sum_;
    float stable_=0,oppositeStable_=0;
};
}  // namespace feeder_physics
