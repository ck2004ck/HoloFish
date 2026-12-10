#include <string>
#define main originalPourRegressionMain
#include "pour_runtime.cpp"
#undef main
#include "../src/aquarium/pour_actions.h"
static void dump(const char* name,const std::vector<uint8_t>& pixels){
 std::string path=std::string(".tools/preview/")+name+".ppm";FILE* f=fopen(path.c_str(),"wb");CHECK(f);fprintf(f,"P6\n240 240\n255\n");
 for(int y=0;y<240;++y)for(int x=0;x<240;++x){uint16_t c=aquarium::kPalette[pixels[16+y*240+239-x]];
  unsigned char rgb[]={static_cast<unsigned char>(((c>>11)&31)*255/31),static_cast<unsigned char>(((c>>5)&63)*255/63),static_cast<unsigned char>((c&31)*255/31)};fwrite(rgb,1,3,f);}fclose(f);
}
int main(){
 using namespace aquarium;Aquarium tank;tank.reset(99);for(int i=0;i<3;++i)CHECK(tank.species(i)==Species::Fish);
 while(tank.fishCount())CHECK(tank.removeFish(0));
 unsigned totals[4]={};
 for(int i=0;i<10000;++i){CHECK(tank.addFish());auto kind=tank.species(0);CHECK(unsigned(kind)<4);++totals[unsigned(kind)];CHECK(tank.meals(0)==0&&tank.fish_[0].falling>0);CHECK(tank.removeFish(0));}
 CHECK(totals[0]>6700&&totals[0]<7300);for(int i=1;i<4;++i)CHECK(totals[i]>800&&totals[i]<1200);
 printf("SPECIES samples=10000 fish=%u jelly=%u seahorse=%u octopus=%u\n",totals[0],totals[1],totals[2],totals[3]);
 std::vector<uint8_t> pixels(240*240+32,0xcd);uint32_t meals[17]={};
 for(int kind=0;kind<4;++kind){
  tank.reset(93);while(tank.fishCount()>1)CHECK(tank.removeFish(1));CHECK(tank.setSpecies(0,static_cast<Species>(kind)));
  meals[0]=9;tank.setMeals(meals,17);auto& fish=tank.fish_[0];fish.x=90;fish.y=120;fish.vx=fish.vy=0;fish.falling=0;
  float small=fish.halfHeight;fish.target=0;fish.reactIn=0;tank.searchIn_=1;
  auto& pellet=tank.pellets_[0];pellet={};pellet.x=fish.x+fish.facing*fish.radius;pellet.y=fish.y;pellet.state=Aquarium::PelletState::Wet;
  tank.update(.01f,{0,0});CHECK(tank.meals(0)==10&&tank.stage(0)==GrowthStage::Juvenile&&tank.bites_[0].remaining>0);
  CHECK(tank.species(0)==static_cast<Species>(kind)&&fish.halfHeight>=small);
  if(kind)CHECK(fabsf(fish.growthFromScale-.70f)<.01f);
  for(int i=0;i<30;++i)tank.update(.01f,{0,0});CHECK(tank.meals(0)==10); // no extra meal from effects
  for(unsigned eaten:{0u,10u,50u,200u}){
   meals[0]=eaten;tank.setMeals(meals,17);fish.x=120;fish.y=130;fish.falling=0;tank.draw(pixels.data()+16);
   for(int i=0;i<240*240;++i)CHECK(pixels[16+i]<kPaletteSize);
   for(int i=0;i<16;++i)CHECK(pixels[i]==0xcd&&pixels[pixels.size()-1-i]==0xcd);
   char name[60];snprintf(name,sizeof(name),"creature-%d-%u",kind,eaten);dump(name,pixels);
  }
 }
 tank.reset(43);CHECK(tank.addFish());for(int i=0;i<4;++i){CHECK(tank.setSpecies(i,static_cast<Species>(i)));meals[i]=60;}
 tank.setMeals(meals,17);for(int i=0;i<4;++i){tank.fish_[i].x=40+i*52;tank.fish_[i].y=120;tank.fish_[i].facing=1;tank.fish_[i].falling=0;}
 for(int j=0;j<25;++j){tank.draw(pixels.data()+16);char name[60];snprintf(name,sizeof(name),"creatures-%02d",j);dump(name,pixels);tank.update(.065f,{0,0});}
 auto survivor=tank.species(2);CHECK(tank.removeFish(1)&&tank.species(1)==survivor);
 auto caught=tank.species(tank.fishCount()-1);CHECK(tank.scoopFish());CHECK(tank.scoop_.fish.species==caught);int remaining=tank.fishCount();
 bool splash=false;for(int i=0;i<39;++i){tank.update(.01f,{0,0});for(auto& d:tank.splashes_)splash|=d.life>0;}
 CHECK(splash);for(int i=0;i<6;++i)CHECK(tank.catchBubbles_[i].rise>=18&&tank.catchBubbles_[i].rise<=28);
 for(int i=0;i<170;++i)tank.update(.01f,{0,0});CHECK(!tank.scoopBusy()&&tank.fishCount()==remaining);for(auto& b:tank.catchBubbles_)CHECK(b.life==0);
 for(int kind=0;kind<4;++kind)for(float x:{0.f,239.f})for(float y:{-40.f,260.f}){
  tank.scoop_.active=true;tank.scoop_.age=.39f;tank.scoop_.fish.species=static_cast<Species>(kind);tank.scoop_.fish.x=x;tank.scoop_.fish.y=y;
  tank.draw(pixels.data()+16);for(int i=0;i<16;++i)CHECK(pixels[i]==0xcd&&pixels[pixels.size()-1-i]==0xcd);
 }
 printf("PASS all four species eat once/flash/grow/render safely; survivor and detached scoop retain species; entry splash/catch bubbles; previews use actual draw/update\n");
 printf("PASS %u creature/animation assertions\n",checks);
}
