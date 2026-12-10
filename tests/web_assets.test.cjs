// Offline regression tests execute the production web sources with a small fake DOM.
// They do not replace hardware, a real browser, NVS power-loss or Wi-Fi testing.
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),vm=require('node:vm');
const root=path.join(__dirname,'..');
const read=n=>fs.readFileSync(path.join(root,n),'utf8').replace(/^\uFEFF/,'');
let passed=0;
async function test(name,fn){await fn();console.log('PASS',name);passed++;}
const tick=()=>new Promise(setImmediate);
function setup(responses=[],page='dashboard',storage=new Map()){
  const elements=new Map(),timers=new Map(),calls=[];let timerId=0;
  function element(tag='div'){
    const classes=new Set();let id='';
    const e={tagName:tag,children:[],style:{},value:'',textContent:'',disabled:false,checked:false,open:false,
      classList:{add(...names){names.forEach(n=>classes.add(n));},remove(...names){names.forEach(n=>classes.delete(n));},contains(n){return classes.has(n);},toggle(n,on){if(on===undefined)on=!classes.has(n);on?classes.add(n):classes.delete(n);}},
      append(...nodes){this.children.push(...nodes);},replaceChildren(...nodes){this.children=[...nodes];this.textContent='';},addEventListener(){},matches(){return false;}};
    Object.defineProperty(e,'id',{get(){return id;},set(value){id=value;elements.set(value,e);}});return e;
  }
  const get=id=>{if(!elements.has(id)){const e=element();e.id=id;}return elements.get(id);};
  const ctx={console,TextDecoder,Uint8Array,Uint32Array,crypto:require("node:crypto").webcrypto,URLSearchParams,AbortController,Date,Promise,Error,JSON,Math,
    sessionStorage:{setItem(k,v){storage.set(k,v);},getItem(k){return storage.get(k)||null;}},
    window:{addEventListener(){},confirm:()=>true,prompt(){}},navigator:{clipboard:{writeText:async()=>{}}},
    document:{hidden:false,querySelectorAll:()=>[],getElementById:get,createElement:element,createTextNode:text=>({textContent:text}),addEventListener(){}},
    setTimeout(fn,ms){const id=++timerId;timers.set(id,{fn,ms});return id;},clearTimeout(id){timers.delete(id);},
    async fetch(url,options={}){calls.push({url,options});assert.ok(responses.length,'Unexpected request: '+url);const r=responses.shift();if(r.error)throw Error(r.error);return {ok:(r.code||200)<400,status:r.code||200,json:async()=>r.body};}};
  vm.createContext(ctx);vm.runInContext(read('web/common.js'),ctx);
  if(page==='dashboard')vm.runInContext(read('web/render.js'),ctx);
  vm.runInContext(read('web/'+page+'.js'),ctx);ctx.delay=async()=>{};ctx.csrf='test-csrf';
  return {ctx,calls,get,timers,storage};
}
function settings(overrides={}){return {csrf:'token',generation:0,statusBarEnabled:false,showTime:false,showWifi:false,showSeconds:false,clockScaleQuarter:6,fishColors:Array.from({length:3},()=>({body:255,fin:255})),motion:{tilt:true,shake:true},microphone:{minimumThreshold:12000,noiseMultiplierTenths:70,crestRatioTenths:28,transientCooldownMs:500,loudSensitivityTenths:24,beatSensitivityTenths:15},save:{requestId:0,state:'idle'},...overrides};}
function dashboard(overrides={}){return {status:{device:{name:'小鱼缸',fw:'test',bootId:1,resetReason:1,portalStackFree:8000},uptime:60,clock:'12:00:00',perf:{fps10:300,avgUs:100,maxUs:200,drop:0,dropTotal:0,heap:80000},wifi:{state:'online',rssi:-55,ip:'192.168.1.88',mdns:true},storage:{ready:true,backend:'nvs'},mic:{ready:true,healthy:true,level:0,music:0,beat:0},events:{current:0,nextInMs:2000,completed:0}},fish:{growthThresholds:[10,50,200],fish:[]},settings:settings(),network:{connected:true,ip:'192.168.1.88'},appliedGeneration:0,...overrides};}
(async()=>{
 await test('all generated scripts parse; web sources parse',()=>{
  for(const m of read('src/web_assets.h').matchAll(/<script>([\s\S]*?)<\/script>/g))new vm.Script(m[1]);
  for(const n of ['common','render','dashboard','provision'])new vm.Script(read('web/'+n+'.js'));
 });
 await test('no login/admin-password form or authentication routes remain',()=>{
  const html=read('web/dashboard.html')+read('web/provision.html');assert.ok(!/loginForm|id="admin"|id="password"/.test(html));
  const cpp=read('src/wifi_portal.cpp');assert.ok(!/findSession|\/api\/login|serviceLoginVerification/.test(cpp));
  assert.ok(!read('src/config_store.cpp').includes('PasswordKdf::derive'));
 });
 await test('Chinese SSID decode and invalid UTF-8 rejection',()=>{const {ctx}=setup();assert.equal(ctx.wifiHex2str(Buffer.from('小鱼缸 WiFi').toString('hex')),'小鱼缸 WiFi');assert.throws(()=>ctx.wifiHex2str('ff'));assert.throws(()=>ctx.wifiHex2str('fg'));});
 await test('scan polls until ready and hostile SSID is only text',async()=>{
  const evil='<img src=x onerror=alert(1)>';
  const {ctx,calls,get}=setup([{body:{state:'scanning'}},{body:{state:'ready',networks:[{ssidHex:Buffer.from(evil).toString('hex'),rssi:-55,secure:false}]}}]);
  await ctx.wifiScan();assert.equal(calls.length,2);assert.equal(get('wifiList').children[0].children[1].textContent,evil+' (-55 dBm)');assert.equal(get('wifiList').children[0].innerHTML,undefined);
 });
 await test('request queue waits for full response body, not just headers',async()=>{
  const {ctx}=setup();let firstDone,secondStarted=false;
  ctx.fetch=async url=>({ok:true,status:200,json:()=>url==='first'?new Promise(r=>{firstDone=r;}):(secondStarted=true,Promise.resolve({}))});
  const a=ctx.request('first'),b=ctx.request('second');await tick();assert.equal(secondStarted,false);firstDone({});await a;await b;assert.equal(secondStarted,true);
 });
 await test('queue recovers after a failed request',async()=>{
  const {ctx}=setup([{error:'offline'},{body:{ready:true}}]);await assert.rejects(ctx.api('/one'),/offline/);assert.equal((await ctx.api('/two')).ready,true);
 });
 await test('POST sends anti-misoperation token without a password',async()=>{
  const {ctx,calls}=setup([{code:202,body:{requestId:7}}]);await ctx.post('/api/settings',{statusBar:'1'});assert.equal(calls[0].options.headers['X-HF-CSRF'],'test-csrf');assert.equal(calls[0].options.body.get('statusBar'),'1');
 });
 await test('expired boot token is refreshed once before rejected POST retry',async()=>{
  const {ctx,calls}=setup([{code:403,body:{error:'csrf_failed'}},{body:{csrf:'new-token'}},{code:202,body:{requestId:1}}]);await ctx.post('/api/settings');assert.equal(calls.length,3);assert.equal(calls[2].options.headers['X-HF-CSRF'],'new-token');
 });
 await test('NTP accepted is not success until real synced status',async()=>{
  const {ctx,calls,get}=setup([{code:202,body:{}},{body:{connected:true,ntp:'syncing'}},{body:{connected:true,ntp:'synced',timeValid:true,epoch:1796601600}}]);await ctx.wifiSyncTime();assert.equal(calls.length,3);assert.match(get('wifiMsg').textContent,/已确认 NTP/);
 });
 await test('NTP UI waits beyond the old 35-second polling window',async()=>{
  const responses=[{code:202,body:{}}];for(let i=0;i<40;i++)responses.push({body:{connected:true,ntp:'syncing'}});responses.push({body:{connected:true,ntp:'synced',timeValid:true,epoch:1796601600}});
  const {ctx,calls,get}=setup(responses);await ctx.wifiSyncTime();assert.equal(calls.length,42);assert.match(get('wifiMsg').textContent,/已确认 NTP/);
 });
 await test('NTP timeout and offline errors are visible',async()=>{
  let t=setup([{code:202,body:{}},{body:{connected:true,ntp:'timeout'}}]);await t.ctx.wifiSyncTime();assert.match(t.get('wifiMsg').textContent,/UDP\/123/);
  t=setup([{code:409,body:{error:'wifi_offline'}}]);await t.ctx.wifiSyncTime();assert.match(t.get('wifiMsg').textContent,/wifi_offline/);assert.ok(!t.get('wifiMsg').textContent.includes('已确认'));
 });
 await test('Wi-Fi connect waits for committed matching generation and shows IP',async()=>{
  const {ctx,calls,get}=setup([{code:202,body:{requestId:7}},{body:{requestId:7,save:'saved',configGeneration:2,connected:true,ip:'192.168.1.2'}},{body:{requestId:7,save:'saved',configGeneration:7,connected:true,ip:'192.168.1.88'}}]);get('wifiSsidInput').value='中文网络';get('wifiPass').value='12345678';await ctx.wifiConnect();assert.equal(calls.length,3);assert.equal(calls[0].options.body.get('ssid'),'中文网络');assert.equal(get('wifiPass').value,'');assert.match(get('wifiMsg').textContent,/192\.168\.1\.88/);assert.equal(get('ipLink').href,'http://192.168.1.88/');
 });
 await test('Wi-Fi save failure does not report connection success',async()=>{
  const {ctx,get}=setup([{code:202,body:{requestId:9}},{body:{requestId:9,save:'failed',saveError:'write_failed'}}]);get('wifiSsidInput').value='test';await ctx.wifiConnect();assert.match(get('wifiMsg').textContent,/write_failed/);assert.ok(!get('wifiMsg').textContent.includes('Wi-Fi 已连接'));
 });
 await test('invalid connect request is not reported as success',async()=>{
  const {ctx,get}=setup([{code:400,body:{error:'invalid_wifi_config'}}]);get('wifiSsidInput').value='test';await ctx.wifiConnect();assert.match(get('wifiMsg').textContent,/invalid_wifi_config/);
 });
 await test('initial AP provisioning has no admin field and shows assigned IP',async()=>{
  const {ctx,calls,get}=setup([{body:{csrf:'open-token'}},{code:202,body:{protocol:1,requestId:7,bootId:2}},{body:{protocol:1,requestId:7,configGeneration:7,bootId:2,save:'saved',network:'online',online:true,ip:'192.168.0.66'}}],'provision');get('ssid').value='家庭网络';get('name').value='小鱼缸';get('wifi').value='12345678';await ctx.submitProvision({preventDefault(){}});assert.equal(calls[1].options.body.has('admin'),false);assert.equal(calls[1].options.headers['X-HF-CSRF'],'open-token');assert.equal(get('ipText').textContent,'192.168.0.66');assert.match(get('msg').textContent,/配网成功/);assert.equal(get('success').classList.contains('hidden'),false);
 });
 await test('provision success requires online + matching generation + valid IP',()=>{
  const {ctx}=setup([],'provision'),job={requestId:4};assert.equal(ctx.provisionOutcome({protocol:1,configGeneration:4,online:false,network:'connecting'},job),'');assert.equal(ctx.provisionOutcome({protocol:1,configGeneration:3,online:true,ip:'192.168.0.3'},job),'');assert.equal(ctx.provisionOutcome({protocol:1,configGeneration:4,online:true,ip:'0.0.0.0'},job),'');assert.throws(()=>ctx.provisionOutcome({protocol:1,requestId:4,save:'failed',error:'write_failed'},job),/write_failed/);
 });
 await test('IP display rejects unusable and injected addresses',()=>{const {ctx,get}=setup();for(const ip of ['0.0.0.0','999.1.1.1','javascript:alert(1)','192.168.1.2/evil'])assert.equal(ctx.showAddress(ip),false);assert.equal(get('ipLink').href,undefined);assert.equal(ctx.showAddress('192.168.1.23'),true);});
 await test('normal refresh uses ONE aggregate request; collapsed BLE sends none',async()=>{
  const {ctx,calls,get,timers}=setup([{body:dashboard()}]);await ctx.refresh();assert.deepEqual(calls.map(c=>c.url),['/api/dashboard']);assert.equal(get('ipText').textContent,'192.168.1.88');assert.equal([...timers.values()].filter(t=>t.ms===2000).length,1);assert.equal(get('saveSettings').disabled,false);
 });
 await test('hidden tab stops polling completely',async()=>{const {ctx,calls,timers}=setup();ctx.document.hidden=true;await ctx.refresh();assert.equal(calls.length,0);assert.equal(timers.size,0);});
 await test('reentrant refresh cannot make duplicate requests or timers',async()=>{
  const {ctx,calls,timers}=setup([{body:dashboard()}]);await Promise.all([ctx.refresh(),ctx.refresh()]);assert.equal(calls.length,1);assert.equal([...timers.values()].filter(t=>t.ms===2000).length,1);
 });
 await test('unsaved settings are not overwritten by background polling',async()=>{
  const {ctx,get}=setup([{body:dashboard()}]);ctx.settingsLoaded=true;ctx.settingsDirty=true;ctx.generation=42;get('micMinimumThreshold').value='12345';await ctx.refresh();assert.equal(ctx.generation,42);assert.equal(get('micMinimumThreshold').value,'12345');
 });
 await test('save success waits for runtime acknowledgement, not only flash commit',()=>{
  const {ctx,get}=setup();ctx.saveRequest=77;
  const j=dashboard({settings:settings({generation:77,save:{requestId:77,state:'saved'}}),appliedGeneration:0});ctx.checkSave(j);assert.equal(ctx.saveRequest,77);assert.match(get('settingsMsg').textContent,/等待/);j.appliedGeneration=77;ctx.checkSave(j);assert.equal(ctx.saveRequest,0);assert.match(get('settingsMsg').textContent,/无需重启/);
 });
 await test('save response cannot pair a new completion with an old settings generation',()=>{
  const {ctx,get}=setup();ctx.saveRequest=77;ctx.checkSave(dashboard({settings:settings({generation:3,save:{requestId:77,state:'saved'}}),appliedGeneration:3}));assert.equal(ctx.saveRequest,77);assert.match(get('settingsMsg').textContent,/等待/);
 });
 await test('save failure remains visible and re-enables the button',()=>{const {ctx,get}=setup();ctx.saveRequest=7;ctx.checkSave(dashboard({settings:settings({save:{requestId:7,state:'failed',error:'write_failed'}})}));assert.equal(ctx.saveRequest,0);assert.equal(get('saveSettings').disabled,false);assert.match(get('settingsMsg').textContent,/write_failed/);});
 await test('stale configuration reports conflict rather than silently overwriting',async()=>{
  const {ctx,get}=setup([{code:409,body:{error:'stale_generation'}}]);ctx.loadSettings(settings());await ctx.saveSettings({preventDefault(){}});assert.match(get('settingsMsg').textContent,/其他页面/);assert.equal(get('saveSettings').disabled,false);
 });
 await test('boot change is explicitly reported, not mistaken for a successful save',async()=>{
  const {ctx,get}=setup([{body:dashboard()}]);ctx.lastBootId=99;ctx.saveRequest=7;await ctx.refresh();assert.match(get('connectionMsg').textContent,/重新启动/);assert.match(get('settingsMsg').textContent,/设备重启/);assert.equal(ctx.saveRequest,0);
 });
 await test('settings form submits no manual fish colours or roster version',async()=>{
  const {ctx,calls}=setup([{code:202,body:{requestId:8}}]);ctx.loadSettings(settings());await ctx.saveSettings({preventDefault(){}});const body=calls[0].options.body;
  for(let i=0;i<3;i++)assert.equal(body.has('fish'+i+'Body')||body.has('fish'+i+'Fin'),false);assert.equal(body.has('fishRevision'),false);
 });
 await test('manual colour editor is absent; random-fish add button is present',()=>{const html=read('web/dashboard.html');assert.ok(!html.includes('id="colorSettings"'));assert.ok(!read('web/dashboard.js').includes('renderColorSettings'));assert.match(html,/增加生物.*随机配色/);assert.ok(html.indexOf('id="fishAdd"')<html.indexOf('id="fishDetails"'));});
 await test('growth cards use device thresholds and old meal counts',()=>{
  const {ctx,get}=setup();ctx.renderFish({growthThresholds:[10,50,200],fish:[{stage:0,displayStage:0,meals:9,progress:900},{stage:1,displayStage:1,meals:49,progress:975},{stage:2,displayStage:2,meals:199,progress:993},{stage:3,displayStage:3,meals:501,progress:1000}]});const cards=get('fish').children;for(let i=0;i<3;i++)assert.equal(cards[i].children[5].textContent,'距下一阶段还需 1 粒');assert.equal(cards[3].children[5].textContent,'已达到最高阶段');assert.equal(cards[3].children[4].textContent,'累计进食 501 粒');ctx.renderFish({growthThresholds:[12,60,240],fish:[{stage:0,displayStage:0,meals:9,progress:750}]});assert.equal(get('fish').children[0].children[5].textContent,'距下一阶段还需 3 粒');
 });
 await test('unchanged fish DOM is not rebuilt every poll',()=>{const {ctx,get}=setup(),j={fish:[{stage:0,displayStage:0,meals:0,progress:0}]};ctx.renderFish(j);const card=get('fish').children[0];ctx.renderFish(j);assert.equal(get('fish').children[0],card);});
 await test('time, seconds and Wi-Fi switches round-trip independently in all eight combinations',async()=>{
  for(const showTime of [false,true])for(const showWifi of [false,true])for(const showSeconds of [false,true]){
   const {ctx,calls,get}=setup([{code:202,body:{requestId:8}}]);ctx.loadSettings(settings({showTime,showWifi,showSeconds}));
   assert.equal(get('showTime').checked,showTime);assert.equal(get('showWifi').checked,showWifi);assert.equal(get('showSeconds').checked,showSeconds);
   await ctx.saveSettings({preventDefault(){}});const b=calls[0].options.body;
   assert.equal(b.get('showTime'),showTime?'1':'0');assert.equal(b.get('showWifi'),showWifi?'1':'0');assert.equal(b.get('showSeconds'),showSeconds?'1':'0');assert.equal(b.has('statusBar'),false);
  }
 });
 await test('old settings without seconds default off and do not change other toggles',()=>{
  const {ctx,get}=setup();ctx.loadSettings(settings({showSeconds:true}));assert.equal(get('showSeconds').checked,true);
  const old=settings({showTime:true,showWifi:false});delete old.showSeconds;ctx.loadSettings(old);
  assert.equal(get('showSeconds').checked,false);assert.equal(get('showTime').checked,true);assert.equal(get('showWifi').checked,false);
 });
 await test('provisioning queued response is not mistaken for connection failure',()=>{
  const {ctx}=setup([],'provision');assert.equal(ctx.provisionOutcome({protocol:1,configGeneration:4,network:'provisioning',connectPending:true,connectFailed:false},{requestId:4}),'');
  assert.throws(()=>ctx.provisionOutcome({protocol:1,configGeneration:4,network:'provisioning',connectFailed:true},{requestId:4}),/连接失败/);
 });
 await test('opening or refreshing portal reads current IP without rescanning or resubmitting',async()=>{
  const {ctx,calls,get}=setup([{body:{protocol:1,bootId:3,configGeneration:9,online:true,ip:'192.168.1.44',ap:true}}],'provision');await ctx.startProvision();
  assert.equal(get('ipText').textContent,'192.168.1.44');assert.equal(get('success').classList.contains('hidden'),false);
  assert.deepEqual(calls.map(c=>c.url),['/api/provision/status']);assert.equal(get('finishProvision').classList.contains('hidden'),false);
 });
 await test('recovered accepted job waits for its generation rather than showing old IP',async()=>{
  const {ctx,calls,get}=setup([{body:{protocol:1,bootId:3,requestId:9,activeRequestId:9,save:'saving',configGeneration:8,online:true,ip:'192.168.1.22'}},{body:{protocol:1,bootId:3,requestId:9,configGeneration:9,save:'saved',online:true,ip:'192.168.1.44'}}],'provision');
  await ctx.checkProvisionStatus();assert.equal(get('ipText').textContent,'192.168.1.44');assert.equal(calls.length,2);assert.ok(calls.every(c=>!c.options.method));
 });
 await test('channel loss stops waiting, gives reconnect instructions, and refresh recovers IP',async()=>{
  const {ctx,calls,get,storage}=setup([{body:{csrf:'token'}},{code:202,body:{protocol:1,requestId:7,bootId:2}},{error:'network lost'}],'provision');
  get('ssid').value='private-network';get('wifi').value='private-password';await ctx.submitProvision({preventDefault(){}});
  assert.equal(calls.length,3);assert.match(get('msg').textContent,/重新连接 yu/);assert.equal(get('checkStatus').disabled,false);
  const saved=[...storage.values()].join('');assert.ok(!saved.includes('private-network')&&!saved.includes('private-password'));
  const refreshed=setup([{body:{protocol:1,bootId:2,requestId:7,activeRequestId:7,configGeneration:7,online:true,ip:'192.168.1.33',ap:true}}],'provision',storage);
  await refreshed.ctx.startProvision();assert.equal(refreshed.get('ipText').textContent,'192.168.1.33');assert.equal(refreshed.calls.length,1);
 });
 await test('lost POST reply recovers accepted job read-only without a duplicate save',async()=>{
  const storage=new Map();const first=setup([{body:{csrf:'token'}},{error:'Failed to fetch'}],'provision',storage);await first.ctx.submitProvision({preventDefault(){}});
  const retry=setup([{body:{protocol:1,bootId:2,requestId:12,activeRequestId:12,configGeneration:11,save:'pending',online:false}},{body:{protocol:1,bootId:2,requestId:12,configGeneration:12,save:'saved',online:true,ip:'192.168.0.88'}}],'provision',storage);
  await retry.ctx.checkProvisionStatus();assert.equal(retry.get('ipText').textContent,'192.168.0.88');assert.ok(retry.calls.every(c=>!c.options.method));
 });
 await test('provision wait uses wall-clock deadline rather than 90 five-second requests',async()=>{
  const waiting={protocol:1,requestId:7,configGeneration:7,bootId:2,save:'saved',online:false,network:'connecting'};
  const {ctx,calls,get}=setup(Array.from({length:20},()=>({body:waiting})),'provision');let now=0;ctx.Date={now:()=>now};ctx.delay=async()=>{now+=8000;};
  await assert.rejects(ctx.watchProvision({requestId:7,bootId:2,started:0}),/90 秒/);assert.ok(calls.length<=11);assert.ok(now<=98000);
 });
 await test('AP closure is explicit, authenticated with boot token and matching generation',async()=>{
  const {ctx,calls,get}=setup([{body:{protocol:1,bootId:2,configGeneration:17,online:true,ip:'192.168.0.17',ap:true}},{body:{csrf:'new-token'}},{body:{state:'closing',closeAfterMs:3000}}],'provision');
  await ctx.startProvision();assert.equal(calls.length,1);await ctx.finishProvision();
  assert.equal(calls[2].url,'/api/provision/complete');assert.equal(calls[2].options.body.get('requestId'),'17');assert.equal(calls[2].options.headers['X-HF-CSRF'],'new-token');assert.match(get('apHint').textContent,/3 秒/);
 });
 await test('portal works with unavailable session storage and offline state does not trigger scans',async()=>{
  const {ctx,calls,get}=setup([{body:{protocol:1,online:false,network:'provisioning',configGeneration:0}}],'provision');ctx.sessionStorage={getItem(){throw Error('blocked');},setItem(){throw Error('blocked');}};
  await ctx.startProvision();assert.equal(calls.length,1);assert.match(get('msg').textContent,/尚未连接/);assert.equal(get('save').disabled,false);
 });
 await test('device restart during provisioning is not silently polled forever',async()=>{
  const {ctx,get}=setup([{body:{protocol:1,bootId:99,requestId:7,configGeneration:7,online:false,network:'connecting'}}],'provision');
  await assert.rejects(ctx.watchProvision({requestId:7,bootId:2,started:Date.now()}),/设备已重启/);
 });
 await test('all nine clock sizes load, display and save without changing visibility',async()=>{
  for(let scale=4;scale<=12;scale++){
   const {ctx,calls,get}=setup([{code:202,body:{requestId:8}}]);ctx.loadSettings(settings({clockScaleQuarter:scale,showTime:true,showWifi:false}));
   assert.equal(get('clockScale').value,String(scale));assert.equal(get('clockScaleValue').textContent,(scale/4).toFixed(2)+'×');
   await ctx.saveSettings({preventDefault(){}});assert.equal(calls[0].options.body.get('clockScaleQuarter'),String(scale));
   assert.equal(calls[0].options.body.get('showTime'),'1');assert.equal(calls[0].options.body.get('showWifi'),'0');
  }
 });
 await test('legacy dashboard response defaults to 1.5x clock size',()=>{
  const {ctx,get}=setup();const old=settings();delete old.clockScaleQuarter;ctx.loadSettings(old);assert.equal(get('clockScale').value,'6');assert.equal(get('clockScaleValue').textContent,'1.50×');
 });
 await test('black-white theme contains no color gradients, blur or rounded controls',()=>{
  const css=read('web/style.css');assert.ok(!/gradient|backdrop-filter|transition:width/.test(css));assert.match(css,/border-radius:0/);
  for(const color of css.matchAll(/#([0-9a-f]{3}|[0-9a-f]{6})\b/ig)){const h=color[1];assert.ok(h.length===3?h[0]===h[1]&&h[1]===h[2]:h.slice(0,2)===h.slice(2,4)&&h.slice(2,4)===h.slice(4,6),h);}
 });
 function ble(overrides={}){return {state:'connected',error:'none',requestError:'none',feederReady:true,connected:true,completedRequestId:0,activeRequestId:0,scanGeneration:1,rssi:-48,mtu:23,heap:{free:80000,largest:60000},devices:[],services:[],notifications:[],...overrides};}
 await test('BLE healthy status replaces stale operation warning and restores status after HTTP failure',async()=>{
  const {ctx,get}=setup([{body:ble()},{error:'Failed to fetch'},{body:ble()}]);get('bleDetails').open=true;get('bleMsg').textContent='蓝牙操作失败';
  await ctx.refreshBle();assert.match(get('bleMsg').textContent,/喂食器已连接/);const signature=ctx.lines.cache.bleState;
  await ctx.refreshBle();assert.match(get('bleState').textContent,/不代表已断开/);assert.equal(ctx.lines.cache.bleState,undefined);
  await ctx.refreshBle();assert.equal(ctx.lines.cache.bleState,signature);assert.equal(get('bleState').textContent,'');assert.ok(get('bleState').children.length);
 });
 await test('BLE accepted request waits for execution ID instead of claiming success',async()=>{
  const {ctx,get}=setup([{code:202,body:{requestId:77}},{body:ble({state:'connecting',connected:false,feederReady:false,activeRequestId:77})},{body:ble({completedRequestId:77})}]);get('bleDetails').open=true;
  await ctx.bleAction('/api/ble/connect',{generation:1,index:0});assert.match(get('bleMsg').textContent,/等待连接结果/);assert.equal(ctx.bleJob.done,false);
  await ctx.refreshBle();assert.match(get('bleMsg').textContent,/连接完成.*喂食器已连接/);assert.equal(ctx.bleJob.done,true);
 });
 await test('BLE busy operation is distinct from a working connected link',async()=>{
  const {ctx,get}=setup([{code:202,body:{requestId:77}},{body:ble({completedRequestId:77,requestError:'busy'})}]);get('bleDetails').open=true;
  await ctx.bleAction('/api/ble/connect');assert.match(get('bleMsg').textContent,/无需重复连接/);assert.match(get('bleMsg').textContent,/喂食器已连接/);
  assert.equal(ctx.bleJob.success,false);assert.equal(ctx.bleJob.done,true);assert.ok(!get('bleMsg').textContent.includes('蓝牙操作失败'));
 });
 await test('BLE lost POST reply only reads status and never repeats a command',async()=>{
  const {ctx,get,calls}=setup([{error:'Failed to fetch'},{body:ble()}]);get('bleDetails').open=true;
  await ctx.bleAction('/api/ble/connect');assert.equal(calls.filter(c=>c.options.method==='POST').length,1);assert.equal(calls[1].url,'/api/ble/status');
  assert.match(get('bleMsg').textContent,/请求未确认/);assert.match(get('bleMsg').textContent,/喂食器已连接/);assert.equal(ctx.bleJob.success,false);
 });
 await test('BLE real operation failure is still visible and duplicate clicks are blocked',async()=>{
  const {ctx,get,calls}=setup([{code:202,body:{requestId:77}},{body:ble({state:'connecting',connected:false,feederReady:false})},{body:ble({state:'idle',connected:false,completedRequestId:77,requestError:'connect_failed'})}]);get('bleDetails').open=true;
  await ctx.bleAction('/api/ble/connect');const count=calls.length;await ctx.bleAction('/api/ble/connect');assert.equal(calls.length,count);
  await ctx.refreshBle();assert.match(get('bleMsg').textContent,/连接未建立/);assert.equal(ctx.bleJob.success,false);assert.equal(ctx.bleJob.done,true);
 });
 await test('automatic saved Wi-Fi and time sync are visible without extra polling or display switches',async()=>{
  const {ctx,get,calls}=setup([{body:dashboard({network:{autoConnect:true,autoTimeSync:true,connected:true,ntp:'synced',ip:'192.168.1.88'}})}]);
  await ctx.refresh();assert.equal(calls.length,1);assert.match(JSON.stringify(get('autoNetworkState').children),/开机连接上次保存.*每 6 小时/);
  ctx.renderNetworkAutomation({autoConnect:false,connected:false});assert.match(JSON.stringify(get('autoNetworkState').children),/等待首次配网.*联网后自动对时/);
  ctx.renderNetworkAutomation({autoConnect:true,connected:true,ntp:'timeout'});assert.match(JSON.stringify(get('autoNetworkState').children),/后台会自动重试/);
  assert.equal(get('showTime').checked,false);assert.equal(get('showWifi').checked,false);
 });
 await test('fish management is inside settings; zero-fish view and explicit delete controls',()=>{
  const html=read('web/dashboard.html');assert.ok(html.indexOf('id="settingsForm"')<html.indexOf('id="fishDetails"'));assert.ok(html.indexOf('id="fishDetails"')<html.indexOf('id="fish"'));
  const {ctx,get}=setup();ctx.loadSettings(settings({fishRevision:1}));ctx.renderFish({revision:1,settingsGeneration:0,fish:[]});assert.match(get('fish').children[0].textContent,/没有生物/);assert.equal(get('fishAdd').disabled,false);assert.ok(!read('web/dashboard.html').includes('id="fish0Body"'));
 });
 await test('delete cancelled or dirty settings never sends a request',async()=>{
  const {ctx,calls}=setup();ctx.renderFish({revision:2,settingsGeneration:0,fish:[{id:0,meals:0}]});ctx.window.confirm=()=>false;await ctx.fishChange('delete',0,2);assert.equal(calls.length,0);ctx.window.confirm=()=>true;ctx.settingsDirty=true;await ctx.fishChange('delete',0,2);assert.equal(calls.length,0);
 });
 await test('fish change requires execution AND persistence, blocks duplicate clicks',async()=>{
  const {ctx,calls,get}=setup([{code:202,body:{accepted:true}}]);ctx.loadSettings(settings({fishRevision:2}));ctx.lastBootId=9;ctx.renderFish({revision:2,settingsGeneration:0,fish:[{id:0,meals:50}]});
  await Promise.all([ctx.fishChange('delete',0,2),ctx.fishChange('delete',0,2)]);assert.equal(calls.length,1);const id=ctx.fishJob.id;assert.equal(calls[0].options.body.get('bootId'),'9');assert.equal(calls[0].options.body.get('revision'),'2');assert.equal(get('saveSettings').disabled,true);
  ctx.renderFish({revision:3,requestId:id,result:1,savePending:true,fish:[]});assert.ok(ctx.fishJob);assert.match(get('fishMsg').textContent,/正在保存/);
  ctx.renderFish({revision:3,requestId:id,result:1,savePending:false,fish:[]});assert.equal(ctx.fishJob,null);assert.match(get('fishMsg').textContent,/已保存/);
 });
 await test('lost fish POST only observes matching result; never automatically replays',async()=>{
  const {ctx,calls}=setup([{error:Error('lost response')}]);ctx.renderFish({revision:4,settingsGeneration:0,fish:[]});await ctx.fishChange('add',0,4);assert.equal(calls.length,1);const id=ctx.fishJob.id;
  ctx.renderFish({revision:5,requestId:id+1,result:1,savePending:false,fish:[]});assert.ok(ctx.fishJob);
  ctx.renderFish({revision:5,requestId:id,result:1,savePending:false,fish:[]});assert.equal(ctx.fishJob,null);assert.equal(calls.length,1);
 });
 await test('fish changes cannot silently discard unsaved unrelated settings',async()=>{
  const {ctx,calls,get}=setup();ctx.loadSettings(settings());ctx.renderFish({revision:2,settingsGeneration:0,fish:[{id:0,body:1,fin:0}]});get('showTime').checked=true;ctx.settingsDirty=true;
  await ctx.fishChange('delete',0,2);assert.equal(calls.length,0);assert.equal(get('showTime').checked,true);
 });
 await test('fish roster update does not recreate removed colour controls or change switches',()=>{
  const {ctx,get}=setup();ctx.loadSettings(settings());get('showWifi').checked=true;ctx.renderFish({revision:2,fish:[{id:0,body:1,fin:0}]});ctx.renderFish({revision:3,fish:[{id:0,body:4,fin:1}]});assert.equal(get('showWifi').checked,true);assert.equal(typeof ctx.renderColorSettings,'undefined');
 });
 await test('creature species and growth labels coexist with legacy fish and deletion controls',()=>{
  const {ctx,get}=setup();ctx.renderFish({revision:8,fish:[0,1,2,3].map((species,id)=>({id,species,stage:1,displayStage:1,body:id,meals:15,progress:100}))});
  const cards=get('fish').children;assert.equal(cards.length,4);
  for(let i=0;i<4;i++){assert.match(cards[i].children[0].textContent,new RegExp(['鱼','水母','海马','小章鱼'][i]));assert.match(cards[i].children[3].textContent,/种类/);}
  assert.match(get('fishCountLabel').textContent,/4\/17/);
 });
 console.log(passed+' tests passed');
})().catch(e=>{console.error(e);process.exitCode=1;});
