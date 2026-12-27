import test from 'node:test';
import assert from 'node:assert/strict';
import {glassComponents,glassDefaults,glassRanges,glassValue,hoverDefaults,hoverKeys,validGlassSettingsCommand,validGlassSettingsState} from '../glass-settings-protocol.js';
import {validHostMessage} from '../bridge.js';
import {glassSettingsSection,globalMaterialThemeSection,globalSelectionOutlineSection} from '../glass-settings.js';

const state=()=>({version:1,type:'glass-settings-state',saved:true,
  components:Object.fromEntries(glassComponents.map(component=>[component,glassDefaults()]))});

test('frosted and acrylic settings disclose texture softness instead of wallpaper blur',()=>{
  const markup=glassSettingsSection('dock');
  assert.match(markup,/data-glass-key="frostBlur"/);
  assert.match(markup,/data-glass-key="acrylicBlur"/);
  assert.match(markup,/Texture softness|\u7eb9\u7406\u67d4\u5316/);
  assert.match(markup,/No wallpaper or screen sampling|\u4e0d\u91c7\u96c6\u58c1\u7eb8\u6216\u5c4f\u5e55/);
  assert.doesNotMatch(markup,/Background blur|Colour pick-up/);
});

test('every component has its own complete set of liquid glass defaults',()=>{
  assert.equal(validHostMessage(state()),true);
  const changed=state();changed.components.dock.refThickness=40;
  assert.equal(validGlassSettingsState(changed),true);
  assert.equal(changed.components.organizer.refThickness,glassRanges.refThickness[3]);
  const missing=state();delete missing.components.weather;
  assert.equal(validGlassSettingsState(missing),false);
  const outside=state();outside.components.dock.blurRadius=500;
  assert.equal(validGlassSettingsState(outside),false);
});

test('glass commands name one component and stay inside the control ranges',()=>{
  assert.equal(validGlassSettingsCommand('snapshot',{}),true);
  assert.equal(validGlassSettingsCommand('reset',{component:'dynamicIsland'}),true);
  assert.equal(validGlassSettingsCommand('reset',{component:'spectrum'}),false);
  assert.equal(validGlassSettingsCommand('set',{component:'dock',key:'refFactor',value:1.4,final:true}),true);
  assert.equal(validGlassSettingsCommand('set',{component:'dock',key:'refFactor',value:9,final:true}),false);
  assert.equal(validGlassSettingsCommand('set',{component:'dock',key:'blurEdge',value:false,final:false}),true);
  assert.equal(validGlassSettingsCommand('set',{component:'dock',key:'refFactor',value:1.4}),false);
  assert.equal(glassValue('refDistance',0.12345),0.123);
  assert.equal(glassValue('shadowExpand',0),2);
});

test('Acrylic colour is atomic and its reset targets only Acrylic',()=>{
  const color={component:'almanac',key:'acrylicColor',value:0x204060,final:false};
  assert.equal(validGlassSettingsCommand('set',color),true);
  for(const value of [-1,0x1000000,0.5,'#204060'])
    assert.equal(validGlassSettingsCommand('set',{...color,value}),false);
  assert.equal(validGlassSettingsCommand('reset',{component:'almanac',target:'acrylic'}),true);
  assert.equal(validGlassSettingsCommand('reset',{component:'almanac',target:'blur'}),false);
  const changed=state();
  changed.components.almanac.acrylicBlur=100;
  assert.equal(validGlassSettingsState(changed),true);
  changed.components.almanac.acrylicBlur=100.5;
  assert.equal(validGlassSettingsState(changed),false);
});

