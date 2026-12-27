import {canvasCard,canvasIds} from "./canvas-components.js";
import { escapeHTML as h, back, toggle } from "./dom.js";
import { modules, widgets, localizedItem } from "./catalog.js";
import { t } from "./localization.js";
import { searchCatalog, taskbarDisplayedPreferences, organizerDisplayedEnabled } from "./state.js";
import { organizerStatus } from "./organizer.js";
export function toolbar(active,query="") {
  return `<div class="ModuleToolbar qy-bar">
      <div class="qy-brand"><span aria-hidden="true">◈</span>阿虞桌面</div>
      <nav aria-label="${t("美化工具","Desktop customization")}">
        <button type="button" data-open="widgets" data-catalog-tab="widgets" aria-pressed="${active==="widgets"}">${t("桌面组件","Widgets")}</button>
        <button type="button" data-view="desktopBeauty" data-catalog-tab="desktopBeauty" aria-pressed="${active!=="widgets"}"><svg aria-hidden="true" width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8"><path d="M3 7h4m4 0h10M3 17h10m4 0h4"/><circle cx="9" cy="7" r="2.5"/><circle cx="15" cy="17" r="2.5"/></svg>${t("桌面增强","Customize")}</button>
      </nav><div class="toolbar-side right qy-toolbar-side">${searchBox(query)}<button type="button" class="qy-advanced" data-qy-open aria-label="${t("桌面增强设置","Advanced desktop settings")}" title="${t("桌面增强设置","Advanced desktop settings")}"><svg width="17" height="17" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" aria-hidden="true"><path d="M4 7h8m4 0h4M4 17h3m4 0h9"/><circle cx="14" cy="7" r="2"/><circle cx="9" cy="17" r="2"/></svg></button></div></div>`;
}
export function searchBox(query = "") {
  const label=t("搜索美化工具和组件","Search styles and widgets");
  return `<form class="ModuleSearch" role="search"><svg width="15" height="15" viewBox="0 0 24 24" aria-hidden="true"><circle cx="10.5" cy="10.5" r="7" fill="none" stroke="currentColor" stroke-width="2.8"/><path d="m16 16 5 5" stroke="currentColor" stroke-width="2.8"/></svg><input class="SearchInput" name="q" autocomplete="off" spellcheck="false" placeholder="${label}" aria-label="${label}" value="${h(query)}"><button type="button" class="SearchClear" data-action="clear" aria-label="${t("清除搜索","Clear search")}" ${query ? "" : "hidden"}>×</button></form>`;
}
export function card(item, state, isWidget = false) {
  const display=localizedItem(item);
  if(canvasIds.includes(item.id))return canvasCard(display,state.canvasWidgets?.[item.id]);
  const supported = ["clock","calendar","performance","pomodoro","countdown","moments","spectrum","almanac","todayTodo","weather","organizer","icons","taskbar","minimize","radial","dock","dynamicIsland","music","notes","globalMaterial"].includes(item.id);
  const preferences = item.id==='music'?state.musicDesktop:item.id==='notes'?state.notes:item.id==='taskbar'?taskbarDisplayedPreferences(state):state[item.id];
  const enabled = item.id==='organizer'?organizerDisplayedEnabled(state):supported && !!preferences?.enabled;
  const status = item.id === "clock" ? state.status : state[`${item.id}Status`];
  const pending = item.id==='music'||item.id==='notes'?!!preferences?.pending:
    status === "saving" || (["taskbar","minimize","radial","dock","dynamicIsland"].includes(item.id) && status === "loading");
  const action = item.id === "clock" ? "toggle" : supported ? `${item.id}-toggle` : "unsupported";
  const busyLabel=item.id==='organizer'?`<span class="organizer-pending" data-organizer-pending role="status" ${pending?'':'hidden'}>${pending?h(organizerStatus(state)):''}</span>`:'';
  const control=toggle(enabled, display.title, action, supported ? pending : true);
  const organizerControl=item.id==='organizer'?control.replace('<button ',`<button aria-busy="${pending}" title="${pending?h(organizerStatus(state)):''}" `):control;
  const settingsLabel=h(t(`打开${display.title}设置`,`Open ${display.title} settings`));
  const settingsButton=supported?`<button type="button" class="CardSettings" data-component-settings="${item.id}" aria-label="${settingsLabel}"><svg aria-hidden="true" width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"><path d="M12 2.5l1.5 2.7 3 .8 2.7-1 2 3.5-2.2 2v3l2.2 2-2 3.5-2.7-1-3 .8L12 21.5l-1.5-2.7-3-.8-2.7 1-2-3.5 2.2-2v-3l-2.2-2 2-3.5 2.7 1 3-.8z"/><circle cx="12" cy="12" r="3"/></svg><span>${t("设置","Settings")}</span></button>`:"";
  return `<article class="Card" aria-label="${h(display.title)}${isWidget ? t("组件"," widget") : t("模块"," module")}${t("卡片"," card")}"><button class="OpenButton" data-open="${item.id}" aria-label="${h(t(`打开${display.title}设置`,`Open ${display.title} settings`))}"><h3 class="Title">${h(display.title)}</h3><p class="Description">${h(display.description)}</p></button>${settingsButton}${isWidget || item.toggle ? `<div class="Toggle">${busyLabel}${organizerControl}</div>` : ""}</article>`;
}
export function catalog(state, isWidgets) {
  return `<div class="ExperienceRoot">${toolbar(isWidgets?"widgets":"desktopBeauty")}<div class="MarketShell"><section class="DesktopBeautyLayout"><div class="CardGrid" role="region" aria-label="${isWidgets ? t("组件列表","Widgets") : t("桌面美化模块","Desktop styles")}">${(isWidgets ? widgets : modules).filter(item=>!item.hidden).map((item) => card(item, state, isWidgets)).join("")}</div></section></div></div>`;
}
export function syncMusicDesktopControls(root,state,action='music-toggle') {
  root.querySelectorAll(`[data-action="${action}"]`).forEach(button=>{
    button.classList.toggle('checked',state.enabled);
    button.setAttribute('aria-checked',String(state.enabled));
    button.disabled=state.pending;
  });
}
export function search(state) {
  const result=searchCatalog([...modules,...widgets].filter(item=>!item.hidden),state.query);
  const cards=result.map(item=>card(item,state,widgets.some(widget=>widget.id===item.id))).join("");
  return `<div class="ExperienceRoot"><div class="MarketShell"><section class="DesktopBeautyLayout">
    <div class="SearchResultsHead">${back()}<div class="SearchResultsSearch">${searchBox(state.query)}</div></div>
    <div class="CardGrid">${cards || `<p class="empty">${t("没有找到匹配的内容","No matching content found")}</p>`}</div>
  </section></div></div>`;
}
export function unavailablePage(title) {
  return `<div class="settings"><div class="settings-head">${back()}<div><h3>${h(title)}</h3><p>${t("该功能暂未接入","This feature is not yet available")}</p></div></div><div class="settings-body"><p>${t(`此版本尚未接入${h(title)}，没有更改系统设置。`,`${h(title)} is not available in this version. System settings have not been changed.`)}</p></div></div>`;
}
