#define main originalPourRegressionMain
#include "pour_runtime.cpp"
#undef main
#include "../src/aquarium/pour_actions.h"
int main(){
 using namespace aquarium;using pour::Result;
 Aquarium tank;tank.reset(17);uint32_t values[17]={11,57,230};tank.setMeals(values,17);
 tank.setFishColors(0,{1,1});tank.setFishColors(1,{2,0});tank.setFishColors(2,{4,1});
 const auto revision=tank.fishRevision();CHECK(!tank.removeFish(-1)&&!tank.removeFish(3)&&tank.fishRevision()==revision);
 CHECK(tank.removeFish(1)&&tank.fishCount()==2&&tank.fishRevision()!=revision);
 CHECK(tank.meals(0)==11&&tank.meals(1)==230&&tank.stage(1)==GrowthStage::SparklingAdult);
 CHECK(tank.fishColors(0).bodyPalette==1&&tank.fishColors(1).bodyPalette==4&&tank.fishColors(1).finVariant==1);
 CHECK(tank.addFish()&&tank.meals(2)==0&&tank.meals(1)==230);
 uint32_t lastFeed=0,lastFish=0;pour::Receiver receiver;pour::Frame hello,response;hello.session=7;receiver.prepare(hello,response);
 pour::Frame remove;remove.kind=pour::Kind::Request;remove.operation='R';remove.session=7;remove.sequence=1;
 CHECK(receiver.prepare(remove,response));auto result=applyPour(tank,'R',1000,lastFeed,lastFish);CHECK(result==Result::Applied&&tank.fishCount()==2);
 response=receiver.finish(remove,result,tank.fishCount());CHECK(!receiver.prepare(remove,response)&&response.result==Result::Applied&&tank.fishCount()==2);
 CHECK(tank.meals(1)==230&&tank.fishColors(1).bodyPalette==4);
 CHECK(applyPour(tank,'R',1100,lastFeed,lastFish)==Result::Busy&&tank.fishCount()==2);
 tank.update(.1f,{0,0});for(int i=0;i<15;++i)tank.update(.1f,{0,0});
 CHECK(applyPour(tank,'R',1600,lastFeed,lastFish)==Result::Applied&&tank.fishCount()==1);
 for(int i=0;i<16;++i)tank.update(.1f,{0,0});
 CHECK(applyPour(tank,'R',2200,lastFeed,lastFish)==Result::Applied&&tank.fishCount()==0);
 CHECK(applyPour(tank,'R',3000,lastFeed,lastFish)==Result::Empty&&tank.fishCount()==0);
 std::vector<uint8_t> frame(kWidth*kHeight+32,0xCD);
 for(int i=0;i<3000;++i){if(i%30==0)tank.shake(120);tank.update(.02f,{.2f,-.1f});if(i%15==0)tank.draw(frame.data()+16);CHECK(tank.fishCount()==0&&tank.pelletCount()<=8);}
 for(int i=0;i<16;++i)CHECK(frame[i]==0xCD&&frame[frame.size()-1-i]==0xCD);
 CHECK(applyPour(tank,'A',4000,lastFeed,lastFish)==Result::Applied&&tank.fishCount()==1&&tank.meals(0)==0);
 CHECK(tank.fishColors(0).bodyPalette<6);for(int i=1;i<17;++i)CHECK(tank.addFish());
 CHECK(applyPour(tank,'A',5000,lastFeed,lastFish)==Result::Full&&tank.fishCount()==17);
 CHECK(applyPour(tank,'?',6000,lastFeed,lastFish)==Result::Invalid);
 printf("PASS production roster removes selected/last fish, preserves survivor meals/colour, fresh fry on add; BLE duplicate removal; cooldown/full/empty; 60s zero-fish physics/render and boundaries\n");
 printf("PASS %u roster/aquarium assertions\n",checks);
}