test('global material previews and separate outline use distinct validated commands',()=>{
  const theme={preset:4,material:'frosted-glass',color:0x336699,saturation:120,brightness:95,transparency:40};
  const outline={mode:1,colorA:0x7389ff,colorB:0x21d8c5};
  assert.equal(validGlassSettingsCommand('theme',theme),true);
  assert.equal(validGlassSettingsCommand('outline',outline),true);
  assert.equal(validGlassSettingsCommand('theme',{...theme,outline}),false);
  assert.equal(validGlassSettingsCommand('outline',{...outline,theme}),false);
  assert.equal(validGlassSettingsCommand('theme',{...theme,transparency:101}),false);
  assert.equal(validGlassSettingsCommand('theme',{...theme,material:'wallpaper'}),false);
  assert.equal(validGlassSettingsCommand('outline',{...outline,mode:3}),false);
  for(const mode of [0,1,2])assert.equal(validGlassSettingsCommand('outline',{...outline,mode}),true);
  const extended={...state(),theme,themeApplied:true,outline};
  assert.equal(validHostMessage(extended),true);
  assert.equal(validHostMessage({...extended,outline:{...outline,colorA:-1}}),false);
  const markup=globalMaterialThemeSection();
  assert.equal([...markup.matchAll(/data-theme-preset=/g)].length,9);
  assert.doesNotMatch(markup,/data-theme-field="(?:transparency|brightness|detail)"/);
  assert.doesNotMatch(markup,/data-theme-apply/);
  assert.equal(validGlassSettingsCommand('theme',{...theme,final:false}),true);
  assert.equal(validGlassSettingsCommand('theme',{...theme,final:true}),true);
  assert.equal(validGlassSettingsCommand('theme',{...theme,final:"true"}),false);
  assert.match(markup,/data-theme-field="saturation"/);
  assert.doesNotMatch(markup,/data-outline-field=/);
  const outlineMarkup=globalSelectionOutlineSection();
  assert.match(outlineMarkup,/data-outline-field="mode"/);
  assert.match(outlineMarkup,/data-outline-field="colorA"/);
  assert.doesNotMatch(outlineMarkup,/data-theme-field=/);
});

test('blur glass is a distinct per-component variant and global material options have a dedicated detail parameter',()=>{
  assert.equal(validGlassSettingsCommand('variant',{component:'clock',blurGlass:true}),true);
  assert.equal(validGlassSettingsCommand('variant',{component:'calendar',blurGlass:true}),true);
  assert.equal(validGlassSettingsCommand('variant',{component:'spectrum',blurGlass:true}),false);
  assert.equal(validGlassSettingsCommand('variant',{component:'clock',blurGlass:1}),false);
  const theme={preset:2,material:'blur-glass',color:0x336699,saturation:100,brightness:100,transparency:40,detail:85};
  assert.equal(validGlassSettingsCommand('theme',theme),true);
  assert.equal(validGlassSettingsCommand('theme',{...theme,detail:101}),false);
  assert.equal(validGlassSettingsCommand('theme',{...theme,parameters:{blurGlassOpacity:0.34,blurGlassSoftness:40}}),true);
  assert.equal(validGlassSettingsCommand('theme',{...theme,parameters:{frostBlur:40}}),false);
  assert.equal(validGlassSettingsCommand('theme',{...theme,parameters:{blurGlassSoftness:101}}),false);
  const markup=glassSettingsSection('clock');
  assert.doesNotMatch(markup,/data-glass-key="(?:refFactor|refDistance)"/);
  assert.match(markup,/Actual backdrop refraction|真实背景折射/);
  assert.match(markup,/data-glass-blur/);
  assert.match(markup,/data-glass-key="blurGlassOpacity"/);
  assert.match(markup,/data-glass-key="frostBlur"/);
  const global=globalMaterialThemeSection();
  assert.match(global,/value="blur-glass"/);
  assert.match(global,/value="frosted-glass"/);
  assert.doesNotMatch(global,/data-theme-detail-label/);
  assert.match(global,/data-theme-optics-mode="blur-glass"/);
  const variants=Object.fromEntries(glassComponents.map(id=>[id,id==='clock']));
  assert.equal(validGlassSettingsState({...state(),theme,themeApplied:true,outline:{mode:0,colorA:0,colorB:0},variants}),true);
});

