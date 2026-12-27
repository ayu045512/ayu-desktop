import {escapeHTML as h} from './dom.js';
import {t} from './localization.js';
import {settingsFrame,settingsGroup,settingsSelect,syncSettingsSelect} from './settings-frame.js';
import {glassSettingsSection,glassMaterialValue} from './glass-settings.js';

export const canvasIds=['canvasRing','canvasSystem','canvasSteam','canvasGameCover','canvasContainer'];
const materialIds=['liquid-glass','frosted-glass','blur-glass','acrylic','none'];
const maxSteamFolders=32;
const geometryLimits={
 canvasRing:[240,1000,240,1000], canvasSystem:[140,1400,120,700],
 canvasSteam:[300,1600,220,1100], canvasGameCover:[140,1600,160,1100], canvasContainer:[120,1200,112,1000],
};
const systemIds=['recycle','bluetooth','wifi','volume','battery','brightness','network','settings','mute','airplane',
 'ethernet','display','storage','datetime','vpn','hotspot','apps','accessibility','notifications','updates',
 'power','taskmanager','devicemanager','clipboard'];
const systemEnglish=['Recycle bin','Bluetooth','Wi-Fi','Volume','Battery','Brightness','Network','Settings','Mute status','Airplane mode',
 'Ethernet','Display resolution','System drive space','Date and time','VPN','Mobile hotspot','Apps','Accessibility','Notifications','Windows Update',
 'Power and sleep','Task Manager','Device Manager','Clipboard'];
const titles={
 canvasRing:['环形应用选择器','Ring app selector','自定义八个应用槽位和顺序。','Customize the eight app slots and their order.'],
 canvasSystem:['系统快捷组件','System shortcuts','选择单项、双项或三项样式，调整显示功能和顺序。','Choose one-, two-, or three-function styles and arrange the displayed shortcuts.'],
 canvasSteam:['游戏墙','Game wall','自动读取本地游戏文件夹和 Steam 游戏库，自定义封面、显示和顺序。','Import local game folders and Steam libraries, customize cover art and ordering.'],
 canvasGameCover:['游戏展示卡','Game cover card','每张卡独立显示一个游戏封面，支持本地启动程序和 Steam，可添加多张。','Show one game cover per card, from a local launch program or Steam; add multiple independent cards.'],
 canvasContainer:['灵动收纳盒','Dynamic storage box','映射本地文件夹或添加本地项目，支持网格、列表和文件夹快览。','Map a local folder or add local projects in a grid, list, or quick folder preview.'],
};
export function canvasMaterials(){return [
 ['liquid-glass',t('液态玻璃','Liquid glass')],
 ['frosted-glass',t('磨砂玻璃','Frosted glass')],
 ['blur-glass',t('毛玻璃','Blurred glass')],
 ['acrylic',t('亚克力材质','Acrylic')],
 ['none',t('无材质','No material')],
];}
export function syncCanvasMaterial(root,id,widgetState){
 if(!canvasIds.includes(id))return;
 syncSettingsSelect(root,'canvas-material-'+id,glassMaterialValue(id,widgetState?.material??'liquid-glass'),canvasMaterials(),widgetState?.status==='saving');
}

const object=value=>!!value&&typeof value==='object'&&!Array.isArray(value);
const keys=(value,expected)=>object(value)&&Object.keys(value).length===expected.length&&expected.every(k=>Object.hasOwn(value,k));
const int=(v,min,max)=>Number.isInteger(v)&&v>=min&&v<=max;
const text=(v,max,min=0)=>typeof v==='string'&&v.length>=min&&v.length<=max&&!v.includes('\u0000');
const localPath=(v,empty=false)=>text(v,32760)&&(empty&&v===''||/^[A-Za-z]:[\\/]/.test(v));
const appId=v=>typeof v==='string'&&/^[1-9][0-9]{0,9}$/.test(v)&&Number(v)<=4294967295;
const wallId=v=>appId(v)||typeof v==='string'&&v.startsWith('local-')&&appId(v.slice(6));
const distinct=(items,key)=>new Set(items.map(key)).size===items.length;
const safeName=v=>text(v,64,1)&&v.trim().length>0&&!/[\u0000-\u001f]/.test(v);
const bool=v=>typeof v==='boolean';

export const validCanvasCommand=(id,action,value,length)=>canvasIds.includes(id)&&(
 (action==='configure'&&length===2)||(action==='enabled'&&length===3&&bool(value))||
 (action==='material'&&length===3&&materialIds.includes(value)));
const instanceFields=['slot','enabled','running','material','width','height','error'];
const validInstance=v=>keys(v,instanceFields)&&int(v.slot,0,15)&&bool(v.enabled)&&bool(v.running)&&materialIds.includes(v.material)&&int(v.width,140,1600)&&int(v.height,160,1100)&&['','runtime','save'].includes(v.error);
const validInstances=m=>int(m.instance,0,15)&&Array.isArray(m.instances)&&m.instances.length<=16&&m.instances.every(validInstance)&&distinct(m.instances,x=>x.slot)&&(m.instances.length?m.instances.some(x=>x.slot===m.instance):m.instance===0);
export function validCanvasState(m){
 return m?.version===1&&m.type==='canvas-state'&&Array.isArray(m.items)&&[4,5].includes(m.items.length)&&m.items.every(v=>
 v&&canvasIds.includes(v.id)&&bool(v.enabled)&&bool(v.running)&&materialIds.includes(v.material)&&
 int(v.width,100,1600)&&int(v.height,100,1100)&&['','runtime','save'].includes(v.error)&&(v.id!=='canvasGameCover'||validInstances(v)))&&distinct(m.items,v=>v.id);
}
export const canvasStateOf=m=>Object.fromEntries(m.items.map(v=>[v.id,v]));

function geometryValid(g,l){
 return keys(l,['minWidth','maxWidth','minHeight','maxHeight'])&&int(l.minWidth,100,1600)&&int(l.maxWidth,l.minWidth,1600)&&
 int(l.minHeight,100,1100)&&int(l.maxHeight,l.minHeight,1100)&&keys(g,['x','y','width','height'])&&
 int(g.x,-32768,32767)&&int(g.y,-32768,32767)&&int(g.width,l.minWidth,l.maxWidth)&&int(g.height,l.minHeight,l.maxHeight);
}
function validRing(s){
 return keys(s,['items'])&&Array.isArray(s.items)&&s.items.length===8&&s.items.every((i,n)=>
 keys(i,['index','name','path','empty'])&&i.index===n&&bool(i.empty)&&text(i.name,32760)&&localPath(i.path,true)&&
 (i.empty?i.path===''&&i.name==='':i.path!==''));
}
function validSystem(s){
 return keys(s,['count','slots','choices'])&&int(s.count,1,3)&&Array.isArray(s.slots)&&s.slots.length===3&&Array.isArray(s.choices)&&
 s.choices.length>0&&s.choices.length<=systemIds.length&&s.choices.every(c=>keys(c,['id','label'])&&systemIds.includes(c.id)&&text(c.label,128,1))&&
 distinct(s.choices,c=>c.id)&&s.slots.every(id=>s.choices.some(c=>c.id===id));
}
const onlineQuery=v=>text(v,512,1)&&!/[\\\\\u0000-\u001f]/.test(v)&&!v.includes('://')&&!/^(?:[A-Za-z]:\/|\/)/.test(v);
const candidateId=v=>appId(v)||typeof v==='string'&&v.startsWith('gog-')&&appId(v.slice(4));
const validOrientation=v=>['portrait','landscape'].includes(v);
const validSource=v=>['all','steam','gog'].includes(v);
const validPosterPreview=v=>(keys(v,['id','image'])||keys(v,['id','image','orientation'])&&validOrientation(v.orientation))&&candidateId(v.id)&&text(v.image,132000)&&
 (v.image===''||/^data:image\/jpeg;base64,[A-Za-z0-9+/]+={0,2}$/.test(v.image));
