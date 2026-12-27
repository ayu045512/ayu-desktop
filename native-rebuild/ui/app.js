import "./edition.js";
import {canvasIds,canvasStateOf,canvasSettingsPage,canvasSettingsContent,syncCanvasMaterial} from "./canvas-components.js";
import { createBridge } from "./bridge.js";
import { prepareInitialView } from "./startup.js";
import {mountSettingsSelect} from './settings-frame.js';
import {mountSettingsChoice} from './settings-choice.js';
import {mountSettingsRanges} from './settings-range.js';
import {mountInteractionMotion} from './interaction-motion.js';
import {
  initialState,
  reduce,
  createVisibilityTimer,
  createClockPreviewTimer,
  createVisibilityCleanup,
} from "./state.js";
import { mountTitlebar } from "./titlebar.js";
import {
  catalog,
  syncMusicDesktopControls,
  search,
  unavailablePage,
} from "./pages.js";
import {updateClockPreview} from './clock.js';
import {mountRadialShortcut} from './radial.js';
import {mountDockSummonShortcut,syncDockControls} from './dock.js';
import {islandStatus,syncIslandControls,validIslandHoverDelay,previewIslandHoverDelay} from './dynamic-island.js';
import {createComponentSettingsController} from './component-settings.js';
import {createComponentSettingsCommands} from './component-settings-commands.js';
import {mountOrganizerTitleEditor} from './organizer.js';
import {islandStyleWidgets} from './island-styles.js';
import {mountExpandedWidgetPicker} from './expanded-widgets.js';
import {mountTodoBoards} from './todo-board.js';
import {mountIslandNotifications,syncIslandNotifications} from './island-notifications.js';
import {mountIslandTools} from './island-tools.js';
import {mountGlassSettings,glassMaterialValue,globalMaterialThemeSection,globalSelectionOutlineSection} from "./glass-settings.js";
import {settingsFrame} from "./settings-frame.js";
import { modules, widgets, localizedItem } from "./catalog.js";
import { isWindowDragTarget } from "./window-interaction.js";
import {createMusicDesktop,musicDesktopPage,syncMusicDesktopSettings} from './music-desktop.js';
import { mountApplicationSettings } from "./application-settings.js";
import { createNoticeController } from "./notice.js";
import { createLumeModalController } from "./ayu-modal.js";
import { setLanguage, getLanguage, t } from "./localization.js";
import {mountWhatsNew} from "./whats-new.js";
import { DIAGNOSTICS_ENABLED, createDiagnosticsRecorder, buildDiagnosticReport, diagnosticReportText } from "./diagnostics.js";
const bridge = createBridge();
const whatsNew=mountWhatsNew(document.body,{ack:release=>bridge.whatsNewAcknowledge(release),language:getLanguage()});
const diagnosticsRecorder = createDiagnosticsRecorder({enabled:DIAGNOSTICS_ENABLED});
const announcedDiagnosticMismatches=new Set();
const announcedDiagnosticFaults=new Set();
const diagnostics = {
  ...diagnosticsRecorder,
  clear() {
    announcedDiagnosticMismatches.clear();
    announcedDiagnosticFaults.clear();
    diagnosticsRecorder.clear();
  },
  buildReport: options => buildDiagnosticReport({
    ...options,
    version: "1.0.1",
    events: diagnosticsRecorder.list(),
    health: diagnosticsRecorder.health(),
    native: diagnosticsRecorder.native(),
    mismatches: diagnosticsRecorder.mismatches(),
  }),
  text: diagnosticReportText,
};
let canvasWidgetState={},canvasDetailState={},renderedView="",renderedTab="";
let onlineThumbFrame=0,onlineThumbRequest=null;
let state = initialState(),
  musicDesktopState = {enabled:false,pending:false},
  unavailableTitle = "",
  tab = "settings",
  applicationSettingsSection = "general",
  initialized = false;
const content = document.querySelector("#content"),
  app = document.querySelector("#app"),
  notice = document.querySelector("#notice");
const interactionMotion=mountInteractionMotion(app);
const notices = createNoticeController(notice);
const visibilityCleanup=createVisibilityCleanup(
  () => {},
  generation=>bridge.lifecycle("cleanup",generation),
);
const chosenMaterial=component=>glassMaterialValue(component,component==='music'?musicDesktopState.material||'liquid-glass':canvasIds.includes(component)?canvasWidgetState[component]?.material:state[component]?.material);
const glass=mountGlassSettings(content,{send:(action,fields)=>bridge.glassSettings(action,fields),
  isLiquid:component=>chosenMaterial(component)==='liquid-glass',
  isFrosted:component=>chosenMaterial(component)==='frosted-glass',
  isBlur:component=>chosenMaterial(component)==='blur-glass',
  isAcrylic:component=>chosenMaterial(component)==='acrylic'});
const componentCommands=createComponentSettingsCommands({getState:()=>state,request,
  send:(...command)=>bridge.send(...command),showNotice,resetGlass:component=>glass.reset(component),
  selectVariant:component=>bridge.glassSettings("variant",{component,blurGlass:true})});
const musicDesktopController=createMusicDesktop({
  send:(action,fields)=>bridge.musicDesktop(action,fields),
  onChange:value=>{
    musicDesktopState=value;
    syncMusicDesktopControls(content,value);
    syncMusicDesktopSettings(content,value);
    glass.sync();
  },
  onError:()=>showNotice(t('桌面音乐组件操作失败，请重试','Could not update the desktop music widget.')),
});
const unmountOrganizerTitleEditor=mountOrganizerTitleEditor(content,{getState:()=>state,
  save:(collectionId,title)=>request('organizer','rename',collectionId,title)});
