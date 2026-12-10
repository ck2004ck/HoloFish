#include <M5Unified.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <esp_system.h>
#include <atomic>
#include "../../shared/pour_protocol.h"
#include "../../shared/pour_policy.h"
#include "feeder_ui.h"
#include "firmware_info.h"
// Use board-routed square-wave buzzer tones, not recorded/PCM speaker audio.

namespace {
std::atomic<bool> connected{false},advertiseAgain{false},ackOverflow{false};
std::atomic<uint32_t> linkRevision{0};
BLECharacteristic* commandCharacteristic=nullptr;
QueueHandle_t ackQueue=nullptr;
StaticQueue_t ackControl;
alignas(pour::Frame) uint8_t ackStorage[4*sizeof(pour::Frame)]={};

class ServerCallbacks:public BLEServerCallbacks {
    void onConnect(BLEServer*)override{connected.store(true);linkRevision.fetch_add(1);}
    void onDisconnect(BLEServer*)override{connected.store(false);linkRevision.fetch_add(1);advertiseAgain.store(true);}
};
class AckCallbacks:public BLECharacteristicCallbacks {
    void onWrite(BLECharacteristic* characteristic)override{
        const std::string bytes=characteristic->getValue();pour::Frame ack;
        if(pour::decode(reinterpret_cast<const uint8_t*>(bytes.data()),bytes.size(),ack)&&ack.kind==pour::Kind::Ack)
            if(xQueueSend(ackQueue,&ack,0)!=pdTRUE)ackOverflow.store(true);
    }
};
FeederUi ui;
feeder_physics::ImuFilter filter;
feeder_physics::Scene scene;
pour::Gate gate;
bool feed=true,ready=false,pending=false,uncertain=false,protocolFault=false,fishFull=false;
bool scoop=false,scoopEmpty=false,scoopKeyArmed=false,scoopKeyTracking=false,scoopKeyUsed=false;
uint32_t scoopKeyAt=0,scoopCount=0;
bool manual=false,wasPouring=false,keyUsed=false;
bool speakerReady=false,resultFeedback=false;
uint32_t revision=0,session=0,sequence=0,pendingAt=0,pendingSequence=0;
uint32_t nextHello=0,retryAfter=0,lastKeyAt=0;
feeder_display::FramePacer framePacer;
uint32_t feedCount=0,fishCount=0,resultAt=0;
const char* resultMessage="";
char pendingOperation=0;
const char* message="保持静止校准";
bool issueAction(uint32_t now);

void stopSound(){if(speakerReady)M5.Buzzer.stop();}
void successSound(char operation,uint32_t){
    if(!speakerReady)return;
    // Distinct short square-wave cues; exactly one tone per Applied ACK.
    const unsigned frequency=operation=='F'?3200:operation=='R'?1500:2000;
    const uint32_t duration=operation=='F'?28:70;
    if(!M5.Buzzer.tone(frequency,duration))Serial.println("[buzzer] tone unavailable");
}
bool transmit(const pour::Frame& frame){
    if(!connected.load()||linkRevision.load()!=revision||!commandCharacteristic)return false;
    uint8_t data[pour::kPacketBytes];pour::encode(frame,data);
    commandCharacteristic->setValue(data,sizeof(data));commandCharacteristic->notify();return true;
}
void resetTransport(uint32_t now){
    revision=linkRevision.load();session=esp_random();if(!session)session=1;
    sequence=0;ready=pending=uncertain=protocolFault=fishFull=false;
    manual=wasPouring=false;resultFeedback=false;
    scoopKeyArmed=scoopKeyTracking=scoopKeyUsed=false;scoopEmpty=false;
    gate.block();scene.cancelOutlet();stopSound();
    nextHello=now+350;retryAfter=now;
    xQueueReset(ackQueue);ackOverflow.store(false);
    message=connected.load()?"连接确认中":"未连接";
}
void stopGesture(){gate.block();manual=false;resultFeedback=false;scene.cancelOutlet();stopSound();}
void beginManual(uint32_t now){
    // KEY1 / M5.BtnA is an explicit single action, not a synthetic IMU gesture.
    if(!connected.load()||!ready){message="尚未连接就绪";return;}
    if(protocolFault){message="请重新连接";return;}
    if(uncertain){message="上次结果未确认";return;}
    if(pending){message="等待确认";return;}
    if(!feed&&!scoop&&fishFull){message="鱼缸已满";return;}
    
    if(keyUsed&&!pour::elapsed(now,lastKeyAt,400))return;
    gate.block();scoopEmpty=false;resultFeedback=false;scene.beginKeyOutlet();manual=true;
    if(issueAction(now)){keyUsed=true;lastKeyAt=now;message=scoop?"按键捞鱼":feed?"按键投食":"按键放鱼";}
    else manual=false;
}
void receiveAcks(uint32_t now){
    pour::Frame ack;
    while(xQueueReceive(ackQueue,&ack,0)==pdTRUE){
        if(!connected.load()||linkRevision.load()!=revision||ack.session!=session)continue;
        if(!ack.sequence&&ack.result==pour::Result::Ready){ready=true;if(!uncertain&&!protocolFault)message="准备就绪";continue;}
        if(!pending||ack.sequence!=pendingSequence||ack.operation!=pendingOperation)continue;
        pending=false;
        const bool success=ack.result==pour::Result::Applied;
        scene.resolve(success);
        if(success){
            if(ack.operation=='F'){if(feedCount!=UINT32_MAX)++feedCount;}else if(ack.operation=='R'){if(scoopCount!=UINT32_MAX)++scoopCount;}else if(fishCount!=UINT32_MAX)++fishCount;
            successSound(ack.operation,now);message=ack.operation=='R'?"捞鱼成功":"倒入成功";
        }else if(ack.result==pour::Result::Full){
            if(ack.operation=='A')fishFull=true;
            retryAfter=now+800;message=ack.operation=='F'?"饲料暂满":"鱼缸已满";
        }else if(ack.result==pour::Result::Empty){scoopEmpty=true;gate.block();message="没有可捞的小鱼";}else if(ack.result==pour::Result::Busy){retryAfter=now+500;message=ack.operation=='R'?"小网收起中":"稍候再倒";}
        else{protocolFault=true;gate.block();message="请重新连接";}
        manual=false;resultMessage=message;resultAt=now;resultFeedback=true;
        Serial.printf("[ack] seq=%lu result=%u count=%u\n",static_cast<unsigned long>(ack.sequence),unsigned(ack.result),ack.count);
    }
}
void serviceTransport(uint32_t now){
    if(ackOverflow.exchange(false)){protocolFault=true;pending=false;stopGesture();message="确认队列异常";}
    if(!connected.load())return;
    if(!ready&&!protocolFault&&static_cast<int32_t>(now-nextHello)>=0){
        pour::Frame hello;hello.session=session;transmit(hello);nextHello=now+1000;
    }
    if(pending&&pour::elapsed(now,pendingAt,pour::kAckTimeoutMs)){
        // Never automatically replay an uncertain action, even after reconnection.
        pending=false;uncertain=true;stopGesture();message="结果未确认";
    }
}
bool issueAction(uint32_t now){
    if(pending||!ready||uncertain||protocolFault||sequence==UINT32_MAX){scene.cancelOutlet();return false;}
    pour::Frame request;request.kind=pour::Kind::Request;request.operation=scoop?'R':feed?'F':'A';request.session=session;request.sequence=++sequence;
    if(!transmit(request)){stopGesture();message="连接已断开";return false;}
    pending=true;pendingAt=now;pendingSequence=request.sequence;pendingOperation=request.operation;
    message="等待确认";
    if(scoop)gate.block(); // Scoop can only come from a deliberate KEY1 hold.
    Serial.printf("[pour] seq=%lu op=%c source=%s\n",static_cast<unsigned long>(sequence),request.operation,manual?"KEY1":"IMU");
    return true;
}
void issueCrossing(uint32_t now){
    if(manual||!gate.active()){scene.cancelOutlet();return;}
    issueAction(now);
}
}  // namespace