test('theme and outline browser controls send independent commands on real manager page',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:30000,
},async()=>{
  const {fileURLToPath}=await import('node:url');
  const {createBrowserHarness,createFixturePage}=await import('./component-settings-browser.mjs');
  const output=fileURLToPath(new URL('../../../build-artifacts/native-rebuild/theme-outline-browser/',import.meta.url));
  const harness=await createBrowserHarness(output);
  try {
    const {context,page,report}=await createFixturePage(harness,{width:1280,height:800});
    try{
      await page.locator('[data-open="widgets"]').first().click();
      await page.locator('[data-view="desktopBeauty"]').first().click();
      await page.locator('.CardSettings[data-component-settings="globalMaterial"]').click();
      const section=page.locator('[data-global-material-theme]');
      assert.equal(await section.locator('[data-theme-preset]').count(),9);
      const geometry=await page.evaluate(()=>{
        const theme=document.querySelector('[data-global-material-theme]'),outline=document.querySelector('[data-global-selection-outline]');
        return {themeBottom:theme.getBoundingClientRect().bottom,outlineTop:outline.getBoundingClientRect().top};
      });
      assert.ok(geometry.themeBottom<=geometry.outlineTop,'theme and outline must not overlap on the dedicated page');
      assert.equal(await page.locator('[data-settings-scope="globalMaterial"]').count(),1);
      assert.equal(await page.locator('.canvas-component-card').count(),0);
      await page.screenshot({path:output+'preview-top.png'});
      const outline={mode:1,colorA:0x7389ff,colorB:0x21d8c5};
      const variants=Object.fromEntries(glassComponents.map(id=>[id,false]));
      await page.evaluate(message=>componentFixture.receive(message),{...state(),theme:null,themeApplied:true,outline,variants});
      await section.locator('[data-theme-preset="2"]').click();
      const blurTheme=await page.evaluate(()=>componentFixture.commands.at(-1));
      assert.equal(blurTheme.material,'blur-glass');assert.equal(blurTheme.detail,85);
      assert.equal(blurTheme.final,true);assert.equal(await section.locator('[data-theme-optics-mode="blur-glass"] [data-glass-key="blurGlassSoftness"]').isVisible(),true);assert.equal(await section.locator('[data-theme-optics-mode="frosted-glass"]').isVisible(),false);
      await section.locator('[data-theme-preset="4"]').click();
      const command=await page.evaluate(()=>componentFixture.commands.at(-1));
      assert.equal(command.action,'theme');
      assert.equal(command.preset,4);
      assert.equal(command.material,'frosted-glass');
      assert.equal(Object.hasOwn(command,'mode'),false);
      const {version,scope,action,final,...theme}=command;assert.equal(final,true);
      assert.equal(version,1);assert.equal(scope,'glass-settings');assert.equal(action,'theme');
      const scroll=page.locator('.settings-body');
      await scroll.evaluate(el=>{el.scrollTop=300;});
      const scrollTop=await scroll.evaluate(el=>el.scrollTop);
      assert.ok(scrollTop>0,'theme page has a real scroll range');
      await page.evaluate(message=>{componentFixture.receive(message);componentFixture.prepare('weather');}, {...state(),theme,themeApplied:true,outline,variants});
      assert.equal(await scroll.evaluate(el=>el.scrollTop),scrollTop,'theme snapshots preserve the user scroll position');
      assert.equal(await section.locator('[data-theme-preset="4"]').getAttribute('aria-pressed'),'true');
      assert.equal(await section.locator('[data-theme-optics-mode="frosted-glass"] [data-glass-key="frostBlur"]').isVisible(),true);assert.equal(await section.locator('[data-theme-optics-mode="blur-glass"]').isVisible(),false);assert.equal(await section.locator('[data-theme-field="color"]:visible').count(),1);assert.equal(await section.locator('[data-theme-field="saturation"][type="range"]:visible').count(),1);assert.equal(await section.locator('[data-theme-apply]').count(),0);
      assert.equal(await page.locator('html').getAttribute('data-ayu-selection-outline'),'1');
      const outlineChooser=page.locator('[data-global-selection-outline] [data-settings-choice-trigger]');
      await outlineChooser.evaluate(node=>node.scrollIntoView({block:'center'}));
      await page.clock.runFor(400);
      await outlineChooser.click();
      await page.clock.runFor(400);
      await page.locator('[data-settings-choice-popup] [data-settings-choice-option="2"]').click();
      const outlineCommand=await page.evaluate(()=>componentFixture.commands.at(-1));
      assert.deepEqual(outlineCommand,{version:1,scope:'glass-settings',action:'outline',mode:2,colorA:outline.colorA,colorB:outline.colorB});
      await page.evaluate(message=>componentFixture.receive(message),{...state(),theme,themeApplied:true,outline:{...outline,mode:2},variants});
      assert.equal(await section.locator('[data-theme-preset="4"]').getAttribute('aria-pressed'),'true');
      const chooser=section.locator('.settings-choice__trigger').first();
      await chooser.scrollIntoViewIfNeeded();await page.clock.runFor(400);await chooser.click();await page.clock.runFor(400);
      await page.locator('[data-settings-choice-popup] [data-settings-choice-option="liquid-glass"]').click();
      const optics=section.locator('[data-theme-optics]');
      assert.equal(await optics.locator('[data-glass-tab]').count(),5);
      await optics.locator('[data-glass-tab="lighting"]').click();
      const range=optics.locator('[data-glass-number="glareFactor"]');
      assert.equal(await range.isVisible(),true);
      await range.fill('44');await range.press('Enter');
      await optics.locator('[data-glass-tab="reflection"]').click();
      assert.equal(await optics.locator('[data-glass-number="fresnelFactor"]').isVisible(),true);
      await optics.locator('[data-glass-tab="darkEdge"]').click();
      assert.equal(await optics.locator('[data-glass-number="darkEdgeWidth"]').isVisible(),true);
      await optics.locator('[data-glass-tab="shadow"]').click();
      assert.equal(await optics.locator('[data-glass-number="shadowY"]').isVisible(),true);
      await optics.locator('[data-glass-tab="material"]').click();
      assert.equal(await optics.locator('[data-glass-number="refThickness"]').isVisible(),true);
      assert.equal(await optics.locator('[data-glass-key="refDistance"],[data-glass-key="refFactor"]').count(),0);
      assert.equal(await optics.locator('[data-theme-optics-mode="liquid-glass"] .glass-settings__note').isVisible(),true);
      assert.equal(await optics.locator('[data-glass-key="blurRadius"]').isVisible(),true);
      const before=await page.evaluate(()=>componentFixture.commands.length);
      const refThickness=optics.locator('[data-glass-key="refThickness"]');
      await refThickness.evaluate(el=>{for(const value of ['22','23','24','25','26']){el.value=value;el.dispatchEvent(new Event('input',{bubbles:true}));}});
      await page.clock.runFor(90);
      const previewCommands=await page.evaluate(before=>componentFixture.commands.slice(before).filter(c=>c?.action==='theme'),before);
      assert.equal(previewCommands.length,1,'rapid drag coalesces to latest preview');
      assert.equal(previewCommands[0].final,false);assert.equal(previewCommands[0].parameters.refThickness,26);
      await refThickness.dispatchEvent('change');
      const finalDrag=await page.evaluate(()=>componentFixture.commands.at(-1));
      assert.equal(finalDrag.final,true);assert.equal(finalDrag.parameters.refThickness,26);
      const picker=section.locator('[data-theme-optics-mode="liquid-glass"] [data-glass-color="tint"]');
      await picker.fill('#416589');await picker.dispatchEvent('change');
      const custom=await page.evaluate(()=>componentFixture.commands.at(-1));
      assert.equal(custom.action,'theme');assert.equal(custom.preset,0);assert.equal(custom.color,0x416589);
      assert.equal(custom.material,'liquid-glass');assert.equal(custom.final,true);assert.equal(custom.parameters.glareFactor,44);assert.equal(custom.parameters.refThickness,26);
      assert.equal(await section.locator('[data-theme-field="color"]:visible').count(),0);
      assert.equal(await section.locator('[data-glass-color]:visible').count(),1);
      assert.equal(await section.locator('[data-theme-field="saturation"][type="range"]:visible').count(),1);
      assert.equal(await page.evaluate(()=>componentFixture.commands.some(x=>typeof x==='string'&&x.includes('|enabled|'))),false);
      assert.equal(custom.parameters.refDistance,0.05);assert.equal(custom.parameters.blurEdge,true);
      assert.equal(await page.locator('html').getAttribute('data-ayu-selection-outline'),'2');
      // A queued color preview cannot overwrite a newly chosen preset.
      await picker.evaluate(el=>{for(const value of ['#111111','#222222','#333333']){el.value=value;el.dispatchEvent(new Event('input',{bubbles:true}));}});
      await section.locator('[data-theme-preset="2"]').click();
      await page.clock.runFor(450);
      const newest=await page.evaluate(()=>componentFixture.commands.at(-1));
      assert.equal(newest.preset,2);assert.equal(newest.material,'blur-glass');assert.equal(newest.final,true);
      const blur=optics.locator('[data-theme-optics-mode="blur-glass"]');
      assert.equal(await blur.locator('[data-glass-color]:visible').count(),1);
      assert.equal(await blur.locator('[data-glass-key="blurGlassOpacity"]').isVisible(),true);
      assert.equal(await blur.locator('[data-glass-key="blurGlassBrightness"]').isVisible(),true);
      assert.equal(await blur.locator('[data-glass-key="blurGlassSoftness"]').isVisible(),true);
      assert.equal(await section.locator('[data-theme-field="saturation"][type="range"]:visible').count(),1);
      assert.deepEqual(report.errors,[]);
      await page.screenshot({path:output+'preview.png',fullPage:true});
      // Return to a real pre-existing component and exercise its separate
      // native mode command immediately after a global theme.
      await page.evaluate(()=>{componentFixture.prepare('clock');componentFixture.navigate('clock');});
      const clockNative=await page.evaluate(()=>componentFixture.received.filter(m=>m.type==='settings').at(-1));
      assert.ok(clockNative?.clock);
      await page.evaluate(message=>componentFixture.receive(message),{...clockNative,clock:{...clockNative.clock,material:'frosted-glass'},saved:true});
      await page.locator('#clock-material').click();
      await page.locator('[data-select-owner="clock-material"][data-select-value="blur-glass"]').click();
      assert.deepEqual(await page.evaluate(()=>componentFixture.commands.at(-1)),{version:1,scope:'glass-settings',action:'variant',component:'clock',blurGlass:true});
      await page.evaluate(message=>componentFixture.receive(message),{...state(),theme,themeApplied:true,outline,variants:{...variants,clock:true}});
      assert.equal(await page.locator('[data-glass-blur]').isVisible(),true);
      assert.equal(await page.locator('[data-glass-frost]').isVisible(),false);
      assert.match(await page.locator('#clock-material').textContent(),/毛玻璃|Blur glass/);
      await page.locator('#clock-material').click();
      await page.locator('[data-select-owner="clock-material"][data-select-value="acrylic"]').click();
      assert.equal(await page.evaluate(()=>componentFixture.commands.at(-1)),'v1|clock|material|acrylic');
      await page.evaluate(message=>componentFixture.receive(message),{...clockNative,clock:{...clockNative.clock,material:'acrylic'},saved:true});
      await page.evaluate(message=>componentFixture.receive(message),{...state(),theme,themeApplied:true,outline,variants});
      assert.equal(await page.locator('[data-glass-acrylic]').isVisible(),true);
      assert.equal(await page.locator('[data-glass-blur]').isVisible(),false);
      await page.locator('#clock-material').click();
      await page.locator('[data-select-owner="clock-material"][data-select-value="none"]').click();
      assert.equal(await page.evaluate(()=>componentFixture.commands.at(-1)),'v1|clock|material|none');
      await page.evaluate(message=>componentFixture.receive(message),{...clockNative,clock:{...clockNative.clock,material:'none'},saved:true});
      assert.equal(await page.locator('[data-glass-acrylic]').isVisible(),false);
      assert.equal(await page.locator('[data-glass-blur]').isVisible(),false);
      assert.deepEqual(report.errors,[]);
    }finally{await context.close();}
  }finally{await harness.close();}
});

