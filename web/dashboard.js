'use strict';
var latestFish=null,fishJob=null;
var generation=0, settingsLoaded=false, settingsDirty=false, saveRequest=0;
var pollTimer=0, refreshBusy=false, errors=0, lastBootId=0, lastBleAt=0, bleBusy=false;
var scanBusy=false, wifiBusy=false, ntpBusy=false, deviceNameLoaded=false;
var bleActionBusy=false, bleJob=null, lastBleSnapshot=null;
const micKeys=['minimumThreshold','noiseMultiplierTenths','crestRatioTenths','transientCooldownMs','loudSensitivityTenths','beatSensitivityTenths'];
function micId(key){return 'mic'+key[0].toUpperCase()+key.slice(1);}
function loadSettings(set){
  csrf=set.csrf;generation=set.generation;
  q('showTime').checked=set.showTime;q('showSeconds').checked=!!set.showSeconds;q('showWifi').checked=set.showWifi;q('tiltEnabled').checked=set.motion.tilt;q('shakeEnabled').checked=set.motion.shake;
  q('clockScale').value=String(set.clockScaleQuarter??6);updateClockScale();
  micKeys.forEach(k=>{q(micId(k)).value=String(set.microphone[k]);});
  settingsLoaded=true;settingsDirty=false;q('saveSettings').disabled=false;updateFishControls();
}
function updateClockScale(){q('clockScaleValue').textContent=(Number(q('clockScale').value)/4).toFixed(2)+'×';}
function resetReasonName(reason){return ({1:"上电",2:"外部复位",3:"软件复位",4:"程序异常",5:"中断看门狗",6:"任务看门狗",7:"看门狗",8:"深睡眠唤醒",9:"供电电压不足",10:"SDIO 复位"})[reason]||("未知原因 "+reason);}
function checkSave(j){
  const set=j.settings;csrf=set.csrf;
  if(!saveRequest){if(!settingsLoaded&&!settingsDirty)loadSettings(set);return;}
  if(set.save.requestId!==saveRequest)return;
  if(set.save.state==='failed'){
    saveRequest=0;q('saveSettings').disabled=false;q('settingsMsg').textContent='保存失败：'+set.save.error+'。请重试，原运行参数未更改。';return;
  }
  if(set.save.state==='saved'){
    if(set.generation!==saveRequest||j.appliedGeneration!==set.generation){q('settingsMsg').textContent='已写入，等待鱼缸应用配置…';return;}
    saveRequest=0;loadSettings(set);q('settingsMsg').textContent='已保存并生效，无需重启。';
  }
}
function scheduleRefresh(ms=2000){clearTimeout(pollTimer);if(!document.hidden)pollTimer=setTimeout(refresh,ms);}
async function refresh(){
  clearTimeout(pollTimer);pollTimer=0;
  if(refreshBusy||document.hidden)return;
  refreshBusy=true;
  try{
    const j=await api('/api/dashboard');
    const boot=j.status.device.bootId;
    if(lastBootId&&boot!==lastBootId){
      q('connectionMsg').textContent='检测到设备重新启动，复位原因：'+resetReasonName(j.status.device.resetReason)+'。若保存配置时反复出现，请记录下方诊断信息。';
      bleJob=null;lastBleSnapshot=null;lastBleAt=0;
      if(fishJob){fishJob=null;q('fishMsg').textContent='操作期间设备重启，结果未确认，请核对当前鱼只，不会自动重发。';}
      if(saveRequest){saveRequest=0;settingsLoaded=false;q('settingsMsg').textContent='保存期间设备重启，正在重新读取实际配置，请核对后再操作。';}
    }
    lastBootId=boot;checkSave(j);renderStatus(j.status);renderFish(j.fish);renderNetworkAutomation(j.network);
    if(j.network.connected&&showAddress(j.network.ip))q('connectionState').textContent='已连接家庭 Wi-Fi · 每 2 秒轻量刷新';
    else q('connectionState').textContent='家庭 Wi-Fi 未连接 · 当前通过配网热点访问';
    q('resetInfo').textContent='启动编号 '+boot+' · 复位原因：'+resetReasonName(j.status.device.resetReason)+' · 后台任务剩余栈 '+j.status.device.portalStackFree+' B';
    if(!deviceNameLoaded){q('deviceName').value=j.status.device.name||'我的小鱼缸';deviceNameLoaded=true;}
    if(!q('settingsMsg').textContent||q('settingsMsg').textContent==='正在读取配置…')q('settingsMsg').textContent='配置已读取，可直接修改。';
    errors=0;
    if(q('bleDetails').open&&Date.now()-lastBleAt>=5000)await refreshBle();
  }catch(e){
    q('connectionState').textContent='连接暂不可用，正在重试…';
    if(++errors>=3)q('connectionMsg').textContent='网页暂时无法访问鱼缸。若刚更换 Wi-Fi，请将手机连接到新网络，再通过鱼缸新 IP 或 http://holofish.local 打开。';
  }finally{refreshBusy=false;scheduleRefresh(errors?5000:2000);}
}
async function saveSettings(event){
  event.preventDefault();if(!settingsLoaded||saveRequest||fishJob)return;
  q('saveSettings').disabled=true;q('settingsMsg').textContent='正在提交配置…';
  const body={baseGeneration:generation,showTime:q('showTime').checked?'1':'0',showSeconds:q('showSeconds').checked?'1':'0',showWifi:q('showWifi').checked?'1':'0',clockScaleQuarter:q('clockScale').value,timezone:'Asia/Shanghai',tilt:q('tiltEnabled').checked?'1':'0',shake:q('shakeEnabled').checked?'1':'0'};
  micKeys.forEach(k=>{body[micId(k)]=q(micId(k)).value;});
  try{
    const j=await post('/api/settings',body);saveRequest=j.requestId;settingsDirty=false;
    q('settingsMsg').textContent='已提交，等待写入和热应用…';scheduleRefresh(250);
  }catch(e){
    q('saveSettings').disabled=false;
    q('settingsMsg').textContent=['stale_generation','stale_roster'].includes(e.message)?'配置已被其他页面修改，请点“重新读取配置”后再保存。':'提交未确认：'+e.message+'。网络超时时请先重新读取配置核对。';
  }
}
async function wifiScan(){
  if(scanBusy)return;scanBusy=true;q('wifiScan').disabled=true;q('wifiMsg').textContent='正在扫描…';
  try{await scanNetworks('wifiList',name=>{q('wifiSsidInput').value=name;});q('wifiMsg').textContent='选择网络或手工输入名称。';}
  catch(e){q('wifiMsg').textContent=e.message;}finally{scanBusy=false;q('wifiScan').disabled=false;}
}
async function wifiConnect(){
  if(wifiBusy)return;
  const ssid=q('wifiSsidInput').value;
  if(!ssid){q('wifiMsg').textContent='请填写或选择 Wi-Fi 名称';return;}
  wifiBusy=true;q('wifiConnect').disabled=true;
  try{
    const j=await post('/api/wifi/connect',{ssid,pass:q('wifiPass').value,name:q('deviceName').value||'我的小鱼缸'});
    q('wifiPass').value='';q('wifiMsg').textContent='已提交，正在保存并连接。网络切换期间网页可能短暂断开，不代表鱼缸重启。';
    for(let i=0;i<35;i++){
      await delay(1000);const status=await api('/api/network/status');
      if(status.requestId!==j.requestId)continue;
      if(status.save==='failed')throw Error(status.saveError);
      if(status.save==='saved'&&status.configGeneration===j.requestId&&status.connected&&validIp(status.ip)){
        showAddress(status.ip);q('wifiMsg').textContent='Wi-Fi 已连接，鱼缸 IP：'+status.ip+'。请在同一家庭网络打开此地址。';return;
      }
    }
    q('wifiMsg').textContent='连接尚未确认，请检查 Wi-Fi；若网页断开，请回到家庭网络访问 http://holofish.local 或路由器查看新 IP。';
  }catch(e){q('wifiMsg').textContent='连接结果未确认：'+e.message+'。若刚切换网络，请在新家庭网络访问 http://holofish.local 或查看路由器分配的 IP。';}
  finally{wifiBusy=false;q('wifiConnect').disabled=false;}
}
async function wifiSyncTime(){
  if(ntpBusy)return;ntpBusy=true;q('ntpSync').disabled=true;q('wifiMsg').textContent='正在请求时间服务器…';
  try{
    await post('/api/ntp/sync');
    for(let i=0;i<60;i++){
      await delay(1000);const s=await api('/api/network/status');
      if(!s.connected)throw Error('Wi-Fi 已断开');
      if(s.ntp==='timeout')throw Error('对时超时，请确认路由器允许访问 NTP（UDP/123）');
      if(s.ntp==='synced'&&s.timeValid){q('wifiMsg').textContent='已确认 NTP 同步，北京时间：'+new Date(s.epoch*1000).toLocaleString('zh-CN',{timeZone:'Asia/Shanghai'});return;}
    }
    throw Error('对时等待超时，请稍后重试');
  }catch(e){q('wifiMsg').textContent='对时失败：'+e.message;}finally{ntpBusy=false;q('ntpSync').disabled=false;}
}
function bleControlsBusy(){return bleActionBusy||!!(bleJob&&!bleJob.done);}
function bleErrorText(error){return ({peer_storage_failed:'设备记忆保存失败，仍可扫描连接；请稍后重试',busy:'蓝牙正在处理其他请求，或已经连接，无需重复连接',wifi_busy:'Wi-Fi 正忙，请稍后再试',stale_selection:'设备列表已更新，请重新扫描后选择',invalid_selection:'设备选择已失效，请重新扫描',connect_failed:'连接未建立，请检查喂食器是否开机',gatt_discovery_failed:'蓝牙已连接，但服务发现不完整',ble_unavailable:'蓝牙状态暂不可用',disconnected:'连接已断开'})[error]||error;}
function updateBleAction(b){
  const link=b.connected?(b.feederReady?'喂食器已连接，投食通道已建立。':'蓝牙已连接。'):'';
  const job=bleJob;
  if(!job){q('bleMsg').textContent=link;return;}
  if(job.id&&b.completedRequestId===job.id){
    job.done=true;job.error=(b.requestError??b.error)||'none';
    if(job.error==='none')job.success=true;
  }
  if(!job.done&&Date.now()-job.started>20000){job.done=true;job.error='结果仍未确认，不会自动重复提交';}
  if(!job.done){q('bleMsg').textContent=(link?link+' ':'')+'请求已受理，等待'+job.label+'结果…';return;}
  if(job.success){q('bleMsg').textContent=job.label+'完成。'+link;return;}
  q('bleMsg').textContent='本次'+job.label+(job.id?'未完成：':'请求未确认：')+bleErrorText(job.error)+'。'+link;
}
async function refreshBle(){
  if(bleBusy||!q('bleDetails').open||document.hidden)return null;
  bleBusy=true;lastBleAt=Date.now();
  try{const b=await api('/api/ble/status');lastBleSnapshot=b;renderBle(b);return b;}
  catch(e){
    // A temporary HTTP failure is not a disconnected BLE link. Invalidate the
    // DOM signature so the next identical healthy snapshot really redraws it.
    if(lines.cache)delete lines.cache.bleState;
    q('bleState').textContent='蓝牙状态读取暂不可用（不代表已断开）：'+e.message;return null;
  }finally{bleBusy=false;}
}
async function bleAction(path,fields={}){
  if(bleControlsBusy())return;
  bleActionBusy=true;
  const label=path.endsWith('/scan')?'扫描':path.endsWith('/connect')?'连接':path.endsWith('/forget')?'忘记喂食器':'断开';
  bleJob={path,label,id:0,started:Date.now(),done:false,error:'',success:false};
  q('bleMsg').textContent='正在提交'+label+'请求…';
  if(lastBleSnapshot)renderBle(lastBleSnapshot);
  try{
    const reply=await post(path,fields);
    if(!Number.isInteger(reply.requestId)||reply.requestId<=0)throw Error('无有效请求编号');
    bleJob.id=reply.requestId;q('bleMsg').textContent='请求已受理，等待'+label+'结果…';
  }catch(e){bleJob.done=true;bleJob.error=e.message;q('bleMsg').textContent='本次'+label+'请求未确认：'+bleErrorText(e.message)+'。不会自动重复提交。';}
  finally{bleActionBusy=false;lastBleAt=0;}
  // Only read back status. Never repeat a POST whose reply may have been lost.
  await refreshBle();
}