const validThumb=v=>keys(v,['state','image'])&&['loading','ready','unavailable'].includes(v.state)&&text(v.image,16400)&&(v.image===''||/^data:image\/jpeg;base64,[A-Za-z0-9+/]+={0,2}$/.test(v.image))&&(v.state==='ready'?v.image!=='':v.image==='');
const safePosterBasename=v=>text(v,255)&&!/[\\\/:*?"<>|\u0000-\u001f]/.test(v)&&v!=='.'&&v!=='..';
function validOnline(v){
 const fields=['gameId','query','mode','error','saved','candidates'];
 if(!object(v))return false;
 const optional=['source','orientation','preview','savedLocation','fallback'];
 return keys(v,[...fields,...optional.filter(k=>Object.hasOwn(v,k))])&&
 (!('source' in v)&&!('orientation' in v)||validSource(v.source)&&validOrientation(v.orientation))&&
 (!('preview' in v)||validPosterPreview(v.preview)&&(!('orientation' in v)||v.preview.orientation===v.orientation))&&
 (!('savedLocation' in v)||['','game','downloads'].includes(v.savedLocation))&&
 (!('fallback' in v)||keys(v.fallback,['candidate','name'])&&candidateId(v.fallback.candidate)&&safePosterBasename(v.fallback.name))&&
 (v.gameId==='local'||wallId(v.gameId))&&text(v.query,512)&&['idle','searching','previewing','downloading'].includes(v.mode)&&text(v.error,128)&&bool(v.saved)&&
 Array.isArray(v.candidates)&&v.candidates.length<=24&&v.candidates.every(c=>(keys(c,['id','name'])||keys(c,['id','name','thumb'])&&validThumb(c.thumb))&&candidateId(c.id)&&text(c.name,300,1))&&distinct(v.candidates,c=>c.id);
}
function validSteam(s){
 const fields=['folders','folder','games','visibleCount','hiddenCount','detected','loading','error','automatic'];
 const imported=[...fields,'importAdded','importSkipped'];
 return (keys(s,fields)||((keys(s,imported)||keys(s,[...imported,'online'])&&validOnline(s.online))&&int(s.importAdded,0,128)&&int(s.importSkipped,0,4096)))&&localPath(s.folder,true)&&
 Array.isArray(s.folders)&&s.folders.length<=maxSteamFolders&&s.folders.every(p=>localPath(p))&&distinct(s.folders,p=>p.toLowerCase())&&
 s.folder===(s.folders[0]??'')&&(!s.automatic||s.folders.length===0)&&
 Array.isArray(s.games)&&s.games.length<=4096&&s.games.every(g=>{const fields=['id','name','hidden','hasCover','customCover','customCoverReady','coverSource'];return (keys(g,fields)&&appId(g.id)||keys(g,[...fields,'programPath','alias'])&&localPath(g.programPath,true)&&alias(g.alias)&&((appId(g.id)&&g.programPath==='')||(wallId(g.id)&&!appId(g.id)&&/\.(exe|lnk)$/i.test(g.programPath))))&&['custom','online','steam','installed',''].includes(g.coverSource)&&wallId(g.id)&&text(g.name,300,1)&&bool(g.hidden)&&bool(g.hasCover)&&['','selected'].includes(g.customCover)&&bool(g.customCoverReady);})&&
 distinct(s.games,g=>g.id)&&int(s.visibleCount,0,s.games.length)&&int(s.hiddenCount,0,s.games.length)&&
 s.hiddenCount===s.games.filter(g=>g.hidden).length&&s.visibleCount===s.games.length-s.hiddenCount&&
 bool(s.detected)&&bool(s.loading)&&bool(s.automatic)&&text(s.error,128);
}
function validContainer(s){
 return keys(s,['name','folder','layout','items'])&&safeName(s.name)&&localPath(s.folder,true)&&['grid','list','preview'].includes(s.layout)&&
 Array.isArray(s.items)&&s.items.length<=256&&s.items.every((i,n)=>keys(i,['index','name','path','mapped'])&&
 i.index===n&&text(i.name,32760,1)&&localPath(i.path)&&bool(i.mapped))&&distinct(s.items,i=>i.path.toLowerCase());
}
const alias=v=>text(v,128)&&!/[\u0000-\u001f]/.test(v);
function validGameCover(s){
 const fields=['folders','folder','automatic','games','selectedId','programPath','selectedAlias','selectedTitle','selectedAvailable','coverReady','coverLoading','detected','loading','error','customCover','customCoverReady','coverSource'];
 return (keys(s,fields)||(keys(s,[...fields,'folderCandidates','importSkipped'])||keys(s,[...fields,'folderCandidates','importSkipped','online'])&&validOnline(s.online)&&s.online.gameId===s.selectedId)&&Array.isArray(s.folderCandidates)&&s.folderCandidates.length<=128&&s.folderCandidates.every(v=>text(v,300,1))&&int(s.importSkipped,0,4096))&&
 localPath(s.folder,true)&&Array.isArray(s.folders)&&s.folders.length<=maxSteamFolders&&s.folders.every(p=>localPath(p))&&distinct(s.folders,p=>p.toLowerCase())&&s.folder===(s.folders[0]??'')&&(!s.automatic||s.folders.length===0)&&
 Array.isArray(s.games)&&s.games.length<=4096&&s.games.every(g=>keys(g,['id','name','hasCover','alias'])&&appId(g.id)&&text(g.name,300,1)&&bool(g.hasCover)&&alias(g.alias))&&distinct(s.games,g=>g.id)&&
 (s.selectedId==='local'?localPath(s.programPath)&&/\.(exe|lnk)$/i.test(s.programPath):(s.selectedId===''||appId(s.selectedId))&&s.programPath==='')&&alias(s.selectedAlias)&&text(s.selectedTitle,300)&&bool(s.selectedAvailable)&&bool(s.coverReady)&&bool(s.coverLoading)&&localPath(s.customCover,true)&&bool(s.customCoverReady)&&['custom','online','installed','steam',''].includes(s.coverSource)&&bool(s.detected)&&bool(s.loading)&&bool(s.automatic)&&text(s.error,128);
}
const settingsValidators={canvasRing:validRing,canvasSystem:validSystem,canvasSteam:validSteam,canvasGameCover:validGameCover,canvasContainer:validContainer};
export function validCanvasSettingsState(m){
 const fields=['version','type','id','ok','settings','geometry','limits'];
 return (m?.id==='canvasGameCover'?keys(m,[...fields,'instance','instances'])&&validInstances(m):keys(m,fields))&&m.version===1&&m.type==='canvas-settings-state'&&canvasIds.includes(m.id)&&
 bool(m.ok)&&geometryValid(m.geometry,m.limits)&&settingsValidators[m.id](m.settings);
}
const validCoverSearch=f=>Object.keys(f).every(k=>['id','query','source','orientation'].includes(k))&&
 typeof f.id==='string'&&(!('query' in f)||onlineQuery(f.query))&&(!('source' in f)||validSource(f.source))&&(!('orientation' in f)||validOrientation(f.orientation));
const validThumbRequest=f=>keys(f,['id','orientation','ids'])&&validOrientation(f.orientation)&&Array.isArray(f.ids)&&f.ids.length>=1&&f.ids.length<=3&&f.ids.every(candidateId)&&new Set(f.ids).size===f.ids.length;
const validCoverCandidate=f=>(keys(f,['id','candidate'])||keys(f,['id','candidate','orientation'])&&validOrientation(f.orientation))&&candidateId(f.candidate);
export function validCanvasSettingsCommand(id,action,fields){
 if(!canvasIds.includes(id)||!object(fields))return false;
 const empty=()=>keys(fields,[]);
 const index=(key,max)=>keys(fields,[key])&&int(fields[key],0,max);
 const pair=(max)=>keys(fields,['from','to'])&&int(fields.from,0,max)&&int(fields.to,0,max);
 if(action==='snapshot')return empty();
 if(action==='geometry'){
  const [minWidth,maxWidth,minHeight,maxHeight]=geometryLimits[id];
  return geometryValid(fields,{minWidth,maxWidth,minHeight,maxHeight});
 }
 if(id==='canvasRing')return ['pick','remove'].includes(action)?index('index',7):action==='move'&&pair(7);
 if(id==='canvasSystem'){
  if(action==='select')return keys(fields,['slot','id'])&&int(fields.slot,0,2)&&systemIds.includes(fields.id);
  if(action==='setCount')return keys(fields,['count'])&&int(fields.count,1,3);
  return action==='swap'?pair(2):action==='reset'&&empty();
 }
 if(['canvasSteam','canvasGameCover'].includes(id)){
  const validGame=id==='canvasSteam'?wallId:game=>game==='local'||appId(game);
  if(action==='loadOnlineThumbs')return validThumbRequest(fields)&&validGame(fields.id);
  if(['saveOnlineDownloads','loadOnlineMoved'].includes(action))return keys(fields,['id','candidate','orientation'])&&validCoverCandidate(fields)&&validGame(fields.id);
  if(action==='openOnlineGameFolder')return keys(fields,['id'])&&validGame(fields.id);
 }
 if(id==='canvasSteam'){
  if(['chooseFolder','addFolder','autoDetect','refresh','restoreAll','pickProgram','importFolder','cancelOnlineCover','closeOnlineCover'].includes(action))return empty();
  if(action==='searchOnlineCover')return validCoverSearch(fields)&&wallId(fields.id);
  if(action==='downloadOnlineCover'||action==='previewOnlineCover')return validCoverCandidate(fields)&&wallId(fields.id);
  if(action==='setOnlineOrientation')return keys(fields,['orientation'])&&validOrientation(fields.orientation);
  if(action==='removeFolder')return index('index',maxSteamFolders-1);
  if(['hide','restore','pickCover','resetCover'].includes(action))return keys(fields,['id'])&&wallId(fields.id);
  if(action==='removeProgram')return keys(fields,['id'])&&wallId(fields.id)&&!appId(fields.id);
  if(action==='setAlias')return keys(fields,['id','value'])&&wallId(fields.id)&&!appId(fields.id)&&alias(fields.value);
  return action==='move'&&keys(fields,['from','to'])&&wallId(fields.from)&&wallId(fields.to);
 }
 if(id==='canvasGameCover'){
  if(['cancelOnlineCover','closeOnlineCover'].includes(action))return empty();
  if(action==='searchOnlineCover')return validCoverSearch(fields)&&(fields.id==='local'||appId(fields.id));
  if(action==='previewOnlineCover'||action==='downloadOnlineCover')return validCoverCandidate(fields)&&(fields.id==='local'||appId(fields.id));
  if(action==='setOnlineOrientation')return keys(fields,['orientation'])&&validOrientation(fields.orientation);
  if(['chooseFolder','addFolder','autoDetect','refresh','clearGame','createInstance','pickProgram','pickCover','resetCover','importFolder'].includes(action))return empty();
  if(action==='removeFolder')return index('index',maxSteamFolders-1);
  if(action==='selectFolderGame')return index('index',127);
  if(['selectInstance','deleteInstance'].includes(action))return index('slot',15);
  if(action==='setInstanceEnabled')return keys(fields,['enabled'])&&bool(fields.enabled);
  if(action==='selectGame')return keys(fields,['id'])&&appId(fields.id);
  if(action==='setCoverSize')return keys(fields,['orientation'])&&['portrait','landscape'].includes(fields.orientation);
  if(action==='setAlias')return keys(fields,['id','value'])&&(appId(fields.id)||fields.id==='local')&&alias(fields.value);
  return false;
 }
 if(id==='canvasContainer'){
  if(['chooseFolder','addFile','addFolder','unlink','refresh'].includes(action))return empty();
  if(action==='addItem')return empty()||keys(fields,['kind'])&&['file','folder'].includes(fields.kind);
  if(action==='rename')return keys(fields,['value'])&&safeName(fields.value);
  if(action==='setLayout')return keys(fields,['value'])&&['grid','list','preview'].includes(fields.value);
  // Native side resolves the path only to a currently present virtual
  // reference; the web manager normally sends the displayed index.
  if(action==='remove')return index('index',255)||keys(fields,['path'])&&localPath(fields.path);
  return action==='move'&&pair(255);
 }
 return false;
}

const gear='<svg aria-hidden="true" width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"><path d="M12 2.5l1.5 2.7 3 .8 2.7-1 2 3.5-2.2 2v3l2.2 2-2 3.5-2.7-1-3 .8L12 21.5l-1.5-2.7-3-.8-2.7 1-2-3.5 2.2-2v-3l-2.2-2 2-3.5 2.7 1 3-.8z"/><circle cx="12" cy="12" r="3"/></svg>';
export function canvasCard(item,state){
 const s=state||{enabled:false,running:false,material:'liquid-glass',error:''};
 const id=item.id;if(!canvasIds.includes(id))return '';
 const settingsLabel=h(t('打开'+item.title+'设置','Open '+item.title+' settings'));
 return '<article class="Card canvas-component-card" aria-label="'+h(item.title)+t('组件卡片',' widget card')+'">'+
  '<button class="OpenButton" type="button" data-open="'+id+'" data-canvas-id="'+id+'" data-canvas-action="configure" aria-label="'+settingsLabel+'">'+
  '<h3 class="Title">'+h(item.title)+'</h3><p class="Description">'+h(item.description)+'</p></button>'+
  '<button type="button" class="CardSettings canvas-settings-button" data-component-settings="'+id+'" data-canvas-id="'+id+'" data-canvas-action="configure" aria-label="'+settingsLabel+'">'+gear+'<span>'+t('设置','Settings')+'</span></button>'+
  '<div class="Toggle"><button type="button" role="switch" aria-checked="'+String(!!s.enabled)+'" aria-label="'+h(item.title)+'" class="switch'+(s.enabled?' checked':'')+' canvas-toggle" data-action="canvas-toggle" data-canvas-id="'+id+'" data-canvas-action="toggle"><span></span></button></div></article>';
}

function op(id,action,label,attrs={},disabled=false,{compact=false,pressed}={}){
 const attr=Object.entries(attrs).map(([key,value])=>' data-'+key+'="'+h(value)+'"').join('');
 return '<button type="button" class="canvas-op settings-reset-button'+(compact?' canvas-op--compact':'')+'" data-canvas-id="'+id+'" data-canvas-op="'+action+'"'+attr+
  (disabled?' disabled':'')+(typeof pressed==='boolean'?' aria-pressed="'+pressed+'"':'')+'><span>'+h(label)+'</span></button>';
}
const note=label=>'<p class="canvas-settings-note">'+h(label)+'</p>';
const noItems=label=>'<p class="canvas-settings-empty">'+h(label)+'</p>';
const pathText=path=>'<span class="canvas-path" title="'+h(path)+'">'+h(path||t('未选择','Not selected'))+'</span>';
const itemText=(name,path='')=>'<div class="canvas-list-text"><strong title="'+h(name)+'">'+h(name)+'</strong>'+(path?pathText(path):'')+'</div>';
const list=(rows,extra='')=>'<div class="canvas-settings-list'+extra+'" role="list">'+rows+'</div>';
const dragRow=(id,key,body,extra='')=>'<div class="canvas-settings-row'+extra+'" role="listitem" draggable="true" data-canvas-id="'+id+'" data-canvas-drag="'+h(key)+'"><span class="canvas-drag-grip" aria-hidden="true">⋮⋮</span>'+body+'</div>';
function moveButtons(id,action,from,above,below,disabled=false){
 return op(id,action,t('上移','Move up'),{from,to:above??from},disabled||above===undefined,{compact:true})+
 op(id,action,t('下移','Move down'),{from,to:below??from},disabled||below===undefined,{compact:true});
}
function ring(s){
 const id='canvasRing';
 return settingsGroup(note(t('每个槽位可选择一个本地应用。拖动槽位或使用上移、下移调整顺序。','Choose a local application in each slot. Drag slots or use Move up and Move down.'))+
 list(s.items.map((i,n)=>dragRow(id,i.index,
   '<span class="canvas-slot-number">'+String(n+1).padStart(2,'0')+'</span>'+
   itemText(i.empty?t('空槽位','Empty slot'):i.name,i.path)+'<div class="canvas-row-ops">'+
   op(id,'pick',i.empty?t('添加应用','Add app'):t('更换','Replace'),{index:i.index},false,{compact:true})+
   op(id,'remove',t('移除','Remove'),{index:i.index},i.empty,{compact:true})+
   moveButtons(id,'move',i.index,s.items[n-1]?.index,s.items[n+1]?.index)+'</div>')).join('')),t('应用槽位','Application slots'));
}
function system(s){
 const id='canvasSystem';
 const options=s.choices.map(c=>[c.id,t(c.label,systemEnglish[systemIds.indexOf(c.id)]??c.label)]);
 const styles=[
  [1,t('样式一 · 单项','Style 1 · One')],
  [2,t('样式二 · 双项','Style 2 · Two')],
  [3,t('样式三 · 三项','Style 3 · Three')]];
 const styleGroup=settingsGroup('<div class="setting-row"><div>'+h(t('显示样式','Display style'))+'<p>'+h(t('未显示的槽位会保留原设置。','Hidden slots keep their settings.'))+'</p></div>'+
  '<div class="canvas-settings-actions canvas-style-actions">'+styles.map(([count,label])=>op(id,'setCount',label,{value:count},false,{pressed:s.count===count})).join('')+'</div></div>',t('样式','Style'));
 const rows=s.slots.slice(0,s.count).map((value,n)=>dragRow(id,n,
  '<span class="canvas-slot-number">'+String(n+1).padStart(2,'0')+'</span><div class="canvas-system-select" data-canvas-slot="'+n+'">'+
  '<select class="canvas-settings-input canvas-system-choice" id="canvas-slot-'+n+'" data-canvas-system-slot="'+n+'" aria-label="'+h(t('系统功能 '+(n+1),'System function '+(n+1)))+'">'+
  options.map(([key,label])=>'<option value="'+h(key)+'"'+(key===value?' selected':'')+'>'+h(label)+'</option>').join('')+'</select></div>'+
  '<div class="canvas-row-ops">'+moveButtons(id,'swap',n,n>0?n-1:undefined,n<s.count-1?n+1:undefined)+'</div>')).join('');
 return styleGroup+settingsGroup(note(t('每个显示位置可独立选择系统功能，拖动或使用上移、下移交换位置。','Choose each visible system function independently. Drag or move to swap positions.'))+
 '<div class="canvas-settings-list canvas-system-list" role="list">'+rows+'</div><div class="canvas-settings-actions">'+op(id,'reset',t('恢复默认','Restore defaults'))+'</div>',t('系统功能','System functions'));
}
function onlineCoverPanel(id,s,embedded=false){
 const online=s.online;
 const busy=!!online&&online.mode!=='idle';
 const source=online?.source||'all',orientation=online?.orientation||'portrait';
 const errors={
  'invalid-search':t('\u8bf7\u8f93\u5165\u6e38\u620f\u540d\u79f0\uff0c\u4e0d\u662f\u6587\u4ef6\u8def\u5f84\u3002','Enter a game name, not a file path.'),
  'search-unavailable':t('\u8054\u7f51\u67e5\u627e\u5931\u8d25\uff0c\u8bf7\u68c0\u67e5\u7f51\u7edc\u540e\u91cd\u8bd5\u3002','Online search failed. Check your network and retry.'),
  'partial-search':t('\u90e8\u5206\u56fe\u5e93\u6682\u65f6\u4e0d\u53ef\u7528\uff0c\u5df2\u663e\u793a\u5176\u4ed6\u641c\u7d22\u7ed3\u679c\u3002','One artwork source is unavailable; other results remain selectable.'),
  'search-format':t('\u56fe\u5e93 \u641c\u7d22\u8fd4\u56de\u683c\u5f0f\u4e0d\u53ef\u7528\u3002','Artwork search returned an unsupported response.'),
  'metadata-unavailable':t('\u65e0\u6cd5\u8bfb\u53d6 \u56fe\u5e93\u6700\u65b0\u5c01\u9762\u7d22\u5f15\uff0c\u8bf7\u7a0d\u540e\u91cd\u8bd5\u6216\u9009\u62e9\u672c\u5730\u56fe\u7247\u3002','Artwork metadata is unavailable; retry later or choose a local image.'),
  'poster-unavailable':t('\u8be5\u5019\u9009\u6ca1\u6709\u6240\u9009\u65b9\u5411\u7684\u6d77\u62a5\uff0c\u8bf7\u9009\u62e9\u5176\u4ed6\u5019\u9009\u3002','This result has no artwork in the selected orientation. Choose another.'),
  'poster-invalid':t('\u6d77\u62a5\u683c\u5f0f\u6216\u6bd4\u4f8b\u4e0d\u7b26\u5408\u8981\u6c42\u3002','The image format or dimensions are unsuitable.'),
  'preview-unavailable':t('\u6d77\u62a5\u9884\u89c8\u6682\u4e0d\u53ef\u7528\uff0c\u8bf7\u91cd\u8bd5\u6216\u9009\u62e9\u5176\u4ed6\u5019\u9009\u3002','Preview unavailable; retry or choose another result.'),
  'download-unavailable':t('\u4e0b\u8f7d\u5931\u8d25\uff0c\u539f\u5c01\u9762\u672a\u66f4\u6539\u3002','Download failed. The current cover is unchanged.'),
  'save-image':t('\u65e0\u6cd5\u5199\u5165\u6e38\u620f\u6587\u4ef6\u5939\uff0c\u539f\u5c01\u9762\u672a\u66f4\u6539\u3002','Could not write into the game folder. Current cover is unchanged.'),
  'save-settings':t('\u5c01\u9762\u8bbe\u7f6e\u672a\u80fd\u4fdd\u5b58\u3002','Cover settings could not be saved.'),
  'save-downloads':t('无法保存到下载文件夹。','Could not save to the Downloads folder.'),
  'downloads-unavailable':t('下载目录不可用。','Downloads folder unavailable.'),
  'moved-cover-missing':t('\u6e38\u620f\u6587\u4ef6\u5939\u5c1a\u672a\u627e\u5230\u8fd9\u5f20\u6d77\u62a5\uff0c\u8bf7\u786e\u8ba4\u5df2\u79fb\u5165\u3002','The poster is not in the game folder yet. Confirm it has been moved.'),
  'save-cover':t('\u65e0\u6cd5\u5199\u5165\u6e38\u620f\u6587\u4ef6\u5939\u6216\u4fdd\u5b58\u8bbe\u7f6e\uff0c\u8bf7\u68c0\u67e5\u76ee\u5f55\u6743\u9650\u3002','Could not save in the game folder or save settings. Check folder permissions.'),
  'game-folder-unavailable':t('\u6e38\u620f\u5b89\u88c5\u76ee\u5f55\u65e0\u6cd5\u786e\u5b9a\uff0c\u4e0b\u8f7d\u672a\u5f00\u59cb\u3002','The game installation folder is unavailable; no download was started.'),
  'game-changed':t('\u6e38\u620f\u76ee\u5f55\u5df2\u6539\u53d8\uff0c\u672a\u66f4\u6362\u5c01\u9762\u3002','The game folder changed; the cover was not replaced.'),
  'cancelled':t('\u5df2\u53d6\u6d88\uff0c\u539f\u5c01\u9762\u672a\u66f4\u6539\u3002','Cancelled. The current cover is unchanged.'),
  'cover-limit':t('\u5c01\u9762\u81ea\u5b9a\u4e49\u6570\u91cf\u5df2\u8fbe\u4e0a\u9650\u3002','Custom cover limit reached.')
 };
 const currentPoster=online?.preview&&validPosterPreview(online.preview)&&online.preview.image?online.preview:null;
 const posterPreview=currentPoster?'<details open class="canvas-online-preview"><summary>'+h(t('\u6d77\u62a5\u5927\u56fe\u9884\u89c8','Poster preview'))+'</summary><img data-online-poster-preview src="'+h(currentPoster.image)+'" alt="'+h(t('\u6d77\u62a5\u9884\u89c8','Poster preview'))+'"></details>':'';
 const fallback=online?.fallback;
 const fallbackPanel=fallback&&['save-image','save-downloads','downloads-unavailable','moved-cover-missing','save-settings',''].includes(online.error)?
 '<dialog role="alertdialog" aria-labelledby="online-fallback-title" class="canvas-online-fallback" data-online-fallback><h3 id="online-fallback-title">'+h(fallback.name?t('\u624b\u52a8\u653e\u5165\u6e38\u620f\u6587\u4ef6\u5939','Move the poster into the game folder'):t('\u6e38\u620f\u6587\u4ef6\u5939\u5199\u5165\u5931\u8d25','Could not write to the game folder'))+'</h3>'+
 note(fallback.name?t('海报已保存到下载文件夹\uff0c\u539f\u5c01\u9762\u5c1a\u672a\u66ff\u6362\u3002\u8bf7\u5c06\u4e0b\u9762\u6587\u4ef6\u79fb\u5165\u6e38\u620f\u76ee\u5f55\u540e\uff0c\u70b9\u51fb\u300c已放入，加载封面\u300d\u3002','The poster was saved to your Downloads folder; the current cover is unchanged. Move the named file into the game folder, then click Load moved poster.'):t('可先将海报保存到下载文件夹\uff0c\u518d\u624b\u52a8\u79fb\u5165\u6e38\u620f\u76ee\u5f55\u3002','Save the poster to your Downloads folder, then move it into the game folder manually.'))+
 (fallback.name?'<strong data-online-fallback-name>'+h(fallback.name)+'</strong>':'')+
 '<div class="canvas-settings-actions">'+(!fallback.name?op(id,'saveOnlineDownloads',t('保存到下载文件夹','Save to Downloads'),{'item-id':online.gameId,'candidate-id':fallback.candidate,orientation},busy):'')+
 op(id,'openOnlineGameFolder',t('\u6253\u5f00\u6e38\u620f\u6587\u4ef6\u5939','Open game folder'),{'item-id':online.gameId},busy)+
 (fallback.name?op(id,'loadOnlineMoved',t('已放入，加载封面','Load moved poster'),{'item-id':online.gameId,'candidate-id':fallback.candidate,orientation},busy):'')+
 op(id,'closeOnlineCover',t('\u5173\u95ed','Close'),{},busy)+'</div></dialog>':'';
 const onlineControl=online?('<div class="setting-row"><label for="wall-online-query">'+h(t('\u6e38\u620f\u540d\u79f0','Game name'))+'</label><input id="wall-online-query" type="search" maxlength="160" class="canvas-settings-input" data-wall-online-query data-online-game="'+h(online.gameId)+'" value="'+h(online.query)+'" '+(busy?'disabled':'')+'></div>'+
 '<div class="canvas-settings-actions" data-online-source="'+h(source)+'" data-online-orientation="'+h(orientation)+'"><span>'+h(t('\u56fe\u5e93\u6765\u6e90','Artwork source'))+'</span>'+
 [['all',t('\u5168\u90e8','All')],['steam','Steam'],['gog','GOG']].map(([value,label])=>op(id,'searchOnlineCover',label,{'item-id':online.gameId,'online-query':'true',source:value,orientation},busy,{pressed:source===value,compact:true})).join('')+
 '<span>'+h(t('\u6d77\u62a5\u65b9\u5411','Orientation'))+'</span>'+
 [['portrait',t('\u7ad6\u7248','Portrait')],['landscape',t('\u6a2a\u7248','Landscape')]].map(([value,label])=>op(id,'setOnlineOrientation',label,{orientation:value},busy,{pressed:orientation===value,compact:true})).join('')+
 (busy?op(id,'cancelOnlineCover',t('\u53d6\u6d88','Cancel')):'')+(fallbackPanel?'':op(id,'closeOnlineCover',t('\u5173\u95ed','Close')))+'</div>'+
 note(t('\u4e3b\u52a8\u641c\u7d22\u65f6\u4ec5\u5411\u6240\u9009\u56fe\u5e93\u53d1\u9001\u6e38\u620f\u540d\u79f0\uff0c\u56de\u8f66\u641c\u7d22\u3002\u70b9\u51fb\u300c\u4f7f\u7528\u8be5\u6d77\u62a5\u300d\u4fdd\u5b58\u5230\u6e38\u620f\u76ee\u5f55\uff0c\u4e0d\u8986\u76d6\u539f\u6587\u4ef6\u3002','Only the game title is sent to selected artwork sources. Press Enter to search. Use the selected artwork to save into the game folder, without overwriting files; preview is optional.'))+
 (online.mode==='searching'?note(t('\u6b63\u5728\u8054\u7f51\u641c\u7d22\u2026','Searching online…')):online.mode==='previewing'?note(t('\u6b63\u5728\u8bfb\u53d6\u9884\u89c8\u2026','Loading preview…')):online.mode==='downloading'?note(t('\u6b63\u5728\u4e0b\u8f7d\u5e76\u9a8c\u8bc1\u6d77\u62a5\u2026','Downloading and validating poster…')):online.error?note(errors[online.error]||t('\u64cd\u4f5c\u5931\u8d25\uff0c\u539f\u5c01\u9762\u4e0d\u53d8\u3002','Could not complete the request; existing artwork is unchanged.')):online.saved&&online.savedLocation!=='downloads'?note(t('\u5c01\u9762\u5df2\u4fdd\u5b58\u5728\u6e38\u620f\u6587\u4ef6\u5939\uff0c\u539f\u6587\u4ef6\u4fdd\u7559\u3002','The cover is saved in the game folder. Original files are preserved.')):!online.candidates.length?note(t('\u672a\u641c\u5230\u5339\u914d\u6e38\u620f\uff0c\u53ef\u4fee\u6539\u4e2d\u6587\u6216\u82f1\u6587\u540d\u79f0\u91cd\u8bd5\u3002','No matches. Try another Chinese or English title.')):'')+
 fallbackPanel+(online.candidates.length?list(online.candidates.map(candidate=>{
 const thumb=candidate.thumb,thumbImage=thumb?.state==='ready'?thumb.image:currentPoster?.id===candidate.id?currentPoster.image:'',
  thumbLabel=thumb?.state==='unavailable'?t('\u6682\u65e0\u6d77\u62a5','No artwork'):t('\u52a0\u8f7d\u6d77\u62a5','Loading artwork');
 return '<div class="canvas-settings-row canvas-online-row" role="listitem" data-online-candidate="'+h(candidate.id)+'" data-online-thumb-state="'+h(thumb?.state||'unknown')+'">'+
 '<div class="canvas-online-thumb" data-orientation="'+h(orientation)+'">'+(thumbImage?'<img data-online-thumb src="'+h(thumbImage)+'" alt="">':'<span data-online-thumb-placeholder aria-label="'+h(thumbLabel)+'" title="'+h(thumbLabel)+'">'+h(thumb?.state==='unavailable'?'–':'…')+'</span>')+'</div>'+
 itemText(candidate.name,candidate.id.startsWith('gog-')?'GOG '+candidate.id.slice(4):'Steam AppID '+candidate.id)+'<div class="canvas-row-ops">'+
 op(id,'previewOnlineCover',t('\u9884\u89c8\u6d77\u62a5','Preview poster'),{'item-id':online.gameId,'candidate-id':candidate.id,orientation},busy,{compact:true})+
 op(id,'downloadOnlineCover',t('\u4f7f\u7528\u8be5\u6d77\u62a5','Use this poster'),{'item-id':online.gameId,'candidate-id':candidate.id,orientation},busy,{compact:true})+'</div></div>';
 }).join(''),' canvas-online-results'):'')+posterPreview):'';
 return onlineControl?(embedded?'<div class="canvas-cover-online" data-cover-online-wrap>'+onlineControl+'</div>':settingsGroup(onlineControl,t('\u8054\u7f51\u6d77\u62a5','Online poster'))):'';
}
function steam(s){
 const id='canvasSteam';
 const mode=s.automatic?t('自动检测本地 Steam','Detect local Steam automatically'):t('手动指定 Steam 文件夹','Manually selected Steam folders');
 const status=s.loading?t('正在读取本地游戏库…','Reading local game library…'):s.error?t('无法读取游戏库，请检查 Steam 安装或重新选择目录。','Could not read the game library. Check Steam or choose another folder.'):
 s.detected?t('已找到本地 Steam 游戏库。','Local Steam library found.'):t('未检测到 Steam 游戏库。','No Steam library found.');
 const folderRows=s.folders.map((folder,index)=>'<div class="canvas-settings-row" role="listitem">'+itemText(t('Steam 文件夹 '+(index+1),'Steam folder '+(index+1)),folder)+
 '<div class="canvas-row-ops">'+op(id,'removeFolder',t('解除映射','Unlink'),{index},s.loading,{compact:true})+'</div></div>').join('');
 const control=settingsGroup('<div class="setting-row"><div>'+h(t('Steam 来源','Steam source'))+'<p>'+h(mode)+'</p></div></div>'+
 (folderRows?list(folderRows):note(s.automatic?t('未指定文件夹，将自动寻找本地 Steam。','No manual folders; detect local Steam automatically.'):t('未映射任何文件夹。请选择本地 Steam 库，或手动开启自动检测。','No mapped folders. Add a local Steam library, or explicitly enable auto detect.')))+
 '<div class="canvas-settings-actions">'+op(id,'addFolder',t('添加 Steam 文件夹','Add Steam folder'),{},s.loading||s.folders.length>=maxSteamFolders)+
 op(id,'autoDetect',t('自动检测','Auto detect'),{},s.loading)+op(id,'refresh',t('刷新游戏库','Refresh library'),{},s.loading)+'</div>'+
 note(t('可添加多个 Steam 库目录；解除映射不会删除游戏或文件。','Add multiple Steam library folders; unlinking never deletes games or files.'))+note(status),t('本地 Steam 游戏库','Local Steam library'));
 const localControl=settingsGroup('<div class="canvas-settings-actions">'+op(id,'importFolder',t('选择游戏文件夹','Import game folder'),{},s.loading)+op(id,'pickProgram',t('手动添加启动程序','Add program manually'),{},s.loading)+'</div>'+note(t('选择游戏安装文件夹或游戏集合文件夹，自动识别启动程序和封面。不确定的程序不会自动加入。','Choose one game folder or a collection folder. Launch programs and covers are found automatically; ambiguous programs are skipped.'))+((s.importAdded||s.importSkipped||(s.error==='no-game-found'||s.error==='import-limit'))?note(t('已添加 ','Added ')+(s.importAdded||0)+t(' 个，跳过 ','; skipped ')+(s.importSkipped||0)+t(' 个（重复或无法唯一识别）',' (duplicate or ambiguous)')):'') +(s.error==='import-limit'?note(t('\u5df2\u8fbe\u5230\u626b\u63cf\u4e0a\u9650\uff0c\u7ed3\u679c\u53ef\u80fd\u4e0d\u5b8c\u6574\uff0c\u8bf7\u5206\u6279\u9009\u62e9\u5b50\u6587\u4ef6\u5939\u3002','Scan limit reached. Some games may be omitted; import smaller subfolders.')):''),t('本地游戏','Local games'));
 const header='<div class="canvas-settings-counts">'+h(t('显示','Visible'))+' <b>'+s.visibleCount+'</b> · '+h(t('隐藏','Hidden'))+' <b>'+s.hiddenCount+'</b></div>'+
 '<div class="canvas-settings-actions">'+op(id,'restoreAll',t('恢复全部隐藏游戏','Restore all hidden games'),{},s.loading||!s.hiddenCount)+'</div>';
 const coverStatus=g=>g.customCoverReady&&g.coverSource==='online'?t('\u8054\u7f51\u5c01\u9762','Online cover'):g.customCoverReady?t('自定义封面','Custom cover'):g.customCover?(g.hasCover?t('自定义封面不可用，使用原封面','Custom cover unavailable; using original'):t('自定义封面不可用','Custom cover unavailable')):g.hasCover?t('已有封面','Cover available'):t('暂无封面','No cover');
 const gameRows=s.games.map((g,n)=>dragRow(id,g.id,
   itemText(g.name,(g.programPath?t('本地游戏','Local game')+' · ':'')+(g.hidden?t('隐藏','Hidden'):t('已显示','Visible'))+' · '+coverStatus(g))+'<div class="canvas-row-ops">'+
   (!g.hasCover?op(id,'pickCover',t('\u9009\u62e9\u672c\u5730\u56fe\u7247','Choose local image'),{'item-id':g.id},s.loading,{compact:true}):'')+
   op(id,'searchOnlineCover',g.hasCover?t('\u8054\u7f51\u66f4\u6362\u5c01\u9762','Find a replacement online'):t('\u8054\u7f51\u67e5\u627e\u5c01\u9762','Find cover online'),{'item-id':g.id},s.loading||!!(s.online&&s.online.mode!=='idle'),{compact:true})+
   op(id,'resetCover',t('恢复封面','Restore cover'),{'item-id':g.id},s.loading||!g.customCover,{compact:true})+
   (g.programPath?'<input class="canvas-settings-input" data-wall-alias maxlength="128" value="'+h(g.alias||'')+'" placeholder="'+h(t('游戏别名','Game alias'))+'">'+op(id,'setAlias',t('保存名称','Save name'),{'item-id':g.id},s.loading,{compact:true})+op(id,'removeProgram',t('移除','Remove'),{'item-id':g.id},s.loading,{compact:true}):'')+
   op(id,g.hidden?'restore':'hide',g.hidden?t('恢复','Restore'):t('隐藏','Hide'),{'item-id':g.id},s.loading,{compact:true})+
   moveButtons(id,'move',g.id,s.games[n-1]?.id,s.games[n+1]?.id,s.loading)+'</div>',g.hidden?' canvas-settings-row--dimmed':'')).join('');
 const onlineControl=onlineCoverPanel(id,s);
 return onlineControl+localControl+control+settingsGroup(note(t('找不到封面或想替换时，可以为每个游戏选择本地图片；恢复封面只移除自定义引用，不删除图片或游戏。','Choose a local image for each missing or unwanted cover. Restoring only removes the custom reference; it never deletes files or games.'))+header+(gameRows?list(gameRows):noItems(t('还没有可显示的游戏。','No games to display.')))+note(t('隐藏只改变游戏墙显示，不会卸载或删除游戏；拖动调整顺序。','Hiding affects only the game wall; it never uninstalls or deletes a game. Drag to reorder.')),t('显示和排序','Visibility and order'));
}
function gameCover(s,state){
 const id='canvasGameCover',current=state.instances.find(i=>i.slot===state.instance);
 const instances=settingsGroup(note(t('每张展示卡的游戏、位置、尺寸、材质独立保存。关闭不会删除游戏或组件设置。','Each card keeps its own game, position, dimensions and material. Closing does not delete its game or settings.'))+
 '<div class="canvas-settings-actions">'+op(id,'createInstance',t('添加展示卡','Add game card'),{},state.instances.length>=16)+
 '<span class="canvas-settings-counts">'+state.instances.filter(v=>v.enabled).length+'/'+state.instances.length+' '+h(t('已启用','enabled'))+'</span></div>'+
 (state.instances.length?list(state.instances.map(v=>'<div class="canvas-settings-row canvas-cover-instance" role="listitem" data-cover-slot="'+v.slot+'">'+
 itemText(t('展示卡 '+(v.slot+1),'Game card '+(v.slot+1)),v.enabled?t('已启用','Enabled'):t('已关闭','Closed'))+
 '<div class="canvas-row-ops">'+op(id,'selectInstance',state.instance===v.slot?t('正在编辑','Editing'):t('编辑','Edit'),{slot:v.slot},false,{compact:true,pressed:state.instance===v.slot})+op(id,'deleteInstance',t('\u5220\u9664','Delete'),{slot:v.slot},false,{compact:true})+'</div></div>').join('')):noItems(t('\u5c1a\u672a\u6709\u5c55\u793a\u5361\uff0c\u8bf7\u65b0\u5efa\u4e00\u5f20\u3002','No game cards. Add one to get started.')))+
 (current?'<div class="canvas-settings-actions">'+op(id,'setInstanceEnabled',current?.enabled?t('关闭当前展示卡','Close current card'):t('启用当前展示卡','Enable current card'),{enabled:!current?.enabled})+'</div>':''),t('展示卡管理','Game cards'));
 if(!current)return instances;
 const folderRows=s.folders.map((folder,index)=>'<div class="canvas-settings-row" role="listitem">'+itemText(t('Steam 文件夹 '+(index+1),'Steam folder '+(index+1)),folder)+'<div class="canvas-row-ops">'+op(id,'removeFolder',t('解除映射','Unlink'),{index},s.loading,{compact:true})+'</div></div>').join('');
 const sources=settingsGroup(note(s.loading?t('正在读取本地游戏库…','Reading local game library…'):s.error?t('无法读取游戏库，请检查 Steam 文件夹。','Could not read the game library. Check Steam folders.'):s.detected?t('已找到本地 Steam 游戏库。','Local Steam library found.'):t('未检测到 Steam 游戏库。','No local Steam library found.'))+
 (folderRows?list(folderRows):note(s.automatic?t('自动检测本地 Steam','Detect local Steam automatically'):t('尚未映射 Steam 文件夹','No mapped Steam folders')))+
 '<div class="canvas-settings-actions">'+op(id,'addFolder',t('添加 Steam 文件夹','Add Steam folder'),{},s.loading||s.folders.length>=maxSteamFolders)+op(id,'autoDetect',t('自动检测','Auto detect'),{},s.loading)+op(id,'refresh',t('刷新游戏库','Refresh library'),{},s.loading)+'</div>'+
 note(t('可添加多个本地游戏目录；解除映射不会删除游戏文件。','Map multiple local game libraries; unlinking never deletes files.')),t('本地 Steam 游戏库','Local Steam library'));
 const coverSources={online:t('\u8054\u7f51\u6d77\u62a5','Online poster'),custom:t('自定义封面','Custom cover'),installed:t('本地游戏目录','Local game folder'),steam:t('Steam 海报','Steam artwork'),'':t('无封面','No cover')};
 const status=s.coverLoading?t('正在读取封面…','Loading cover…'):s.coverReady?coverSources[s.coverSource]:s.selectedId&&!s.selectedAvailable?(s.selectedId==='local'?t('启动程序不可用','Launch program unavailable'):t('游戏不在当前库中','Game not in current library')):s.selectedId?t('无封面','No cover'):t('尚未选择游戏','No game selected');
 const selected='<div class="canvas-settings-row"><div class="canvas-list-text"><strong data-cover-selected-title>'+h(s.selectedTitle||t('尚未选择游戏','No game selected'))+'</strong>'+pathText(status)+(s.programPath?pathText(s.programPath):'')+'</div>'+op(id,'clearGame',t('清除选择','Clear selection'),{},!s.selectedId,{compact:true})+'</div>'+
 (s.selectedId?'<div class="setting-row"><label for="canvas-game-alias">'+h(t('显示名称','Display name'))+'</label><div class="canvas-name-control"><input id="canvas-game-alias" data-cover-alias type="text" maxlength="128" value="'+h(s.selectedAlias)+'" placeholder="'+h(s.selectedTitle||t('使用游戏原名','Use game title'))+'" class="canvas-settings-input" autocomplete="off">'+op(id,'setAlias',t('保存名称','Save name'),{'item-id':s.selectedId})+'</div></div>'+note(t('可填写中文名或其他名称，留空后恢复游戏原名。','Enter a Chinese title or another display name; leave empty to use the original title.')):'');
 const coverTools=settingsGroup('<div class="setting-row"><div>'+h(t('封面方向','Cover orientation'))+'<p>'+h(t('按卡片比例适配封面，可继续拖动边缘自由缩放。','Artwork adapts to the card ratio; drag its edges to freely resize.'))+'</p></div><div class="canvas-settings-actions">'+op(id,'setCoverSize',t('竖版','Portrait'),{orientation:'portrait'},false,{pressed:state.geometry.height>=state.geometry.width})+op(id,'setCoverSize',t('横版','Landscape'),{orientation:'landscape'},false,{pressed:state.geometry.width>state.geometry.height})+'</div></div><div class="canvas-settings-row">'+itemText(s.customCover&&!s.customCoverReady?t('自定义封面不可用','Custom cover unavailable'):coverSources[s.coverSource],s.customCover)+'</div><div class="canvas-settings-actions">'+op(id,'pickCover',t('更换自定义封面','Choose custom cover'))+op(id,'resetCover',t('恢复自动封面','Restore automatic cover'),{},!s.customCover)+op(id,'searchOnlineCover',s.coverReady?t('\u8054\u7f51\u66f4\u6362\u5c01\u9762','Find a replacement online'):t('\u8054\u7f51\u67e5\u627e\u5c01\u9762','Find cover online'),{'item-id':s.selectedId,orientation:state.geometry.width>state.geometry.height?'landscape':'portrait'},!s.selectedAvailable||!!(s.online&&s.online.mode!=='idle'))+'</div>'+onlineCoverPanel(id,s,true)+note(t('优先使用自定义封面，其次寻找本地游戏目录图片，再使用 Steam 海报。恢复不会删除原图片。','Custom artwork takes priority, followed by local game-folder artwork, then Steam artwork. Restoring never deletes the original file.')),t('封面','Cover'));
 const games=s.games.map(g=>'<div class="canvas-settings-row canvas-cover-game" role="listitem" data-cover-game="'+h(g.id)+'" data-cover-search-text="'+h(g.name+' '+g.alias+' '+g.id)+'">'+itemText(g.alias||g.name,g.alias?g.name:g.hasCover?t('有封面','Cover available'):t('暂无封面','No cover'))+
 '<div class="canvas-row-ops">'+op(id,'selectGame',s.selectedId===g.id?t('已选择','Selected'):t('选择','Choose'),{'item-id':g.id},s.loading,{compact:true,pressed:s.selectedId===g.id})+'</div></div>').join('');
 return instances+settingsGroup('<div class="canvas-settings-actions">'+op(id,'importFolder',t('\u9009\u62e9\u6e38\u620f\u6587\u4ef6\u5939','Choose game folder'))+op(id,'pickProgram',t('\u624b\u52a8\u9009\u62e9\u542f\u52a8\u7a0b\u5e8f','Choose program manually'))+'</div>'+note(t('\u4f18\u5148\u9009\u62e9\u6e38\u620f\u6587\u4ef6\u5939\uff0c\u81ea\u52a8\u8bfb\u53d6\u6e38\u620f\u548c\u5c01\u9762\u3002\u627e\u4e0d\u5230\u65f6\u53ef\u624b\u52a8\u9009\u62e9\u3002','Choose a game folder to detect its launcher and artwork. If unavailable, choose manually.'))+((s.folderCandidates?.length)?list(s.folderCandidates.map((name,index)=>'<div class="canvas-settings-row" role="listitem">'+itemText(name,'')+op(id,'selectFolderGame',t('\u9009\u62e9','Select'),{index},false,{compact:true})+'</div>').join('')):s.error==='no-game-found'?note(t('\u672a\u627e\u5230\u53ef\u552f\u4e00\u8bc6\u522b\u7684\u6e38\u620f\uff0c\u8bf7\u6362\u4e00\u4e2a\u6587\u4ef6\u5939\u3002','No reliably identified game. Choose another folder.')):'')+(s.error==='import-limit'?note(t('\u5df2\u8fbe\u5230\u626b\u63cf\u4e0a\u9650\uff0c\u7ed3\u679c\u53ef\u80fd\u4e0d\u5b8c\u6574\uff0c\u8bf7\u9009\u62e9\u66f4\u5c0f\u7684\u5b50\u6587\u4ef6\u5939\u3002','Scan limit reached. Choose a smaller subfolder for complete results.')):'')+selected+'<label class="canvas-cover-search"><span>'+h(t('搜索游戏','Search games'))+'</span><input type="search" class="canvas-settings-input" data-cover-search placeholder="'+h(t('输入游戏名称','Enter game title'))+'"></label>'+
 (games?list(games):noItems(t('没有可显示的游戏。','No games to display.')))+note(t('默认只显示无边框的封面，鼠标悬停时下方独立弹出游戏名称。','Only the borderless cover is shown normally; hover to reveal a separate title below it.')),t('选择游戏','Choose game'))+coverTools+sources;
}
function container(s){
 const id='canvasContainer';
 const name='<div class="setting-row"><label for="canvas-container-name">'+t('名称','Name')+'</label><div class="canvas-name-control">'+
 '<input id="canvas-container-name" type="text" maxlength="64" data-canvas-name value="'+h(s.name)+'" class="canvas-settings-input" autocomplete="off">'+
 op(id,'rename',t('保存名称','Save name'))+'</div></div>';
 const folder='<div class="setting-row"><div>'+t('映射文件夹','Mapped folder')+'<p>'+t('文件夹内容会自动同步到收纳盒。','Folder contents sync to the box.')+'</p></div><div class="canvas-folder-value">'+pathText(s.folder)+'</div></div>'+
 '<div class="canvas-settings-actions">'+op(id,'chooseFolder',t('映射文件夹','Map folder'))+op(id,'unlink',t('解除映射','Unlink'),{},!s.folder)+op(id,'refresh',t('刷新','Refresh'))+'</div>'+
 '<div class="canvas-settings-actions"><select class="canvas-settings-input canvas-kind" data-canvas-kind aria-label="'+h(t('本地项目类型','Local project type'))+'"><option value="file">'+t('文件 / 应用','File / app')+'</option><option value="folder">'+t('文件夹','Folder')+'</option></select>'+
 op(id,'addItem',t('添加本地项目','Add local project'))+'</div>'+note(t('解除映射和移除项目只会移除收纳盒中的引用，不会删除原文件。','Unlinking and removing items only remove box references; original files are never deleted.'));
 const layout='<div class="setting-row"><label>'+t('布局','Layout')+'</label><div class="canvas-settings-actions canvas-layout-actions">'+
 op(id,'setLayout',t('网格','Grid'),{value:'grid'},false,{pressed:s.layout==='grid'})+op(id,'setLayout',t('列表','List'),{value:'list'},false,{pressed:s.layout==='list'})+
 op(id,'setLayout',t('文件夹快览','Folder preview'),{value:'preview'},false,{pressed:s.layout==='preview'})+'</div></div>'+
 (s.layout==='preview'?note(t('在桌面单击快览展开，移开鼠标仍保持打开；单击桌面空白处或切换到其他窗口收回。展开后单击选中，双击打开原文件。','Click the desktop preview to expand; moving the pointer away keeps it open. Click blank desktop space or switch to another window to retract. Single click selects, double click opens the original file.')):'');
 const rows=s.items.map((i,n)=>dragRow(id,i.index,itemText(i.name,i.path)+'<span class="canvas-source-badge">'+h(i.mapped?t('映射','Mapped'):t('本地项目','Local project'))+'</span><div class="canvas-row-ops">'+
 op(id,'remove',t('移除','Remove'),{index:i.index},false,{compact:true})+moveButtons(id,'move',i.index,s.items[n-1]?.index,s.items[n+1]?.index)+'</div>')).join('');
 return settingsGroup(name,t('基本信息','General'))+settingsGroup(folder,t('内容','Contents'))+settingsGroup(layout,t('布局','Layout'))+
 settingsGroup(rows?list(rows):noItems(t('尚未添加任何本地项目。','No local projects added yet.')),t('项目和顺序','Items and order'));
}
const contentRenderers={canvasRing:ring,canvasSystem:system,canvasSteam:steam,canvasGameCover:gameCover,canvasContainer:container};
function geometry(id,state){
 const g=state.geometry,l=state.limits;
 const fields=[['x',t('位置 X','Position X'),-32768,32767],['y',t('位置 Y','Position Y'),-32768,32767],
 ['width',t('宽度','Width'),l.minWidth,l.maxWidth],['height',t('高度','Height'),l.minHeight,l.maxHeight]];
 return settingsGroup('<div class="canvas-geometry-grid">'+fields.map(([field,label,min,max])=>
 '<label class="canvas-geometry-field"><span>'+h(label)+'</span><input class="canvas-settings-input setting-number" type="number" data-canvas-geometry="'+field+
 '" min="'+min+'" max="'+max+'" step="1" value="'+g[field]+'" aria-label="'+h(label)+'"></label>').join('')+'</div>'+
 '<div class="canvas-settings-actions">'+op(id,'geometry',t('应用位置和大小','Apply position and size'))+'</div>'+
 note(t('可以直接拖动桌面组件的边缘调整大小，也可以在这里输入位置和尺寸。','Drag desktop widget edges to resize, or enter its position and dimensions here.')),t('位置和大小','Position and size'));
}
export function canvasSettingsContent(id,settingsState){
 if(!canvasIds.includes(id))return '';
 const loaded=validCanvasSettingsState(settingsState)&&settingsState.id===id;
 let body=loaded?contentRenderers[id](settingsState.settings,settingsState)+(id==='canvasGameCover'&&!settingsState.instances.length?'':geometry(id,settingsState)):noItems(t('正在读取组件设置…','Loading widget settings…'));
 if(loaded&&!settingsState.ok)body='<p class="canvas-settings-error" role="alert">'+h(t('设置未应用，原配置保留。','Settings were not applied; previous settings retained.'))+'</p>'+body;
 return '<div class="canvas-settings-content" data-canvas-settings-content="'+id+'">'+body+'</div>';
}
export function canvasSettingsPage(id,widgetState,settingsState,tab='settings'){
 if(!canvasIds.includes(id))return '';
 const [zh,en,zhDescription,enDescription]=titles[id],title=t(zh,en),description=t(zhDescription,enDescription);
 const material=t('组件材质','Material'),selectId='canvas-material-'+id;
 const materialRow=id==='canvasSteam'?settingsGroup(note(t('游戏墙只显示单张封面，不绘制整墙底板。','The game wall displays individual covers without a wall-wide material panel.')),t('外观','Appearance')):settingsGroup('<div class="setting-row"><label for="'+selectId+'">'+h(material)+'</label>'+
 settingsSelect(selectId,material,glassMaterialValue(id,widgetState?.material??'liquid-glass'),canvasMaterials(),widgetState?.status==='saving')+'</div>',t('外观','Appearance'));
 const appearance=materialRow+glassSettingsSection(id,id==='canvasSteam');
 const shownAppearance=id==='canvasGameCover'?'<div data-canvas-cover-appearance'+(settingsState?.instances?.length===0?' hidden':'')+'>'+appearance+'</div>':appearance;
 const body=tab==='settings'?canvasSettingsContent(id,settingsState)+shownAppearance:
 '<div class="settings-details"><h3>'+h(t('功能说明','About this widget'))+'</h3><p>'+h(description)+'</p><p>'+
 h(t('组件可独立启用，拖动桌面组件调整位置。','Enable the widget independently and drag it on the desktop to adjust its position.'))+'</p></div>';
 const error=!!widgetState?.error,status=error?t('操作失败，原配置已保留。','Could not apply; previous settings retained.'): '';
 return settingsFrame({title,description,tab,body,status,error,scope:id});
}

