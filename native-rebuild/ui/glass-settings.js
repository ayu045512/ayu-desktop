// Material controls for the component shown on the settings page. Each
// component keeps its own values; the shell stores them and updates the material
// engine (apps/shell/glass_settings_session.cpp).
import {escapeHTML as h,toggle} from './dom.js';
import {t} from './localization.js';
import {acrylicKeys,glassComponents,glassRanges,glassDefaults,glassValue,cornerComponents,validMaterialTheme,validSelectionOutline,validGlassVariants,themeParameterKeys,hoverKeys,hoverDefaults,hoverRanges,validHoverValue} from './glass-settings-protocol.js';

// Shared by every page of this window: what the shell last reported.
const store={
  values:Object.fromEntries(glassComponents.map(component=>[component,glassDefaults()])),
  hover:Object.fromEntries(glassComponents.map(component=>[component,hoverDefaults(component)])),
  tab:'material',  // The group on show, kept across pages.
  variants:Object.fromEntries(glassComponents.map(component=>[component,false])),
  saved:true,theme:null,themeApplied:true,themeDraft:null,outline:{mode:0,colorA:0x7389ff,colorB:0x21d8c5},
};
export const blurGlassFor=component=>!!store.variants[component];
export const glassMaterialValue=(component,nativeMaterial)=>nativeMaterial==='frosted-glass'&&blurGlassFor(component)?'blur-glass':nativeMaterial;
const liquidCompatibilityNote=()=>t('当前兼容材质不采集桌面或壁纸。以下控件调节玻璃自身的色调、轮廓光泽、材质柔化及内阴影；真实背景折射系数和背景距离不可用。','This compatible material never captures the desktop or wallpaper. These controls adjust its tint, edge lighting, material softness, and inner shadow. Actual backdrop refraction and background gap are unavailable.');
const groups=()=>[
  ['material',t('玻璃材质','Glass material'),[
    ['refThickness',t('边缘厚度','Edge thickness')],
    ['refDispersion',t('边缘色散','Edge dispersion')],
    ['tint',t('色调','Tint')],['tintAlpha',t('色调浓度','Tint strength')],
    ['blurRadius',t('材质柔化半径','Material softness radius')],['blurEdge',t('柔化玻璃边缘','Soften glass edges')]]],
  ['lighting',t('光照','Lighting'),[
    ['glareAngle',t('光照角度','Light angle')],['glareFactor',t('高光强度','Highlight intensity')],
    ['glareRange',t('高光范围','Highlight range')],['glareHardness',t('高光硬度','Highlight hardness')],
    ['glareConvergence',t('高光聚拢度','Highlight concentration')],
    ['glareOppositeFactor',t('高光对侧强度','Opposite side highlight')]]],
  ['reflection',t('反射','Reflection'),[
    ['fresnelFactor',t('菲涅尔强度','Fresnel intensity')],['fresnelRange',t('菲涅尔范围','Fresnel range')],
    ['fresnelHardness',t('菲涅尔硬度','Fresnel hardness')]]],
  ['darkEdge',t('暗边','Dark edge'),[
    ['darkEdgeFactor',t('强度 (%)','Intensity (%)')],['darkEdgeWidth',t('宽度 (px)','Width (px)')],
    ['darkEdgeRange',t('截止范围 (%)','Coverage (%)')],['darkEdgeFade',t('渐隐比例 (%)','Fade (%)')],
    ['darkEdgeSoftness',t('边宽柔化 (px)','Softness (px)')],['darkEdgeLighting',t('受光权重 (%)','Light mix (%)')]]],
  ['shadow',t('内阴影','Inner shadow'),[
    ['shadowFactor',t('内阴影强度','Inner shadow intensity')],['shadowExpand',t('内阴影扩散','Inner shadow spread')],
    ['shadowX',t('阴影位置 X','Shadow offset X')],['shadowY',t('阴影位置 Y','Shadow offset Y')]]],
];
const frostRows=()=>[['frostTint',t('透光强度','Translucency')],['frostBlur',t('纹理柔化','Texture softness')],['frostBrightness',t('亮度','Brightness')]];
const blurRows=()=>[['blurTint',t('颜色','Tint')],['blurGlassOpacity',t('不透明度','Opacity')],['blurGlassSoftness',t('雾化柔度','Diffuse softness')],['blurGlassBrightness',t('亮度','Brightness')]];
const acrylicRows=()=>[
  ['acrylicColor',t('色调','Tint')],
  ['acrylicOpacity',t('色调浓度 (%)','Tint strength (%)')],
  ['acrylicBlur',t('纹理柔化 (%)','Texture softness (%)')],
  ['acrylicGrain',t('颗粒强度 (%)','Grain intensity (%)')],
];
const acrylicTitle=()=>t('亚克力材质','Acrylic');
const progress=(key,value)=>{const [min,max]=glassRanges[key];return (value-min)/(max-min)*100;};
const hex=values=>'#'+['tintRed','tintGreen','tintBlue'].map(key=>Math.round(values[key]).toString(16).padStart(2,'0')).join('');
const blurHex=values=>'#'+['blurGlassRed','blurGlassGreen','blurGlassBlue'].map(key=>Math.round(values[key]).toString(16).padStart(2,'0')).join('');
const acrylicHex=values=>'#'+values.acrylicColor.toString(16).padStart(6,'0');