function startDashboard(){
  q('clockScale').oninput=()=>{updateClockScale();settingsDirty=true;};
  q('settingsForm').onsubmit=saveSettings;
  q('settingsForm').addEventListener('input',()=>{settingsDirty=true;updateFishControls();});
  q('reloadSettings').onclick=async()=>{
    if(saveRequest||fishJob)return;
    if(settingsDirty&&!window.confirm('放弃尚未保存的修改，读取设备实际配置？'))return;
    try{loadSettings(await api('/api/settings'));q('settingsMsg').textContent='已重新读取设备配置。';}catch(e){q('settingsMsg').textContent=e.message;}
  };
  q('fishAdd').onclick=()=>fishChange('add',0,latestFish?.revision);q('fishRead').onclick=readFish;
  q('refreshNow').onclick=()=>scheduleRefresh(0);q('copyIp').onclick=copyIp;
  q('wifiScan').onclick=wifiScan;q('wifiConnect').onclick=wifiConnect;q('ntpSync').onclick=wifiSyncTime;
  q('bleScan').onclick=()=>bleAction('/api/ble/scan');q('bleDisconnect').onclick=()=>bleAction('/api/ble/disconnect');q('bleForget').onclick=()=>{if(window.confirm('忘记并断开喂食器？将暂停自动重连，点击扫描后重新选择。'))bleAction('/api/ble/forget');};
  q('bleDetails').addEventListener('toggle',()=>{if(q('bleDetails').open){lastBleAt=0;refreshBle();}});
  document.addEventListener('visibilitychange',()=>{clearTimeout(pollTimer);if(!document.hidden)scheduleRefresh(0);});
  refresh();
}
window.addEventListener('DOMContentLoaded',startDashboard);

