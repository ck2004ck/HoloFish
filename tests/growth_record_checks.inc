#define CHECK(x) do{if(!(x)){fprintf(stderr,"FAIL record line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
int main(){
 uint32_t meals[17];uint8_t count,bodies[17],fins[17],species[17];
 for(int n=0;n<=17;++n){
  GrowthRecord r{};r.magic=kGrowthMagic;r.version=kGrowthVersion;r.fishCount=n;
  for(int i=0;i<n;++i){r.meals[i]=i==0?4294967295u:i*31;r.bodies[i]=(i+4)%6;r.fins[i]=i%2;r.species[i]=i%4;}
  r.crc=crc32(reinterpret_cast<uint8_t*>(&r),offsetof(GrowthRecord,crc));
  CHECK(decodeGrowth(reinterpret_cast<uint8_t*>(&r),sizeof(r),meals,&count,bodies,fins,species));CHECK(count==n);
  CHECK(!memcmp(meals,r.meals,sizeof(meals))&&!memcmp(bodies,r.bodies,17)&&!memcmp(fins,r.fins,17)&&!memcmp(species,r.species,17));
  reinterpret_cast<uint8_t*>(&r)[12]^=1;CHECK(!decodeGrowth(reinterpret_cast<uint8_t*>(&r),sizeof(r),meals,&count,bodies,fins,species));
 }
 GrowthRecord bad{};bad.magic=kGrowthMagic;bad.version=kGrowthVersion;bad.fishCount=18;bad.crc=crc32(reinterpret_cast<uint8_t*>(&bad),offsetof(GrowthRecord,crc));
 CHECK(!decodeGrowth(reinterpret_cast<uint8_t*>(&bad),sizeof(bad),meals,&count));bad.fishCount=1;bad.bodies[0]=6;bad.crc=crc32(reinterpret_cast<uint8_t*>(&bad),offsetof(GrowthRecord,crc));
 CHECK(!decodeGrowth(reinterpret_cast<uint8_t*>(&bad),sizeof(bad),meals,&count));
 GrowthRecordV3 old{};old.magic=kGrowthMagic;old.version=3;old.fishCount=3;old.meals[1]=51;old.crc=crc32(reinterpret_cast<uint8_t*>(&old),offsetof(GrowthRecordV3,crc));
 CHECK(decodeGrowth(reinterpret_cast<uint8_t*>(&old),sizeof(old),meals,&count,bodies,fins,species)&&count==3&&meals[1]==51&&bodies[0]==255);
 CHECK(!decodeGrowth(reinterpret_cast<uint8_t*>(&old),sizeof(old)-1,meals,&count));
 GrowthRecordV4 legacy{};legacy.magic=kGrowthMagic;legacy.version=4;legacy.fishCount=17;
 for(int i=0;i<17;++i){legacy.meals[i]=i*32;legacy.bodies[i]=i%6;legacy.fins[i]=i%2;}
 legacy.crc=crc32(reinterpret_cast<uint8_t*>(&legacy),offsetof(GrowthRecordV4,crc));
 CHECK(decodeGrowth(reinterpret_cast<uint8_t*>(&legacy),sizeof(legacy),meals,&count,bodies,fins,species));
 CHECK(count==17&&!memcmp(meals,legacy.meals,sizeof(meals))&&!memcmp(bodies,legacy.bodies,17)&&!memcmp(fins,legacy.fins,17));
 for(int i=0;i<17;++i)CHECK(species[i]==0);
 GrowthRecord invalid{};invalid.magic=kGrowthMagic;invalid.version=kGrowthVersion;invalid.fishCount=1;invalid.species[0]=4;
 invalid.crc=crc32(reinterpret_cast<uint8_t*>(&invalid),offsetof(GrowthRecord,crc));
 CHECK(!decodeGrowth(reinterpret_cast<uint8_t*>(&invalid),sizeof(invalid),meals,&count,bodies,fins,species));
 puts("PASS exact production growth codec: 0..17 fish, UINT32 meals/colours, CRC corruption, count/colour bounds, v3/v4 migration to v5 species=fish, invalid species and truncation");
}
