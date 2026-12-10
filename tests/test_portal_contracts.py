from pathlib import Path
import re,sys,unittest,hashlib
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
from embed_web import generate
class PortalContractTests(unittest.TestCase):
    def test_embedded_pages_are_current(self):
        self.assertEqual((ROOT/'src/web_assets.h').read_text(encoding='utf-8'),generate())
    def test_all_mutations_check_boot_token(self):
        source=(ROOT/'src/wifi_portal.cpp').read_text(encoding='utf-8')
        for name in ['handleSettingsUpdate','handleWifiConnect','handleNtpSync','handleProvision','handleBleScan','handleBleConnect','handleBleDisconnect','handleBleForget','handleProvisionComplete']:
            body=source.split('void WifiPortal::'+name+'() {',1)[1].split('\n}',1)[0]
            self.assertIn('requireCsrf()',body,name)
    def test_config_updates_never_explicitly_restart_device(self):
        for name in ['wifi_portal.cpp','config_store.cpp','main.cpp']:
            source=(ROOT/'src'/name).read_text(encoding='utf-8')
            self.assertNotRegex(source,r'ESP\s*\.\s*restart|esp_restart\s*\(')
    def test_same_wifi_does_not_unconditionally_disconnect(self):
        source=(ROOT/'src/wifi_portal.cpp').read_text(encoding='utf-8')
        self.assertIn('if (credentialsChanged || WiFi.status() != WL_CONNECTED) {',source)
        self.assertIn('connectQueued_ = true;',source)
        self.assertIn('nextReconnectMs_ = millis() + kProvisionReplyGraceMs;',source)
        self.assertIn('kApStopDelayMs = 5 * 60 * 1000',source)
    def test_legacy_storage_colours_validated_but_not_accepted_by_settings_api(self):
        self.assertIn('validFishColorSetting(body, fin)',(ROOT/'src/config_store.cpp').read_text(encoding='utf-8'))
        portal=(ROOT/'src/wifi_portal.cpp').read_text(encoding='utf-8')
        update=portal.split('void WifiPortal::handleSettingsUpdate()',1)[1].split('void WifiPortal::',1)[0]
        self.assertIn('exactFormFields',update)
        self.assertNotIn('fish0Body',update)
        self.assertNotIn('fishBody[index] =',update)
    def test_default_nvs_live_save_uses_exact_readback_not_second_json_tree(self):
        source=(ROOT/'src/config_store.cpp').read_text(encoding='utf-8')
        for name in ['saveSettingsFile','saveWifi']:
            body=source.split('bool ConfigStore::'+name+'(',1)[1].split('  if (!sdReady_) {',1)[1].split('\n  }',1)[0]
            self.assertIn('memcmp(wifiJsonScratch_, verifyJsonScratch_, length) == 0',body)
            self.assertNotRegex(body,r'parseSettings\(|parseWifi\(')
    def test_application_ack_is_from_animation_owner(self):
        main=(ROOT/'src/main.cpp').read_text(encoding='utf-8');portal=(ROOT/'src/wifi_portal.cpp').read_text(encoding='utf-8')
        self.assertIn('snapshot.settingsGeneration = appliedSettingsGeneration;',main)
        self.assertIn('runtime.settingsGeneration',portal)
        self.assertNotIn('tank.',portal)
    def test_deprecated_password_fields_do_not_enable_login_or_derivation(self):
        source=(ROOT/'src/config_store.cpp').read_text(encoding='utf-8')
        self.assertNotIn('PasswordKdf::',source)
        self.assertIn('config.kdfIterations = 0;',source)
    def test_ble_controller_initializes_only_before_wifi(self):
        source=(ROOT/'src/ble_manager.cpp').read_text(encoding='utf-8')
        begin=source.split('bool BleManager::begin()',1)[1].split('bool BleManager::enqueue',1)[0]
        self.assertLess(begin.index('initializeStack()'),begin.index('xTaskCreatePinnedToCore'))
        self.assertEqual(source.count('initializeStack()'),2)  # definition + boot call
        init=source.split('bool BleManager::initializeStack()',1)[1].split('void BleManager::handleScan',1)[0]
        self.assertIn('WiFi.getMode() != WIFI_MODE_NULL',init)
        main=(ROOT/'src/main.cpp').read_text(encoding='utf-8')
        self.assertLess(main.index('bleManager.begin()'),main.index('wifiPortal.begin('))
    def test_wifi_never_disables_coexistence_modem_sleep(self):
        source=(ROOT/'src/wifi_portal.cpp').read_text(encoding='utf-8')
        self.assertNotIn('WiFi.setSleep(false)',source)
        self.assertIn('WiFi.setSleep(WIFI_PS_MIN_MODEM)',source)
        self.assertIn('esp_wifi_set_ps(WIFI_PS_MIN_MODEM)',source)
    def test_ntp_rotation_and_ui_timeout_are_in_sync(self):
        source=(ROOT/'src/wifi_portal.cpp').read_text(encoding='utf-8')
        self.assertIn('network_policy::kNtpAttemptTimeoutMs',source)
        self.assertIn('ntpServerIndex(attempt, 2)',source)
        self.assertIn('for(let i=0;i<60;i++)',(ROOT/'web/dashboard.js').read_text(encoding='utf-8'))
    def test_provision_ip_precedes_delayed_online_services(self):
        source=(ROOT/'src/wifi_portal.cpp').read_text(encoding='utf-8')
        finish=source.split('void WifiPortal::finishStaConnection()',1)[1].split('void WifiPortal::serviceOnlineServices()',1)[0]
        self.assertIn('onlineServicesPending_ = true;',finish)
        self.assertNotIn('MDNS.begin',finish)
        self.assertNotIn('startTimeSync();',finish)
        loop=source.split('void WifiPortal::taskLoop()',1)[1].split('void WifiPortal::configureRoutes()',1)[0]
        self.assertLess(loop.index('server_.handleClient()'),loop.index('serviceOnlineServices()'))
        self.assertIn('if (connectQueued_ || onlineServicesPending_) return;',source)
    def test_provision_status_has_only_station_ip_and_explicit_connect_state(self):
        source=(ROOT/'src/wifi_portal.cpp').read_text(encoding='utf-8')
        status=source.split('void WifiPortal::handleProvisionStatus()',1)[1].split('void WifiPortal::handleProvisionComplete()',1)[0]
        self.assertIn('online ? WiFi.localIP() : IPAddress()',status)
        for field in ['activeRequestId','connectPending','connectFailed','apRemainingMs']:
            self.assertIn(field,status)
        self.assertIn('const uint32_t nowMs = millis();',status)
    def test_ap_root_always_restores_provision_page(self):
        source=(ROOT/'src/wifi_portal.cpp').read_text(encoding='utf-8')
        ap=source.split('void WifiPortal::handleRoot()',1)[1].split('} else if (isLanRequest())',1)[0]
        self.assertIn('kProvisionPage',ap)
        self.assertNotIn('kDashboardPage',ap)
    def test_provision_close_requires_current_generation_and_online(self):
        source=(ROOT/'src/wifi_portal.cpp').read_text(encoding='utf-8')
        complete=source.split('void WifiPortal::handleProvisionComplete()',1)[1].split('void WifiPortal::handleGenerate204()',1)[0]
        for check in ['requireCsrf()', 'config_.generation != generation', 'WiFi.status() != WL_CONNECTED', 'kProvisionCloseGraceMs']:
            self.assertIn(check,complete)
    def test_legacy_settings_crc_functions_remain_byte_compatible(self):
        source=(ROOT/'src/config_store.cpp').read_text(encoding='utf-8')
        expected={'settingsCrcV1':'89723a8c18fc166fd8045c7b096febbd1ce4ace231f48102c871dd5d6598c4f4',
                  'settingsCrcV2':'c19f462b9e7702c9e1ad872d7229e6c30bccc6ecb8c9d125b1780ba9ddf99fb1',
                  'settingsCrc':'ec1cc5f69af967c63e391b3b9bf74bf1ea20b5d987a97af5d36388695c3d0287'}
        for name,digest in expected.items():
            body=source.split('uint32_t '+name+'(',1)[1].split('\n}',1)[0]
            self.assertEqual(hashlib.sha256(body.encode()).hexdigest(),digest,name)
    def test_new_settings_schema_extends_crc_and_migrates_legacy_display(self):
        source=(ROOT/'src/config_store.cpp').read_text(encoding='utf-8')
        for text in ['schema >= 2 && schema <= 7','schema >= 4 ? ConfigStore::kMaxFish : 3','schema >= 4 || body != 255',
                     'display_policy::fromLegacy(parsed.statusBarEnabled)','parsed.showTime = legacyDisplay.showTime;',
                     'parsed.showWifi = legacyDisplay.showWifi;', 'parsed.statusBarEnabled == (parsed.showTime || parsed.showWifi)',
                     'schema == 5 ? settingsCrcV5(parsed)', 'static_cast<unsigned long>(settingsCrcV7(settings))']:
            self.assertIn(text,source)
        crc=source.split('uint32_t settingsCrcV5(',1)[1].split('\n}',1)[0]
        self.assertIn('~settingsCrc(settings)',crc)
        self.assertIn('settings.showTime',crc);self.assertIn('settings.showWifi',crc)
    def test_boot_reuses_committed_wifi_and_not_driver_persistence(self):
        main=(ROOT/'src/main.cpp').read_text(encoding='utf-8')
        portal=(ROOT/'src/wifi_portal.cpp').read_text(encoding='utf-8')
        store=(ROOT/'src/config_store.cpp').read_text(encoding='utf-8')
        self.assertLess(main.index('configStore.loadWifi(wifiConfig)'),main.index('wifiPortal.begin('))
        self.assertIn('hasWifi ? &wifiConfig : nullptr',main)
        self.assertIn('if (hasConfig_) startSta();\n  else startAp();',portal)
        self.assertIn('WiFi.begin(config_.ssid, config_.wifiPassword)',portal)
        self.assertIn('WiFi.persistent(false)',portal)
        load=store.split('bool ConfigStore::loadWifi(',1)[1].split('bool ConfigStore::',1)[0]
        self.assertIn('nvs_.getBytes("wifi_v1"',load);self.assertIn('parseWifi(',load)
    def test_auto_time_sync_on_online_and_guard_against_duplicate_or_offline_start(self):
        portal=(ROOT/'src/wifi_portal.cpp').read_text(encoding='utf-8')
        online=portal.split('void WifiPortal::serviceOnlineServices()',1)[1].split('void WifiPortal::startAp()',1)[0]
        self.assertIn('startTimeSync();',online)
        start=portal.split('void WifiPortal::startTimeSync()',1)[1].split('void WifiPortal::serviceTimeSync()',1)[0]
        self.assertIn('if (WiFi.status() != WL_CONNECTED || ntpPending_) return;',start)
        service=portal.split('void WifiPortal::serviceTimeSync()',1)[1].split('void WifiPortal::handleNetworkStatus()',1)[0]
        self.assertIn('6 * 60 * 60 * 1000',service)
        self.assertIn('nextNtpAttemptMs_ = now + ntpRetryMs_',service)
        self.assertIn('startTimeSync();',service)
    def test_connection_failure_retains_saved_wifi_for_background_retry(self):
        portal=(ROOT/'src/wifi_portal.cpp').read_text(encoding='utf-8')
        ap=portal.split('void WifiPortal::startAp()',1)[1].split('void WifiPortal::stopAp()',1)[0]
        self.assertNotIn('hasConfig_ = false',ap);self.assertNotIn('config_ =',ap)
        self.assertIn('nextReconnectMs_ = millis() + reconnectDelayMs_',ap)
        state=portal.split('void WifiPortal::serviceStateMachine()',1)[1].split('void WifiPortal::serviceSavedConfig()',1)[0]
        self.assertIn('mode_ == Mode::ApProvisioning && hasConfig_',state)
        self.assertIn('now - nextReconnectMs_',state)
if __name__=='__main__':unittest.main()
