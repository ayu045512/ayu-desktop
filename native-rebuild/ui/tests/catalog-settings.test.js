import test from 'node:test';
import assert from 'node:assert/strict';
import {initialState,reduce} from '../state.js';
import {modules,widgets} from '../catalog.js';
import {canvasIds} from '../canvas-components.js';
import {validHostMessage} from '../bridge.js';
import {catalog,search} from '../pages.js';
import {usageGuideMarkup} from '../usage-guide.js';
import {createBrowserHarness} from './component-settings-browser.mjs';
import {fileURLToPath} from 'node:url';
import path from 'node:path';

const visible=items=>items.filter(x=>!x.hidden).map(x=>x.id);
const enhancements=visible(modules), desktop=visible(widgets);
const settingsIds=html=>[...html.matchAll(/data-component-settings="([^"]+)"/g)].map(x=>x[1]);

const systemChoices=['recycle','bluetooth','wifi','volume','battery','brightness','network','settings','mute','airplane','ethernet','display','storage','datetime','vpn','hotspot','apps','accessibility','notifications','updates','power','taskmanager','devicemanager','clipboard'];
const systemChoiceLabels=['回收站','蓝牙','Wi-Fi','音量','电池','亮度','网络','设置','静音状态','飞行模式','有线网络','显示分辨率','系统盘空间','日期时间','VPN','移动热点','应用管理','辅助功能','通知','Windows 更新','电源和节能','任务管理器','设备管理器','剪贴板'];
const sizes={canvasRing:[240,1000,240,1000],canvasSystem:[140,1400,120,700],canvasSteam:[300,1600,220,1100],canvasGameCover:[140,1600,160,1100],canvasContainer:[120,1200,112,1000]};
const sampleDetails={
  canvasRing:{items:Array.from({length:8},(_,index)=>({index,name:index===0?'Existing App':'',path:index===0?'C:\\Fixtures\\Existing.exe':'',empty:index!==0}))},
  canvasSystem:{count:3,slots:['recycle','bluetooth','wifi'],choices:systemChoices.map((id,index)=>({id,label:systemChoiceLabels[index]}))},
  canvasSteam:{folders:['D:\\Steam','E:\\SteamLibrary'],folder:'D:\\Steam',games:[{id:'123',name:'Fixture Game A',hidden:false,hasCover:false,customCover:'',customCoverReady:false,coverSource:''},{id:'456',name:'Fixture Game B',hidden:true,hasCover:true,customCover:'',customCoverReady:false,coverSource:'steam'}],visibleCount:1,hiddenCount:1,detected:true,loading:false,error:'',automatic:false},
  canvasGameCover:{folders:['D:\\Steam'],folder:'D:\\Steam',games:[{id:'123',name:'游戏 A',hasCover:true,alias:''},{id:'456',name:'游戏 B',hasCover:true,alias:''}],selectedId:'123',programPath:'',selectedAlias:'',selectedTitle:'游戏 A',selectedAvailable:true,coverReady:true,coverLoading:false,detected:true,loading:false,error:'',automatic:false,customCover:'',customCoverReady:false,coverSource:'steam'},
  canvasContainer:{name:'Fixture Box',folder:'D:\\Mapped',layout:'grid',items:[{index:0,name:'Mapped File',path:'D:\\Mapped\\item.txt',mapped:true},{index:1,name:'Local File',path:'C:\\Fixtures\\keep.txt',mapped:false}]},
};
function canvasFixture(){
  const coverInstances={instance:0,instances:[{slot:0,enabled:false,running:false,material:'liquid-glass',width:140,height:160,error:''}]};
  const details=Object.fromEntries(canvasIds.map(id=>{
    const [minWidth,maxWidth,minHeight,maxHeight]=sizes[id];
    return [id,{version:1,type:'canvas-settings-state',id,ok:true,settings:structuredClone(sampleDetails[id]),geometry:{x:10,y:20,width:minWidth,height:minHeight},limits:{minWidth,maxWidth,minHeight,maxHeight},...(id==='canvasGameCover'?structuredClone(coverInstances):{})}];
  }));
  const state={version:1,type:'canvas-state',items:canvasIds.map(id=>({id,enabled:false,running:false,material:'liquid-glass',width:sizes[id][0],height:sizes[id][2],error:'',...(id==='canvasGameCover'?structuredClone(coverInstances):{})}))};
  for(const message of [state,...Object.values(details)])assert.equal(validHostMessage(message),true);
  return {state,details};
}
// Only simulated local fixture records; button clicks never invoke the native
// OS, Steam, external network or user folders in this browser test.
function installCanvasFixture({state,details}){
  window.commands=[];
  const listeners=new Set();
  const emit=message=>{for(const listener of listeners)listener({data:structuredClone(message)});};
  const post=message=>{const copy=structuredClone(message);queueMicrotask(()=>emit(copy));};
  window.emitHost=emit;
  const coverData=new Map([[0,structuredClone(details.canvasGameCover.settings)]]);
  const syncCover=()=>{
    const detail=details.canvasGameCover,item=state.items.find(v=>v.id==='canvasGameCover');
    const row=detail.instances.find(v=>v.slot===detail.instance)||{enabled:false,running:false,material:'liquid-glass',width:320,height:380,error:''};Object.assign(item,row,{instance:detail.instance,instances:structuredClone(detail.instances)});delete item.slot;
    post(state);post(detail);
  };
  const swap=(items,from,to)=>{[items[from],items[to]]=[items[to],items[from]];};
  const move=(items,from,to)=>{items.splice(to,0,items.splice(from,1)[0]);};
  const reindex=items=>items.forEach((item,index)=>item.index=index);
  window.chrome={webview:{
    postMessage(command){
      window.commands.push(structuredClone(command));
      if(typeof command==='string'){
        const [,id,action,value]=command.split('|');
        if(!details[id])return;
        const item=state.items.find(v=>v.id===id);
        if(action==='configure')post({version:1,type:'navigate',page:id});
        else if(action==='enabled'){item.enabled=value==='true';item.running=item.enabled;if(id==='canvasGameCover'){Object.assign(details[id].instances.find(v=>v.slot===details[id].instance),{enabled:item.enabled,running:item.running});syncCover();}else post(state);}
        else if(action==='material'){item.material=value;if(id==='canvasGameCover'){details[id].instances.find(v=>v.slot===details[id].instance).material=value;syncCover();}else post(state);}
        return;
      }
      if(command?.scope==='glass-settings'&&command.action==='variant'){
        const item=state.items.find(v=>v.id===command.component);
        if(item){item.material=command.blurGlass?'blur-glass':'frosted-glass';post(state);}
        return;
      }
      if(command?.scope!=='canvas-settings'||!details[command.id])return;
      const {id,action,fields}=command,detail=details[id],s=detail.settings;
      if(action==='geometry')detail.geometry={...fields};
      else if(id==='canvasRing'){
        if(action==='pick')s.items[fields.index]={index:fields.index,name:'Picked App',path:'C:\\Fixtures\\picked.exe',empty:false};
        if(action==='remove')s.items[fields.index]={index:fields.index,name:'',path:'',empty:true};
        if(action==='move'){move(s.items,fields.from,fields.to);reindex(s.items);}
      }else if(id==='canvasSystem'){
        if(action==='select')s.slots[fields.slot]=fields.id;
        if(action==='setCount')s.count=fields.count;
        if(action==='swap')swap(s.slots,fields.from,fields.to);
        if(action==='reset')s.slots=['recycle','bluetooth','wifi'];
      }else if(id==='canvasSteam'){
        if(action==='importFolder'){
          s.games=s.games.map(g=>({...g,programPath:g.programPath||'',alias:g.alias||''}));
          s.games.push({id:'local-1',name:'Imported Local Game',hidden:false,hasCover:true,customCover:'',customCoverReady:false,coverSource:'installed',programPath:'D:\\Games\\Imported.exe',alias:''});
          s.importAdded=1;s.importSkipped=1;
        }
        if(action==='removeProgram')s.games=s.games.filter(g=>g.id!==fields.id);
        if(action==='setAlias'){const g=s.games.find(g=>g.id===fields.id);g.alias=fields.value;g.name=fields.value||'Imported Local Game';}
        if(action==='addFolder'||action==='chooseFolder'){if(!s.folders.includes('F:\\MoreSteam'))s.folders.push('F:\\MoreSteam');s.automatic=false;}
        if(action==='removeFolder')s.folders.splice(fields.index,1);
        if(action==='autoDetect'){s.folders=[];s.automatic=true;}
        if(action==='hide'||action==='restore')s.games.find(g=>g.id===fields.id).hidden=action==='hide';
        if(action==='pickCover'){const game=s.games.find(g=>g.id===fields.id);game.customCover='selected';game.customCoverReady=true;game.hasCover=true;game.coverSource='custom';}
        if(action==='resetCover'){const game=s.games.find(g=>g.id===fields.id);game.customCover='';game.customCoverReady=false;game.hasCover=game.id==='456';game.coverSource=game.hasCover?'steam':'';}
        if(action==='searchOnlineCover'){
          s.importAdded??=0;s.importSkipped??=0;const game=s.games.find(g=>g.id===fields.id);
          s.online={gameId:game.id,query:fields.query||game.name,mode:'idle',error:'',saved:false,candidates:fields.source==='gog'?Array.from({length:24},(_,i)=>({id:'gog-'+(100+i),name:'GOG fixture '+(i+1)})):[{id:'620',name:'Portal 2'}],source:fields.source||'all',orientation:fields.orientation||'portrait'};
        }
        if(action==='setOnlineOrientation'){s.online.orientation=fields.orientation;delete s.online.preview;s.online.candidates.forEach(c=>delete c.thumb);}
        if(action==='loadOnlineThumbs'){const c=s.online.candidates.find(c=>c.id===fields.ids[0]);if(c)c.thumb={state:'ready',image:'data:image/jpeg;base64,/9j/2Q=='};}
        if(action==='previewOnlineCover')s.online.preview={id:fields.candidate,image:'data:image/jpeg;base64,/9j/2Q==',orientation:fields.orientation};
        if(action==='downloadOnlineCover'){
          const game=s.games.find(g=>g.id===fields.id);game.customCover='selected';game.customCoverReady=true;game.hasCover=true;game.coverSource='online';s.online.saved=true;
        }
        if(action==='closeOnlineCover')delete s.online;
        if(action==='restoreAll')s.games.forEach(g=>g.hidden=false);
        if(action==='move')move(s.games,s.games.findIndex(g=>g.id===fields.from),s.games.findIndex(g=>g.id===fields.to));
        s.folder=s.folders[0]??'';s.visibleCount=s.games.filter(g=>!g.hidden).length;s.hiddenCount=s.games.length-s.visibleCount;
      }else if(id==='canvasGameCover'){
        const row=detail.instances.find(v=>v.slot===detail.instance);
        const emptyCard=()=>{const next={...structuredClone(s),selectedId:'',programPath:'',selectedAlias:'',selectedTitle:'',selectedAvailable:false,coverReady:false,customCover:'',customCoverReady:false,coverSource:''};delete next.online;return next;};
        if(action==='deleteInstance'){
          detail.instances=detail.instances.filter(v=>v.slot!==fields.slot);coverData.delete(fields.slot);
          if(detail.instance===fields.slot){detail.instance=detail.instances.find(v=>v.enabled)?.slot??detail.instances[0]?.slot??0;detail.settings=detail.instances.length?structuredClone(coverData.get(detail.instance)):emptyCard();}
          const nextRow=detail.instances.find(v=>v.slot===detail.instance);
          Object.assign(detail.geometry,{width:nextRow?.width??320,height:nextRow?.height??380});
        }else if(action==='createInstance'){
          if(row)coverData.set(detail.instance,structuredClone(s));
          const slot=Array.from({length:16},(_,i)=>i).find(i=>!detail.instances.some(v=>v.slot===i));
          detail.instances.push({slot,enabled:true,running:true,material:'liquid-glass',width:140,height:160,error:''});
          detail.instance=slot;detail.settings=emptyCard();
        }else if(action==='selectInstance'){
          coverData.set(detail.instance,structuredClone(s));detail.instance=fields.slot;detail.settings=structuredClone(coverData.get(fields.slot));
        }else if(action==='setInstanceEnabled'){row.enabled=fields.enabled;row.running=fields.enabled;}
        else if(action==='selectGame'){const game=s.games.find(g=>g.id===fields.id);Object.assign(s,{selectedId:game.id,programPath:'',selectedAlias:game.alias,selectedTitle:game.alias||game.name,selectedAvailable:true,coverReady:true,coverSource:'installed'});}
        else if(action==='importFolder')Object.assign(s,{folderCandidates:['Folder Game A','Folder Game B'],importSkipped:1});
        else if(action==='selectFolderGame'){const title=s.folderCandidates[fields.index];Object.assign(s,{selectedId:'local',programPath:'D:\\Games\\Folder.exe',selectedAlias:'',selectedTitle:title,selectedAvailable:true,coverReady:true,coverSource:'installed',folderCandidates:[]});}
        else if(action==='pickProgram')Object.assign(s,{selectedId:'local',programPath:'D:\\Games\\Fixture.exe',selectedAlias:'',selectedTitle:'Fixture',selectedAvailable:true,coverReady:true,coverSource:'installed',...(s.folderCandidates?{folderCandidates:[]}:{})});
        else if(action==='setAlias'){if(fields.id==='local'){s.selectedAlias=fields.value;s.selectedTitle=fields.value||'Fixture';}else{const game=s.games.find(g=>g.id===fields.id);game.alias=fields.value;s.selectedAlias=fields.value;s.selectedTitle=fields.value||game.name;}}
        else if(action==='setCoverSize'){
          const [width,height]=fields.orientation==='landscape'?[520,300]:[320,380];Object.assign(detail.geometry,{width,height});Object.assign(row,{width,height});
        }
        else if(action==='searchOnlineCover'){s.folderCandidates??=[];s.importSkipped??=0;s.online={gameId:s.selectedId,query:fields.query||s.selectedTitle,mode:'idle',error:'',saved:false,candidates:[{id:'gog-1640424747',name:'Fixture GOG'}],source:fields.source||'all',orientation:fields.orientation||'portrait'};}
        else if(action==='loadOnlineThumbs'){const c=s.online.candidates.find(c=>c.id===fields.ids[0]);if(c)c.thumb={state:'ready',image:'data:image/jpeg;base64,/9j/2Q=='};}
        else if(action==='previewOnlineCover'){s.online.preview={id:fields.candidate,image:'data:image/jpeg;base64,/9j/2Q==',orientation:fields.orientation};}
        else if(action==='downloadOnlineCover'){s.online.error='save-image';s.online.savedLocation='';s.online.fallback={candidate:fields.candidate,name:''};}
        else if(action==='saveOnlineDownloads'){s.online.error='';s.online.savedLocation='downloads';s.online.fallback.name='Ayu-FixtureOnline.jpg';}
        else if(action==='loadOnlineMoved'){s.customCover='D:\\\\FixtureOnline.jpg';s.customCoverReady=true;s.coverReady=true;s.coverSource='online';s.online.saved=true;s.online.savedLocation='game';delete s.online.fallback;delete s.online.preview;}
        else if(action==='closeOnlineCover')delete s.online;
        else if(action==='pickCover'){s.customCover='D:\\FixtureCover.png';s.customCoverReady=true;s.coverSource='custom';}
        else if(action==='resetCover'){s.customCover='';s.customCoverReady=false;s.coverSource=s.selectedId?'steam':'';}
        else if(action==='clearGame')Object.assign(s,{selectedId:'',programPath:'',selectedTitle:'',selectedAlias:'',selectedAvailable:false,coverReady:false,coverSource:''});
        syncCover();return;
      }else if(id==='canvasContainer'){
        if(action==='chooseFolder'){
          s.folder='D:\\MappedNext';s.items=s.items.filter(i=>!i.mapped);
          s.items.unshift({index:0,name:'New Mapped File',path:'D:\\MappedNext\\new.txt',mapped:true});
        }
        if(action==='addItem')s.items.push({index:s.items.length,name:fields.kind==='folder'?'Local Folder':'Added File',path:fields.kind==='folder'?'C:\\Fixtures\\directory':'C:\\Fixtures\\added.txt',mapped:false});
        if(action==='unlink'){s.folder='';s.items=s.items.filter(i=>!i.mapped);}
        if(action==='rename')s.name=fields.value;
        if(action==='setLayout')s.layout=fields.value;
        if(action==='remove')s.items.splice(fields.index,1);
        if(action==='move')move(s.items,fields.from,fields.to);
        reindex(s.items);
      }
      post(detail);
    },
    addEventListener(kind,listener){if(kind==='message')listeners.add(listener);},
    removeEventListener(kind,listener){if(kind==='message')listeners.delete(listener);}
  }};
}


