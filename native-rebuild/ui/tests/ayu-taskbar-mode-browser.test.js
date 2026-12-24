import test from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import {createBrowserHarness} from './component-settings-browser.mjs';

test('Ayu smart, native-only and hidden taskbar modes render and retire legacy compact',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:45000
},async()=>{
  const harness=await createBrowserHarness(path.resolve(process.env.LUME_TASKBAR_MODE_TEST_OUTPUT||'../build-artifacts/taskbar-mode-browser'));
  try {
    const page=await harness.browser.newPage({viewport:{width:1366,height:850}});
    await page.addInitScript(()=>{
      const listeners=new Set();
      const emit=data=>listeners.forEach(listener=>listener({data}));
      let mode=1;
      window.modeFixture={commands:[],emitLegacy(value){emit({version:1,type:'taskbar-state',qy:{nativeTaskbarMode:value}})},emitRetired(){emit({version:1,type:'taskbar-state',qy:{maximizedTaskbarMode:0,nativeTaskbarMode:false}})}};
      const emitMode=()=>emit({version:1,type:'taskbar-state',qy:{maximizedTaskbarMode:mode,nativeTaskbarMode:mode===1||mode===3}});
      const dock={version:1,type:'dock-state',enabled:true,running:true,material:'liquid-glass',
        reflection:false,systemTray:false,iconScale:100,position:50,positionMode:'center',positionOffset:0,bottomOffset:0,iconSpacing:10,pinned:11,added:0,
        launchpadScale:100,launchpadIconScale:100,materialStatus:'native-ready',loadStatus:'loaded',error:'',result:'snapshot',saved:false};
      window.chrome={webview:{addEventListener:(_,listener)=>listeners.add(listener),removeEventListener:(_,listener)=>listeners.delete(listener),
        postMessage(command){
          if(command==='v1|ready')queueMicrotask(()=>{
            emit({...dock});emit({version:1,type:'navigate',page:'dock'});emitMode();
          });
          if(command?.type==='qy-command'&&command.action==='read')queueMicrotask(emitMode);
          if(command?.type==='qy-command'&&command.action==='taskbar-mode'){
            window.modeFixture.commands.push(command.mode);mode=command.mode;queueMicrotask(emitMode);
          }
        }}};
    });
    await page.goto(harness.origin);
    const control=page.locator('#ayu-taskbar-mode');
    await control.waitFor({state:'attached'});
    assert.deepEqual(await control.locator('option').evaluateAll(els=>els.map(el=>el.value)),['native','windows','none']);
    assert.equal(await page.locator('#ayu-taskbar-mode-help p').count(),3);
    for (const explanation of await page.locator('#ayu-taskbar-mode-help p').all()) assert.equal(await explanation.isVisible(),true);
    for(const [value,n] of [['none',2],['windows',3],['native',1]]){
      await control.selectOption(value,{force:true});
      await page.waitForFunction(([value,n])=>document.documentElement.dataset.ayuTaskbarMode===value&&window.modeFixture.commands.at(-1)===n,[value,n]);
      assert.equal(await control.inputValue(),value);
    }
    assert.deepEqual(await page.evaluate(()=>window.modeFixture.commands),[2,3,1]);
    await page.evaluate(()=>window.modeFixture.emitLegacy(false));
    assert.equal(await control.inputValue(),'native');
    await page.evaluate(()=>window.modeFixture.emitRetired());
    assert.equal(await control.inputValue(),'native');
    await page.evaluate(()=>window.modeFixture.emitLegacy(true));
    assert.equal(await control.inputValue(),'native');
    await page.close();
  } finally {await harness.close();}
});
