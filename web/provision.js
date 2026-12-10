'use strict';
var provisionBusy=false, provisionEpoch=0, scanBusy=false, confirmedGeneration=0;
const provisionStorageKey='holofish.provision.v1';
const provisionWaitMs=90000;
const reconnectHint='热点暂时不可达。手机可能随鱼缸切换 Wi-Fi 信道而断开，请重新连接 yu 热点，打开 http://192.168.4.1，再点“重新检查连接状态”；不必再次提交密码。';
function rememberProvision(job){try{sessionStorage.setItem(provisionStorageKey,JSON.stringify(job));}catch(_){}}
function savedProvision(){
  try{const j=JSON.parse(sessionStorage.getItem(provisionStorageKey));if(j&&Number.isInteger(j.requestId)&&j.requestId>=0&&Number.isFinite(j.started))return j;}catch(_){}
  return null;
}
function setProvisionBusy(busy){
  provisionBusy=busy;q('save').disabled=busy;q('scan').disabled=busy||scanBusy;q('checkStatus').disabled=busy;q('finishProvision').disabled=busy;
}
async function scanProvision(){
  if(scanBusy||provisionBusy)return;
  scanBusy=true;q('scan').disabled=true;q('msg').textContent='正在扫描 Wi-Fi…';
  const epoch=provisionEpoch;
  try{await scanNetworks('networks',name=>{q('ssid').value=name;},()=>epoch!==provisionEpoch);if(!provisionBusy)q('msg').textContent='选择网络或手工填写 Wi-Fi 名称。';}
  catch(e){if(!provisionBusy)q('msg').textContent=e.message;}finally{scanBusy=false;q('scan').disabled=provisionBusy;}
}
function provisionOutcome(status,job){
  if(status.protocol!==1)throw Error('设备状态版本不兼容，请刷新页面');
  if(status.requestId===job.requestId&&status.save==='failed')throw Error('保存失败：'+status.error);
  if(status.configGeneration===job.requestId&&status.online&&validIp(status.ip))return status.ip;
  if(status.configGeneration===job.requestId&&status.connectFailed)throw Error('Wi-Fi 连接失败，请检查 2.4 GHz 网络名称和密码');
  return '';
}
function showProvisionSuccess(status,job){
  if(!status.online||!validIp(status.ip))return false;
  confirmedGeneration=status.configGeneration;
  showAddress(status.ip);q('success').classList.remove('hidden');q('finishProvision').classList.remove('hidden');
  rememberProvision({requestId:status.configGeneration,bootId:status.bootId,started:Date.now(),ip:status.ip});
  q('msg').textContent='配网成功，鱼缸当前 IP：'+status.ip+'。'+(job&&job.bootId&&status.bootId!==job.bootId?'检测到设备曾重启。':'已保存，不需要重启。');
  q('apHint').textContent=status.ap?'请先记下 IP。热点连接成功后最多保留约 5 分钟，也可点击下方按钮提前关闭。手机切回家庭 Wi-Fi 后才能打开上方地址。':'请让手机连接同一个家庭 Wi-Fi，再打开上方地址。';
  q('finishProvision').classList.toggle('hidden',!status.ap);
  return true;
}
function recoverProvisionJob(status,stored){
  const id=status.activeRequestId||((status.save==='pending'||status.save==='saving'||status.save==='deriving')?status.requestId:0)||((status.network==='connecting'||status.connectPending||status.connectFailed)?status.configGeneration:0);
  if(id)return {requestId:id,bootId:status.bootId,started:stored&&stored.requestId===id?stored.started:Date.now(),ip:''};
  if(stored&&stored.requestId&&stored.bootId===status.bootId&&status.requestId===stored.requestId)return stored;
  return null;
}
async function watchProvision(job){
  const deadline=job.started+provisionWaitMs;
  while(Date.now()<deadline){
    await delay(800);
    if(Date.now()>=deadline)break;
    let s;try{s=await api('/api/provision/status');}catch(_){throw Error(reconnectHint);}
    const ip=provisionOutcome(s,job);
    if(ip){showProvisionSuccess(s,job);return;}
    if(s.bootId!==job.bootId)throw Error('设备已重启，点“重新检查连接状态”恢复结果；不要反复提交密码');
    q('msg').textContent=s.connectPending?'配置已保存，即将连接家庭 Wi-Fi…':s.save==='saved'?'配置已保存，正在连接家庭 Wi-Fi（最长约 30 秒）…':'正在写入并校验 Wi-Fi 配置…';
  }
  throw Error('本次等待已达约 90 秒，请重连 yu 热点后点“重新检查连接状态”，或在家庭 Wi-Fi 中访问 http://holofish.local');
}
async function submitProvision(event){
  event.preventDefault();if(provisionBusy)return;
  setProvisionBusy(true);++provisionEpoch;confirmedGeneration=0;q('msg').textContent='正在保存 Wi-Fi 配置…';
  q('success').classList.add('hidden');
  try{
    csrf=(await api('/api/settings')).csrf;
    rememberProvision({requestId:0,bootId:0,started:Date.now(),ip:''});
    let job;
    try{job=await post('/api/provision',{ssid:q('ssid').value,wifi:q('wifi').value,name:q('name').value});}
    catch(e){if(/Failed to fetch|fetch|network|abort|timeout|网络/i.test(e.message))throw Error(reconnectHint);throw e;}
    if(job.protocol!==1||!job.requestId||!job.bootId)throw Error('设备返回了无效请求编号');
    q('wifi').value='';job={requestId:job.requestId,bootId:job.bootId,started:Date.now(),ip:''};rememberProvision(job);
    await watchProvision(job);
  }catch(e){q('msg').textContent='配网未确认：'+e.message;}
  finally{setProvisionBusy(false);}
}
async function checkProvisionStatus(){
  if(provisionBusy)return;
  setProvisionBusy(true);++provisionEpoch;
  q('msg').textContent='正在读取鱼缸连接状态…';q('success').classList.add('hidden');confirmedGeneration=0;
  try{
    let s;try{s=await api('/api/provision/status');}catch(_){throw Error(reconnectHint);}
    if(s.protocol!==1)throw Error('设备状态版本不兼容，请刷新页面');
    const stored=savedProvision(),job=recoverProvisionJob(s,stored);
    // An older online configuration is not success for a newly accepted save.
    const saving=job&&job.requestId!==s.configGeneration;
    if(!saving&&showProvisionSuccess(s,stored))return;
    if(job){
      provisionOutcome(s,job);
      job.started=Date.now();rememberProvision(job);await watchProvision(job);return;
    }
    q('msg').textContent='尚未连接家庭 Wi-Fi，请选择网络或填写名称和密码。';
  }catch(e){q('msg').textContent='状态未确认：'+e.message;}
  finally{setProvisionBusy(false);}
}
async function finishProvision(){
  if(provisionBusy||!confirmedGeneration)return;
  setProvisionBusy(true);
  try{
    csrf=(await api('/api/settings')).csrf;
    await post('/api/provision/complete',{requestId:confirmedGeneration});
    q('apHint').textContent='已确认，热点约 3 秒后关闭。请将手机切回家庭 Wi-Fi，并打开上方 IP 地址。';
    q('finishProvision').classList.add('hidden');
  }catch(e){q('apHint').textContent='尚未确认关闭：'+e.message+'。请重连热点后重新检查状态。';}
  finally{setProvisionBusy(false);}
}
function startProvision(){q('scan').onclick=scanProvision;q('provisionForm').onsubmit=submitProvision;q('copyIp').onclick=copyIp;q('checkStatus').onclick=()=>checkProvisionStatus();q('finishProvision').onclick=finishProvision;return checkProvisionStatus();}
window.addEventListener('DOMContentLoaded',startProvision);
