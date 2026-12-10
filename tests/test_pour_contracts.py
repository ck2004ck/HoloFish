from pathlib import Path
import unittest,json,re,hashlib
ROOT=Path(__file__).resolve().parents[1]
def source(p):return (ROOT/p).read_text(encoding='utf-8')
class PourContractTests(unittest.TestCase):
    def test_only_feeder_has_sound_output(self):
        for p in (ROOT/'src').rglob('*'):
            if p.suffix in ('.cpp','.h'):self.assertNotIn('M5.Speaker',p.read_text(encoding='utf-8'),str(p))
        main=source('feeder/src/main.cpp')
        self.assertEqual(main.count('successSound(ack.operation,now)'),1)
        block=main.split('if(success){',1)[1].split('}else if(ack.result',1)[0]
        self.assertIn('successSound(ack.operation,now)',block)
    def test_gatt_write_only_from_ble_owner_task(self):
        main=source('src/main.cpp');ble=source('src/ble_manager.cpp')
        self.assertNotIn('writeValue',main)
        block=ble.split('void BleManager::serviceFeederReplies()',1)[1].split('void BleManager::taskEntry',1)[0]
        self.assertIn('outgoing.epoch != feederEpoch_.load()',block)
        self.assertIn('ackCharacteristic_->writeValue',block)
        self.assertEqual(ble.count('ackCharacteristic_->writeValue'),1)
        self.assertIn('serviceFeederReplies();',ble.split('void BleManager::taskLoop()',1)[1])
    def test_expired_and_legacy_commands_cannot_execute(self):
        self.assertIn('<= pour::kRequestTtlMs',source('src/main.cpp'))
        callback=source('src/ble_manager.cpp').split('void BleManager::captureNotification',1)[1].split('void BleManager::publish',1)[0]
        self.assertIn('pour::decode(data, length, request.frame)',callback)
        self.assertNotIn('length == 1',callback)
    def test_feeder_timeout_does_not_replay(self):
        main=source('feeder/src/main.cpp')
        block=main.split('if(pending&&pour::elapsed',1)[1].split('bool issueAction',1)[0]
        self.assertIn('uncertain=true',block);self.assertIn('stopGesture()',block)
        self.assertNotIn('transmit(',block)
        self.assertIn('ack.sequence!=pendingSequence',main)
        self.assertIn('ack.session!=session',main)
    def test_ui_has_no_instruction_footer_or_frame_allocations(self):
        ui=source('feeder/src/feeder_ui.h')
        self.assertNotIn('A 执行',ui);self.assertNotIn('B 切换',ui)
        draw=ui.split('    void draw(',1)[1].split('private:',1)[0]
        self.assertNotIn('createSprite(',draw);self.assertNotIn('new ',draw)
    def test_actual_bite_owns_flash_and_growth(self):
        body=source('src/aquarium/aquarium.cpp').split('target->state = PelletState::Empty;',1)[1].split('} else if (fish.pursueFor',1)[0]
        self.assertIn('bites_[index] = {0, 0, 0.18f}',body);self.assertIn('++fish.meals',body)
        draw=source('src/aquarium/aquarium.cpp').split('const Bite& bite = bites_[index];',1)[1]
        self.assertIn('fish.x + fish.facing * fish.radius',draw)
    def test_scale_schema6_is_strict_and_crc5_unchanged(self):
        store=source('src/config_store.cpp')
        for text in ['settingsCrcV6', 'schema == 6 ? 4', 'display_policy::validScale(scale)', 'schema == 6 ? settingsCrcV6(parsed)']:
            self.assertIn(text,store)
        crc5=store.split('uint32_t settingsCrcV5(',1)[1].split('\n}',1)[0]
        self.assertEqual(hashlib.sha256(crc5.encode()).hexdigest(),'bb293beb12ac521a81e59f02509b38b4b9d929dee99f6cc20e83b4ab74997f5a')
        portal=source('src/wifi_portal.cpp')
        self.assertIn('parseUnsigned(server_.arg("clockScaleQuarter"), 4, 12, clockScale)',portal)
    def test_settings_json_fits_static_buffer(self):
        data=dict(format='holofish-settings',schemaVersion=7,generation=4294967295,
                  display=dict(statusBarEnabled=True,showTime=True,showWifi=True,showSeconds=True,clockScaleQuarter=12),
                  time=dict(zone='Asia/Shanghai'),aquarium=dict(fishColors=[dict(bodyPalette=255,finVariant=255) for _ in range(17)]),
                  motion=dict(tilt=True,shake=True),microphone=dict(minimumThreshold=2000000,noiseMultiplierTenths=300,crestRatioTenths=100,transientCooldownMs=5000,loudSensitivityTenths=100,beatSensitivityTenths=40),crc32='ffffffff')
        self.assertLess(len(json.dumps(data,separators=(',',':')).encode())+2,1537)
    def test_fixed_vessel_buzzer_and_battery(self):
        main=source('feeder/src/main.cpp');ui=source('feeder/src/feeder_ui.h')
        self.assertIn('M5.Buzzer.tone(frequency,duration)',main)
        self.assertIn('M5.Buzzer.stop()',main)
        self.assertIn('cfg.internal_mic=false',main)
        self.assertNotIn('playRaw(',main);self.assertNotIn('#include "pour_sounds.h"',main)
        self.assertIn('pushRotateZoom(&out,cx,cy,0,s,s,kKey)',ui)
        self.assertIn('drawRoundRect(bx,4,36,16,4,c)',ui)
        self.assertIn('drawCenterString(percentage,bx+18,7)',ui)
    def test_ble_operation_result_does_not_poison_link_error(self):
        ble=source('src/ble_manager.cpp')
        block=ble.split('void BleManager::completeCommand(',1)[1].split('void BleManager::handleScan',1)[0]
        self.assertIn('working_.requestError = error',block)
        self.assertIn('if (error == Error::kBusy) { publish(); return; }',block)
        self.assertEqual(ble.count('working_.completedRequestId ='),1)
        self.assertIn('BleManager::errorName(snapshot.requestError)',source('src/wifi_portal.cpp'))
    def test_key1_is_independent_of_imu_and_physics(self):
        main=source('feeder/src/main.cpp')
        block=main.split('void beginManual(',1)[1].split('void receiveAcks(',1)[0]
        self.assertIn('issueAction(now)',block);self.assertNotIn('filter.pose',block)
        self.assertNotIn('requestOutlet(',block);self.assertNotIn('sinf(',block)
        self.assertIn('M5.BtnA.wasPressed()',main)
        self.assertIn('if(pending){gate.block();message="等待本次完成";}',main)
    def test_imu_gravity_is_not_specific_force_or_folded_pitch(self):
        imu=source('feeder/src/imu_pour.h')
        self.assertIn('pose.x=-horizontal;pose.y=vertical',imu)
        self.assertIn('pose.shakeY=bound(vertical-dot(accel,base_)',imu)
        self.assertNotIn('direction_*sqrtf',imu)
    def test_generated_audio_is_bounded_and_current(self):
        import sys
        sys.path.insert(0,str(ROOT/'tools'))
        from generate_pour_sounds import generate,sounds
        self.assertEqual(source('feeder/src/pour_sounds.h'),generate())
        pop,click=sounds();self.assertEqual((len(pop),len(click)),(1200,320))
        self.assertLess(max(abs(v) for v in pop+click),32767)
        self.assertTrue(any(pop) and any(click))
if __name__=='__main__':unittest.main()