test('real component settings edit and reset the Acrylic controls independently',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:30000,
},async()=>{
  const {fileURLToPath}=await import('node:url');
  const {createBrowserHarness,createFixturePage}=await import('./component-settings-browser.mjs');
  const output=fileURLToPath(new URL('../../../build-artifacts/native-rebuild/acrylic-settings-browser/',import.meta.url));
  const harness=await createBrowserHarness(output);
  try {
    const {context,page,report}=await createFixturePage(harness,{width:1280,height:800});
    try {
      const reply=state();
      reply.components.weather.acrylicOpacity=42;
      reply.components.weather.refThickness=37;
      await page.evaluate(message=>{
        componentFixture.prepare('weather');
        componentFixture.navigate('weather');
        componentFixture.receive(message);
        componentFixture.weatherState=componentFixture.received.find(item=>item.type==='weather-state');
      },reply);
      await page.locator('#weather-material').click();
      await page.locator('[data-select-owner="weather-material"][data-select-value="acrylic"]').click();
      assert.equal(await page.evaluate(()=>componentFixture.commands.at(-1)),'v1|weather|material|acrylic');
      await page.evaluate(()=>componentFixture.receive({
        ...componentFixture.weatherState,material:'acrylic',saved:true,result:'applied',
      }));
      assert.equal(await page.locator('[data-glass-title]').textContent(),'亚克力材质');
      assert.equal(await page.locator('[data-glass-acrylic]').isVisible(),true);
      assert.equal(await page.locator('[data-glass-acrylic] .glass-settings__note').isVisible(),true);
      assert.equal(await page.locator('[data-glass-groups]').isVisible(),false);
      assert.equal(await page.locator('[data-glass-frost]').isVisible(),false);
      const opacity=page.locator('[data-glass-number="acrylicOpacity"]');
      assert.equal(await opacity.inputValue(),'42');
      await opacity.fill('31');
      await opacity.press('Tab');
      const last=()=>page.evaluate(()=>componentFixture.commands.at(-1));
      assert.deepEqual(await last(),{version:1,scope:'glass-settings',action:'set',component:'weather',
        key:'acrylicOpacity',value:31,final:true});
      await page.locator('[data-glass-reset]').click();
      assert.deepEqual(await last(),{version:1,scope:'glass-settings',action:'reset',component:'weather',target:'acrylic'});
      assert.equal(await opacity.inputValue(),'66');
      await page.evaluate(()=>componentFixture.receive({
        ...componentFixture.weatherState,material:'liquid-glass',saved:true,result:'applied',
      }));
      assert.equal(await page.locator('[data-glass-acrylic]').isVisible(),false);
      assert.equal(await page.locator('[data-glass-number="refThickness"]').inputValue(),'37');
      assert.deepEqual(report.errors,[]);
    } finally {await context.close();}
  } finally {await harness.close();}
});

