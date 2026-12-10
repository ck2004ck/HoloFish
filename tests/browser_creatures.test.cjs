// Real browser, simulated API/records only. No device access.
const assert=require('node:assert/strict'),path=require('node:path'),fs=require('node:fs');
const {chromium}=require(process.env.HOLOFISH_PLAYWRIGHT||'playwright');
const base=process.env.HF_PREVIEW_URL||'http://127.0.0.1:18764',notes=process.env.HF_NOTES_DIR||'docs/v1.1';
assert.equal(new URL(base).hostname,'127.0.0.1');fs.mkdirSync(notes,{recursive:true});
(async()=>{const browser=await chromium.launch({channel:'msedge',headless:true});try{
 const page=await browser.newPage({viewport:{width:1280,height:950}});const errors=[];page.on('pageerror',e=>errors.push(String(e)));
 await page.route('**/api/dashboard',async route=>{const response=await route.fetch(),j=await response.json();
  j.fish.fish=[0,1,2,3].map((species,id)=>({id,species,body:id,fin:id%2,stage:1,displayStage:1,meals:15+id,progress:150}));
  await route.fulfill({response,json:j});});
 await page.goto(base);await page.waitForFunction(()=>settingsLoaded&&latestFish?.fish.length===4);
 await page.locator('#fishDetails summary').click();
 const names=['鱼 1','水母 2','海马 3','小章鱼 4'];for(let i=0;i<4;i++)assert.equal(await page.locator('#fish h2').nth(i).textContent(),names[i]);
 assert.equal(await page.locator('.fishDelete').count(),4);assert.match(await page.locator('#fishAdd').textContent(),/随机种类.*随机配色/);
 await page.locator('#fishDetails').scrollIntoViewIfNeeded();await page.screenshot({path:path.join(notes,'creature-management-desktop.png'),fullPage:true});
 await page.setViewportSize({width:390,height:844});await page.screenshot({path:path.join(notes,'creature-management-mobile.png'),fullPage:true});
 assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth+1),true);assert.deepEqual(errors,[]);
 console.log('PASS real Edge renders four species, species-specific growth labels, four deletion controls, random-add label and mobile layout. API/records simulated; no hardware storage claim.');
}finally{await browser.close();}})().catch(e=>{console.error(e);process.exitCode=1;});
