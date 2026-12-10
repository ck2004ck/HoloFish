from pathlib import Path
import hashlib,json,unittest
ROOT=Path(__file__).resolve().parents[1]
def text(name):return (ROOT/name).read_text(encoding='utf-8')
class RenderPerformanceContracts(unittest.TestCase):
 def test_no_aquarium_gameplay_or_feeder_physics_change(self):
  previous=json.loads(text('releases/holofish-v1.1/source-hashes.json'))
  for name,h in previous.items():
   if name.startswith(('src/aquarium/','feeder/src/','shared/')) and not name.endswith('firmware_info.h') and name not in ('feeder/src/main.cpp','feeder/src/feeder_ui.h','feeder/src/pour_scene.h'):
    data=(ROOT/name).read_bytes()
    if name=='src/aquarium/aquarium.h':data=data.replace(b'    friend class RenderInterpolator; // Read-only display snapshots; never update gameplay.\r\n',b'')
    if name=='src/aquarium/aquarium.cpp':
     old=(ROOT/'backups/before-v1.3'/name).read_bytes();a=data.index(b'void drawStatusBar(');b=data.index(b'void Aquarium::draw(',a);oa=old.index(b'void drawStatusBar(');ob=old.index(b'void Aquarium::draw(',oa);data=data[:a]+old[oa:ob]+data[b:]
    self.assertEqual(hashlib.sha256(data).hexdigest(),h,name)
  for name in ['src/imu_input.cpp','src/snap_input.cpp']:
   self.assertEqual(hashlib.sha256((ROOT/name).read_bytes()).hexdigest(),previous[name],name)
 def test_target_30_no_spi_overclock_and_physics_unchanged(self):
  main=text('src/main.cpp');helper=text('src/frame_transfer.h')
  self.assertIn('kTargetFrameUs=33333',helper);self.assertIn('framePacer.due(now)',main);self.assertNotIn('framePacer.observe',main);self.assertIn('fixed_frame::Pacer',main)
  self.assertIn('gfx->begin(40000000)',main);self.assertIn('kPhysicsPeriodUs = 20000',main)
  self.assertIn('refreshBand++%frame_transfer::kBands',main)
 def test_allocations_are_one_time_and_bounded(self):
  main=text('src/main.cpp');render=main.split('uint32_t renderFrame()',1)[1].split('void setup()',1)[0]
  self.assertNotIn('heap_caps_malloc',render);self.assertNotIn('new ',render)
  self.assertIn('frame_transfer::kBandPixels*sizeof(uint16_t)',main)
  self.assertIn('previousFrame=static_cast<uint8_t*>',main)
  self.assertNotIn('kHeight * sizeof(uint16_t)',main)
 def test_true_runtime_metrics_not_estimated_fps(self):
  main=text('src/main.cpp');portal=text('src/wifi_portal.cpp');web=text('web/render.js')
  for field in ['drawUs','prepareUs','transferUs','transferPermille','targetFps']:
   self.assertIn(field,portal);self.assertIn(field,web)
  self.assertIn('frames * 1000000.0f / elapsedUs',main)
  self.assertIn('sentPixelsTotal*1000/(uint64_t(frames)',main)
 def test_snapshot_fields_and_current_web(self):
  h=text('src/runtime_snapshot.h');self.assertIn('renderDrawUs=0,renderPrepareUs=0,renderTransferUs=0',h)
  self.assertIn('transferPermille=0,targetFps=30',h)
if __name__=='__main__':unittest.main()
