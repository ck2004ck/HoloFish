'use strict';
var csrf = '';
var requestQueue = Promise.resolve();
const q = id => document.getElementById(id);
function delay(ms) { return new Promise(resolve => setTimeout(resolve, ms)); }
// Every browser tab has one in-flight request, even while an action interrupts polling.
function request(url, options = {}) {
  const run = async () => {
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), 5000);
    try {
      const response = await fetch(url, {...options, signal: controller.signal, cache:'no-store'});
      const json = await response.json(); // Keep queue/timeout until the whole response is received.
      return {ok:response.ok,status:response.status,json:async()=>json};
    }
    finally { clearTimeout(timer); }
  };
  const pending = requestQueue.then(run, run);
  requestQueue = pending.catch(() => {});
  return pending;
}
async function api(url, options = {}, retryCsrf = true) {
  const opts = {...options};
  if (opts.method === 'POST') opts.headers = {...opts.headers, 'X-HF-CSRF':csrf};
  const response = await request(url, opts);
  const json = await response.json();
  // A reboot changes the token. A rejected-CSRF POST did not execute, so retry once safely.
  if (response.status === 403 && json.error === 'csrf_failed' && retryCsrf) {
    csrf = (await api('/api/settings', {}, false)).csrf;
    return api(url, options, false);
  }
  if (!response.ok) throw Error(json.error || ('HTTP '+response.status));
  return json;
}
function post(url, fields = {}) {
  return api(url, {method:'POST', headers:{'Content-Type':'application/x-www-form-urlencoded'}, body:new URLSearchParams(fields)});
}
function validIp(ip) {
  if (typeof ip !== 'string' || !/^\d{1,3}(\.\d{1,3}){3}$/.test(ip)) return false;
  return ip !== '0.0.0.0' && ip.split('.').every(v => Number(v) <= 255);
}
function showAddress(ip) {
  if (!validIp(ip)) return false;
  q('ipText').textContent = ip;
  q('ipLink').href = 'http://'+ip+'/';
  q('ipLink').textContent = '打开 http://'+ip+'/';
  q('ipLink').classList.remove('hidden');
  return true;
}
async function copyIp() {
  const text = q('ipText').textContent;
  if (!validIp(text)) return;
  try { await navigator.clipboard.writeText(text); }
  catch (_) { window.prompt('复制鱼缸 IP 地址',text); }
}
function wifiHex2str(hex) {
  if (!/^(?:[0-9a-f]{2})*$/i.test(hex)) throw Error('无效 Wi-Fi 名称编码');
  return new TextDecoder('utf-8',{fatal:true}).decode(new Uint8Array((hex.match(/../g)||[]).map(x=>parseInt(x,16))));
}
function renderNetworks(networks, target, onSelect) {
  const box = q(target); box.replaceChildren();
  networks.forEach(n => {
    let name; try { name=wifiHex2str(n.ssidHex); } catch (_) { return; }
    if (!name) return;
    const label=document.createElement('label'),radio=document.createElement('input'),span=document.createElement('span');
    label.className='networkChoice';radio.type='radio';radio.name='network';
    radio.onchange=()=>onSelect(name);span.textContent=name+' ('+n.rssi+' dBm)'+(n.secure?' · 加密':'');
    label.append(radio,span);box.append(label);
  });
}
async function scanNetworks(target, onSelect, isCancelled = () => false) {
  for (let i=0;i<16;i++) {
    if (isCancelled()) return;
    const j=await api('/api/networks');
    if (isCancelled()) return;
    if (j.state==='ready') {renderNetworks(j.networks,target,onSelect);return;}
    if (j.state==='error') throw Error('扫描失败，请稍后重试');
    await delay(500);
  }
  throw Error('扫描超时，可手工填写 Wi-Fi 名称');
}
