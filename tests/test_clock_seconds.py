from pathlib import Path
import hashlib,json,os,subprocess,unittest
R=Path(__file__).resolve().parents[1]
def read(p):return (R/p).read_text(encoding='utf-8')
def function(source,ret,name):return ret+' '+name+'('+source.split(ret+' '+name+'(',1)[1].split('\n}',1)[0]+'\n}'
class ClockSecondsTests(unittest.TestCase):
 def test_legacy_crc_and_non_settings_storage_unchanged(self):
  old=read('backups/before-v1.3/src/config_store.cpp');now=read('src/config_store.cpp')
  for name in ['settingsCrcV1','settingsCrcV2','settingsCrc','settingsCrcV5','settingsCrcV6']:
   self.assertEqual(function(old,'uint32_t',name),function(now,'uint32_t',name))
  self.assertEqual(old.split('uint32_t wifiCrc(',1)[1].split('bool parseSettings(',1)[0],now.split('uint32_t wifiCrc(',1)[1].split('bool parseSettings(',1)[0])
  self.assertEqual(old.split('bool readSettingsFile(',1)[1],now.split('bool readSettingsFile(',1)[1])
 def test_schema7_migrates_old_settings_with_seconds_off(self):
  s=read('src/config_store.cpp');h=read('src/config_store.h')
  self.assertIn('bool showSeconds = false;',h)
  for check in ['schema == 7 ? 5 : schema == 6 ? 4','schema >= 5 && schema <= 7','schema >= 6 && schema <= 7','schema >= 2 && schema <= 7','cJSON_IsBool(seconds)','schema == 7 ? settingsCrcV7(parsed)']:
   self.assertIn(check,s)
  parse=s.split('bool parseSettings(',1)[1].split('bool serializeSettings(',1)[0]
  self.assertIn('if (schema == 7)',parse);self.assertIn('parsed.showSeconds=cJSON_IsTrue(seconds)',parse)
 def test_seconds_hardware_snapshot_and_live_apply(self):
  p=read('src/wifi_portal.cpp');m=read('src/main.cpp');ui=read('web/dashboard.js')
  self.assertIn('next.second = local.tm_sec',p);self.assertIn('statusBarView.second = portal.second',m)
  self.assertIn('statusBarView.showSeconds = settings.showSeconds',m);self.assertIn('statusBarView.showSeconds = portal.showSeconds',m)
  self.assertIn('requested.showSeconds = server_.arg("showSeconds") == "1"',p)
  self.assertIn('(server_.arg("showSeconds") != "0" && server_.arg("showSeconds") != "1")',p)
  self.assertIn("q('showSeconds').checked=!!set.showSeconds",ui)
 def test_actual_production_serializer_and_crc(self):
  zig=R/'.tools/zig-windows-x86_64-0.13.0/zig.exe'
  if not zig.exists():self.skipTest('native C++ compiler not available')
  source=read('src/config_store.cpp');header=read('src/config_store.h')
  settings='struct Settings {'+header.split('  struct Settings {',1)[1].split('\n  };',1)[0]+'\n};'
  cpp='#include <stdint.h>\n#include <cstdio>\n#include <cstring>\n#include <cstdlib>\n#include <initializer_list>\n'
  cpp+='class ConfigStore {public:static constexpr int kMaxFish=17;'+settings+'};\n'
  for ret,name in [('uint32_t','crc32Update'),('void','crcField')]+[('uint32_t',n) for n in ['settingsCrcV1','settingsCrcV2','settingsCrc','settingsCrcV5','settingsCrcV6','settingsCrcV7']]+[('bool','appendText'),('bool','serializeSettings')]:cpp+=function(source,ret,name)+'\n'
  cpp+=r"""
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FAIL serializer %d: %s\n",__LINE__,#x);exit(1);}}while(0)
int main(){unsigned count=0;
 for(bool time:{false,true})for(bool wifi:{false,true})for(bool seconds:{false,true})for(unsigned q=4;q<=12;++q){
  ConfigStore::Settings s;s.generation=UINT32_MAX;s.showTime=time;s.showWifi=wifi;s.showSeconds=seconds;s.statusBarEnabled=time||wifi;s.clockScaleQuarter=q;
  s.micMinimumThreshold=2000000;s.micNoiseMultiplierTenths=300;s.micCrestRatioTenths=100;s.micTransientCooldownMs=5000;s.micLoudSensitivityTenths=100;s.micBeatSensitivityTenths=40;
  const auto crc6=settingsCrcV6(s),crc7=settingsCrcV7(s);s.showSeconds=!seconds;CHECK(settingsCrcV6(s)==crc6&&settingsCrcV7(s)!=crc7);s.showSeconds=seconds;
  unsigned char bytes[1568];memset(bytes,0xcd,sizeof(bytes));size_t length=0;
  CHECK(serializeSettings(s,(char*)bytes+16,1536,length));CHECK(length<1536&&strlen((char*)bytes+16)==length);
  for(unsigned i=0;i<16;++i)CHECK(bytes[i]==0xcd&&bytes[sizeof(bytes)-i-1]==0xcd);
  printf("%s",bytes+16);CHECK(!serializeSettings(s,(char*)bytes+16,16,length));++count;
 }
 fprintf(stderr,"PASS production serializeSettings/settings CRCs: %u combinations, legacy CRC6 unchanged, CRC7 covers seconds, <=1536 bytes, bounded writes and short-buffer rejection; no NVS hardware test\n",count);
}
"""
  out=R/'docs/v1.3';out.mkdir(exist_ok=True);path=out/'settings-codec-runtime.cpp';path.write_text(cpp,encoding='utf-8')
  env=os.environ.copy();env['ZIG_GLOBAL_CACHE_DIR']=str(R/'.tools/zig-cache');env['ZIG_LOCAL_CACHE_DIR']=str(R/'.tools/zig-local')
  exe=out/'settings-codec-runtime.exe'
  subprocess.run([str(zig),'c++','-std=c++17','-O2',str(path),'-o',str(exe)],cwd=R,env=env,check=True,capture_output=True)
  result=subprocess.run([str(exe)],check=True,capture_output=True,text=True)
  records=[json.loads(line) for line in result.stdout.splitlines()];self.assertEqual(len(records),72)
  seen=set()
  for obj in records:
   self.assertEqual(obj['schemaVersion'],7);d=obj['display'];seen.add((d['showTime'],d['showWifi'],d['showSeconds'],d['clockScaleQuarter']))
   self.assertIsInstance(d['showSeconds'],bool);self.assertEqual(d['statusBarEnabled'],d['showTime'] or d['showWifi']);self.assertEqual(len(obj['aquarium']['fishColors']),17)
  self.assertEqual(len(seen),72)
  (out/'test-settings-codec-runtime.log').write_text(result.stderr+'PASS Python JSON decoding/field round-trip for all 72 serialized settings records. Production parser migration is covered by code contracts, not native cJSON execution.\n',encoding='utf-8')
if __name__=='__main__':unittest.main()
