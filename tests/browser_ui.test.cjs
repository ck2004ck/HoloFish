// Real headless browser + localhost-only simulated API. Not a device test.
const assert=require('node:assert/strict'),path=require('node:path'),fs=require('node:fs');
const {chromium}=require(process.env.HOLOFISH_PLAYWRIGHT||'playwright');
const base=process.env.HF_PREVIEW_URL||'http://127.0.0.1:18764';
const notes=process.env.HF_NOTES_DIR||'docs/pixel-pour';fs.mkdirSync(notes,{recursive:true});
assert.ok(['localhost','127.0.0.1'].includes(new URL(base).hostname));
(async()=>{
 const browser=await chromium.launch({channel:'msedge',headless:true});
 try{
  const context=await browser.newContext({viewport:{width:1280,height:900}}),page=await context.newPage();
  const errors=[],external=[];page.on('pageerror',e=>errors.push(e.message));page.on('request',r=>{if(!r.url().startsWith(base))external.push(r.url());});
  await page.goto(base);await page.waitForFunction(()=>!document.getElementById('saveSettings').disabled);
  assert.equal(await page.locator('#ipText').textContent(),'192.168.1.88');
  await page.locator('#diagnostics summary').click();await page.waitForFunction(()=>document.getElementById('perf').textContent.includes('目标 30'));
  assert.match(await page.locator('#perf').textContent(),/绘图 \/ 转换 \/ 传输/);
  assert.match(await page.locator('#perf').textContent(),/30.0%/);
  assert.match(await page.locator('#perf').textContent(),/目标 30/);
  assert.match(await page.locator('#perf').textContent(),/每帧工作量/);
  await page.locator('#diagnostics summary').click();
  assert.match(await page.locator('#autoNetworkState').textContent(),/开机连接上次保存.*已对时/);
  for(let q=4;q<=12;q++){
   await page.locator('#clockScale').evaluate((e,q)=>{e.value=String(q);e.dispatchEvent(new Event('input',{bubbles:true}));},q);
   assert.equal(await page.locator('#clockScaleValue').textContent(),(q/4).toFixed(2)+'×');
   await page.locator('#saveSettings').click();await page.waitForFunction(()=>document.getElementById('settingsMsg').textContent.includes('无需重启'));
  }
  for(const time of [false,true])for(const wifi of [false,true])for(const seconds of [false,true]){
   await page.locator('#showTime').setChecked(time);await page.locator('#showWifi').setChecked(wifi);await page.locator('#showSeconds').setChecked(seconds);await page.locator('#saveSettings').click();
   await page.waitForFunction(()=>document.getElementById('settingsMsg').textContent.includes('无需重启'));
   await page.reload();await page.waitForFunction(()=>!document.getElementById('saveSettings').disabled);
   assert.equal(await page.locator('#showTime').isChecked(),time);assert.equal(await page.locator('#showWifi').isChecked(),wifi);assert.equal(await page.locator('#showSeconds').isChecked(),seconds);
  }
  // Reproduce the automatic-connection/manual-action race and lost HTTP replies.
  let bleState={state:'connected',error:'none',requestError:'none',feederReady:true,connected:true,completedRequestId:0,activeRequestId:0,scanGeneration:1,rssi:-48,mtu:23,heap:{free:80000,largest:60000},devices:[],services:[],notifications:[]};
  let failStatus=false,losePost=false,nextId=77,posts=0;
  await page.route('**/api/ble/status',async route=>{if(failStatus){failStatus=false;return route.abort('failed');}await route.fulfill({json:bleState});});
  await page.route(/\/api\/ble\/(connect|forget|scan)$/, async route=>{posts++;if(losePost){losePost=false;return route.abort('failed');}await route.fulfill({status:202,json:{requestId:nextId}});});
  await page.locator('#bleDetails').evaluate(e=>{e.open=true;});
  await page.waitForFunction(()=>document.getElementById('bleMsg').textContent.includes('投食通道已建立'));
  failStatus=true;await page.evaluate(()=>refreshBle());assert.match(await page.locator('#bleState').textContent(),/不代表已断开/);
  await page.evaluate(()=>refreshBle());assert.ok(!(await page.locator('#bleState').textContent()).includes('暂不可用'));
  bleState.completedRequestId=77;bleState.requestError='busy';await page.evaluate(()=>bleAction('/api/ble/connect',{generation:1,index:0}));
  assert.match(await page.locator('#bleMsg').textContent(),/无需重复连接.*喂食器已连接/);
  losePost=true;const beforeLost=posts;await page.evaluate(()=>bleAction('/api/ble/connect',{generation:1,index:0}));
  assert.equal(posts,beforeLost+1);assert.match(await page.locator('#bleMsg').textContent(),/请求未确认.*喂食器已连接/);
  nextId=78;Object.assign(bleState,{state:'idle',connected:false,feederReady:false,completedRequestId:78,requestError:'connect_failed'});
  await page.evaluate(()=>bleAction('/api/ble/connect',{generation:1,index:0}));assert.match(await page.locator('#bleMsg').textContent(),/连接未建立/);
  nextId=79;Object.assign(bleState,{state:'connecting',activeRequestId:79});const beforeDouble=posts;
  await page.evaluate(()=>Promise.all([bleAction('/api/ble/connect',{generation:1,index:0}),bleAction('/api/ble/connect',{generation:1,index:0})]));
  assert.equal(posts,beforeDouble+1);assert.match(await page.locator('#bleMsg').textContent(),/等待连接结果/);
  Object.assign(bleState,{state:'connected',connected:true,feederReady:true,completedRequestId:79,activeRequestId:0,requestError:'none'});
  await page.evaluate(()=>refreshBle());assert.match(await page.locator('#bleMsg').textContent(),/连接完成.*喂食器已连接/);
  Object.assign(bleState,{remembered:true,autoPaused:false,peerSaveFailed:false});await page.evaluate(()=>refreshBle());
  assert.match(await page.locator('#bleState').textContent(),/优先直连上次喂食器/);
  bleState.peerSaveFailed=true;await page.evaluate(()=>refreshBle());assert.match(await page.locator('#bleState').textContent(),/保存失败/);bleState.peerSaveFailed=false;
  nextId=80;Object.assign(bleState,{state:'idle',connected:false,feederReady:false,remembered:false,autoPaused:true,completedRequestId:80});
  const beforeForget=posts;await page.evaluate(()=>bleAction('/api/ble/forget'));assert.equal(posts,beforeForget+1);
  assert.match(await page.locator('#bleState').textContent(),/已暂停/);assert.equal(await page.locator('#bleForget').isDisabled(),true);
  nextId=81;Object.assign(bleState,{autoPaused:false,completedRequestId:81});await page.evaluate(()=>bleAction('/api/ble/scan'));
  assert.match(await page.locator('#bleState').textContent(),/首次扫描并记住/);
  await page.locator('#bleDetails').scrollIntoViewIfNeeded();await page.screenshot({path:path.join(notes,'ble-management.png')});
  await page.evaluate(()=>scrollTo(0,0));await page.screenshot({path:path.join(notes,'dashboard-desktop.png')});
  const mobile=await context.newPage();await mobile.setViewportSize({width:390,height:844});
  mobile.on('pageerror',e=>errors.push(e.message));await mobile.goto(base);await mobile.waitForFunction(()=>!document.getElementById('saveSettings').disabled);
  assert.ok(await mobile.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
  await mobile.locator('#clockScale').scrollIntoViewIfNeeded();await mobile.screenshot({path:path.join(notes,'dashboard-mobile.png')});
  await mobile.goto(base+'/provision');await mobile.waitForFunction(()=>!document.getElementById('success').classList.contains('hidden'));
  assert.equal(await mobile.locator('#ipText').textContent(),'192.168.1.88');
  assert.ok(await mobile.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
  await mobile.screenshot({path:path.join(notes,'provision-mobile.png'),fullPage:true});
  await mobile.locator('#finishProvision').click();await mobile.waitForFunction(()=>document.getElementById('apHint').textContent.includes('3 秒'));
  assert.deepEqual(errors,[]);assert.deepEqual(external,[]);
  console.log('PASS real Edge browser: nine clock sizes, eight time/seconds/Wi-Fi combinations, reload persistence, mobile width and IP confirmation');
  console.log('PASS real Edge BLE UI: busy link stays connected, stale warning recovery, lost POST not replayed, true failure and duplicate-click guard');
  console.log('SIMULATED API ONLY: no device, no serial access');
 }finally{await browser.close();}
})().catch(e=>{console.error(e);process.exitCode=1;});