function row(component,key,label,values) {
  const id=`glass-${component}-${key}`;
  if(key==='blurEdge')
    return `<div class="glass-settings__row"><span class="glass-settings__label">${h(label)}</span>${toggle(values.blurEdge,label,'blurEdge',false,true).replace('data-action=','data-glass-toggle=')}</div>`;
  if(key==='tint'||key==='blurTint'||key==='acrylicColor') {
    const color=key==='tint'?hex(values):key==='blurTint'?blurHex(values):acrylicHex(values);
    return `<div class="glass-settings__row"><label class="glass-settings__label" for="${id}">${h(label)}</label><input class="glass-settings__color" id="${id}" type="color" data-glass-color="${key}" value="${color}"></div>`;
  }
  const [min,max,step]=glassRanges[key],value=values[key];
  // One cell of the grid: name and value on a line, the slider under them.
  // .setting-range only lends the slider its look; the shared slider
  // controller (whole numbers only) is not attached to these inputs.
  return `<div class="setting-range glass-settings__row"><label class="glass-settings__label" for="${id}">${h(label)}</label><input class="setting-number glass-settings__number" type="number" data-glass-number="${key}" min="${min}" max="${max}" step="${step}" value="${value}" aria-label="${h(label)}"><input id="${id}" type="range" data-glass-key="${key}" min="${min}" max="${max}" step="${step}" value="${value}" aria-label="${h(label)}" style="--range-progress:${progress(key,value)}%"></div>`;
}

const hoverLabel=(key,component)=>key==='whole'&&component==='dynamicIsland'?t('\u6536\u8d77\u72b6\u6001\u60ac\u505c\u5e45\u5ea6 (%)','Compact hover strength (%)'):key==='whole'?t('\u6574\u4f53\u60ac\u505c\u5e45\u5ea6 (%)','Component hover strength (%)'):key==='item'?t('\u56fe\u6807 / \u5c01\u9762\u60ac\u505c\u5e45\u5ea6 (%)','Icon / cover hover strength (%)'):t('\u8fc7\u6e21\u65f6\u957f (ms)','Transition duration (ms)');
const hoverProgress=(key,value)=>(value-hoverRanges[key][0])/(hoverRanges[key][1]-hoverRanges[key][0])*100;
export function hoverSettingsSection(component){
  const keys=hoverKeys(component);if(!keys.length)return '';
  const values=store.hover[component],title=t('\u52a8\u6548\u8bbe\u7f6e','Motion settings'),reset=t('\u6062\u590d\u52a8\u6548\u9ed8\u8ba4\u503c','Restore motion defaults');
  return '<section class="glass-settings" data-hover-settings="'+component+'"><div class="glass-settings__head"><h2>'+h(title)+'</h2><button type="button" class="reset settings-reset-button" data-hover-reset aria-label="'+h(reset)+'"><span class="settings-reset-button__text">'+h(t('\u6062\u590d\u9ed8\u8ba4','Restore defaults'))+'</span></button></div><div class="glass-settings__panel"><div class="glass-settings__grid">'+keys.map(key=>{
    const [min,max]=hoverRanges[key],value=values[key],label=h(hoverLabel(key,component)),id='hover-'+component+'-'+key;
    return '<div class="setting-range glass-settings__row"><label class="glass-settings__label" for="'+id+'">'+label+'</label><input class="setting-number glass-settings__number" type="number" data-hover-number="'+key+'" min="'+min+'" max="'+max+'" step="1" value="'+value+'" aria-label="'+label+'"><input id="'+id+'" type="range" data-hover-key="'+key+'" min="'+min+'" max="'+max+'" step="1" value="'+value+'" aria-label="'+label+'" style="--range-progress:'+hoverProgress(key,value)+'%"></div>';
  }).join('')+'</div><p class="glass-settings__note">'+h(component==='dynamicIsland'?t('0% \u5173\u95ed\u6536\u8d77\u5f62\u6001\u7684\u60ac\u505c\u7f29\u653e\uff0c100% \u4e3a\u539f\u6709\u5e45\u5ea6\uff1b\u5c55\u5f00\u5f62\u6001\u4ecd\u7531\u539f\u6709\u8bbe\u7f6e\u63a7\u5236\u3002','0% disables compact hover scaling; 100% is the original strength. Expanded size remains controlled by its existing settings.'):keys.length===1&&keys[0]==='duration'?t('\u8c03\u6574\u7ec4\u4ef6\u8fc7\u6e21\u901f\u5ea6\uff0c\u6570\u503c\u8d8a\u5c0f\u52a8\u6548\u8d8a\u5feb\u3002','Smaller duration makes transitions faster.'):t('0% \u5173\u95ed\u76f8\u5e94\u7684\u7f29\u653e\uff0c100% \u4e3a\u539f\u6709\u5e45\u5ea6\uff1b\u65f6\u957f\u8d8a\u5c0f\u52a8\u6548\u8d8a\u5feb\u3002','0% disables the corresponding scaling; 100% is the original strength. Smaller duration is faster.'))+'</p><p class="glass-settings__note glass-settings__note--error" data-hover-status role="status"'+(store.saved?' hidden':'')+'>'+h(t('\u52a8\u6548\u8bbe\u7f6e\u672a\u80fd\u4fdd\u5b58\u3002','Motion settings could not be saved.'))+'</p></div></section>';
}