test('motion settings validate independent strengths, duration and scope capabilities',()=>{
  const hoverEffects=Object.fromEntries(glassComponents.map(component=>[component,hoverDefaults(component)]));
  assert.equal(validHostMessage({...state(),hoverEffects}),true);
  assert.equal(hoverEffects.organizer.whole,40);
  assert.equal(hoverEffects.canvasSteam.whole,0);
  assert.equal(hoverEffects.radial.item,0);
  const command={component:'organizer',key:'whole',value:0,final:false};
  assert.equal(validGlassSettingsCommand('hoverEffects',command),true);
  assert.equal(validGlassSettingsCommand('hoverEffects',{...command,value:101}),false);
  assert.equal(validGlassSettingsCommand('hoverEffects',{...command,value:1.5}),false);
  assert.equal(validGlassSettingsCommand('hoverEffects',{...command,component:'dock'}),false);
  assert.equal(validGlassSettingsCommand('hoverEffects',{...command,component:'dynamicIsland',key:'duration',value:80}),true);
  assert.equal(validGlassSettingsCommand('hoverEffects',{...command,key:'duration',value:79}),false);
  assert.equal(validGlassSettingsCommand('resetHoverEffects',{component:'organizer'}),true);
  assert.equal(validHostMessage({...state(),hoverEffects:{...hoverEffects,organizer:{whole:0,item:0,duration:301}}}),false);
  for(const component of glassComponents.filter(id=>id!=='dynamicIsland')){
    const markup=glassSettingsSection(component,component==='canvasSteam');
    assert.match(markup,new RegExp('data-hover-settings="'+component+'"'));
    for(const key of Object.keys(hoverDefaults(component)))assert.equal(markup.includes('data-hover-key="'+key+'"'),hoverKeys(component).includes(key));
  }
});

