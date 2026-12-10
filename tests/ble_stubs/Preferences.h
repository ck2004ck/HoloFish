#pragma once
#include <map>
#include <string>
#include <vector>
#include <cstring>
struct Preferences{
 static std::map<std::string,std::vector<uint8_t>>& values(){static std::map<std::string,std::vector<uint8_t>> v;return v;}
 static unsigned& writes(){static unsigned n=0;return n;}static bool& fail(){static bool b=false;return b;}
 bool begin(const char*,bool){return true;}
 size_t getBytesLength(const char* k){return values()[k].size();}
 size_t getBytes(const char* k,void* out,size_t cap){auto& b=values()[k];if(b.size()>cap)return 0;memcpy(out,b.data(),b.size());return b.size();}
 size_t putBytes(const char* k,const void* p,size_t n){if(fail())return 0;const auto* b=(const uint8_t*)p;values()[k]=std::vector<uint8_t>(b,b+n);++writes();return n;}
 bool isKey(const char* k){return values().count(k)&&!values()[k].empty();}
 bool remove(const char* k){if(fail())return false;values().erase(k);return true;}
};