// The section a page puts below its material choice. sync() hides it while
// the component uses another material.
export function glassSettingsSection(component,shapeOnly=false) {
  const values=store.values[component],reset=t('恢复玻璃默认值','Restore glass defaults');
  // The corner radius applies to every material, so its block is always shown.
  const shape=cornerComponents.includes(component)?`<section class="glass-settings" data-glass-settings="${component}" data-glass-shape><div class="glass-settings__head"><h2>${t('外形','Shape')}</h2></div><div class="glass-settings__panel"><div class="glass-settings__grid">${row(component,'cornerRadius',t('圆角 (px)','Corner radius (px)'),values)}</div></div></section>`:'';
  const motion=component==='dynamicIsland'?'':hoverSettingsSection(component);
  if(shapeOnly)return shape+motion;
  return shape+motion+`<section class="glass-settings" data-glass-settings="${component}" hidden><div class="glass-settings__head"><h2 data-glass-title>${t('液态玻璃','Liquid glass')}</h2><button type="button" class="reset settings-reset-button" data-glass-reset aria-label="${h(reset)}" title="${h(reset)}"><span class="settings-reset-button__text">${t('恢复默认','Restore defaults')}</span></button></div>`+
    `<p class="glass-settings__note glass-settings__note--error" data-glass-status role="status"${store.saved?' hidden':''}>${t('未能保存，当前调整只在本次运行期间有效。','Could not save; the changes last only until ayu closes.')}</p>`+
    // One panel: the groups are tabs along its top, and the group on show
    // lays its controls out in two columns.
    `<div class="glass-settings__panel" data-glass-groups><p class="glass-settings__note">${h(liquidCompatibilityNote())}</p><div class="glass-settings__tabs" role="tablist">${groups().map(([id,label])=>
      `<button type="button" role="tab" data-glass-tab="${id}" aria-selected="${store.tab===id}">${h(label)}</button>`).join('')}</div>${groups().map(([id,label,rows])=>
      `<div class="glass-settings__grid" role="tabpanel" aria-label="${h(label)}" data-glass-group="${id}"${store.tab===id?'':' hidden'}>${rows.map(([key,text])=>row(component,key,text,values)).join('')}</div>`).join('')}</div>`+
    `<div class="glass-settings__panel" data-glass-frost hidden><div class="glass-settings__grid">${frostRows().map(([key,text])=>row(component,key,text,values)).join('')}</div><p class="glass-settings__note">${t('直接透出当前桌面，柔化仅作用于材质纹理，不采集壁纸或屏幕。','The current desktop shows through; softness affects only the material texture. No wallpaper or screen sampling.')}</p></div>`+
    `<div class="glass-settings__panel" data-glass-blur hidden><div class="glass-settings__grid">${blurRows().map(([key,text])=>row(component,key,text,values)).join('')}</div><p class="glass-settings__note">${t('柔和扩散的半透明玻璃；柔度调节材质本身，不采集桌面或壁纸。','A soft diffuse translucent surface. Softness affects its own material; no screen or wallpaper sampling.')}</p></div>`+
    `<div class="glass-settings__panel" data-glass-acrylic hidden><div class="glass-settings__grid">${acrylicRows().map(([key,text])=>row(component,key,text,values)).join('')}</div><p class="glass-settings__note">${t('直接透出当前桌面，柔化仅作用于材质纹理，不采集壁纸或屏幕。','The current desktop shows through; softness affects only the material texture. No wallpaper or screen sampling.')}</p></div></section>`;
}

