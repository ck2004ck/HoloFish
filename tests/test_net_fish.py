"""No device access: contracts plus native execution of the exact production record codec."""
import os, subprocess, unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def text(name):return (ROOT/name).read_text(encoding='utf-8')
class NetFishContracts(unittest.TestCase):
 def test_one_animation_owner_and_guarded_web_commands(self):
  cpp=text('src/wifi_portal.cpp');block=cpp.split('void WifiPortal::handleFishChange()',1)[1].split('bool WifiPortal::writeFish',1)[0]
  for guard in ['isLanRequest','requireCsrf','exactFormFields','boot != bootId_','revision != current.fishRevision','store_->storageReady()','runtimeMailbox_->queueFish']:
   self.assertIn(guard,block)
  self.assertNotIn('tank.',block)
  main=text('src/main.cpp');self.assertIn('fishCommand.revision != tank.fishRevision()',main);self.assertIn('uint32_t(millis() - fishCommand.atMs) > 3000',main)
 def test_manual_colour_control_removed_not_applied_on_other_settings(self):
  self.assertNotIn('renderColorSettings',text('web/dashboard.js'))
  self.assertNotIn('id="colorSettings"',text('web/dashboard.html'))
  block=text('src/main.cpp').split('void applySettings(',1)[1].split('uint32_t roundedMetric',1)[0]
  self.assertNotIn('setFishColors',block)
  update=text('src/wifi_portal.cpp').split('void WifiPortal::handleSettingsUpdate()',1)[1].split('void WifiPortal::',1)[0]
  self.assertNotIn('fish0Body',update)
 def test_reboot_restores_zero_count_and_survivor_colours(self):
  main=text('src/main.cpp');self.assertIn('while (tank.fishCount() > savedFishCount)',main)
  self.assertLess(main.index('applySettings(settings);'),main.index('if (savedBodies[i] < 6'))
  cpp=text('src/config_store.cpp');self.assertIn('"growth_v4"',cpp);self.assertIn('memcmp(&record, &verified, sizeof(record)) == 0',cpp)
  self.assertIn('growthPending_.immediate ||',cpp)
 def test_long_hold_is_exclusive_to_net_and_no_repeated_catch(self):
  cpp=text('feeder/src/main.cpp');self.assertIn('if(keyPressed&&!modePressed&&!scoop)',cpp);self.assertIn('elapsed(now,scoopKeyAt,800)',cpp)
  self.assertIn('if(scoop)gate.block()',cpp);self.assertIn('scoopKeyArmed=scoopKeyTracking=scoopKeyUsed=false',cpp)
  policy=text('shared/pour_policy.h');self.assertNotIn('130',policy);self.assertIn('kStartStableMs = 150',policy)
  self.assertIn('if(scoop)gate.block();',cpp);self.assertNotIn('gestureStable',cpp)
  self.assertNotIn('if(pouring&&scoop',cpp)
 def test_actual_growth_record_codec(self):
  zig=ROOT/'.tools/zig-windows-x86_64-0.13.0/zig.exe'
  if not zig.exists():self.skipTest('local native compiler unavailable')
  cpp=text('src/config_store.cpp')
  records=cpp[cpp.index('constexpr uint32_t kGrowthMagic'):cpp.index('class LockGuard')]
  crc=cpp[cpp.index('uint32_t crc32Update'):cpp.index('void crcField')]
  codec=cpp[cpp.index('template <typename Record>\nbool validGrowthRecord'):cpp.index('bool readGrowthFile')]
  source='#include <cstdint>\n#include <cstddef>\n#include <cstring>\n#include <cstdio>\n#include <cstdlib>\nstruct ConfigStore{static constexpr int kMaxFish=17;};\n'+records+crc+codec+text('tests/growth_record_checks.inc')
  out=ROOT/'docs/pour-unlock';out.mkdir(exist_ok=True);path=ROOT/'.tools/growth-record-runtime.cpp';path.write_text(source,encoding='utf-8')
  env={**os.environ,'ZIG_GLOBAL_CACHE_DIR':str(ROOT/'.tools/zig-cache'),'ZIG_LOCAL_CACHE_DIR':str(ROOT/'.tools/zig-local')}
  subprocess.run([str(zig),'c++','-std=c++11','-O1',str(path),'-o',str(out/'growth-record-runtime.exe')],cwd=ROOT,env=env,check=True,capture_output=True)
  result=subprocess.run([str(out/'growth-record-runtime.exe')],check=True,capture_output=True,text=True)
  (out/'test-growth-record-runtime.log').write_text(result.stdout,encoding='utf-8')
if __name__=='__main__':unittest.main()