test('motion edits preview, commit and reset from the real settings page',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:30000,
},async()=>{
  const {fileURLToPath}=await import('node:url');
  const {createBrowserHarness,createFixturePage}=await import('./component-settings-browser.mjs');
  const output=fileURLToPath(new URL('../../../build-artifacts/native-rebuild/hover-settings-browser/',import.meta.url));
  const harness=await createBrowserHarness(output);
  try{
    const {context,page,report}=await createFixturePage(harness,{width:1280,height:800});
    try{
      const hoverEffects=Object.fromEntries(glassComponents.map(component=>[component,hoverDefaults(component)]));
      hoverEffects.organizer.item=34;
      await page.evaluate(message=>{componentFixture.prepare('organizer');componentFixture.navigate('organizer');componentFixture.receive(message);},{...state(),hoverEffects});
      const section=page.locator('[data-hover-settings="organizer"]');
      assert.equal(await section.isVisible(),true);
      assert.equal(await section.locator('[data-hover-number="whole"]').inputValue(),'40');
      assert.equal(await section.locator('[data-hover-number="item"]').inputValue(),'34');
      const slider=section.locator('[data-hover-key="whole"]');
      await slider.evaluate(el=>{for(const value of ['29','22','0']){el.value=value;el.dispatchEvent(new Event('input',{bubbles:true}));}});
      await page.clock.runFor(90);
      const last=()=>page.evaluate(()=>componentFixture.commands.at(-1));
      assert.deepEqual(await last(),{version:1,scope:'glass-settings',action:'hoverEffects',component:'organizer',key:'whole',value:0,final:false});
      await slider.dispatchEvent('change');
      assert.deepEqual(await last(),{version:1,scope:'glass-settings',action:'hoverEffects',component:'organizer',key:'whole',value:0,final:true});
      const duration=section.locator('[data-hover-number="duration"]');
      await duration.fill('220');await duration.press('Enter');
      assert.deepEqual(await last(),{version:1,scope:'glass-settings',action:'hoverEffects',component:'organizer',key:'duration',value:220,final:true});
      await section.locator('[data-hover-reset]').click();
      assert.deepEqual(await last(),{version:1,scope:'glass-settings',action:'resetHoverEffects',component:'organizer'});
      assert.equal(await section.locator('[data-hover-number="whole"]').inputValue(),'40');
      assert.equal(await section.locator('[data-hover-number="item"]').inputValue(),'100');
      assert.equal(await duration.inputValue(),'144');
      assert.deepEqual(report.errors,[]);
    }finally{await context.close();}
  }finally{await harness.close();}
});
