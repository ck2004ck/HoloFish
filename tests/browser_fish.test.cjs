// Real browser + localhost simulated API only. Never opens serial/device APIs.
const assert=require('node:assert/strict'),path=require('node:path'),fs=require('node:fs');
const {chromium}=require(process.env.HOLOFISH_PLAYWRIGHT||'playwright');
const base=process.env.HF_PREVIEW_URL||'http://127.0.0.1:18764',notes=process.env.HF_NOTES_DIR||'docs/net-fish';
assert.ok(['127.0.0.1','localhost'].includes(new URL(base).hostname));fs.mkdirSync(notes,{recursive:true});
(async()=>{
 const browser=await chromium.launch({channel:'msedge',headless:true});
 try{
  const page=await browser.newPage({viewport:{width:1280,height:900}}),errors=[];let confirm=true,posts=0;
  page.on('pageerror',e=>errors.push(e.message));page.on('dialog',d=>confirm?d.accept():d.dismiss());page.on('request',r=>{if(r.url().endsWith('/api/fish/change')&&r.method()==='POST')posts++;});
  await page.goto(base);await page.waitForFunction(()=>settingsLoaded&&latestFish);
  assert.ok(await page.locator('#settingsForm #fishDetails #fish').count());await page.locator('#fishDetails summary').click();
  const initial=await page.evaluate(()=>latestFish.fish.map(f=>({meals:f.meals,body:f.body,fin:f.fin})));
  confirm=false;await page.locator('.fishDelete').nth(1).click();assert.equal(posts,0);confirm=true;
  await page.locator('.fishDelete').nth(1).click();await page.waitForFunction(()=>!fishJob&&latestFish.fish.length===2);
  assert.deepEqual(await page.evaluate(()=>latestFish.fish.map(f=>({meals:f.meals,body:f.body,fin:f.fin}))),[initial[0],initial[2]]);
  assert.match(await page.locator('#fishMsg').textContent(),/已保存/);
  await page.locator('#fishAdd').scrollIntoViewIfNeeded();await page.screenshot({path:path.join(notes,'fish-management-desktop.png')});
  // Actual POST executes but its HTTP response is lost: read-only recovery, no replay.
  await page.route('**/api/fish/change',async route=>{await route.fetch();await route.abort('failed');},{times:1});const beforeLost=posts;
  await page.evaluate(async()=>{await fishChange('add',0,latestFish.revision);await refresh();});await page.waitForFunction(()=>!fishJob);
  assert.equal(posts,beforeLost+1);assert.equal(await page.evaluate(()=>latestFish.fish.length),3);
  const beforeDouble=posts;await page.evaluate(async()=>{await Promise.all([fishChange('add',0,latestFish.revision),fishChange('add',0,latestFish.revision)]);await refresh();});
  assert.equal(posts,beforeDouble+1);assert.equal(await page.evaluate(()=>latestFish.fish.length),4);
  // Capacity and zero-fish behaviour, followed by a page reload (same mock server).
  await page.evaluate(async()=>{while(latestFish.fish.length<17){await fishChange('add',0,latestFish.revision);await refresh();}});
  assert.equal(await page.locator('.fishDelete').count(),17);assert.equal(await page.locator('#fishAdd').isDisabled(),true);
  await page.evaluate(async()=>{while(latestFish.fish.length){await fishChange('delete',0,latestFish.revision);await refresh();}});
  assert.match(await page.locator('#fish').textContent(),/没有生物/);await page.reload();await page.waitForFunction(()=>settingsLoaded&&latestFish?.fish.length===0);
  assert.equal(await page.locator('#colorSettings').count(),0);await page.locator('#fishDetails summary').click();await page.locator('#fishAdd').click();await page.waitForFunction(()=>!fishJob&&latestFish.fish.length===1);
  assert.equal(await page.evaluate(()=>latestFish.fish[0].meals),0);
  assert.match(await page.locator('#fishAdd').textContent(),/随机配色/);
  const colour=await page.evaluate(()=>({body:latestFish.fish[0].body,fin:latestFish.fish[0].fin}));
  await page.locator('#showWifi').setChecked(!(await page.locator('#showWifi').isChecked()));await page.locator('#saveSettings').click();
  await page.waitForFunction(()=>document.getElementById('settingsMsg').textContent.includes('无需重启'));
  await page.reload();await page.waitForFunction(()=>settingsLoaded&&latestFish?.fish.length===1);
  assert.deepEqual(await page.evaluate(()=>({body:latestFish.fish[0].body,fin:latestFish.fish[0].fin})),colour);
  await page.locator('#fishDetails summary').click();
  // Unrelated dirty settings remain protected; colour editing has no controls.
  await page.locator('#showTime').setChecked(!(await page.locator('#showTime').isChecked()));assert.equal(await page.locator('#fishAdd').isDisabled(),true);
  await page.locator('#reloadSettings').click();assert.equal(await page.locator('#fishAdd').isDisabled(),false);
  await page.setViewportSize({width:390,height:844});await page.locator('#fishAdd').scrollIntoViewIfNeeded();assert.ok(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
  await page.screenshot({path:path.join(notes,'fish-management-mobile.png')});assert.deepEqual(errors,[]);
  console.log('PASS real Edge fish UI: inside settings, cancel deletion, preserve survivor meals/colour, add/delete 0..17, reload empty, fresh fry, dirty-settings lock, lost POST no replay, duplicate-click guard, mobile width');
  console.log('SIMULATED API only: reload checks mock-server state, not hardware NVS. Production persistence codec is tested separately.');
 }finally{await browser.close();}
})().catch(e=>{console.error(e);process.exitCode=1;});
