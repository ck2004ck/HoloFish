#include <string>
#define main originalPourRegressionMain
#include "pour_runtime.cpp"
#undef main
#include "../src/aquarium/pour_actions.h"
static void dumpTank(const char* name, const std::vector<uint8_t>& pixels){
 const std::string file=std::string(".tools/preview/")+name+".ppm";
 FILE* f=fopen(file.c_str(),"wb");CHECK(f);fprintf(f,"P6\n240 240\n255\n");
 for(int y=0;y<240;++y)for(int x=0;x<240;++x){uint16_t c=aquarium::kPalette[pixels[16+y*240+239-x]];
  unsigned char rgb[]={static_cast<unsigned char>(((c>>11)&31)*255/31),static_cast<unsigned char>(((c>>5)&63)*255/63),static_cast<unsigned char>((c&31)*255/31)};fwrite(rgb,1,3,f);
 }fclose(f);
}
int main(){
 using namespace aquarium;Aquarium tank;tank.reset(72);uint32_t values[17]={5,51,234};tank.setMeals(values,17);tank.setFishColors(2,{3,1});
 tank.fish_[2].x=115;tank.fish_[2].y=130;tank.fish_[2].falling=0;
 const auto meals=tank.meals(2),revision=tank.fishRevision();CHECK(tank.scoopFish());CHECK(tank.fishCount()==2&&tank.scoopBusy()&&tank.fishRevision()!=revision);
 CHECK(tank.scoop_.fish.meals==meals&&tank.scoop_.fish.bodyPalette==3&&tank.scoop_.shown==GrowthStage::SparklingAdult);
 CHECK(tank.meals(0)==5&&tank.meals(1)==51);CHECK(!tank.scoopFish()&&tank.fishCount()==2);
 tank.consumeGrowthDirty();uint32_t lastFeed=0,lastFish=0;CHECK(applyPour(tank,'R',5000,lastFeed,lastFish)==pour::Result::Busy&&tank.fishCount()==2);
 std::vector<uint8_t> pixels(240*240+32,0xCD),without(240*240);
 for(float age:{.24f,.38f,.64f,1.02f,1.18f}){
  tank.scoop_.age=age;tank.draw(pixels.data()+16);tank.scoop_.active=false;tank.draw(without.data());tank.scoop_.active=true;
  unsigned changed=0;for(int i=0;i<240*240;++i){CHECK(pixels[16+i]<kPaletteSize);changed+=pixels[16+i]!=without[i];}
  CHECK(changed>80);for(int i=0;i<16;++i)CHECK(pixels[i]==0xCD&&pixels[pixels.size()-1-i]==0xCD);
  if(age==.24f)dumpTank("tank-net-enter",pixels);if(age==.38f)dumpTank("tank-net-catch",pixels);if(age==1.02f)dumpTank("tank-net-lift",pixels);
 }
 tank.scoop_.age=0;tank.scoop_.lifted=false;
 for(int i=0;i<27;++i){char name[40];snprintf(name,sizeof(name),"tank-net-%02d",i);tank.draw(pixels.data()+16);dumpTank(name,pixels);tank.update(.065f,{0,0});}
 tank.scoop_.active=true;tank.scoop_.age=0;for(int i=0;i<180;++i)tank.update(.01f,{0,0});CHECK(!tank.scoopBusy()&&tank.fishCount()==2);
 CHECK(!tank.consumeGrowthDirty()); // Animation itself does not add meals or remove fish again.
 CHECK(tank.addFish()&&tank.meals(2)==0);CHECK(tank.scoopFish());CHECK(tank.fishCount()==2);
 // Extreme target positions/tilts and all growth forms must render safely.
 for(float x:{0.f,12.f,230.f,239.f})for(float y:{-30.f,50.f,218.f,260.f})for(float age:{.01f,.39f,.65f,1.2f}){
  tank.scoop_.fish.x=x;tank.scoop_.fish.y=y;tank.scoop_.age=age;tank.scoop_.fish.halfWidth=31;
  tank.draw(pixels.data()+16);for(int i=0;i<16;++i)CHECK(pixels[i]==0xCD&&pixels[pixels.size()-1-i]==0xCD);
 }
 for(int i=0;i<160;++i)tank.update(.01f,{.9f,.5f});while(tank.fishCount())CHECK(tank.removeFish(tank.fishCount()-1));
 CHECK(!tank.scoopFish()&&!tank.scoopBusy());
 // Random generation samples the palette, not the reusable slot index; valid and fresh.
 unsigned paletteMask=0,finMask=0;
 for(int i=0;i<100;++i){CHECK(tank.addFish());const auto c=tank.fishColors(0);CHECK(c.bodyPalette<6&&c.finVariant<2&&tank.meals(0)==0);paletteMask|=1u<<c.bodyPalette;finMask|=1u<<c.finVariant;CHECK(tank.removeFish(0));}
 CHECK(paletteMask==63&&finMask==3);
 printf("PASS production scoop animation: atomic remove, snapshot colour/stage, entry/catch/lift visible, busy/no extra delete or meal, 64 edge cases, palette/buffer bounds; random add covers six bodies/two fins\n");
 printf("PASS %u animation/random-fish assertions\n",checks);
}