// Nine original material palettes, not images or wallpapers. This preview
// uses the same base colour/opacity inputs as the corresponding native mode.
const palette=[
  [1,'澄澈','Crystal','liquid-glass',0xe0efff,100,104,84],
  [2,'雾蓝','Blue mist','blur-glass',0x86afdb,90,100,61],
  [3,'海盐','Sea salt','liquid-glass',0xa8ecdf,115,98,76],
  [4,'极夜','Midnight','frosted-glass',0x18233e,105,110,36],
  [5,'琉紫','Violet glass','acrylic',0x7050a2,115,104,47],
  [6,'桃雾','Peach haze','liquid-glass',0xffafbe,88,105,74],
  [7,'琥珀','Amber','acrylic',0xd3a66b,110,103,45],
  [8,'松墨','Pine fog','blur-glass',0x3f7968,96,100,44],
  [9,'银霜','Silver frost','acrylic',0xbec8d2,65,110,58],
];
const defaultDetail=material=>material==='liquid-glass'?25:material==='blur-glass'?85:material==='acrylic'?12:60;
const presetValue=entry=>({preset:entry[0],material:entry[3],color:entry[4],saturation:entry[5],brightness:entry[6],transparency:entry[7],detail:entry[0]===4?80:defaultDetail(entry[3])});
const normalizeTheme=theme=>theme?{...theme,detail:theme.detail??defaultDetail(theme.material)}:null;
const initialTheme=()=>presetValue(palette[0]);
const materialLabel=material=>material==='frosted-glass'?t('磨砂玻璃','Frosted glass'):material==='blur-glass'?t('毛玻璃','Blur glass'):material==='acrylic'?t('亚克力','Acrylic'):t('液态玻璃','Liquid glass');
const cssHex=color=>'#'+color.toString(16).padStart(6,'0');
function effectiveThemeColor(theme){
  const channels=[(theme.color>>16)&255,(theme.color>>8)&255,theme.color&255],gray=channels[0]*.299+channels[1]*.587+channels[2]*.114;
  return channels.map(value=>Math.round(Math.min(255,Math.max(0,(gray+(value-gray)*theme.saturation/100)*theme.brightness/100))));
}
function previewStyle(theme) {
  const values=themeValues(theme),material=theme.material;
  let [r,g,b]=effectiveThemeColor(theme),alpha=(100-theme.transparency)/100,detail=theme.detail??defaultDetail(material);
  if(material==='frosted-glass'){alpha=Math.min(1,alpha*(100-values.frostTint)/30);detail=values.frostBlur;[r,g,b]=[r,g,b].map(v=>Math.min(255,Math.round(v*values.frostBrightness/50)));}
  if(material==='liquid-glass'){alpha=values.tintAlpha<=.84?alpha*values.tintAlpha/.84:alpha+(1-alpha)*(values.tintAlpha-.84)/.16;[r,g,b]=[values.tintRed,values.tintGreen,values.tintBlue];detail=(values.refThickness-1)/.79;}
  if(material==='blur-glass'){alpha=values.blurGlassOpacity;detail=values.blurGlassSoftness;[r,g,b]=[values.blurGlassRed,values.blurGlassGreen,values.blurGlassBlue].map(v=>Math.min(255,Math.round(v*(.45+values.blurGlassBrightness*.0095))));}
  if(material==='acrylic'){alpha=values.acrylicOpacity/100;detail=values.acrylicGrain;[r,g,b]=[(values.acrylicColor>>16)&255,(values.acrylicColor>>8)&255,values.acrylicColor&255];}
  return `--theme-preview-color:rgba(${r},${g},${b},${alpha});--theme-preview-opaque:rgb(${r},${g},${b});--theme-preview-detail:${detail}`;
}
function themeValues(theme) {
  const values=glassDefaults(),color=effectiveThemeColor(theme),opacity=(100-theme.transparency)/100;
  [values.tintRed,values.tintGreen,values.tintBlue]=color;
  [values.blurGlassRed,values.blurGlassGreen,values.blurGlassBlue]=color;
  values.tintAlpha=.84;values.acrylicColor=(color[0]<<16)|(color[1]<<8)|color[2];
  values.acrylicOpacity=100-theme.transparency;values.blurGlassOpacity=opacity;values.blurGlassBrightness=50;
  values.frostBrightness=Math.min(100,theme.brightness/2);
  if(theme.material==='liquid-glass')values.refThickness=glassValue('refThickness',1+.79*theme.detail);
  if(theme.material==='frosted-glass')values.frostBlur=theme.detail;
  if(theme.material==='blur-glass')values.blurGlassSoftness=theme.detail;
  if(theme.material==='acrylic')values.acrylicGrain=theme.detail;
  return {...values,...theme.parameters};
}
function themePaletteRows(draft,material){
  const label=t('饱和度 (%)','Saturation (%)');
  const saturation=`<div class="setting-range glass-settings__row"><label class="glass-settings__label" for="theme-saturation-${material}">${h(label)}</label><input class="setting-number glass-settings__number" type="number" data-theme-field="saturation" min="0" max="200" step="1" value="${draft.saturation}" aria-label="${h(label)}"><input id="theme-saturation-${material}" type="range" data-theme-field="saturation" min="0" max="200" step="1" value="${draft.saturation}" aria-label="${h(label)}" style="--range-progress:${draft.saturation/2}%"></div>`;
  const color=`<div class="glass-settings__row"><label class="glass-settings__label" for="theme-frost-color">${t('色调','Tint')}</label><input class="glass-settings__color" id="theme-frost-color" type="color" data-theme-field="color" value="${cssHex(draft.color)}"></div>`;
  return (material==='frosted-glass'?color:'')+saturation;
}
function themeOptics(draft){
  const values=themeValues(draft),renderRows=rows=>rows.map(([key,label])=>row('globalTheme',key,label,values)).join('');
  return `<section class="glass-settings" data-theme-optics><div class="glass-settings__head"><h2 data-theme-optics-title>${materialLabel(draft.material)}</h2><button type="button" class="reset settings-reset-button" data-theme-optics-reset><span class="settings-reset-button__text">${t('恢复默认','Restore defaults')}</span></button></div>
  <div class="glass-settings__panel" data-theme-optics-mode="liquid-glass"><p class="glass-settings__note">${h(liquidCompatibilityNote())}</p><div class="glass-settings__tabs" role="tablist">${groups().map(([id,label])=>`<button type="button" role="tab" data-glass-tab="${id}" aria-selected="${store.tab===id}">${h(label)}</button>`).join('')}</div>${groups().map(([id,label,rows])=>`<div class="glass-settings__grid" role="tabpanel" aria-label="${h(label)}" data-glass-group="${id}"${store.tab===id?'':' hidden'}>${renderRows(rows)}${id==='material'?themePaletteRows(draft,'liquid-glass'):''}</div>`).join('')}</div>
  ${[['frosted-glass',frostRows()],['blur-glass',blurRows()],['acrylic',acrylicRows()]].map(([mode,rows])=>`<div class="glass-settings__panel" data-theme-optics-mode="${mode}"><div class="glass-settings__grid">${renderRows(rows)}${themePaletteRows(draft,mode)}</div></div>`).join('')}</section>`;
}
function themePreview(theme){return `<span class="global-theme-preview" data-preview-material="${theme.material}" style="${previewStyle(theme)}"><span class="global-theme-preview__clock">09:41</span><span class="global-theme-preview__ring"><i></i><i></i><i></i><i></i></span><span class="global-theme-preview__dock"><i></i><i></i><i></i><i></i></span></span>`;}
export function globalMaterialThemeSection() {
  const draft=store.themeDraft||store.theme||initialTheme();
  return `<section class="global-material-theme" data-global-material-theme>
    <div class="glass-settings__head"><h2>${t('全局材质主题','Global material themes')}</h2></div>
    <p class="global-theme-caption">${t('选择主题会统一更新支持材质的组件，不改变桌面布局、壁纸或开关状态。之后仍可以单独调整每个组件。','A theme updates every compatible component surface without changing layout, wallpaper, or whether a component is enabled. Individual settings remain editable.')}</p>
    <div class="global-theme-grid">${palette.map(entry=>{const preset=presetValue(entry);return `<button type="button" class="global-theme-card" data-theme-preset="${entry[0]}" aria-pressed="${store.theme?.preset===entry[0]}">${themePreview(preset)}<strong>${h(t(entry[1],entry[2]))}</strong><small>${h(materialLabel(preset.material))}</small></button>`;}).join('')}</div>
    <div class="global-theme-custom">
      <h3>${t('自定义材质','Custom material')}</h3>
      <label>${t('材质','Material')}<select data-theme-field="material" aria-label="${h(t('材质','Material'))}"><option value="liquid-glass">${t('液态玻璃','Liquid glass')}</option><option value="frosted-glass">${t('磨砂玻璃','Frosted glass')}</option><option value="blur-glass">${t('毛玻璃','Blur glass')}</option><option value="acrylic">${t('亚克力','Acrylic')}</option></select></label>



      ${themeOptics(draft)}
      <div data-theme-custom-preview>${themePreview(draft)}</div>
      <p class="global-theme-live-note">${t('调整即时预览，完成后自动保存。','Changes preview instantly and save automatically.')}</p>
    </div>
    <p role="status" class="global-theme-status" data-theme-status hidden></p>
  </section>`;
}
export function globalSelectionOutlineSection() {
  const outline=store.outline;
  return `<section class="global-material-theme global-outline-settings" data-global-selection-outline>
    <div class="glass-settings__head"><h2>${t('选中描边','Selection outline')}</h2></div>
    <p class="global-theme-caption">${t('此设置独立于主题，切换主题不会改变描边。','This setting is independent of themes.')}</p>
    <div class="global-theme-custom">
      <label>${t('描边模式','Outline mode')}<select data-outline-field="mode" aria-label="${h(t('描边模式','Outline mode'))}"><option value="0">${t('关闭','Off')}</option><option value="1">${t('渐变','Gradient')}</option><option value="2">${t('单色','Solid')}</option></select></label>
      <label data-outline-color-a>${t('颜色一','Color one')}<input type="color" data-outline-field="colorA" value="${cssHex(outline.colorA)}"></label>
      <label data-outline-color-b>${t('颜色二','Color two')}<input type="color" data-outline-field="colorB" value="${cssHex(outline.colorB)}"></label>
      <div class="global-outline-preview" data-outline-preview style="--outline-a:${cssHex(outline.colorA)};--outline-b:${cssHex(outline.colorB)}" data-outline-mode="${outline.mode}">${t('预览','Preview')}</div>
    </div>
  </section>`;
}
// send(action,fields) posts one "glass-settings" command.
export function mountGlassSettings(root,{send,isLiquid=()=>true,isFrosted=()=>false,isAcrylic=()=>false}) {
  const hoverPending=new Map();
  const paintHover=(section,except)=>{
    const component=section.dataset.hoverSettings,values=store.hover[component];
    for(const input of section.querySelectorAll('[data-hover-key],[data-hover-number]')){
      const key=input.dataset.hoverKey||input.dataset.hoverNumber;
      if(input!==except)input.value=String(values[key]);
      if(input.dataset.hoverKey)input.style.setProperty('--range-progress',hoverProgress(key,values[key])+'%');
    }
    section.querySelector('[data-hover-status]').hidden=store.saved;
  };
  const settleHover=(id)=>{
    const pending=hoverPending.get(id);if(!pending)return;
    clearTimeout(pending.preview);clearTimeout(pending.settle);hoverPending.delete(id);
    const [component,key]=id.split(':');
    send('hoverEffects',{component,key,value:store.hover[component][key],final:true});
  };
  const handleHover=(target,final)=>{
    const section=target.closest?.('[data-hover-settings]'),key=target.dataset?.hoverKey||target.dataset?.hoverNumber;
    if(!section||!key)return false;
    const component=section.dataset.hoverSettings,id=component+':'+key,raw=target.valueAsNumber;
    if(!validHoverValue(key,raw)){if(final){paintHover(section);settleHover(id);}return true;}
    store.hover[component][key]=raw;paintHover(section,final?undefined:target);
    if(final){if(!hoverPending.has(id))hoverPending.set(id,{});settleHover(id);return true;}
    const pending=hoverPending.get(id)||{};
    if(!pending.preview)pending.preview=setTimeout(()=>{pending.preview=0;send('hoverEffects',{component,key,value:store.hover[component][key],final:false});},80);
    clearTimeout(pending.settle);pending.settle=setTimeout(()=>settleHover(id),350);hoverPending.set(id,pending);
    return true;
  };
  const queued=new Map();  // Values still being dragged, newest per control.
  let frame=0,active='',asked=false,themeDirty=false,themePending='',themeTimer=0,themeSettle=0;
  const themeSignature=theme=>theme?JSON.stringify([theme.preset,theme.material,theme.color,theme.saturation,theme.brightness,theme.transparency,theme.detail,Object.entries(theme.parameters||{}).sort(([a],[b])=>a.localeCompare(b))]):'';
  const sectionOf=target=>target.closest?.('[data-glass-settings]');
  const flush=()=>{
    frame=0;
    for(const [id,value] of queued){const [component,key]=id.split(':');send('set',{component,key,value,final:false});}
    queued.clear();
  };
  const post=(component,key,value,final)=>{
    store.values[component][key]=value;
    if(final){queued.delete(`${component}:${key}`);send('set',{component,key,value,final:true});return;}
    queued.set(`${component}:${key}`,value);
    frame||=requestAnimationFrame(flush);
  };
  const show=(section,key,value,except)=>{
    const slider=section.querySelector(`[data-glass-key="${key}"]`),number=section.querySelector(`[data-glass-number="${key}"]`);
    if(slider&&slider!==except){slider.value=String(value);}
    if(slider)slider.style.setProperty('--range-progress',`${progress(key,value)}%`);
    if(number&&number!==except)number.value=String(value);
  };
  const paint=section=>{
    const component=section.dataset.glassSettings,values=store.values[component];
    const acrylic=!!isAcrylic(component),liquid=!acrylic&&!!isLiquid(component),blur=!acrylic&&!liquid&&blurGlassFor(component),frosted=!acrylic&&!liquid&&!blur&&!!isFrosted(component);
    const visible=liquid||frosted||blur||acrylic;
    if(section.hasAttribute('data-glass-shape')){if(active!==`${component}:cornerRadius`)show(section,'cornerRadius',values.cornerRadius);return;}
    // Another material: the whole block, heading included, stays off the page.
    section.hidden=!visible;
    const wrapper=section.closest('[data-glass-wrap]');
    if(wrapper)wrapper.hidden=!visible;
    section.querySelector('[data-glass-groups]').hidden=!liquid;
    section.querySelector('[data-glass-frost]').hidden=!frosted;
    section.querySelector('[data-glass-blur]').hidden=!blur;
    section.querySelector('[data-glass-acrylic]').hidden=!acrylic;
    section.querySelector('[data-glass-title]').textContent=acrylic?acrylicTitle():blur?t('毛玻璃','Blur glass'):frosted?t('磨砂玻璃','Frosted glass'):t('液态玻璃','Liquid glass');
    const resetLabel=acrylic?t('恢复亚克力材质默认值','Restore acrylic defaults'):t('恢复玻璃默认值','Restore glass defaults');
    const resetButton=section.querySelector('[data-glass-reset]');
    resetButton.title=resetLabel;
    resetButton.setAttribute('aria-label',resetLabel);
    section.querySelector('[data-glass-status]').hidden=store.saved||!visible;
    for(const tab of section.querySelectorAll('[data-glass-tab]'))tab.setAttribute('aria-selected',String(tab.dataset.glassTab===store.tab));
    for(const group of section.querySelectorAll('[data-glass-group]'))group.hidden=group.dataset.glassGroup!==store.tab;
    for(const key of Object.keys(glassRanges))if(active!==`${component}:${key}`)show(section,key,values[key]);
    for(const picker of section.querySelectorAll('[data-glass-color]')) {
      const key=picker.dataset.glassColor;
      if(active!==`${component}:${key}`)picker.value=key==='tint'?hex(values):key==='blurTint'?blurHex(values):acrylicHex(values);
    }
    const edge=section.querySelector('[data-glass-toggle]');
    if(edge){edge.classList.toggle('checked',values.blurEdge);edge.setAttribute('aria-checked',String(values.blurEdge));}
  };
  const paintGlobal=()=>{
    // Carry the separately persisted outline opt-in to this manager's existing
    // selection controls, without recolouring or animating the whole workspace.
    const docEl=root.ownerDocument?.documentElement??globalThis.document?.documentElement;
    if(docEl){
      docEl.dataset.ayuSelectionOutline=String(store.outline.mode);
      docEl.style.setProperty('--ayu-outline-a',cssHex(store.outline.colorA));
      docEl.style.setProperty('--ayu-outline-b',cssHex(store.outline.colorB));
    }
    const draft=store.themeDraft||store.theme||initialTheme();
    for(const section of root.querySelectorAll('[data-global-material-theme]')){
      for(const button of section.querySelectorAll('[data-theme-preset]'))button.setAttribute('aria-pressed',String(Number(button.dataset.themePreset)===draft.preset&&!!(store.theme||themeDirty||themePending)));
      for(const field of section.querySelectorAll('[data-theme-field]')){
        const key=field.dataset.themeField,value=key==='color'?cssHex(draft[key]):String(draft[key]);
        if(field.value!==value&&!(field===document.activeElement&&field.type==='number')){field.value=value;if(field.tagName==='SELECT')field.setAttribute('value',value);}
        if(key==='saturation'&&field.type==='range')field.style.setProperty('--range-progress',draft.saturation/2+'%');
      }

      const optics=section.querySelector('[data-theme-optics]');
      if(optics){
        const values=themeValues(draft);
        optics.querySelector('[data-theme-optics-title]').textContent=materialLabel(draft.material);
        for(const panel of optics.querySelectorAll('[data-theme-optics-mode]'))panel.hidden=panel.dataset.themeOpticsMode!==draft.material;
        for(const tab of optics.querySelectorAll('[data-glass-tab]'))tab.setAttribute('aria-selected',String(tab.dataset.glassTab===store.tab));
        for(const group of optics.querySelectorAll('[data-glass-group]'))group.hidden=group.dataset.glassGroup!==store.tab;
        for(const key of Object.keys(glassRanges))show(optics,key,values[key],document.activeElement?.matches?.('[data-glass-number]')?document.activeElement:undefined);
        for(const picker of optics.querySelectorAll('[data-glass-color]'))if(picker!==document.activeElement)picker.value=cssHex(draft.color);
        const edge=optics.querySelector('[data-glass-toggle]');edge.classList.toggle('checked',values.blurEdge);edge.setAttribute('aria-checked',String(values.blurEdge));
      }
      const preview=section.querySelector('[data-theme-custom-preview] .global-theme-preview');
      if(preview){preview.dataset.previewMaterial=draft.material;preview.setAttribute('style',previewStyle(draft));}
      const status=section.querySelector('[data-theme-status]');
      if(status){status.hidden=store.saved&&store.themeApplied;status.textContent=!store.themeApplied?t('部分组件未能切换材质，请重试或查看组件设置。','Some components could not change materials. Try again or inspect their settings.'):t('主题未能保存。','The theme could not be saved.');}
    }
    for(const section of root.querySelectorAll('[data-global-selection-outline]')){
      const outline=store.outline;
      for(const field of section.querySelectorAll('[data-outline-field]')){const key=field.dataset.outlineField,value=key==='mode'?String(outline[key]):cssHex(outline[key]);if(field.value!==value){field.value=value;if(field.tagName==='SELECT')field.setAttribute('value',value);}}
      section.querySelector('[data-outline-color-a]').hidden=outline.mode===0;
      section.querySelector('[data-outline-color-b]').hidden=outline.mode!==1;
      const preview=section.querySelector('[data-outline-preview]');preview.dataset.outlineMode=String(outline.mode);preview.style.setProperty('--outline-a',cssHex(outline.colorA));preview.style.setProperty('--outline-b',cssHex(outline.colorB));
    }
  };
  const sync=()=>{
    if(themeDirty&&!root.querySelector('[data-global-material-theme]')&&store.themeDraft)sendTheme(store.themeDraft,true);
    const sections=root.querySelectorAll('[data-glass-settings]');
    for(const section of sections)paint(section);
    // The shell reports the state when the page loads; ask once if a page
    // with these controls is on screen before any report arrived.
    paintGlobal();
    const motionSections=root.querySelectorAll("[data-hover-settings]");
    for(const section of motionSections)paintHover(section,document.activeElement?.matches?.("[data-hover-number]")?document.activeElement:undefined);
    if((sections.length||motionSections.length||root.querySelector('[data-global-material-theme],[data-global-selection-outline]'))&&!asked){asked=true;send('snapshot',{});}
  };
  const color=(target,final)=>{
    const section=sectionOf(target),match=/^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(target.value);
    if(!section||!match)return;
    const component=section.dataset.glassSettings;
    if(target.dataset.glassColor==='acrylicColor'){
      post(component,'acrylicColor',parseInt(target.value.slice(1),16),final);
      return;
    }
    const keys=target.dataset.glassColor==='blurTint'?['blurGlassRed','blurGlassGreen','blurGlassBlue']:['tintRed','tintGreen','tintBlue'];
    // Flush both preceding channels before the final persisted value.
    if(final){keys.slice(0,2).forEach((key,index)=>post(component,key,parseInt(match[index+1],16),false));flush();post(component,keys[2],parseInt(match[3],16),true);}
    else keys.forEach((key,index)=>post(component,key,parseInt(match[index+1],16),false));
  };
  const globalInput=(target,final)=>{
    const themeKey=target.dataset?.themeField,outlineKey=target.dataset?.outlineField;
    if(themeKey){
      if(themeKey==='material'&&!final)return true;
      const current=store.themeDraft||store.theme||initialTheme(),draft={...current,preset:0};
      const raw=themeKey==='color'?parseInt(target.value.slice(1),16):themeKey==='material'?target.value:target.valueAsNumber;
      if(themeKey==='saturation'&&(!Number.isFinite(raw)||(!final&&(raw<0||raw>200))))return true;
      draft[themeKey]=themeKey==='saturation'?Math.round(Math.min(200,Math.max(0,raw))):raw;
      if(themeKey==='material'&&draft.material!==current.material){draft.detail=defaultDetail(draft.material);delete draft.parameters;}
      else if(themeKey!=='material')clearThemeColors(draft);
      if(validMaterialTheme(draft))applyTheme(draft,final);
      return true;
    }
    if(outlineKey){
      const outline={...store.outline,[outlineKey]:outlineKey==='mode'?Number(target.value):parseInt(target.value.slice(1),16)};
      if(validSelectionOutline(outline)){store.outline=outline;paintGlobal();if(final)send('outline',outline);}
      return true;
    }
    return false;
  };
  const clearThemeColors=draft=>{
    const params={...draft.parameters};
    for(const key of ['tintRed','tintGreen','tintBlue','blurGlassRed','blurGlassGreen','blurGlassBlue','acrylicColor'])delete params[key];
    draft.parameters=params;
  };
  const sendTheme=(theme,final)=>{
    if(final){clearTimeout(themeTimer);clearTimeout(themeSettle);themeTimer=themeSettle=0;themeDirty=false;themePending=themeSignature(theme);}
    if(send('theme',{...theme,final})===false&&final){themePending='';store.themeDraft=store.theme;paintGlobal();}
  };
  const applyTheme=(theme,final=true)=>{
    if(!validMaterialTheme(theme))return;
    const values=themeValues(theme);
    const draft={...theme,parameters:Object.fromEntries(themeParameterKeys(theme.material).map(key=>[key,values[key]]))};
    store.themeDraft=draft;themeDirty=true;paintGlobal();
    if(final){sendTheme(draft,true);return;}
    if(!themeTimer)themeTimer=setTimeout(()=>{themeTimer=0;sendTheme(store.themeDraft,false);},80);
    clearTimeout(themeSettle);themeSettle=setTimeout(()=>sendTheme(store.themeDraft,true),350);
  };
  const themeOpticInput=(target,final)=>{
    const optics=target.closest?.('[data-theme-optics]');if(!optics||target.dataset.themeField)return false;
    const draft={...store.themeDraft||store.theme||initialTheme(),preset:0},values=themeValues(draft);
    const update={...draft.parameters},colorKey=target.dataset.glassColor;
    if(colorKey){
      const match=/^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(target.value);if(!match)return true;
      draft.color=parseInt(target.value.slice(1),16);
      draft.parameters=update;clearThemeColors(draft);
      if(validMaterialTheme(draft))applyTheme(draft,final);
      return true;
    }else if(target.matches('[data-glass-toggle]'))update.blurEdge=!values.blurEdge;
    else {
      const key=target.dataset.glassKey||target.dataset.glassNumber;if(!key)return true;
      const raw=target.valueAsNumber;
      if(!Number.isFinite(raw)){if(final)show(optics,key,values[key]);return true;}
      if(!final&&(raw<glassRanges[key][0]||raw>glassRanges[key][1]))return true;
      update[key]=glassValue(key,raw);show(optics,key,update[key],final?undefined:target);
    }
    draft.parameters=update;if(validMaterialTheme(draft))applyTheme(draft,final);
    return true;
  };
  const input=event=>{if(handleHover(event.target,false))return;if(themeOpticInput(event.target,false))return;
    if(globalInput(event.target,false))return;
    const target=event.target,section=sectionOf(target);if(!section)return;
    const component=section.dataset.glassSettings;
    if(target.matches('[data-glass-color]')){active=`${component}:${target.dataset.glassColor}`;color(target,false);return;}
    const key=target.dataset.glassKey||target.dataset.glassNumber;if(!key)return;
    const raw=target.valueAsNumber;
    if(!Number.isFinite(raw)||raw<glassRanges[key][0]||raw>glassRanges[key][1])return;  // Still being typed.
    active=`${component}:${key}`;
    const value=glassValue(key,raw);show(section,key,value,target);post(component,key,value,false);
  };
  const change=event=>{if(handleHover(event.target,true))return;if(themeOpticInput(event.target,true))return;
    if(globalInput(event.target,true))return;
    const target=event.target,section=sectionOf(target);if(!section)return;
    const component=section.dataset.glassSettings;
    if(target.matches('[data-glass-color]')){color(target,true);active='';return;}
    const key=target.dataset.glassKey||target.dataset.glassNumber;if(!key)return;
    active='';
    const raw=target.valueAsNumber;
    if(!Number.isFinite(raw)){show(section,key,store.values[component][key]);return;}
    const value=glassValue(key,raw);show(section,key,value);post(component,key,value,true);
  };
  const reset=(component,target)=>{
    if(!glassComponents.includes(component))return false;
    const applies=key=>!target||(target==='acrylic')===acrylicKeys.includes(key);
    const matches=id=>id.startsWith(`${component}:`)&&applies(id.slice(component.length+1));
    for(const id of [...queued.keys()])if(matches(id))queued.delete(id);
    if(matches(active))active='';
    for(const [key,value] of Object.entries(glassDefaults()))if(applies(key))store.values[component][key]=value;
    sync();
    return send('reset',target?{component,target}:{component});
  };
  const click=event=>{
    const hoverReset=event.target.closest('[data-hover-reset]');
    if(hoverReset){
      const section=hoverReset.closest('[data-hover-settings]'),component=section.dataset.hoverSettings;
      for(const [id,pending] of hoverPending)if(id.startsWith(component+':')){clearTimeout(pending.preview);clearTimeout(pending.settle);hoverPending.delete(id);}
      store.hover[component]=hoverDefaults(component);paintHover(section);send('resetHoverEffects',{component});return;
    }
    const preset=event.target.closest('[data-theme-preset]');if(preset){const entry=palette.find(value=>value[0]===Number(preset.dataset.themePreset));if(entry){const draft=presetValue(entry),values=themeValues(draft);applyTheme({...draft,parameters:Object.fromEntries(themeParameterKeys(draft.material).map(key=>[key,values[key]]))});}return;}
    if(event.target.closest('[data-theme-optics]')){
      const tab=event.target.closest('[data-glass-tab]');if(tab){store.tab=tab.dataset.glassTab;paintGlobal();return;}
      if(event.target.closest('[data-theme-optics-reset]')){
        const draft={...store.themeDraft||store.theme||initialTheme(),preset:0,saturation:100,brightness:100},values=glassDefaults();
        draft.color=draft.material==='acrylic'?values.acrylicColor:draft.material==='blur-glass'?parseInt(blurHex(values).slice(1),16):parseInt(hex(values).slice(1),16);
        draft.parameters=Object.fromEntries(themeParameterKeys(draft.material).map(key=>[key,values[key]]));applyTheme(draft,true);return;
      }
      const toggle=event.target.closest('[data-glass-toggle]');if(toggle)themeOpticInput(toggle,true);
      return;
    }
    const section=sectionOf(event.target);if(!section)return;
    const component=section.dataset.glassSettings;
    if(event.target.closest('[data-glass-reset]')){reset(component,isAcrylic(component)?'acrylic':'glass');return;}
    const tab=event.target.closest('[data-glass-tab]');
    if(tab){store.tab=tab.dataset.glassTab;sync();return;}
    if(event.target.closest('[data-glass-toggle]')){post(component,'blurEdge',!store.values[component].blurEdge,true);paint(section);}
  };
  const key=event=>{
    if(event.key==='Enter'&&event.target.matches?.('[data-hover-number],[data-glass-number],input[type="number"][data-theme-field]')){event.preventDefault();event.target.blur();}
  };
  root.addEventListener('input',input);root.addEventListener('change',change);root.addEventListener('click',click);
  root.addEventListener('keydown',key);
  return {
    receive(message) {
      asked=true;store.saved=message.saved;
      if(message.hoverEffects)for(const component of glassComponents){
        const next={...message.hoverEffects[component]};
        for(const id of hoverPending.keys())if(id.startsWith(component+':')){const key=id.split(':')[1];next[key]=store.hover[component][key];}
        store.hover[component]=next;
      }
      if(Object.hasOwn(message,'theme')){
        store.theme=normalizeTheme(message.theme);store.themeApplied=message.themeApplied;
        if(!themeDirty&&(!themePending||themePending===themeSignature(store.theme))){store.themeDraft=store.theme;themePending='';}
      }
      if(validGlassVariants(message.variants))store.variants=message.variants;
      if(validSelectionOutline(message.outline))store.outline=message.outline;
      for(const component of glassComponents) {
        const next={...glassDefaults(),...message.components[component]};
        // A control still in the hand keeps its newer value.
        for(const id of queued.keys())if(id.startsWith(`${component}:`)){const name=id.slice(component.length+1);next[name]=store.values[component][name];}
        if(active.startsWith(`${component}:`)) {
          const name=active.slice(component.length+1);
          for(const kept of name==='tint'?['tintRed','tintGreen','tintBlue']:name==='blurTint'?['blurGlassRed','blurGlassGreen','blurGlassBlue']:[name])next[kept]=store.values[component][kept];
        }
        store.values[component]=next;
      }
      sync();
    },
    sync,reset,
    dispose() {
      for(const id of [...hoverPending.keys()])settleHover(id);
      if(themeDirty&&store.themeDraft)sendTheme(store.themeDraft,true);
      clearTimeout(themeTimer);clearTimeout(themeSettle);themeTimer=themeSettle=0;
      if(frame)cancelAnimationFrame(frame);frame=0;queued.clear();
      root.removeEventListener('input',input);root.removeEventListener('change',change);root.removeEventListener('click',click);
      root.removeEventListener('keydown',key);
    },
  };
}
// The values shown for a component; tests and pages read, never write.
export const glassSettingsValues=component=>({...store.values[component]});