function updateFishControls(){
  const blocked=!!fishJob||settingsDirty||!!saveRequest||!latestFish;
  q('fishAdd').disabled=blocked||latestFish?.fish.length>=17;
  document.querySelectorAll('.fishDelete').forEach(b=>{b.disabled=blocked;});
  if(fishJob)q('saveSettings').disabled=true;
}
function observeFish(j){
  latestFish=j;
  if(fishJob&&j.requestId===fishJob.id){
    const messages={1:'鱼只变更已生效',2:'鱼只或设置已变化，本次未执行，请重新读取',3:'鱼缸已满，本次未添加',4:'该条鱼已不存在，本次未删除',5:'请求已过期，本次未执行'};
    q('fishMsg').textContent=(messages[j.result]||'结果未知，请核对鱼只')+(j.result===1?(j.savePending?'，正在保存，请勿断电。':'，已保存。'):'。');
    if(j.result!==1||!j.savePending){fishJob=null;if(settingsLoaded)q('saveSettings').disabled=false;}
  }
  updateFishControls();
}
async function fishChange(action,index,revision){
  if(fishJob||saveRequest||settingsDirty){q('fishMsg').textContent='请先保存或放弃尚未保存的设置，并等待当前操作完成。';return;}
  if(!latestFish||revision!==latestFish.revision){q('fishMsg').textContent='列表已变化，请重新读取后操作。';return;}
  if(action==='delete'&&!window.confirm('确定删除生物 '+(index+1)+'？这只生物的成长记录将一起删除，无法撤销；其他生物不受影响。'))return;
  const id=crypto.getRandomValues(new Uint32Array(1))[0]||1;
  fishJob={id,boot:lastBootId,at:Date.now()};updateFishControls();
  q('fishMsg').textContent='正在提交，等待鱼缸执行确认…';
  try{
    await post('/api/fish/change',{requestId:id,revision,index,action,bootId:lastBootId,settingsGeneration:latestFish.settingsGeneration});
    q('fishMsg').textContent='已提交，等待实际执行与保存，不会重复提交。';
  }catch(e){
    // POST may have executed before a lost response: read-only recovery, no retry.
    if(['stale_roster','busy','invalid_fish_request','device_restarted','lan_only','storage_unavailable'].includes(e.message)){
      fishJob=null;q('fishMsg').textContent='未执行：'+e.message+'，请重新读取后再操作。';
    }else q('fishMsg').textContent='提交结果未确认，正在只读核对，不会自动重发。';
  }
  updateFishControls();scheduleRefresh(100);
}
async function readFish(){
  try{
    const j=await api('/api/fish');renderFish(j);
    if(fishJob&&Date.now()-fishJob.at>15000&&j.requestId!==fishJob.id){
      if(window.confirm('未找到本次操作回执，不能判断是否曾执行。请先核对当前列表；确认后解除操作锁，不会自动重发。')){fishJob=null;updateFishControls();q('saveSettings').disabled=!settingsLoaded||!!saveRequest;q('fishMsg').textContent='已读取当前列表，请核对后再操作。';}
    }else if(!fishJob)q('fishMsg').textContent=j.savePending?'已读取，变更仍在保存，请勿断电。':'已读取当前鱼只。';
  }catch(e){q('fishMsg').textContent='读取失败：'+e.message;}
}
