from pathlib import Path
import unittest
R=Path(__file__).resolve().parents[1]
def read(p):return (R/p).read_text(encoding='utf-8')
class AdaptiveDisplayContracts(unittest.TestCase):
 def test_material_controller_and_fixed_vessel(self):
  m=read('feeder/src/main.cpp');h=read('feeder/src/pour_scene.h');ui=read('feeder/src/feeder_ui.h')
  self.assertNotIn('burstRemaining',m);self.assertNotIn('pour::intervalMs',m)
  self.assertIn('scene.requestOutlet()',m);self.assertIn('scene.flow()',m)
  self.assertIn('alive_[outlet_]=false',h);self.assertIn('pose.angle<35',h)
  self.assertIn('scene.surface(',ui);self.assertIn('backdrop(out)',ui)
 def test_sixty_hz_schedule_and_control_independence(self):
  h=read('feeder/src/display_refresh.h');m=read('feeder/src/main.cpp')
  self.assertIn('kFramePeriodUs=16667',h);self.assertIn('kControlPeriodMs=8',h)
  self.assertIn('framePacer.due(micros())',m);self.assertIn('delay(1)',m)
  self.assertNotIn('nextFrame=now+',m)
 def test_destination_dma_completion_and_native_color_path(self):
  ui=read('feeder/src/feeder_ui.h')
  present=ui.split('    void present(){',1)[1].split('    static uint16_t rgb',1)[0]
  self.assertIn('M5.Display.waitDMA()',present);self.assertIn('frame_.pushSprite(0,0)',present)
  self.assertNotIn('setSwapBytes',present);self.assertIn('M5.Display.clearClipRect()',present)
  self.assertIn('if(!historyReady_)',present)
 def test_read_only_interpolation_and_no_allocations_in_frame(self):
  h=read('src/aquarium/render_interpolation.h');m=read('src/main.cpp')
  self.assertIn('const Aquarium& tank',h);self.assertNotIn('tank.update(',h)
  self.assertIn('previous_.fishRevision_!=tank.fishRevision_',h)
  self.assertIn('MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT',m)
  render=m.split('uint32_t renderFrame()',1)[1].split('void setup()',1)[0]
  self.assertNotIn('malloc(',render);self.assertNotIn('new(',render)
 def test_adaptive_actual_metrics(self):
  self.assertIn('snapshot.targetFps=framePacer.targetFps()',read('src/main.cpp'))
  for key in ['maxTargetFps','adaptive','workUs']:
   self.assertIn(key,read('web/render.js'));self.assertIn(key,read('src/wifi_portal.cpp'))
if __name__=='__main__':unittest.main()