test('both catalogs and search contain one settings entry per visible component',()=>{
  const state=initialState();
  assert.deepEqual(enhancements,['taskbar','icons','dock','dynamicIsland','globalMaterial']);
  assert.deepEqual(enhancements.filter(id=>id!=='globalMaterial'),['taskbar','icons','dock','dynamicIsland']);
  assert.equal(desktop.length,17);
  assert.deepEqual(desktop.filter(id=>!canvasIds.includes(id)),[
    'clock','calendar','weather','todayTodo','almanac','performance','music','spectrum','pomodoro','moments','countdown','organizer',
  ]);
  assert.deepEqual(desktop.filter(id=>canvasIds.includes(id)),canvasIds);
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
    assert.equal((guide.match(/<details /g)||[]).length,8);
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
        await page.addInitScript(installCanvasFixture,canvasFixture());
        await page.goto(h.origin);
        await page.locator('.CardSettings').first().waitFor();
        for(const [tab,expected] of [['desktopBeauty',enhancements],['widgets',desktop]]){
          await page.locator('[data-catalog-tab="'+tab+'"]').click();
          assert.equal(await page.locator('[data-catalog-tab="'+tab+'"]').getAttribute('aria-pressed'),'true');
          assert.equal(await page.locator('.list-back').count(),0);
          assert.deepEqual(await page.locator('.CardSettings').evaluateAll(xs=>xs.map(x=>x.dataset.componentSettings)),expected);
          assert.equal(await page.locator('.Card .Toggle').count(),expected.length-(tab==='desktopBeauty'?1:0));
          if(tab==='desktopBeauty')assert.equal(await page.locator('.Card:has([data-component-settings="globalMaterial"]) .Toggle').count(),0);
          else {
            assert.equal(await page.locator('.canvas-component-card .canvas-preview,.canvas-component-card .canvas-card-controls,.canvas-component-card select').count(),0);
            const cardsFit=await page.locator('.Card').evaluateAll(cards=>{
              const original=cards.find(c=>c.querySelector('[data-component-settings=clock]')).getBoundingClientRect();
              return cards.filter(c=>c.classList.contains('canvas-component-card')).every(c=>{
                const rect=c.getBoundingClientRect();
                const desc=c.querySelector('.Description').getBoundingClientRect(),toggle=c.querySelector('.Toggle').getBoundingClientRect();
                return Math.abs(rect.height-original.height)<2&&Math.abs(rect.width-original.width)<2&&desc.bottom<=toggle.top+2;
              });
            });
            assert.equal(cardsFit,true,'new cards match original component card size and do not overlap footer');
          }
          const layout=await page.locator('.CardSettings').evaluateAll(xs=>xs.every(el=>{
            const r=el.getBoundingClientRect(),card=el.closest('.Card').getBoundingClientRect(),switchEl=el.closest('.Card').querySelector('.Toggle');
            if(!switchEl)return el.dataset.componentSettings==='globalMaterial'&&r.width>30&&r.height>=24&&r.left>=card.left&&r.bottom<=card.bottom;
            const sw=switchEl.getBoundingClientRect();
            return r.width>30&&r.height>=24&&r.left>=card.left&&r.right<sw.left&&r.bottom<=card.bottom&&Math.abs(r.bottom-sw.bottom)<2;
          }));
          assert.equal(layout,true,'footer fits cards and does not overlap switches');
          await page.screenshot({path:path.join(output,tab+'-'+width+'.png')});
          for(const scope of expected){
            const before=await page.evaluate(()=>window.commands.filter(x=>typeof x==='string'&&x.includes('|enabled|')).length);
            const el=page.locator('[data-component-settings="'+scope+'"]');
            assert.equal(await el.isEnabled(),true);
            if(canvasIds.includes(scope)){
              // Both entries navigate to the same secondary settings page,
              // with native configure plus the checked snapshot protocol.
              const count=await page.evaluate(id=>window.commands.filter(x=>x==='v1|'+id+'|configure').length,scope);
              for(const entry of [el,page.locator('.Card [data-open="'+scope+'"]')]){
                await entry.click();
                await page.locator('[data-settings-scope="'+scope+'"]').waitFor();
                await page.locator('[data-canvas-op="geometry"]').waitFor();
                if(scope==='canvasSteam'){
                  assert.equal(await page.locator('#canvas-material-'+scope).count(),0);
                  assert.equal(await page.locator('[data-glass-shape] [data-glass-key="cornerRadius"]').count(),1);
                  assert.equal(await page.locator('[data-glass-groups]').count(),0);
                }else{
                  assert.equal(await page.locator('#canvas-material-'+scope).count(),1);
                  assert.deepEqual(await page.locator('[data-select-owner="canvas-material-'+scope+'"]').evaluateAll(xs=>xs.map(x=>x.dataset.selectValue)),['liquid-glass','frosted-glass','blur-glass','acrylic','none']);
                }
                assert.equal(await page.evaluate(()=>window.commands.filter(x=>typeof x==='string'&&x.includes('|enabled|')).length),before,'native settings never toggles a component');
                await page.locator('[data-action="back"]').first().click();
                assert.equal(await page.locator('[data-catalog-tab="'+tab+'"]').getAttribute('aria-pressed'),'true');
              }
              assert.equal(await page.evaluate(id=>window.commands.filter(x=>x==='v1|'+id+'|configure').length,scope),count+2);
              assert.equal(await page.evaluate(id=>window.commands.some(x=>x?.scope==='canvas-settings'&&x.id===id&&x.action==='snapshot'),scope),true);
              const sw=page.locator('.Card:has([data-component-settings="'+scope+'"]) .Toggle button');
              assert.equal(await sw.getAttribute('aria-checked'),'false');
              await sw.click();
              await page.locator('.Card:has([data-component-settings="'+scope+'"]) .Toggle button[aria-checked="true"]').waitFor();
              assert.equal(await page.evaluate(id=>window.commands.includes('v1|'+id+'|enabled|true'),scope),true);
              continue;
            }
            await el.click();
            const dest=scope==='music'?'music-desktop':scope;
            await page.locator('[data-settings-scope="'+dest+'"]').waitFor();
            if(scope==='globalMaterial'){
              assert.equal(await page.locator('[data-global-material-theme]').count(),1);
              assert.equal(await page.locator('[data-global-selection-outline]').count(),1);
            }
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
        assert.equal(await guide.locator('details').count(),8);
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


async function canvasOp(page,id,action,fields,control){
  const before=await page.evaluate(()=>window.commands.length);
  if(control)await control.click();
  const command=await page.evaluate(({before,id,action})=>window.commands.slice(before).find(m=>m?.scope==='canvas-settings'&&m.id===id&&m.action===action),{before,id,action});
  assert.deepEqual(command,{version:1,scope:'canvas-settings',id,action,fields});
}
const opButton=(page,id,action,attrs='')=>page.locator('button[data-canvas-id="'+id+'"][data-canvas-op="'+action+'"]'+attrs);
async function settingsChoice(page,id,value){
  const trigger=page.locator('#'+id);
  await trigger.click();
  const option=page.locator('[data-select-owner="'+id+'"][data-select-value="'+value+'"]');
  await option.click();
}
const systemSource=(page,slot)=>page.locator('select[data-canvas-system-slot="'+slot+'"]');
const systemTrigger=(page,slot)=>page.locator('[data-canvas-slot="'+slot+'"] [data-settings-choice-trigger]');
async function systemPopup(page,slot){
  const trigger=systemTrigger(page,slot);
  await trigger.click();
  const id=await trigger.getAttribute('aria-controls');
  const popup=page.locator('#'+id);
  await popup.waitFor();
  assert.deepEqual(await popup.locator('[role="option"]').evaluateAll(xs=>xs.map(x=>x.dataset.settingsChoiceValue)),systemChoices);
  const metrics=await popup.evaluate(el=>{
    const rect=el.getBoundingClientRect();
    return {body:el.parentElement===document.body,left:rect.left,right:rect.right,top:rect.top,bottom:rect.bottom,
      vw:innerWidth,vh:innerHeight,scrollable:el.scrollHeight>el.clientHeight+2};
  });
  assert(metrics.body&&metrics.left>=-1&&metrics.right<=metrics.vw+1&&metrics.top>=-1&&metrics.bottom<=metrics.vh+1&&metrics.scrollable,
    'system popup escapes all clipping ancestors and stays inside viewport: '+JSON.stringify(metrics));
  // Wheel is asynchronous in Chromium. Opposite-direction wheel events can
  // coalesce while parallel build/browser work starves the compositor. Keep
  // the pointer over the real popup and scroll in bounded, user-like steps;
  // still require the actual scroll boundary and hit-tested visible option.
  const wheelTo=async direction=>{
    for(let attempt=0;attempt<8;++attempt){
      await popup.hover();
      await page.mouse.wheel(0,direction*900);
      try{
        // The compositor may settle the portaled popup a frame after scrollTop
        // reaches the boundary. Wait for the same real hit-test assertion.
        await page.waitForFunction(({id,direction})=>{
          const el=document.getElementById(id);
          if(!el||!(direction<0?el.scrollTop<=2:el.scrollTop>=el.scrollHeight-el.clientHeight-2))return false;
          const target=el.querySelector(`[data-settings-choice-value="${direction<0?"recycle":"clipboard"}"]`);
          if(!target)return false;
          const rect=target.getBoundingClientRect();
          return target.contains(document.elementFromPoint(rect.left+rect.width/2,rect.top+rect.height/2));
        },{id,direction},{timeout:500});
        return;
      }catch(error){
        if(error.name!=='TimeoutError'||!(await popup.isVisible()))throw error;
      }
    }
    assert.fail('real pointer wheel did not reach popup '+(direction<0?'top':'bottom'));
  };
  await wheelTo(-1);
  const hit=option=>option.evaluate(el=>{
    const r=el.getBoundingClientRect(),at=document.elementFromPoint(r.left+r.width/2,r.top+r.height/2);
    return el.contains(at);
  });
  assert.equal(await hit(popup.locator('[data-settings-choice-value="recycle"]')),true,'wheel reaches actual first option');
  await wheelTo(1);
  assert.equal(await hit(popup.locator('[data-settings-choice-value="clipboard"]')),true,'wheel reaches actual last option');
  return popup;
}
async function waitSystemValue(page,slot,value){
  await page.waitForFunction(({slot,value})=>document.querySelector('select[data-canvas-system-slot="'+slot+'"]')?.value===value,{slot,value});
}
async function verifySystemSource(page,slot,value){
  assert.deepEqual(await systemSource(page,slot).locator('option').evaluateAll(xs=>xs.map(x=>x.value)),systemChoices);
  if(value!==undefined)assert.equal(await systemSource(page,slot).inputValue(),value);
}

async function openCanvas(page,id){
  await page.locator('[data-component-settings="'+id+'"]').click();
  await page.locator('[data-settings-scope="'+id+'"]').waitFor();
  await page.locator('[data-canvas-op="geometry"]').waitFor();
}
async function closeCanvas(page){
  await page.locator('[data-action="back"]').first().click();
  assert.equal(await page.locator('[data-catalog-tab="widgets"]').getAttribute('aria-pressed'),'true');
}
async function geometry(page,id){
  const vals={x:-123,y:234,width:sizes[id][0]+12,height:sizes[id][2]+14};
  for(const [key,value] of Object.entries(vals))await page.locator('[data-canvas-geometry="'+key+'"]').fill(String(value));
  await canvasOp(page,id,'geometry',vals,opButton(page,id,'geometry'));
  for(const [key,value] of Object.entries(vals))assert.equal(await page.locator('[data-canvas-geometry="'+key+'"]').inputValue(),String(value));
}
test('actual manager: canvas secondary feature settings, material controls and retained scroll',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:240000,
},async()=>{
  const output=fileURLToPath(new URL('../../../build-artifacts/hf13/canvas-secondary-settings/',import.meta.url));
  const h=await createBrowserHarness(output);
  try{
    for(const [width,height] of [[1347,697],[960,540],[680,864]]){
      const ctx=await h.browser.newContext({viewport:{width,height},reducedMotion:'reduce'});
      try{
        const page=await ctx.newPage(),errors=[];
        page.setDefaultTimeout(5000);page.on('pageerror',e=>errors.push(e.message));
        await page.addInitScript(installCanvasFixture,canvasFixture());
        await page.goto(h.origin);
        await page.locator('[data-catalog-tab="widgets"]').click();

        // Ring: real visible row controls, mock-native response updates DOM.
        await openCanvas(page,'canvasRing');
        assert.equal(await page.locator('[data-canvas-drag]').count(),8);
        await canvasOp(page,'canvasRing','pick',{index:2},opButton(page,'canvasRing','pick','[data-index="2"]'));
        assert.equal(await page.locator('[data-canvas-drag="2"] .canvas-list-text strong').textContent(),'Picked App');
        await canvasOp(page,'canvasRing','move',{from:2,to:1},opButton(page,'canvasRing','move','[data-from="2"][data-to="1"]'));
        assert.equal(await page.locator('[data-canvas-drag="1"] .canvas-list-text strong').textContent(),'Picked App');
        await canvasOp(page,'canvasRing','remove',{index:1},opButton(page,'canvasRing','remove','[data-index="1"]'));
        assert.equal(await page.locator('[data-canvas-drag="1"] .canvas-list-text strong').textContent()==='Picked App',false);
        await geometry(page,'canvasRing');

        // All 5 materials are selected using the actual secondary-page chooser.
        for(const value of ['frosted-glass','blur-glass','acrylic','none','liquid-glass']){
          const before=await page.evaluate(()=>window.commands.length);
          await settingsChoice(page,'canvas-material-canvasRing',value);
          const sent=await page.evaluate(({before,value})=>window.commands.slice(before).some(m=>
            value==='blur-glass'?m?.scope==='glass-settings'&&m.action==='variant'&&m.component==='canvasRing'&&m.blurGlass===true:
            m==='v1|canvasRing|material|'+value),{before,value});
          assert.equal(sent,true,'secondary material '+value+' posts exact request');
        }

        // Update a loaded detail from the host while the manager is scrolled.
        const body=page.locator('[data-settings-scope="canvasRing"] .settings-body');
        const scroll=await body.evaluate(el=>{el.scrollTop=Math.min(200,el.scrollHeight-el.clientHeight);return el.scrollTop;});
        assert(scroll>0,'fixture details require scrolling');
        const update=canvasFixture().details.canvasRing;
        update.geometry={...update.geometry,x:321};
        await page.evaluate(m=>window.emitHost(m),update);
        await page.waitForFunction(()=>document.querySelector('[data-canvas-geometry="x"]')?.value==='321');
        assert(Math.abs(await body.evaluate(el=>el.scrollTop)-scroll)<=1,'host detail update retains scroll');
        await page.screenshot({path:path.join(output,'ring-'+width+'.png')});
        await closeCanvas(page);

        // System: all 24 native choice options are reached by real pointer
        // scrolling in the portal, not by Playwright auto-scrolling a clipped
        // inline option. Each visible slot has its own selected state.
        await openCanvas(page,'canvasSystem');
        for(let slot=0;slot<3;++slot)await verifySystemSource(page,slot,['recycle','bluetooth','wifi'][slot]);
        for(const slot of [1,2]){
          const popup=await systemPopup(page,slot);
          await page.keyboard.press('Escape');await popup.waitFor({state:'hidden'});
        }
        let before=await page.evaluate(()=>window.commands.length);
        const firstPopup=await systemPopup(page,0);
        await firstPopup.locator('[data-settings-choice-value="clipboard"]').click();
        assert.deepEqual(await page.evaluate(before=>window.commands.slice(before).find(m=>m?.scope==='canvas-settings'&&m.action==='select'),before),
          {version:1,scope:'canvas-settings',id:'canvasSystem',action:'select',fields:{slot:0,id:'clipboard'}});
        await waitSystemValue(page,0,'clipboard');
        await canvasOp(page,'canvasSystem','swap',{from:0,to:1},opButton(page,'canvasSystem','swap','[data-from="0"][data-to="1"]'));
        await waitSystemValue(page,1,'clipboard');
        // Hidden slots stay configured when changing the number of visible functions.
        const checkedCounts=new Set();
        for(const count of [1,2,3,2,1,3]){
          const control=opButton(page,'canvasSystem','setCount','[data-value="'+count+'"]');
          await canvasOp(page,'canvasSystem','setCount',{count},control);
          await page.waitForFunction(count=>document.querySelectorAll('[data-canvas-slot]').length===count,count);
          assert.equal(await control.getAttribute('aria-pressed'),'true');
          assert.equal(await page.locator('[data-canvas-slot]').count(),count);
          for(let slot=0;slot<count;++slot)await verifySystemSource(page,slot,['bluetooth','clipboard','wifi'][slot]);
          for(let slot=count;slot<3;++slot)assert.equal(await systemSource(page,slot).count(),0);
          if(!checkedCounts.has(count)){
            const popup=await systemPopup(page,count-1);
            await page.screenshot({path:path.join(output,'system-popup-'+count+'-'+width+'.png')});
            await page.keyboard.press('Escape');await popup.waitFor({state:'hidden'});
            checkedCounts.add(count);
          }
        }
        await page.screenshot({path:path.join(output,'system-styles-'+width+'.png')});
        await canvasOp(page,'canvasSystem','reset',{},opButton(page,'canvasSystem','reset'));
        await waitSystemValue(page,0,'recycle');
        await geometry(page,'canvasSystem');
        await page.screenshot({path:path.join(output,'system-'+width+'.png')});
        await closeCanvas(page);

        // Steam: multiple mappings are independent virtual references.
        await openCanvas(page,'canvasSteam');
        assert.equal(await opButton(page,'canvasSteam','removeFolder').count(),2);
        await canvasOp(page,'canvasSteam','addFolder',{},opButton(page,'canvasSteam','addFolder'));
        await page.locator('.canvas-path[title="F:'+'\\\\MoreSteam"]').waitFor();
        assert.equal(await opButton(page,'canvasSteam','removeFolder').count(),3);
        await canvasOp(page,'canvasSteam','removeFolder',{index:1},opButton(page,'canvasSteam','removeFolder','[data-index="1"]'));
        assert.equal(await opButton(page,'canvasSteam','removeFolder').count(),2);
        const gameRow=page.locator('[data-canvas-id="canvasSteam"][data-canvas-drag="123"]');
        assert.match(await gameRow.textContent(),/暂无封面|No cover/);
        assert.equal(await opButton(page,'canvasSteam','resetCover','[data-item-id="123"]').isDisabled(),true);
        await canvasOp(page,'canvasSteam','pickCover',{id:'123'},opButton(page,'canvasSteam','pickCover','[data-item-id="123"]'));
        await gameRow.getByText(/自定义封面|Custom cover/).waitFor();
        assert.equal(await opButton(page,'canvasSteam','resetCover','[data-item-id="123"]').isEnabled(),true);
        await canvasOp(page,'canvasSteam','resetCover',{id:'123'},opButton(page,'canvasSteam','resetCover','[data-item-id="123"]'));
        await gameRow.getByText(/暂无封面|No cover/).waitFor();
        await canvasOp(page,'canvasSteam','hide',{id:'123'},opButton(page,'canvasSteam','hide','[data-item-id="123"]'));
        await opButton(page,'canvasSteam','restore','[data-item-id="123"]').waitFor();
        await canvasOp(page,'canvasSteam','restoreAll',{},opButton(page,'canvasSteam','restoreAll'));
        assert.equal(await opButton(page,'canvasSteam','hide').count(),2);
        await canvasOp(page,'canvasSteam','searchOnlineCover',{id:'456'},opButton(page,'canvasSteam','searchOnlineCover','[data-item-id="456"]'));
        await page.locator('[data-wall-online-query]').waitFor();
        await page.locator('[data-wall-online-query]').fill('Portal 2');
        await page.locator('[data-wall-online-query]').dispatchEvent('keydown',{key:'Enter',isComposing:true});
        await canvasOp(page,'canvasSteam','searchOnlineCover',{id:'456',query:'Portal 2',source:'all',orientation:'portrait'},{click:()=>page.locator('[data-wall-online-query]').press('Enter')});
        await canvasOp(page,'canvasSteam','searchOnlineCover',{id:'456',query:'Portal 2',source:'gog',orientation:'portrait'},opButton(page,'canvasSteam','searchOnlineCover','[data-source="gog"]'));
        const artworkResults=page.locator('.canvas-online-results');
        await artworkResults.locator('[role=listitem]').last().waitFor();
        assert.equal(await artworkResults.locator('[role=listitem]').count(),24);
        await artworkResults.scrollIntoViewIfNeeded();
        await artworkResults.locator('[data-online-thumb]').first().waitFor();
        const thumbCommands=await page.evaluate(()=>window.commands.filter(c=>c?.action==='loadOnlineThumbs'));
        assert(thumbCommands.length>0&&thumbCommands.every(c=>c.fields.ids.length<=3));
        assert(await artworkResults.locator('[data-online-thumb]').count()<24,'offscreen thumbnails are not loaded eagerly');
        assert(await artworkResults.evaluate(el=>el.clientHeight<=301&&el.scrollHeight>el.clientHeight));
        const queryInput=page.locator('[data-wall-online-query]');
        await queryInput.evaluate(el=>{el.focus({preventScroll:true});el.value='Portal 2 draft';el.setSelectionRange(3,3);});
        assert(await artworkResults.evaluate(el=>{el.scrollTop=el.scrollHeight;return el.scrollTop>0&&el.scrollHeight-el.scrollTop-el.clientHeight<3;}));
        await artworkResults.locator('[data-online-candidate="gog-123"] [data-online-thumb]').waitFor();
        assert(await artworkResults.evaluate(el=>el.scrollHeight-el.scrollTop-el.clientHeight<3));
        assert(await queryInput.evaluate(el=>el===document.activeElement&&el.value==='Portal 2 draft'&&el.selectionStart===3),'thumbnail changes preserve online query draft, selection and focus');
        await queryInput.fill('Portal 2');
        await canvasOp(page,'canvasSteam','searchOnlineCover',{id:'456',query:'Portal 2',source:'all',orientation:'portrait'},opButton(page,'canvasSteam','searchOnlineCover','[data-source="all"]'));

        await canvasOp(page,'canvasSteam','previewOnlineCover',{id:'456',candidate:'620',orientation:'portrait'},opButton(page,'canvasSteam','previewOnlineCover','[data-candidate-id="620"]'));
        await page.locator('[data-online-poster-preview]').waitFor();
        await canvasOp(page,'canvasSteam','setOnlineOrientation',{orientation:'landscape'},opButton(page,'canvasSteam','setOnlineOrientation','[data-orientation="landscape"]'));
        assert.equal(await page.locator('[data-online-poster-preview]').count(),0);
        await canvasOp(page,'canvasSteam','setOnlineOrientation',{orientation:'portrait'},opButton(page,'canvasSteam','setOnlineOrientation','[data-orientation="portrait"]'));
        assert.equal(await page.locator('[data-online-poster-preview]').count(),0); // direct use requires no preview

        await canvasOp(page,'canvasSteam','downloadOnlineCover',{id:'456',candidate:'620',orientation:'portrait'},opButton(page,'canvasSteam','downloadOnlineCover','[data-candidate-id="620"]'));
        await page.locator('[data-canvas-id="canvasSteam"][data-canvas-drag="456"]').getByText(/Online cover|\u8054\u7f51\u5c01\u9762/).waitFor();
        await canvasOp(page,'canvasSteam','resetCover',{id:'456'},opButton(page,'canvasSteam','resetCover','[data-item-id="456"]'));
        await canvasOp(page,'canvasSteam','closeOnlineCover',{},opButton(page,'canvasSteam','closeOnlineCover'));
        await page.locator('[data-wall-online-query]').waitFor({state:'detached'});
        await canvasOp(page,'canvasSteam','importFolder',{},opButton(page,'canvasSteam','importFolder'));
        const importedRow=page.locator('[data-canvas-id="canvasSteam"][data-canvas-drag="local-1"]');
        await importedRow.getByText('Imported Local Game').waitFor();
        await importedRow.locator('[data-wall-alias]').fill('Imported Alias');
        await canvasOp(page,'canvasSteam','setAlias',{id:'local-1',value:'Imported Alias'},opButton(page,'canvasSteam','setAlias','[data-item-id="local-1"]'));
        await importedRow.getByText('Imported Alias').waitFor();
        await canvasOp(page,'canvasSteam','removeProgram',{id:'local-1'},opButton(page,'canvasSteam','removeProgram','[data-item-id="local-1"]'));
        await importedRow.waitFor({state:'detached'});
        await geometry(page,'canvasSteam');
        await page.screenshot({path:path.join(output,'steam-'+width+'.png')});
        await closeCanvas(page);

        // Independent game cover cards, one game and material per native slot.
        await openCanvas(page,'canvasGameCover');
        await page.locator('[data-cover-alias]').fill('第一张');
        await canvasOp(page,'canvasGameCover','setAlias',{id:'123',value:'第一张'},opButton(page,'canvasGameCover','setAlias'));
        await page.locator('[data-cover-selected-title]').filter({hasText:'第一张'}).waitFor();
        await settingsChoice(page,'canvas-material-canvasGameCover','acrylic');
        await canvasOp(page,'canvasGameCover','pickCover',{},opButton(page,'canvasGameCover','pickCover'));
        await page.locator('.canvas-path[title="D:\\\\FixtureCover.png"]').waitFor();
        await canvasOp(page,'canvasGameCover','searchOnlineCover',{id:'123',orientation:'portrait'},opButton(page,'canvasGameCover','searchOnlineCover','[data-item-id="123"]'));
        assert(await page.locator('[data-wall-online-query]').evaluate(el=>el.closest('.settings-group')===document.querySelector('[data-canvas-id="canvasGameCover"][data-canvas-op="pickCover"]').closest('.settings-group')),'cover settings and online panel share the same group');
        await canvasOp(page,'canvasGameCover','previewOnlineCover',{id:'123',candidate:'gog-1640424747',orientation:'portrait'},opButton(page,'canvasGameCover','previewOnlineCover','[data-candidate-id="gog-1640424747"]'));
        await page.locator('[data-online-poster-preview]').waitFor();
        await canvasOp(page,'canvasGameCover','downloadOnlineCover',{id:'123',candidate:'gog-1640424747',orientation:'portrait'},opButton(page,'canvasGameCover','downloadOnlineCover'));
        const fallback=page.locator('dialog[data-online-fallback]');
        await fallback.waitFor({state:'visible'});
        assert.equal(await fallback.locator('[data-canvas-op="loadOnlineMoved"]').count(),0);
        await canvasOp(page,'canvasGameCover','saveOnlineDownloads',{id:'123',candidate:'gog-1640424747',orientation:'portrait'},fallback.locator('[data-canvas-op="saveOnlineDownloads"]'));
        await fallback.locator('[data-online-fallback-name]').getByText('Ayu-FixtureOnline.jpg').waitFor();
        assert.equal(await page.locator('[data-canvas-op="saveOnlineDownloads"]').count(),0);
        await canvasOp(page,'canvasGameCover','openOnlineGameFolder',{id:'123'},fallback.locator('[data-canvas-op="openOnlineGameFolder"]'));
        // Original local cover still bound while the Downloads copy is pending.
        assert.equal(await page.locator('.canvas-path[title="D:\\\\FixtureCover.png"]').count(),1);
        await canvasOp(page,'canvasGameCover','loadOnlineMoved',{id:'123',candidate:'gog-1640424747',orientation:'portrait'},fallback.locator('[data-canvas-op="loadOnlineMoved"]'));
        await fallback.waitFor({state:'detached'});
        await canvasOp(page,'canvasGameCover','closeOnlineCover',{},opButton(page,'canvasGameCover','closeOnlineCover'));

        await canvasOp(page,'canvasGameCover','createInstance',{},opButton(page,'canvasGameCover','createInstance'));
        await page.locator('[data-cover-slot="1"] [aria-pressed="true"]').waitFor();
        await page.locator('[data-cover-search]').fill('游戏 B');
        assert.equal(await page.locator('[data-cover-game="123"]').isVisible(),false);
        await canvasOp(page,'canvasGameCover','selectGame',{id:'456'},opButton(page,'canvasGameCover','selectGame','[data-item-id="456"]'));
        await page.locator('[data-cover-selected-title]').filter({hasText:'游戏 B'}).waitFor();
        await settingsChoice(page,'canvas-material-canvasGameCover','frosted-glass');
        await canvasOp(page,'canvasGameCover','setInstanceEnabled',{enabled:false},opButton(page,'canvasGameCover','setInstanceEnabled'));
        await canvasOp(page,'canvasGameCover','selectInstance',{slot:0},opButton(page,'canvasGameCover','selectInstance','[data-slot="0"]'));
        await page.locator('[data-cover-selected-title]').filter({hasText:'第一张'}).waitFor();
        assert.equal(await page.locator('#canvas-material-canvasGameCover').textContent().then(x=>x.includes('亚克力')),true);
        await canvasOp(page,'canvasGameCover','resetCover',{},opButton(page,'canvasGameCover','resetCover'));
        await canvasOp(page,'canvasGameCover','importFolder',{},opButton(page,'canvasGameCover','importFolder'));
        await page.getByText('Folder Game B',{exact:true}).waitFor();
        await canvasOp(page,'canvasGameCover','selectFolderGame',{index:1},opButton(page,'canvasGameCover','selectFolderGame','[data-index="1"]'));
        await page.locator('[data-cover-selected-title]').filter({hasText:'Folder Game B'}).waitFor();
        await canvasOp(page,'canvasGameCover','pickProgram',{},opButton(page,'canvasGameCover','pickProgram'));
        await page.locator('[data-cover-selected-title]').filter({hasText:'Fixture'}).waitFor();
        await page.locator('[data-cover-alias]').fill('Local fixture title');
        await canvasOp(page,'canvasGameCover','setAlias',{id:'local',value:'Local fixture title'},opButton(page,'canvasGameCover','setAlias'));
        await page.locator('[data-cover-selected-title]').filter({hasText:'Local fixture title'}).waitFor();
        await canvasOp(page,'canvasGameCover','selectGame',{id:'123'},opButton(page,'canvasGameCover','selectGame','[data-item-id="123"]'));
        await canvasOp(page,'canvasGameCover','setCoverSize',{orientation:'landscape'},opButton(page,'canvasGameCover','setCoverSize','[data-orientation="landscape"]'));
        assert.equal(await page.locator('[data-canvas-geometry="width"]').inputValue(),'520');
        await canvasOp(page,'canvasGameCover','setCoverSize',{orientation:'portrait'},opButton(page,'canvasGameCover','setCoverSize','[data-orientation="portrait"]'));
        assert.equal(await page.locator('[data-canvas-geometry="height"]').inputValue(),'380');
        await page.screenshot({path:path.join(output,'game-cover-'+width+'.png')});
        const cardDelete=slot=>opButton(page,'canvasGameCover','deleteInstance','[data-slot="'+slot+'"]');
        const confirmDelete=page.locator('[data-cover-delete-confirm]');
        const countDelete=()=>page.evaluate(()=>window.commands.filter(c=>c?.action==='deleteInstance').length);
        // Cancel is a UI-only decision, no native deletion sent.
        const beforeDelete=await countDelete();
        await cardDelete(1).click();await confirmDelete.waitFor();
        await confirmDelete.locator('[data-cover-delete-cancel]').click();await confirmDelete.waitFor({state:'detached'});
        assert.equal(await countDelete(),beforeDelete);assert.equal(await page.locator('[data-cover-slot]').count(),2);
        // Delete non-current closed card without losing current game.
        await cardDelete(1).click();
        await canvasOp(page,'canvasGameCover','deleteInstance',{slot:1},confirmDelete.locator('[data-cover-delete-accept]'));
        await page.locator('[data-cover-slot="1"]').waitFor({state:'detached'});
        assert.equal(await page.locator('[data-cover-slot="0"] [aria-pressed="true"]').count(),1);
        assert(await page.locator('[data-cover-selected-title]').textContent());
        // Create a new second card with same game, delete it while editing.
        await canvasOp(page,'canvasGameCover','createInstance',{},opButton(page,'canvasGameCover','createInstance'));
        await canvasOp(page,'canvasGameCover','selectGame',{id:'123'},opButton(page,'canvasGameCover','selectGame','[data-item-id="123"]'));
        await cardDelete(1).click();
        await canvasOp(page,'canvasGameCover','deleteInstance',{slot:1},confirmDelete.locator('[data-cover-delete-accept]'));
        await page.locator('[data-cover-slot="1"]').waitFor({state:'detached'});
        assert.equal(await page.locator('[data-cover-slot="0"] [aria-pressed="true"]').count(),1);
        assert.equal(await opButton(page,'canvasGameCover','selectGame','[data-item-id="123"]').getAttribute('aria-pressed'),'true');
        // Last card removal leaves only Add Card, not an old disabled card.
        await cardDelete(0).click();
        await canvasOp(page,'canvasGameCover','deleteInstance',{slot:0},confirmDelete.locator('[data-cover-delete-accept]'));
        await page.locator('[data-cover-slot="0"]').waitFor({state:'detached'});
        assert.equal(await page.locator('[data-canvas-cover-appearance]').isVisible(),false);
        assert.equal(await opButton(page,'canvasGameCover','pickCover').count(),0);
        assert.equal(await opButton(page,'canvasGameCover','setInstanceEnabled').count(),0);
        await canvasOp(page,'canvasGameCover','createInstance',{},opButton(page,'canvasGameCover','createInstance'));
        await page.locator('[data-cover-slot="0"]').waitFor();
        assert.equal(await page.locator('[data-canvas-cover-appearance] #canvas-material-canvasGameCover').isVisible(),true);
        assert.equal(await opButton(page,'canvasGameCover','selectGame','[aria-pressed="true"]').count(),0);
        await closeCanvas(page);

        // Storage box mapping and manually chosen file/folder references remain
        // independent. Unlinking only removes mapped fixture items.
        await openCanvas(page,'canvasContainer');
        await canvasOp(page,'canvasContainer','chooseFolder',{},opButton(page,'canvasContainer','chooseFolder'));
        await page.locator('.canvas-list-text strong[title="New Mapped File"]').waitFor();
        await canvasOp(page,'canvasContainer','addItem',{kind:'file'},opButton(page,'canvasContainer','addItem'));
        await page.locator('.canvas-list-text strong[title="Added File"]').waitFor();
        const kindTrigger=page.locator('.canvas-settings-actions:has([data-canvas-kind]) [data-settings-choice-trigger]');
        await kindTrigger.click();
        await page.locator('[data-settings-choice-option="folder"]').click();
        await canvasOp(page,'canvasContainer','addItem',{kind:'folder'},opButton(page,'canvasContainer','addItem'));
        await page.locator('.canvas-list-text strong[title="Local Folder"]').waitFor();
        await canvasOp(page,'canvasContainer','unlink',{},opButton(page,'canvasContainer','unlink'));
        assert.equal(await page.locator('.canvas-list-text strong[title="New Mapped File"]').count(),0);
        for(const name of ['Local Folder','Added File','Local File'])assert.equal(await page.locator('.canvas-list-text strong[title="'+name+'"]').count(),1);
        await page.locator('[data-canvas-name]').fill('Updated Box');
        await canvasOp(page,'canvasContainer','rename',{value:'Updated Box'},opButton(page,'canvasContainer','rename'));
        assert.equal(await page.locator('[data-canvas-name]').inputValue(),'Updated Box');
        // All three layouts remain distinct, with no changes to the mapped
        // folder, local items or name when changing only layout.
        const layouts=['grid','list','preview'];
        assert.deepEqual(await opButton(page,'canvasContainer','setLayout').evaluateAll(xs=>xs.map(x=>x.dataset.value)),layouts);
        for(const value of ['list','preview','grid','preview','list']){
          await canvasOp(page,'canvasContainer','setLayout',{value},opButton(page,'canvasContainer','setLayout','[data-value="'+value+'"]'));
          await page.waitForFunction(value=>document.querySelector('button[data-canvas-id="canvasContainer"][data-canvas-op="setLayout"][data-value="'+value+'"]')?.getAttribute('aria-pressed')==='true',value);
          for(const other of layouts.filter(x=>x!==value))
            assert.equal(await opButton(page,'canvasContainer','setLayout','[data-value="'+other+'"]').getAttribute('aria-pressed'),'false');
          for(const name of ['Local Folder','Added File','Local File'])assert.equal(await page.locator('.canvas-list-text strong[title="'+name+'"]').count(),1);
          assert.equal(await page.locator('[data-canvas-name]').inputValue(),'Updated Box');
        }
        await geometry(page,'canvasContainer');
        await page.screenshot({path:path.join(output,'container-'+width+'.png')});
        await closeCanvas(page);

        // Desktop right-click is a host navigate message, no native popup.
        await page.locator('[data-catalog-tab="desktopBeauty"]').click();
        before=await page.evaluate(()=>window.commands.length);
        await page.evaluate(()=>window.emitHost({version:1,type:'navigate',page:'canvasSystem'}));
        await page.locator('[data-settings-scope="canvasSystem"]').waitFor();
        assert(await page.evaluate(before=>window.commands.slice(before).some(m=>m?.scope==='canvas-settings'&&m.id==='canvasSystem'&&m.action==='snapshot'),before));
        await closeCanvas(page);
        assert.deepEqual(errors,[]);
        h.report.viewports.push({width,height,passed:true,features:5,systemChoices:24});
      }finally{await ctx.close();}
    }
  }finally{await h.close();}
});