void setup(){
    Serial.begin(115200);auto cfg=M5.config();cfg.internal_mic=false;cfg.internal_spk=true;
    M5.begin(cfg);ui.begin();scene.reset(true);
    M5.Speaker.setVolume(180);speakerReady=M5.Speaker.begin()&&M5.Buzzer.isEnabled();
    ackQueue=xQueueCreateStatic(4,sizeof(pour::Frame),ackStorage,&ackControl);
    if(!ackQueue){message="通信初始化失败";protocolFault=true;return;}
    BLEDevice::init("FishFeeder");BLEServer* server=BLEDevice::createServer();server->setCallbacks(new ServerCallbacks());
    BLEService* service=server->createService(pour::kServiceUuid);
    commandCharacteristic=service->createCharacteristic(pour::kCommandUuid,BLECharacteristic::PROPERTY_NOTIFY|BLECharacteristic::PROPERTY_READ);
    commandCharacteristic->addDescriptor(new BLE2902());
    auto* ack=service->createCharacteristic(pour::kAckUuid,BLECharacteristic::PROPERTY_WRITE);ack->setCallbacks(new AckCallbacks());
    service->start();auto* advertising=BLEDevice::getAdvertising();advertising->addServiceUUID(pour::kServiceUuid);advertising->start();
    Serial.printf("[feeder] firmware=%s protocol=2\n",kFeederFirmwareVersion);
}
void updateController(){
    M5.update();uint32_t now=millis();
    static uint32_t lastStep=now;
    if(!ackQueue)return;
    if(advertiseAgain.exchange(false))BLEDevice::startAdvertising();
    if(linkRevision.load()!=revision)resetTransport(now);
    receiveAcks(now);serviceTransport(now);

    const auto mask=M5.Imu.update();m5::IMU_Class::imu_data_t data{};M5.Imu.getImuData(&data);
    // Stamp completed reads, not the start of an earlier BLE/audio/UI operation.
    now=millis();float dt=(now-lastStep)*0.001f;lastStep=now;if(dt<=0)dt=0.001f;
    static uint32_t lastImuSample=0,lastGyroSample=0;
    static bool imuSeen=false,gyroSeen=false;
    if(mask&m5::IMU_Class::sensor_mask_gyro){lastGyroSample=now;gyroSeen=true;}
    const bool gyroFresh=gyroSeen&&uint32_t(now-lastGyroSample)<=50;
    bool longSampleGap=false;
    if(mask&m5::IMU_Class::sensor_mask_accel){
        const uint32_t gap=imuSeen?uint32_t(now-lastImuSample):0;
        if(imuSeen&&gap>500){gate.block();longSampleGap=true;} // A real long pause must be re-armed upright.
        filter.sample(feeder_physics::vec(data.accel.x,data.accel.y,data.accel.z),
                      feeder_physics::vec(data.gyro.x,data.gyro.y,data.gyro.z),
                      imuSeen?gap*0.001f:0.01f,true,gyroFresh);
        lastImuSample=now;imuSeen=true;
    }
    auto pose=filter.pose;
    const bool accelFresh=imuSeen&&uint32_t(now-lastImuSample)<=50;
    if(!accelFresh)pose.valid=false;
    // Missing/invalid acceleration still blocks automatic gestures, never KEY1.
    if(!pending){
        if(!imuSeen)message="IMU 暂未就绪";
        else if(!accelFresh)message="IMU 暂无新数据";
        else if(filter.error!=feeder_physics::ImuFilter::Error::None){
            using Error=feeder_physics::ImuFilter::Error;
            message=filter.error==Error::GapMotion?"晃动过强请回正":
                    filter.error==Error::BadAccel?"加速度数据异常":
                    filter.error==Error::BadGyro?"陀螺数据异常":"采样时钟异常";
        }else if(!pose.calibrated)message="保持静止校准";
        else if(longSampleGap)message="采样过慢请回正";
    }
    const bool modePressed=M5.BtnB.wasPressed();
    const bool keyPressed=M5.BtnA.wasPressed();
    if(modePressed){
        if(pending){gate.block();message="等待本次完成";}
        else{
            if(scoop){scoop=false;feed=true;}else if(feed)feed=false;else scoop=true;
            uncertain=false;fishFull=scoopEmpty=false;scoopKeyArmed=scoopKeyTracking=scoopKeyUsed=false;
            stopGesture();scene.reset(feed);scene.scoop=scoop;
            if(scoop){scene.particles[0].x=0;scene.particles[0].y=0;}retryAfter=now+350;message="请先回正";
        }
    }
    if(pose.valid&&pose.angle<pour::kResetAngle){
        uncertain=false;fishFull=scoopEmpty=false;
        if(!pending&&ready&&!protocolFault)message="准备就绪";
    }
    const bool usable=connected.load()&&ready&&!uncertain&&!protocolFault&&pose.valid&&pose.calibrated;
    // Scoop is KEY1-only; ordinary pouring uses the original gate, without
    // the beta5 rate/impact latch or 500ms upright delay.
    if(scoop)gate.block();
    else if(!manual)gate.update(pose.angle,usable,pose.y<0.2f,now);
    if(!M5.BtnA.isPressed()){scoopKeyArmed=true;scoopKeyTracking=scoopKeyUsed=false;}
    if(scoop&&M5.BtnA.isPressed()&&!modePressed&&scoopKeyArmed&&!scoopKeyUsed){
        if(!scoopKeyTracking){scoopKeyTracking=true;scoopKeyAt=now;}
        if(pour::elapsed(now,scoopKeyAt,800)){scoopKeyUsed=true;beginManual(now);}
    }
    if(keyPressed&&!modePressed&&!scoop)beginManual(now);
    const bool pouring=usable&&gate.active()&&!manual;
    if(wasPouring&&!pouring&&!pending&&!scene.stream.confirmed)scene.cancelOutlet();
    wasPouring=pouring;
    if(!usable){
        gate.block();
        if(!pending&&!scene.stream.confirmed)scene.cancelOutlet();
    }
    // Current IMU/water state must be applied BEFORE evaluating the mouth.
    float remaining=fminf(dt,0.16f);
    for(int step=0;step<8&&remaining>0.00001f;++step){
        const float slice=fminf(remaining,0.02f);scene.step(pose,slice,pouring&&!pending&&!fishFull&&static_cast<int32_t>(now-retryAfter)>=0);remaining-=slice;
    }
    if(pouring&&!scoop&&!pending&&!fishFull&&static_cast<int32_t>(now-retryAfter)>=0)scene.requestOutlet();
    if(scene.takeCrossing())issueCrossing(now);
    if(pouring&&!scoop&&!pending&&!fishFull&&static_cast<int32_t>(now-retryAfter)>=0)
        message=(!feed&&!scene.canOpen())?"瓶口尚未出水":scene.flow()>.5f?"流量较大":"缓缓倒入";
    if(!connected.load()&&pose.calibrated)message="未连接";
    if(connected.load()&&!ready&&!protocolFault&&pose.calibrated)message="连接确认中";
}
void drawUi(){
    const uint32_t now=millis();
    if(!ackQueue){ui.draw(scene,false,false,false,message,0,0);return;}
    const bool pouring=wasPouring;
    {
        float speed=scene.flow();
        const char* visibleMessage=message;
        if(connected.load()&&ready){
            if(protocolFault)visibleMessage="请重新连接";
            else if(uncertain)visibleMessage="上次结果未确认";
            else if(!pending){
                if(scoop&&scoopEmpty)visibleMessage="没有可捞的小鱼";
                else if(!feed&&!scoop&&fishFull)visibleMessage="鱼缸已满";
                else if(resultFeedback&&!pour::elapsed(now,resultAt,700))visibleMessage=resultMessage;
            }
        }
        ui.draw(scene,connected.load(),ready,pouring&&!fishFull&&!scoopEmpty,visibleMessage,scoop?scoopCount:feed?feedCount:fishCount,speed);
    }
}
void loop(){
    static bool controlStarted=false;
    static uint32_t lastControl=0;
    const uint32_t now=millis();
    if(!controlStarted||uint32_t(now-lastControl)>=feeder_display::kControlPeriodMs){
        controlStarted=true;lastControl=now;updateController();
    }
    // Absolute microsecond deadlines: drawing duration does not accumulate drift.
    if(framePacer.due(micros()))drawUi();
    delay(1); // Yield to BLE/RTOS without the old unconditional 8ms display delay.
}