const unmountSelect=mountSettingsSelect(content,(id,value)=>{
  if(id==='music-desktop-material')return value==='blur-glass'?bridge.glassSettings("variant",{component:"music",blurGlass:true}):musicDesktopController.setMaterial(value);
  if(id.startsWith("canvas-material-")){
    const component=id.slice("canvas-material-".length);
    if(canvasIds.includes(component))return value==="blur-glass"?bridge.glassSettings("variant",{component,blurGlass:true}):bridge.send(component,"material",value);
  }
  if(id.startsWith("canvas-slot-")&&state.view==="canvasSystem"){
    const slot=Number(id.slice("canvas-slot-".length));
    if(Number.isInteger(slot)&&slot>=0&&slot<=2)return bridge.canvasSettings("canvasSystem","select",{slot,id:value});
  }
  return componentCommands.select(id,value);
});
const unmountChoice=mountSettingsChoice(content);
const radialShortcut=mountRadialShortcut(content,{
  getState:()=>state,onShortcut:code=>request('radial','shortcut',code),
  onCaptureChange:active=>bridge.send('radial','capture',active),
});
const dockSummonShortcut=mountDockSummonShortcut(content,{
  getState:()=>state,onShortcut:code=>request('dock','summonShortcut',code),
  onCaptureChange:active=>bridge.send('dock','summonCapture',active),
});
const componentSettings=createComponentSettingsController({
  root:content,showNotice,
  afterSync:(scope,nextState)=>{
    if(scope==='radial'||scope==='all')radialShortcut.sync();
    if(scope==='dock'||scope==='all')dockSummonShortcut.sync();
    unmountChoice.refresh();
  },
});
// A per-style key such as "pulse.barWidth" becomes v1|spectrum|pulse|barWidth|N.
const unmountRanges=mountSettingsRanges(content,(scope,key,value)=>request(scope,...key.split('.'),value));
const todoBoards=mountTodoBoards(content,{bridge});
let islandNotificationTimeout=null;
function sendIslandNotificationCommand(command){
  const {action,...fields}=command;
  delete fields.version;delete fields.scope;
  if(action!=='snapshot'&&['loading','saving','unavailable'].includes(state.islandNotificationsStatus))return false;
  if(action==='snapshot'&&state.islandNotificationsStatus==='saving')return false;
  clearTimeout(islandNotificationTimeout);
  dispatch({type:'request',scope:'island-notifications',key:action});
  const sent=bridge.islandNotifications(action,fields);
  if(!sent){dispatch({type:'unavailable',scope:'island-notifications'});return false;}
  if(['loading','saving'].includes(state.islandNotificationsStatus))islandNotificationTimeout=setTimeout(()=>{
    islandNotificationTimeout=null;dispatch({type:'unavailable',scope:'island-notifications'});
  },5000);
  return true;
}
const unmountIslandNotifications=mountIslandNotifications(content,{getState:()=>state,send:sendIslandNotificationCommand});
const islandTools=mountIslandTools(content,{send:({version,scope,action,...fields})=>bridge.islandTools(action,fields)});
const unmountExpandedWidgets=mountExpandedWidgetPicker(content,{
  getState:()=>state,
  onChange:code=>request('dynamicIsland','expandedLayout',code),
});
function notify(title) {
  showNotice(t(`${title}暂未接入`,`${title} is not yet available`));
}
function showNotice(text, options) {
  notices.show(text, options);
}
const titlebar = mountTitlebar(
  document.querySelector("#titlebar"),
  bridge,
  notify,
  { onSettings: showApplicationSettings },
);
const modal = createLumeModalController(document, {
  onUpdateDownload: () => {
    const accepted = applicationSettings.downloadUpdate();
    if (!accepted)
      showNotice(t("暂时无法开始更新，请稍后重试","Could not start the update. Please try again."));
    return accepted;
  },
  onUpdateInstall: () => {
    const accepted = applicationSettings.installUpdate();
    if (!accepted)
      showNotice(t("暂时无法安装更新，请稍后重试","Could not install the update. Please try again."));
    return accepted;
  },
});
const applicationSettings = mountApplicationSettings(content, {
  bridge,
  diagnostics,
  getDiagnosticsContext: () => ({
    language: document.documentElement.lang || "zh-CN",
    view: state.view,
  }),
  onUpdateChange: (update, busy, updateReminders) => {
    const about=document.querySelector('[data-settings-panel="about"]');
    const foreground=about&&!about.hidden&&state.view==="applicationSettings";
    modal.syncUpdate(update,busy,!!foreground&&['downloading','ready'].includes(update.status));
  },
  onShowUpdateProgress: update => modal.showUpdate(update),
  onBack: () => dispatch({ type: "back" }),
  onLanguage: (language) => {
    setLanguage(language);
    whatsNew.setLanguage(language);
    document.documentElement.lang = language;
    titlebar.setLanguage(language);
    modal.setLanguage(language);
    if (initialized && state.view !== "applicationSettings") render();
  },
});
function showApplicationSettings(section = "general") {
  applicationSettingsSection = ["general", "performance", "user", "diagnostics", "support", "guide", "about"].includes(section) ? section : "general";
  if (state.view === "applicationSettings") applicationSettings.show(applicationSettingsSection);
  else dispatch({ type: "navigate", view: "applicationSettings" });
}
function openMusicDesktopSettings() {
  tab='settings';
  if(state.view==='musicDesktop')render();
  else dispatch({type:'navigate',view:'musicDesktop'});
  if(!musicDesktopState.pending)musicDesktopController.load();
}
function dispatch(event) {
  const previousState=state;
  state = reduce(state, event);
  if(["canvasSteam","canvasGameCover"].includes(previousState.view)&&state.view!==previousState.view&&canvasDetailState[previousState.view]?.settings?.online)canvasOp(previousState.view,"closeOnlineCover",{});
  glass.sync();  // The glass controls follow the component's material.
  // Global and new secondary settings are updated in place. The many
  // component-state snapshots emitted by global themes must not tear down
  // the theme pane, move its scroll position or close the open selector.
  if(event.type==="host"&&(state.view==="globalMaterial"||canvasIds.includes(state.view))&&event.message.type!=="window")return;
  if((event.type==='host'&&event.message.type==='island-notifications-state')||
     (['request','unavailable'].includes(event.type)&&event.scope==='island-notifications')){
    if(event.type==='host'&&state.islandNotificationsStatus!=='saving'){clearTimeout(islandNotificationTimeout);islandNotificationTimeout=null;}
    syncIslandNotifications(content,state);unmountChoice.refresh();return;
  }
  if((event.type==='host'&&event.message.type==='dynamicIsland-state') ||
     (['request','unavailable'].includes(event.type)&&event.scope==='dynamicIsland')) {
    syncIslandControls(content,state);
    if(['error','unavailable','recovered'].includes(state.dynamicIslandStatus) &&
      !content.querySelector('[data-settings-scope="dynamicIsland"]'))showNotice(islandStatus(state));
    return;
  }
  if(event.type==='host' && event.message.type==='music-desktop-state') {
    musicDesktopController.receive(event.message);
    return;
  }
  if (event.type === "host" && event.message.type === "resource-snapshot") {
    return;
  }
  if (componentSettings.receive(event,previousState,state)) {
    return;
  } else if (event.type === "host" && event.message.type === "window") {
    app.classList.toggle("fullscreen", state.fullscreen);
    titlebar.update(state.fullscreen);
  } else if(state!==previousState) render();
}
function syncNotesControls() {
  syncMusicDesktopControls(content, state.notes, "notes-toggle");
}
// The notes window is native; the card shows whether it or the desktop note is open.
function receiveNotes(message) {
  state = {...state, notes:{enabled:message.enabled || message.windowOpen, pending:false}};
  syncNotesControls();
}
function render() {
  const preserve=renderedView===state.view&&renderedTab===tab;
  const selectors=[".settings-body",".settings-card",".CardGrid",".MarketShell",".DesktopBeautyLayout",".canvas-online-results"];
  const scrolls=preserve?selectors.map(selector=>({selector,value:content.querySelector(selector)?.scrollTop||0})): [];
  renderedView=state.view;renderedTab=tab;
  interactionMotion.capture();
  radialShortcut.cancel();
  dockSummonShortcut.cancel();
  if (state.view !== "applicationSettings") applicationSettings.hide();
  app.classList.toggle("fullscreen", state.fullscreen);
  titlebar.update(state.fullscreen);
  switch (state.view) {
    case "applicationSettings":
      applicationSettings.show(applicationSettingsSection);
      break;
    case "home":
    case "desktopBeauty":
      content.innerHTML = catalog(state, false);
      break;
    case "widgets":
      content.innerHTML = catalog({...state,musicDesktop:musicDesktopState,canvasWidgets:canvasWidgetState}, true);
      break;
    case "globalMaterial":
      content.innerHTML=settingsFrame({title:t("材质与描边","Material & outline"),pageTitle:t("全局材质主题","Global material themes"),description:t("统一材质与描边","Manage themes and outlines"),tab:"settings",scope:"globalMaterial",navigationPages:[["settings",t("设置","Settings")]],body:globalMaterialThemeSection()+globalSelectionOutlineSection(),backLabel:t("返回桌面增强","Back to desktop enhancement")});
      break;
    case "canvasRing":case "canvasSystem":case "canvasSteam":case "canvasGameCover":case "canvasContainer":
      content.innerHTML=canvasSettingsPage(state.view,canvasWidgetState[state.view],canvasDetailState[state.view],tab);
      break;
    case "dynamicIsland":
      content.innerHTML = componentSettings.render(state.view,{...state,...islandTools.getState()},tab);
      break;
    case "musicDesktop":
      content.innerHTML = musicDesktopPage(musicDesktopState,tab);
      break;
    case "search":
      content.innerHTML = search({...state,musicDesktop:musicDesktopState,canvasWidgets:canvasWidgetState});
      break;
    default: {
      const page=componentSettings.render(state.view,state,tab);
      if(page!==undefined){content.innerHTML=page;break;}
      const item = [...modules, ...widgets].find(item => item.title === unavailableTitle);
      content.innerHTML = unavailablePage(item ? localizedItem(item).title
        : unavailableTitle === "此功能" ? t("此功能","This feature") : unavailableTitle);
    }
  }
  componentSettings.syncScopes(['radial','dock','dynamicIsland',...(state.view==='weather'?['weather']:[])],state);
  glass.sync();
  unmountChoice.refresh();
  updateVisibility();
  for(const {selector,value} of scrolls){const node=content.querySelector(selector);if(node)node.scrollTop=value;}
  syncOnlineFallback();scheduleOnlineThumbs();
}
function updateClock() {
  updateClockPreview(
    content.querySelector(".clock-preview"),
    state.clock.style,
    new Date(),
    state.clock,
  );
}
// Timers exist only while their surface is visible; no polling while minimized.
const clockTimer = createClockPreviewTimer(updateClock);
content.addEventListener("change",event=>{
  const source=event.target;
  if(state.view!=="canvasSystem"||!source?.matches?.("select[data-canvas-system-slot]")||source.disabled)return;
  const index=source.dataset.canvasSystemSlot;
  if(!/^[0-2]$/.test(index))return;
  if(!bridge.canvasSettings("canvasSystem","select",{slot:Number(index),id:source.value}))
    showNotice(t("\u8bbe\u7f6e\u672a\u66f4\u6539","Settings were not changed"));
});
content.addEventListener("input",event=>{
  const input=event.target.closest?.("[data-cover-search]");if(!input||state.view!=="canvasGameCover")return;
  const query=input.value.trim().toLocaleLowerCase();for(const item of content.querySelectorAll("[data-cover-game]"))item.hidden=!item.dataset.coverSearchText.toLocaleLowerCase().includes(query);
});
let canvasDrag=null;
const canvasOp=(id,action,fields={})=>{
  if(['searchOnlineCover','setOnlineOrientation','closeOnlineCover','cancelOnlineCover','deleteInstance','selectInstance','createInstance'].includes(action))onlineThumbRequest=null;
  return bridge.canvasSettings(id,action,fields);
};
function syncOnlineFallback(){
  const dialog=content.querySelector('dialog[data-online-fallback]');
  if(dialog&&!dialog.open){
    dialog.addEventListener('cancel',event=>{event.preventDefault();canvasOp(state.view,'closeOnlineCover');});
    dialog.showModal();
  }
}
function scheduleOnlineThumbs(){
  if(onlineThumbFrame)return;
  onlineThumbFrame=requestAnimationFrame(()=>{
    onlineThumbFrame=0;
    const id=state.view,online=canvasDetailState[id]?.settings?.online;
    if(!['canvasSteam','canvasGameCover'].includes(id)||tab!=='settings'||!online||online.mode!=='idle'||online.fallback||!state.visible||document.hidden)return;
    if(online.candidates.some(c=>c.thumb?.state==='loading'))return;
    const results=content.querySelector('.canvas-online-results'),body=content.querySelector('.settings-body');
    if(!results)return;
    const area=results.getBoundingClientRect(),viewport=body?.getBoundingClientRect()||area;
    const top=Math.max(area.top,viewport.top,0),bottom=Math.min(area.bottom,viewport.bottom,window.innerHeight);
    if(top>=bottom)return;
    const key=JSON.stringify([id,online.gameId,online.query,online.source,online.orientation,online.candidates.map(c=>c.id)]);
    if(onlineThumbRequest?.key!==key)onlineThumbRequest={key,ids:new Set()};
    // Await the current batch's response; no polling or duplicate requests.
    if([...onlineThumbRequest.ids].some(cid=>!online.candidates.find(c=>c.id===cid)?.thumb))return;
    const visible=[];
    for(const row of results.querySelectorAll('[data-online-candidate]')){
      const rect=row.getBoundingClientRect(),cid=row.dataset.onlineCandidate;
      if(row.dataset.onlineThumbState==='unknown'&&rect.bottom>top&&rect.top<bottom&&!onlineThumbRequest.ids.has(cid)){
        visible.push(cid);break; // Native processes one candidate at a time.
      }
    }
    if(!visible.length)return;
    visible.forEach(cid=>onlineThumbRequest.ids.add(cid));
    if(!canvasOp(id,'loadOnlineThumbs',{id:online.gameId,orientation:online.orientation||'portrait',ids:visible}))onlineThumbRequest=null;
  });
}
content.addEventListener('scroll',scheduleOnlineThumbs,true);
content.addEventListener("dragstart",event=>{
  const el=event.target.closest("[data-canvas-drag]");
  if(!el||!canvasIds.includes(el.dataset.canvasId)||state.view!==el.dataset.canvasId)return;
  canvasDrag={id:el.dataset.canvasId,from:el.dataset.canvasDrag};
  event.dataTransfer.effectAllowed="move";event.dataTransfer.setData("text/plain","ayu-canvas-item");
});
content.addEventListener("dragover",event=>{
  const el=event.target.closest("[data-canvas-drag]");
  if(canvasDrag&&el?.dataset.canvasId===canvasDrag.id){event.preventDefault();event.dataTransfer.dropEffect="move";}
});
content.addEventListener("drop",event=>{
  const el=event.target.closest("[data-canvas-drag]");if(!canvasDrag||el?.dataset.canvasId!==canvasDrag.id)return;
  event.preventDefault();const {id,from}=canvasDrag,to=el.dataset.canvasDrag;canvasDrag=null;
  if(from!==to)canvasOp(id,id==="canvasSystem"?"swap":"move",id==="canvasSteam"?{from,to}:{from:Number(from),to:Number(to)});
});
content.addEventListener("dragend",()=>{canvasDrag=null;});
content.addEventListener("keydown",event=>{
  if(event.key!=="Enter"||event.isComposing||event.keyCode===229||!event.target.matches("[data-wall-online-query]"))return;
  if(event.target.disabled)return;
  const panel=content.querySelector("[data-online-source][data-online-orientation]");
  if(!panel||!["canvasSteam","canvasGameCover"].includes(state.view))return;
  event.preventDefault();
  canvasOp(state.view,"searchOnlineCover",{id:event.target.dataset.onlineGame,query:event.target.value,source:panel.dataset.onlineSource,orientation:panel.dataset.onlineOrientation});
});
function confirmDeleteGameCard(slot){
  if(!canvasDetailState.canvasGameCover?.instances?.some(card=>card.slot===slot))return;
  if(content.querySelector('[data-cover-delete-confirm]'))return;
  const dialog=document.createElement('dialog');dialog.dataset.coverDeleteConfirm='';dialog.className='canvas-cover-delete-confirm';dialog.setAttribute('role','alertdialog');dialog.setAttribute('aria-labelledby','cover-delete-title');
  const title=document.createElement('h3');title.id='cover-delete-title';title.textContent=t('\u5220\u9664\u5c55\u793a\u5361 '+(slot+1),'Delete game card '+(slot+1));
  const message=document.createElement('p');message.textContent=t('\u53ea\u5220\u9664\u8fd9\u5f20\u5c55\u793a\u5361\u7684\u8bbe\u7f6e\u548c\u5b9e\u4f8b\uff0c\u4e0d\u4f1a\u5220\u9664\u4efb\u4f55\u6e38\u620f\u6216\u5c01\u9762\u6587\u4ef6\u3002','Only this card and its settings will be removed. No game or cover files will be deleted.');
  const actions=document.createElement('div');actions.className='canvas-cover-confirm-actions';
  const cancel=document.createElement('button');cancel.type='button';cancel.className='settings-reset-button';cancel.dataset.coverDeleteCancel='';cancel.textContent=t('\u53d6\u6d88','Cancel');
  const confirm=document.createElement('button');confirm.type='button';confirm.className='settings-reset-button';confirm.dataset.coverDeleteAccept='';confirm.textContent=t('\u786e\u8ba4\u5220\u9664','Delete card');
  actions.append(cancel,confirm);dialog.append(title,message,actions);content.append(dialog);
  const dismiss=()=>{if(dialog.open)dialog.close();dialog.remove();};
  cancel.addEventListener('click',dismiss);
  dialog.addEventListener('cancel',event=>{event.preventDefault();dismiss();});
  confirm.addEventListener('click',()=>{
    dismiss();
    if(state.view==='canvasGameCover'&&canvasDetailState.canvasGameCover?.instances?.some(card=>card.slot===slot))
      if(!canvasOp('canvasGameCover','deleteInstance',{slot}))showNotice(t('\u8bbe\u7f6e\u672a\u66f4\u6539','Settings were not changed'));
  });
  dialog.showModal();cancel.focus();
}
function canvasButton(button){
  const id=button.dataset.canvasId,action=button.dataset.canvasOp;
  if(!canvasIds.includes(id)||state.view!==id||!action)return false;
  let fields={};
  if(button.dataset.index!==undefined)fields.index=Number(button.dataset.index);
  if(button.dataset.from!==undefined)fields.from=id==="canvasSteam"?button.dataset.from:Number(button.dataset.from);
  if(button.dataset.to!==undefined)fields.to=id==="canvasSteam"?button.dataset.to:Number(button.dataset.to);
  if(button.dataset.itemId!==undefined)fields.id=button.dataset.itemId;
  if(action==="searchOnlineCover"&&button.dataset.onlineQuery)fields.query=content.querySelector("[data-wall-online-query]")?.value||"";
  if(action==="searchOnlineCover"&&button.dataset.source)fields.source=button.dataset.source;
  if(["searchOnlineCover","downloadOnlineCover","previewOnlineCover","setOnlineOrientation","saveOnlineDownloads","loadOnlineMoved"].includes(action)&&button.dataset.orientation)fields.orientation=button.dataset.orientation;
  if(["downloadOnlineCover","previewOnlineCover","saveOnlineDownloads","loadOnlineMoved"].includes(action))fields.candidate=button.dataset.candidateId;
  if(button.dataset.value!==undefined)fields.value=button.dataset.value;
  if(action==="setCount"){fields.count=Number(button.dataset.value);delete fields.value;}
  if(action==="deleteInstance"){confirmDeleteGameCard(Number(button.dataset.slot));return true;}
  if(action==="selectInstance")fields.slot=Number(button.dataset.slot);
  if(action==="setInstanceEnabled")fields.enabled=button.dataset.enabled==="true";
  if(action==="setCoverSize")fields.orientation=button.dataset.orientation;
  if(action==="setAlias")fields.value=id==="canvasSteam"?(button.closest("[data-canvas-drag]")?.querySelector("[data-wall-alias]")?.value||""):(content.querySelector("[data-cover-alias]")?.value||"");
  if(action==="rename")fields.value=content.querySelector("[data-canvas-name]")?.value||"";
  if(action==="addItem")fields.kind=content.querySelector("[data-canvas-kind]")?.value==="folder"?"folder":"file";
  if(action==="geometry"){for(const key of ["x","y","width","height"])fields[key]=Number(content.querySelector(`[data-canvas-geometry="${key}"]`)?.value);}
  if(!canvasOp(id,action,fields))showNotice(t("设置未更改","Settings were not changed"));
  return true;
}
function syncCanvasPage(id){
  if(state.view!==id)return;
  syncCanvasMaterial(content,id,canvasWidgetState[id]);
  glass.sync();unmountChoice.refresh();
}
function updateCanvasDetail(message){
  const before=canvasDetailState[message.id];
  canvasDetailState={...canvasDetailState,[message.id]:message};
  if(message.settings?.online?.mode==="searching"||!message.settings?.online)onlineThumbRequest=null;
  if(state.view!==message.id||tab!=="settings")return;
  const appearance=content.querySelector("[data-canvas-cover-appearance]");if(appearance&&message.id==="canvasGameCover")appearance.hidden=message.instances.length===0;
  if(before&&JSON.stringify(before.settings)===JSON.stringify(message.settings)&&JSON.stringify(before.geometry)===JSON.stringify(message.geometry)&&before.ok===message.ok&&before.instance===message.instance&&JSON.stringify(before.instances)===JSON.stringify(message.instances))return;
  const node=content.querySelector(`[data-canvas-settings-content="${message.id}"]`);
  if(node){
    const scroll=content.querySelector(".settings-body")?.scrollTop||0;
    const previousOnline=before?.settings?.online,nextOnline=message.settings?.online;
    const sameOnline=!!previousOnline&&!!nextOnline&&previousOnline.gameId===nextOnline.gameId&&before?.instance===message.instance;
    const sameQuery=sameOnline&&previousOnline.query===nextOnline.query;
    const sameList=sameQuery&&previousOnline.source===nextOnline.source&&previousOnline.orientation===nextOnline.orientation&&previousOnline.candidates.map(c=>c.id).join(',')===nextOnline.candidates.map(c=>c.id).join(',');
    const resultScroll=sameList?node.querySelector(".canvas-online-results")?.scrollTop||0:0;
    const queryInput=sameQuery?node.querySelector('[data-wall-online-query]'):null;
    const queryDraft=queryInput?{value:queryInput.value,focused:queryInput===document.activeElement,start:queryInput.selectionStart,end:queryInput.selectionEnd}:null;
    // Thumbnail notifications are visual-only: patch only those rows, so
    // an in-progress IME composition, keyboard focus and result scroll survive.
    const withoutThumb=value=>({...value,settings:{...value.settings,online:{...value.settings.online,candidates:value.settings.online.candidates.map(({thumb,...candidate})=>candidate)}}});
    if(sameList&&JSON.stringify(withoutThumb(before))===JSON.stringify(withoutThumb(message))){
      const fragment=document.createElement("template");fragment.innerHTML=canvasSettingsContent(message.id,message);
      for(const row of node.querySelectorAll('[data-online-candidate]')){
        const other=fragment.content.querySelector('[data-online-candidate="'+row.dataset.onlineCandidate+'"]');
        if(other&&row.dataset.onlineThumbState!==other.dataset.onlineThumbState){
          row.dataset.onlineThumbState=other.dataset.onlineThumbState;
          row.querySelector('.canvas-online-thumb').replaceWith(other.querySelector('.canvas-online-thumb'));
        }
      }
      scheduleOnlineThumbs();return;
    }
    const keepCover=message.id==="canvasGameCover"&&before?.instance===message.instance;
    const search=keepCover?node.querySelector("[data-cover-search]")?.value:null;
    const aliasInput=keepCover&&before?.settings?.selectedId===message.settings?.selectedId&&before?.settings?.programPath===message.settings?.programPath?node.querySelector("[data-cover-alias]"):null;
    const alias=aliasInput&&aliasInput===document.activeElement?aliasInput.value:null;
    node.outerHTML=canvasSettingsContent(message.id,message);unmountChoice.refresh();
    if(search){const el=content.querySelector("[data-cover-search]");if(el){el.value=search;el.dispatchEvent(new Event("input",{bubbles:true}));}}
    if(alias!==null){const el=content.querySelector("[data-cover-alias]");if(el){el.value=alias;el.focus({preventScroll:true});}}
    if(queryDraft){
      const el=content.querySelector("[data-wall-online-query]");
      if(el&&!el.disabled){el.value=queryDraft.value;if(queryDraft.focused){el.focus({preventScroll:true});el.setSelectionRange(queryDraft.start,queryDraft.end);}}
    }
    const results=content.querySelector(".canvas-online-results");if(results)results.scrollTop=resultScroll;
    const body=content.querySelector(".settings-body");if(body)body.scrollTop=scroll;
    if(message.id==="canvasGameCover"&&!previousOnline&&nextOnline){
      const query=content.querySelector("[data-wall-online-query]");
      if(query){query.scrollIntoView({block:"nearest"});if(!query.disabled)query.focus({preventScroll:true});}
    }
    syncOnlineFallback();scheduleOnlineThumbs();
  }
  else render();
}
function updateVisibility() {
  islandTools.setVisible(state.view==='dynamicIsland'&&tab==='tools'&&state.visible&&!document.hidden);
  const visible = document.visibilityState === "visible" && state.visible;
  if(!visible)radialShortcut.cancel();
  clockTimer.update({
    nativeVisible: state.visible,
    documentVisible: document.visibilityState === "visible",
    view: state.view,
    tab,
    previewOpen: !!content.querySelector(".clock-preview-disclosure")?.open,
  });
  app.classList.toggle("suspended", !visible);
}
function request(scope, key, ...values) {
  if ((scope === 'clock' ? state.status : state[`${scope}Status`]) === 'saving') return;
  if (['taskbar','minimize','radial','dock','dynamicIsland'].includes(scope) && state[`${scope}Status`]==='loading') return;
  if (bridge.send(scope, key, ...values))
    dispatch({ type: "request", scope, key, value:values[0] });
  else dispatch({ type: "unavailable", scope });
}
content.addEventListener("click", (event) => {
  const button = event.target.closest("button");
  if (!button || button.disabled || button.getAttribute('aria-disabled')==='true') return;
  notices.dismiss();
  if(button.dataset.canvasOp&&canvasButton(button))return;
  if (button.dataset.canvasId && canvasIds.includes(button.dataset.canvasId)) {
    const id=button.dataset.canvasId;
    if(button.dataset.canvasAction==="configure"){tab="settings";if(state.view!==id)dispatch({type:"navigate",view:id});bridge.send(id,"configure");canvasOp(id,"snapshot");}
    else if(button.dataset.canvasAction==="toggle")bridge.send(id,"enabled",!canvasWidgetState[id]?.enabled);
    return;
  } else if (button.dataset.catalogTab) {
    const view=button.dataset.catalogTab;
    if(view==="widgets"||view==="desktopBeauty")dispatch({type:"catalog-tab",view});
  } else if (button.dataset.view) {
    tab = button.dataset.view === "todayTodo" ? "todo" : button.dataset.view === "dock" ? "dock" : "settings";
    dispatch({ type: "navigate", view: button.dataset.view });
  } else if (button.dataset.action === "back") {
    tab = "settings";
    dispatch({ type: "back" });
  } else if (button.dataset.componentSettings || button.dataset.open) {
    const directSettings = !!button.dataset.componentSettings;
    const id = button.dataset.componentSettings || button.dataset.open;
    if(id==="globalMaterial"){tab="settings";dispatch({type:"navigate",view:id});bridge.glassSettings("snapshot");}
    else if(id==="music")openMusicDesktopSettings();
    else if(id==="notes"){if(!bridge.notes("openWindow"))showNotice(t("便签暂不可用","Notes are unavailable"));}
    else if (["widgets", "clock", "calendar", "performance", "pomodoro", "countdown", "moments", "spectrum", "almanac", "todayTodo", "weather","organizer","icons","taskbar","minimize","radial","dock","dynamicIsland"].includes(id)) {
      if(id==="dynamicIsland")tab=directSettings?"settings":"home";
      else if(id==="todayTodo")tab=directSettings?"settings":"todo";
      else if(id==="dock")tab="dock";
      else tab="settings";
      dispatch({ type: "navigate", view: id });
    }
    else {
      unavailableTitle =
        [...modules, ...widgets].find((i) => i.id === id)?.title || "此功能";
      dispatch({ type: "navigate", view: "unavailable" });
    }
  } else if (button.dataset.action === "notes-toggle") {
    if (!state.notes.pending && bridge.notes("setActive", {value:!state.notes.enabled})) {
      state = {...state, notes:{...state.notes, pending:true}};
      syncNotesControls();
    }
  } else if(button.dataset.islandStyleWidget){
    if(islandStyleWidgets.includes(button.dataset.islandStyleWidget)){
      state={...state,islandStyleWidget:button.dataset.islandStyleWidget};syncIslandControls(content,state);
    }
  } else if(button.dataset.islandClockStyle){
    const style=button.dataset.islandClockStyle;
    if(['simple','progress','digital','date','flip','pixel'].includes(style)&&style!==(state.dynamicIsland.clockStyle??'simple'))request('dynamicIsland','clockStyle',style);
  } else if(button.dataset.islandCalendarStyle){
    const style=button.dataset.islandCalendarStyle;
    if(['default','chinese-almanac'].includes(style)&&style!==(state.dynamicIsland.calendarStyle??'default'))request('dynamicIsland','calendarStyle',style);
  } else if(button.dataset.islandCountdownStyle){
    const style=button.dataset.islandCountdownStyle;
    if(['standard','violet'].includes(style)&&style!==(state.dynamicIsland.countdownStyle??'standard'))request('dynamicIsland','countdownStyle',style);
  } else if (button.dataset.islandPreference) {
    const key=button.dataset.islandPreference;
    if(key==='material'&&button.dataset.value==='blur-glass')bridge.glassSettings('variant',{component:'dynamicIsland',blurGlass:true});
    else if(['material','size','animationSpeed','bounce'].includes(key)&&(key==='material'?chosenMaterial('dynamicIsland'):state.dynamicIsland[key])!==button.dataset.value)request('dynamicIsland',key,button.dataset.value);
  } else if (button.dataset.islandScreen!==undefined) {
    const screen=Number(button.dataset.islandScreen);
    if(Number.isInteger(screen)&&screen>=0&&screen<=64&&screen!==state.dynamicIsland.screen)request('dynamicIsland','screen',screen);
  } else if (button.dataset.islandExpansion) {
    const mode=button.dataset.islandExpansion;
    if(['click','hover'].includes(mode)&&state.dynamicIsland.hover!==(mode==='hover'))request('dynamicIsland','hover',mode==='hover');
  } else if (button.matches('button[data-island-shape]')) {
    if(button.dataset.islandShape!==state.dynamicIsland.shape)request('dynamicIsland','shape',button.dataset.islandShape);
  } else if (button.dataset.dockScreen!==undefined) {
    const screen=Number(button.dataset.dockScreen);
    if(Number.isInteger(screen)&&screen>=0&&screen<=state.dock.screenCount&&screen!==state.dock.screen)request('dock','screen',screen);
  } else if (button.dataset.dockRunningPreview!==undefined) {
    const preview=button.dataset.dockRunningPreview==='true';
    if(state.dock.showRunning&&preview!==state.dock.runningPreview)request('dock','runningPreview',preview);
  } else if (button.dataset.dockSummonMode) {
    const mode=button.dataset.dockSummonMode;
    if(state.dock.summonEnabled&&mode!==state.dock.summonMode)request('dock','summonMode',mode);
  } else if (button.dataset.dockMaterial) {
    if(button.dataset.dockMaterial==='blur-glass')bridge.glassSettings('variant',{component:'dock',blurGlass:true});
    else if(button.dataset.dockMaterial!==chosenMaterial('dock'))request('dock','material',button.dataset.dockMaterial);
  } else if (button.dataset.dockPosition) {
    if(button.dataset.dockPosition!==state.dock.positionMode)request('dock','positionMode',button.dataset.dockPosition);
  } else if (componentCommands.action(button.dataset.action)) return;
  else if (button.dataset.action === "music-toggle" || button.dataset.musicAction === "desktop-enabled")
    musicDesktopController.setEnabled(!musicDesktopState.enabled);
  else if (button.dataset.action === "clear") {
    const input = button.closest("form").querySelector("input");
    input.value = "";
    input.focus();
    button.hidden = true;
  } else if (button.dataset.tab) {
    tab = button.dataset.tab;
    render();
    if(state.view==='dynamicIsland'&&tab==='notifications')sendIslandNotificationCommand({version:1,scope:'island-notifications',action:'snapshot'});
  }
});
content.addEventListener("pointerdown", (event) => {
  if (event.button !== 0 || event.target.closest?.("[data-canvas-drag]") || !isWindowDragTarget(event.target)) return;
  if (bridge.send("window", "drag")) event.preventDefault();
}, true);
content.addEventListener("input", (event) => {
  if(event.target.matches('[data-island-hover-delay]')){
    if(event.target.disabled||event.target.getAttribute('aria-disabled')==='true')syncIslandControls(content,state);
    else previewIslandHoverDelay(event.target,event.target.valueAsNumber);
    return;
  }
  if(componentCommands.input(event.target))return;
  if (event.target.matches(".SearchInput"))
    event.target.closest("form").querySelector(".SearchClear").hidden =
      !event.target.value;
});
content.addEventListener("submit", (event) => {
  if (!event.target.matches(".ModuleSearch")) return;
  event.preventDefault();
  const query = event.target.querySelector("input").value.trim();
  if (query) dispatch({ type: "navigate", view: "search", query });
});
content.addEventListener("change", (event) => {
  if(event.target.id==='dock-edge'){
    const edge=event.target.value;
    if(event.target.disabled||!['top','bottom','left','right'].includes(edge)){syncDockControls(content,state);return;}
    if(edge!==(state.dock.edge??'bottom'))request('dock','edge',edge);
    return;
  }
  if(event.target.matches('[data-island-hover-delay]')){
    const slider=event.target,value=slider.valueAsNumber;
    if(slider.disabled||slider.getAttribute('aria-disabled')==='true'||!validIslandHoverDelay(value)){syncIslandControls(content,state);return;}
    if(value!==(state.dynamicIsland.hoverDelayMs??300)){
      slider.dataset.submitted=String(value);request('dynamicIsland','hoverDelayMs',value);
    }
    return;
  }
  if(componentCommands.change(event.target))return;
});
// Native <details> toggle events do not bubble; capture also covers new pages.
content.addEventListener(
  "toggle",
  (event) => {
    if (event.target.matches(".clock-preview-disclosure")) updateVisibility();
  },
  true,
);
document.addEventListener("visibilitychange", updateVisibility);
const unsubscribe = bridge.subscribe((message) => {
  interactionMotion.capture();
  if(message.type==="whats-new-state"){whatsNew.show(message);return;}
  if(message.type==='island-tools-state') {
    state={...state,islandTools:message,islandToolsStatus:message.error?'error':'ready'};
    islandTools.receive(message);return;
  }
  if(message.type==='glass-settings-state'){glass.receive(message);if(canvasIds.includes(state.view))syncCanvasPage(state.view);else if(state.view==='musicDesktop'){syncMusicDesktopSettings(content,musicDesktopState);unmountChoice.refresh();}else if(state.view!=='globalMaterial'){componentSettings.syncScopes([state.view],state);unmountChoice.refresh();}return;}
  if(message.type==='dynamicIsland-preview')return;
  if(message.type==='todo-board-state'){todoBoards.receive(message);return;}
  if (DIAGNOSTICS_ENABLED) {
  const previousEvents=new Set(diagnosticsRecorder.list().map(event=>
    `${event.type}|${event.firstAt}|${JSON.stringify(event.details)}`));
  const previousNativeEvents=new Set(diagnosticsRecorder.native().events.map(event=>
    `${event.module||''}|${event.kind}|${event.firstAt||event.at}|${event.error||''}|${event.expected||''}|${event.actual||''}`));
  diagnosticsRecorder.record(message);
  const newLocalIssue=diagnosticsRecorder.list().find(event=>{
    const key=`${event.type}|${event.firstAt}|${JSON.stringify(event.details)}`;
    return !previousEvents.has(key) &&
      (event.details?.error||event.details?.catalogError||event.details?.kind==='effect-mismatch');
  });
  const newNativeIssue=diagnosticsRecorder.native().events.find(event=>{
    if(event.kind!=='error'&&event.kind!=='effect-mismatch')return false;
    const key=`${event.module||''}|${event.kind}|${event.firstAt||event.at}|${event.error||''}|${event.expected||''}|${event.actual||''}`;
    return !previousNativeEvents.has(key);
  });
  let showedMismatchNotice=false;
  if(message.type==='diagnostics-state'||message.type?.endsWith('-state')) {
    const current=diagnosticsRecorder.mismatches();
    const currentKeys=new Set(current.map(item=>JSON.stringify([item.component,item.expected,item.actual])));
    const newlyDetected=[];
    for(const mismatch of current) {
      const key=JSON.stringify([mismatch.component,mismatch.expected,mismatch.actual]);
      if(!announcedDiagnosticMismatches.has(key)) {
        announcedDiagnosticFaults.add([mismatch.component,'effect-mismatch',mismatch.expected,mismatch.actual].join('|'));
        newlyDetected.push(mismatch);
      }
      announcedDiagnosticMismatches.add(key);
    }
    if(newlyDetected.length) {
      showedMismatchNotice=true;
      const mismatch=newlyDetected[0];
      const component=({dock:'Dock',taskbar:t('任务栏','Taskbar'),wallpaper:t('壁纸','Wallpaper')})[mismatch.component]||mismatch.component;
      showNotice(newlyDetected.length>1
        ? t(`诊断发现 ${newlyDetected.length} 个效果不一致，包括 ${component}（当前状态：${mismatch.actual}）`,
          `Diagnostics found ${newlyDetected.length} effect mismatches, including ${component} (observed: ${mismatch.actual}).`)
        : t(`诊断发现 ${component} 已启用，但当前状态与预期不符（${mismatch.actual}）`,
          `Diagnostics found ${component} enabled, but its observed state differs from the expected effect (${mismatch.actual}).`));
    }
    for(const key of [...announcedDiagnosticMismatches])if(!currentKeys.has(key))announcedDiagnosticMismatches.delete(key);
    for(const key of [...announcedDiagnosticFaults]) {
      const parts=key.split('|');
      if(parts[1]==='effect-mismatch'&&!currentKeys.has(JSON.stringify([parts[0],parts[2],parts[3]])))
        announcedDiagnosticFaults.delete(key);
    }
  }
  const issue=newLocalIssue ? {
    module:newLocalIssue.type.replace(/-state$/,''),kind:newLocalIssue.details?.kind||'error',
    expected:newLocalIssue.details?.expected||'',actual:newLocalIssue.details?.actual||'',
    error:newLocalIssue.details?.error||newLocalIssue.details?.catalogError||newLocalIssue.details?.status||'',
  } : newNativeIssue;
  const issueKey=issue?(issue.kind==='effect-mismatch'
    ? [issue.module||'',issue.kind||'',issue.expected||'',issue.actual||''].join('|')
    : [issue.module||'',issue.kind||'',issue.expected||'',issue.actual||'',issue.error||''].join('|')):'';
  if(issue&&!showedMismatchNotice&&!announcedDiagnosticFaults.has(issueKey)) {
    announcedDiagnosticFaults.add(issueKey);
    showNotice(t('阿虞发现组件运行异常，诊断记录已保存。打开“诊断与维护”查看详情。',
      'ayu detected a component fault and saved diagnostic details. Open Diagnostics & maintenance to review them.'));
  }
  if(message.type==='diagnostics-state'&&diagnosticsRecorder.native().events.length===0&&
      diagnosticsRecorder.native().mismatches.length===0)announcedDiagnosticFaults.clear();
  }
  if (message.type === "notes-state") {
    receiveNotes(message);
    return;
  }
  if (message.type === "app-update-notice") {
    const current=applicationSettings.updateState();
    if(message.kind==="available"&&current.version===message.updateVersion&&current.status==="ready")modal.showUpdate(current);
    else if(message.kind==="available"&&current.version===message.updateVersion&&current.status==="downloading")modal.showUpdate(current);
    else modal.showUpdateResult(message);
    return;
  }
  if(message.type==="canvas-state"){canvasWidgetState=canvasStateOf(message);if(state.view==="widgets"||state.view==="search")render();else if(canvasIds.includes(state.view))syncCanvasPage(state.view);return;}
  if(message.type==="canvas-settings-state"){updateCanvasDetail(message);return;}
  if (applicationSettings.handleMessage(message)) return;
  if (message.type === "navigate") {
    if (message.page === "applicationSettings") {
      showApplicationSettings(message.section);
      return;
    }
    if(message.page==="music") {
      if(message.section==="desktop")openMusicDesktopSettings();
      return;
    }
    if(canvasIds.includes(message.page)){
      tab="settings";
      if(state.view!==message.page){state={...state,view:message.page,history:["home","desktopBeauty","widgets"]};render();}
      canvasOp(message.page,"snapshot");return;
    }
    const isIsland=message.page==='dynamicIsland';
    const showIslandNotifications=isIsland&&message.section==='notifications';
    const showIslandStyle=isIsland&&message.section&&!showIslandNotifications;
    tab = isIsland ? (showIslandNotifications ? 'notifications' : 'home') : message.page==="todayTodo" ? "todo" : message.page==="dock" ? "dock" : "settings";
    if(showIslandStyle)state={...state,islandStyleWidget:message.section};
    if (state.view !== message.page) {
      state = {...state, view:message.page, history:["icons","taskbar","minimize","radial","dock","dynamicIsland"].includes(message.page)?["home","desktopBeauty"]:["home","desktopBeauty","widgets"]};
    }
    render();
    if(showIslandNotifications)sendIslandNotificationCommand({version:1,scope:'island-notifications',action:'snapshot'});
    if(showIslandStyle)content.querySelector('[data-island-styles]')?.scrollIntoView({block:'nearest'});
    if(message.page==='radial'&&message.section==='shortcut')radialShortcut.start({waitForState:true});
  } else if (message.type === "visibility") {
    state = reduce(state, { type: "host", message });
    updateVisibility();
    if (!message.visible && state.visible === false &&
      state.visibilityGeneration === message.generation)
      visibilityCleanup.acknowledge(message.generation);
  } else dispatch({ type: "host", message });
});
window.addEventListener("beforeunload", () => {
  islandTools.dispose();glass.dispose();whatsNew.dispose();
  clearTimeout(islandNotificationTimeout);unmountIslandNotifications();
  interactionMotion.dispose();
  unmountExpandedWidgets();
  todoBoards.dispose();
  notices.dispose();
  modal.dispose();
  musicDesktopController.dispose();
  unmountSelect();
  unmountOrganizerTitleEditor();
  unmountChoice();
  unmountRanges();
  radialShortcut.dispose();
  clockTimer.dispose();
  applicationSettings.dispose();
  titlebar.dispose();
  unsubscribe();
});
render();
initialized = true;
prepareInitialView(content).then(() => {
  if (!bridge.send("ready")) dispatch({ type: "unavailable", scope:"all" });
  else {
    applicationSettings.requestSnapshot();
  }
}).catch(() => {
  // Keep the native startup deadline active; its visible error path handles
  // missing local assets instead of declaring an incomplete first page ready.
  showNotice(t("首页资源加载失败，请检查安装包内的界面资源。","Could not load home page resources. Check the UI resources in the installation package."));
});
