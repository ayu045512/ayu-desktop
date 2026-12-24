import test from 'node:test';
import assert from 'node:assert/strict';
import {initialState,reduce} from '../state.js';
import {modules,widgets} from '../catalog.js';
import {catalog,search} from '../pages.js';
import {usageGuideMarkup} from '../usage-guide.js';
import {createBrowserHarness} from './component-settings-browser.mjs';
import {fileURLToPath} from 'node:url';
import path from 'node:path';

const visible=items=>items.filter(x=>!x.hidden).map(x=>x.id);
const enhancements=visible(modules), desktop=visible(widgets);
const settingsIds=html=>[...html.matchAll(/data-component-settings="([^"]+)"/g)].map(x=>x[1]);

test('both catalogs and search contain one settings entry per visible component',()=>{
  const state=initialState();
  assert.deepEqual(enhancements,['taskbar','icons','dock','dynamicIsland']);
  assert.equal(desktop.length,12);
  for(const [isWidgets,expected] of [[true,desktop],[false,enhancements]]){
    const html=catalog(state,isWidgets);
    assert.deepEqual(settingsIds(html),expected);
    assert.match(html,/data-catalog-tab="widgets"/);
    assert.match(html,/data-catalog-tab="desktopBeauty"/);
    assert.doesNotMatch(html,/class="list-back"/);
    assert.match(html,/data-qy-open/);
  }
  assert.deepEqual(settingsIds(search({...state,query:''})),[...enhancements,...desktop]);
  let current=reduce(state,{type:'catalog-tab',view:'widgets'});
  for(let i=0;i<20;i++)current=reduce(current,{type:'catalog-tab',view:i%2?'widgets':'desktopBeauty'});
  assert.deepEqual(current.history,[]);
  current=reduce(current,{type:'navigate',view:'clock'});
  current=reduce(current,{type:'back'});
  assert.equal(current.view,'widgets');
  assert.deepEqual(current.history,[]);
  for(const language of ['zh-CN','zh-TW','en']){
    const guide=usageGuideMarkup(language);
    assert.equal((guide.match(/<details /g)||[]).length,6);
    assert.match(guide,/\.ayu-history/);
    assert.doesNotMatch(guide,/<button|<script|https?:/);
  }
});

test('actual manager: tabs, all settings links, return, independent switch and advanced dialog',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:120000,
},async()=>{
  const output=fileURLToPath(new URL('../../../build-artifacts/hf13/catalog-settings-18/',import.meta.url));
  const h=await createBrowserHarness(output);
  try{
    for(const [width,height] of [[1347,697],[960,540],[680,864]]){
      const ctx=await h.browser.newContext({viewport:{width,height},reducedMotion:width===680?'reduce':'no-preference'});
      try{
        const page=await ctx.newPage();
        page.setDefaultTimeout(5000);
        const errors=[];page.on('pageerror',e=>errors.push(e.message));
        await page.addInitScript(()=>{window.commands=[];window.chrome={webview:{postMessage(command){window.commands.push(command)},addEventListener(){},removeEventListener(){}}}});
        await page.goto(h.origin);
        await page.locator('.CardSettings').first().waitFor();
        for(const [tab,expected] of [['desktopBeauty',enhancements],['widgets',desktop]]){
          await page.locator('[data-catalog-tab="'+tab+'"]').click();
          assert.equal(await page.locator('[data-catalog-tab="'+tab+'"]').getAttribute('aria-pressed'),'true');
          assert.equal(await page.locator('.list-back').count(),0);
          assert.deepEqual(await page.locator('.CardSettings').evaluateAll(xs=>xs.map(x=>x.dataset.componentSettings)),expected);
          assert.equal(await page.locator('.Card .Toggle').count(),expected.length);
          const layout=await page.locator('.CardSettings').evaluateAll(xs=>xs.every(el=>{
            const r=el.getBoundingClientRect(),card=el.closest('.Card').getBoundingClientRect(),sw=el.closest('.Card').querySelector('.Toggle').getBoundingClientRect();
            return r.width>30&&r.height>=24&&r.left>=card.left&&r.right<sw.left&&r.bottom<=card.bottom&&Math.abs(r.bottom-sw.bottom)<2;
          }));
          assert.equal(layout,true,'footer fits cards and does not overlap switches');
          await page.screenshot({path:path.join(output,tab+'-'+width+'.png')});
          for(const scope of expected){
            const before=await page.evaluate(()=>window.commands.filter(x=>typeof x==='string'&&x.includes('|enabled|')).length);
            const el=page.locator('[data-component-settings="'+scope+'"]');
            assert.equal(await el.isEnabled(),true);
            await el.click();
            const dest=scope==='music'?'music-desktop':scope;
            await page.locator('[data-settings-scope="'+dest+'"]').waitFor();
            if(['todayTodo','dynamicIsland'].includes(scope))assert.equal(await page.locator('[data-tab="settings"]').getAttribute('aria-selected'),'true');
            assert.equal(await page.evaluate(()=>window.commands.filter(x=>typeof x==='string'&&x.includes('|enabled|')).length),before,'settings never toggles a component');
            await page.locator('[data-action="back"]').first().click();
            assert.equal(await page.locator('[data-catalog-tab="'+tab+'"]').getAttribute('aria-pressed'),'true');
          }
        }
        await page.locator('[data-qy-open]').click();
        assert.equal(await page.locator('#qy-settings').evaluate(x=>x.open),true);
        await page.locator('#qy-settings [data-qy-close]').first().click();
        await page.locator('[data-catalog-tab="desktopBeauty"]').click();
        assert.equal(await page.locator('[data-catalog-tab="desktopBeauty"]').getAttribute('aria-pressed'),'true');
        await page.locator('[data-catalog-tab="widgets"]').click();
        const toggle=page.locator('.Card:has([data-component-settings="clock"]) .Toggle button');
        await toggle.click();
        assert.equal(await page.evaluate(()=>window.commands.some(x=>typeof x==='string'&&x.startsWith('v1|clock|enabled|'))),true);
        await page.locator('[data-titlebar-settings]').click();
        const order=await page.locator('[data-settings-section]').evaluateAll(xs=>xs.filter(x=>x.tagName==='BUTTON').map(x=>x.dataset.settingsSection));
        assert.equal(order.indexOf('guide'),order.indexOf('support')+1);
        assert.equal(order.indexOf('about'),order.indexOf('guide')+1);
        await page.locator('button[data-settings-section="guide"]').click();
        const guide=page.locator('[data-settings-panel="guide"]');
        await guide.waitFor();
        assert.equal(await guide.locator('details').count(),6);
        await guide.locator('details').nth(2).locator('summary').click();
        assert.equal(await guide.locator('details').nth(2).evaluate(x=>x.open),true);
        assert.equal(await guide.evaluate(x=>x.scrollWidth<=x.clientWidth+1),true);
        await page.screenshot({path:path.join(output,'guide-'+width+'.png')});
        await page.locator('button[data-settings-section="support"]').click();
        await page.locator('[data-settings-panel="support"]').waitFor();
        await page.locator('button[data-settings-section="guide"]').click();
        assert.equal(await guide.locator('details').nth(2).evaluate(x=>x.open),true);
        assert.deepEqual(errors,[]);
        h.report.viewports.push({width,height,passed:true,componentLinks:expectedCount()});
      }finally{await ctx.close();}
    }
  }finally{await h.close();}
});
function expectedCount(){return enhancements.length+desktop.length;}
