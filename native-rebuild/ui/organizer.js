import {settingsFrame,settingsSelect,settingsGroup,syncSettingsSelect,settingsReset,syncSettingsControlBusy} from './settings-frame.js';
import {glassSettingsSection,glassMaterialValue} from './glass-settings.js';
import {escapeHTML,toggle} from './dom.js';
import {t} from './localization.js';
import {organizerDisplayedEnabled} from './state.js';
import {settingsRange,syncSettingsRange} from './settings-range.js';
const materials=()=>[['liquid-glass',t('液态玻璃','Liquid glass')],['frosted-glass',t('磨砂玻璃','Frosted glass')],['blur-glass',t('毛玻璃','Blur glass')],['acrylic',t('亚克力材质','Acrylic')],['none',t('无材质','No material')]];
export function organizerStatus(state){
  if(state.organizerStatus==='saving')return typeof state.organizerPending==='boolean'
    ? state.organizerPending?t('正在开启...','Starting...'):t('正在关闭...','Stopping...')
    : '';
  if(state.organizerStatus==='loading')return t('正在读取设置...','Loading settings...');
  if(state.organizerStatus==='unavailable')return t('桌面宿主未连接，图标收纳设置未保存','Desktop host disconnected. Icon organizer settings were not saved.');
  if(state.organizerStatus==='error')return {
    runtime:t('图标收纳启动失败，请检查安装文件','Could not start the icon organizer. Check the installation files.'),save:t('图标收纳设置保存失败，已恢复此前设置，请重试','Could not save icon organizer settings. Previous settings restored. Please try again.'),
    rollback:t('图标收纳恢复失败，请重新启用组件','Could not restore the icon organizer. Enable the widget again.'),editor:t('收纳标题编辑器启动失败，请重试','Could not open the organizer title editor. Please try again.'),
    open:t('无法打开收纳项目，请检查默认应用和访问权限','Could not open the item. Check the default app and access permissions.'),invalid:t('收纳项目无效，请选择有效的本地文件或文件夹','Invalid item. Select a valid local file or folder.'),
    recycle:t('部分图标未移入回收站，已保留在收纳中','Some icons could not be recycled and remain in the collection.'),
    target:t('收纳项目不存在或无法访问，请检查原文件','The item is missing or inaccessible. Check the original file.'),limit:t('收纳框数量已达上限，请合并或关闭空收纳框后重试','The collection limit has been reached. Merge collections or close empty collections and try again.'),
    'auto-archive':t('自动收纳未完成，请检查桌面原文件、收纳目录、同名文件或占用情况。','Automatic collection could not finish. Check the original desktop item and archive for collisions or files in use.'),
    'restore-in-use':t('文件正在被使用，请退出占用它的程序后再移回桌面。','The file is in use. Close the program using it before restoring to the desktop.'),
    restore:t('部分项目未能移回桌面，请查看还原失败的提醒。','Some items could not be restored to the desktop. See the restore failure message.'),
    archive:t('无法读取所选收纳目录。请确认硬盘已连接，并选择原来的「阿虞收纳」文件夹或其上一级目录。','Could not read the archive directory. Check that the drive is connected, then select the existing Ayu archive or its parent.'),
  }[state.organizerError]||t('图标收纳配置读取失败，当前使用默认设置；尚未保存','Could not load icon organizer settings. Using defaults; not yet saved.');
  if(state.organizerLoadStatus==='recovered')return t('已从备份恢复图标收纳配置，尚未保存到主配置','Icon organizer settings restored from backup; not yet saved to the main configuration.');
  if(state.organizerMaterialStatus==='transparent-fallback')return t('当前使用兼容材质','Using a compatible material.');
  return '';
}
export function organizerNotice(state,{previousStatus,hasInlineStatus=false}={}){
  if(hasInlineStatus)return null;
  // Native restore already presents its own detailed warning; avoid a duplicate toast.
  if(state.organizerStatus==='error'&&['restore','restore-in-use'].includes(state.organizerError))return null;
  if(['error','unavailable','recovered'].includes(state.organizerStatus))return organizerStatus(state);
  if(state.organizerStatus==='saved'&&previousStatus==='saving')return !state.organizer.enabled&&!state.organizer.running
    ?t('图标收纳已关闭','Icon organizer closed')
    :t('图标收纳设置已应用并保存','Icon organizer settings applied and saved');
  return null;
}
const archiveBlocked=state=>['loading','saving','unavailable'].includes(state.organizerStatus);
const archivePath=state=>(state.organizer.archiveDirectorySelected!==false&&state.organizer.archiveDirectory)||(state.organizer.archiveDirectory?t('尚未选择存储位置（当前读取：','No storage location selected (currently reading: ')+state.organizer.archiveDirectory+t('）',')'):t('尚未选择存储位置','No storage location selected'));
export function organizerPage(state,tab='settings'){
  const description=t('在桌面集中收纳快捷方式、文件与文件夹。','Organize shortcuts, files and folders on your desktop.');
  const disabled=state.organizerStatus==='saving',p=state.organizer;
  const body=tab==='settings'?
    settingsGroup(`<div class="setting-row organizer-title-row">
      <button type="button" id="organizer-title" class="organizer-collection-name" data-organizer-title
        title="${escapeHTML(t('双击或按 F2 编辑名称','Double-click or press F2 to edit the name'))}"
        ${!canEditTitle(state)?'disabled':''}>${escapeHTML(p.title)}</button>
      <input type="text" class="organizer-title-input" data-organizer-title-input
        aria-label="${escapeHTML(t('收纳名称','Collection name'))}" maxlength="160" hidden>
    </div>`,t('名称','Name'))+
    settingsGroup(`<div class="setting-row"><label for="organizer-material">${t('材质设置','Material')}</label>${settingsSelect('organizer-material',t('材质设置','Material'),glassMaterialValue('organizer',p.material),materials(),disabled)}</div>`,t('材质','Material'))+
    glassSettingsSection('organizer')+
    settingsGroup(
    `<div class="setting-row">${settingsRange('organizer-icon-scale',t('图标大小','Icon size'),p.iconScale??70,50,120,'%',disabled,'organizer','iconScale')}</div>`+
    `<div class="setting-row">${settingsRange('organizer-icon-spacing',t('左右间距','Horizontal spacing'),p.iconSpacing??8,0,24,' px',disabled,'organizer','iconSpacing')}</div>`+
    `<div class="setting-row">${settingsRange('organizer-icon-row-spacing',t('上下间距','Vertical spacing'),p.iconRowSpacing??p.iconSpacing??8,0,24,' px',disabled,'organizer','iconRowSpacing')}</div>`+
    `<div class="setting-row"><label>${t('图标名称','Icon names')}</label>${toggle(p.showNames??true,t('图标名称','Icon names'),'organizer-show-names',disabled)}</div>`,t('图标','Icons'))+
    settingsGroup(
    `<div class="setting-row"><label>${t('同步新图标','Collect new icons')}</label>${toggle(p.collectNew??true,t('同步新图标','Collect new icons'),'organizer-collect-new',disabled)}</div>`,t('自动收纳','Automatic collection'))+
    settingsGroup(
    `<div class="setting-row ayu-organize"><button type="button" data-archive="store">整理到分类文件夹</button><button type="button" data-archive="restore">还原到桌面</button></div>
     <div class="setting-row ayu-organize"><button type="button" data-archive="relocate">移出桌面</button><button type="button" data-archive="open">打开收纳目录</button></div>
     <p class="ayu-organize-note">右键收纳篮分组标题，可重命名或删除分组。删除分组只把项目归入默认分组，不删除原文件。拖动分组标签可调整顺序。</p>
    <p class="ayu-organize-note">拖动到分类标签或右键改分类。尚未实际搬迁的图标可能仍引用桌面原件，请核对真实文件位置，勿直接删除。</p>`,'整理桌面')+
    settingsGroup(
      `<div class="setting-row"><label for="organizer-archive-path">${t('读取路径','Read from')}</label>
         <output id="organizer-archive-path" data-organizer-archive-path title="${escapeHTML(archivePath(state))}" style="overflow-wrap:anywhere;user-select:text" dir="auto">${escapeHTML(archivePath(state))}</output></div>
       <div class="setting-row ayu-organize"><button type="button" data-action="organizer-archive-choose" ${archiveBlocked(state)?'disabled':''}>${t('选择收纳目录…','Choose archive directory…')}</button>
         <button type="button" data-action="organizer-archive-refresh" ${archiveBlocked(state)?'disabled':''}>${t('刷新收纳','Refresh archive')}</button></div>
       <p class="ayu-organize-note">${t('可以选择 D 盘已有的「阿虞收纳」文件夹，也可以选择它所在的上一级目录。刷新只重新读取现有文件和分类，不会搬动或删除文件。','Choose an existing Ayu archive folder on D:, its parent directory, or a new storage location. Refresh reads existing files and groups without moving or deleting them.')}</p>`,
      t('收纳目录','Archive directory'))+
    settingsReset('organizer-reset',disabled,{currentStyle:true}):
    `<div class="settings-details"><h3>${t('功能说明','About this widget')}</h3>
      <p>${t('收纳篮按大分组和子分类整理，默认图标大小为 70%。已有桌面项目可显示在相应分组中；显示图标不一定代表源文件已移动。请先设置专用收纳目录，按需选择自动或手动收纳。','The organizer uses groups and subgroups, with 70% icon size by default. Existing desktop items can appear in their respective groups; displaying an icon does not necessarily mean the source was moved. Choose a dedicated archive folder and use automatic or manual collection as needed.')}</p>
      <p>${t('可将文件或文件夹拖入收纳，拖动图标排序，双击打开。右键收纳空白处，选择「显示方式」可切换折叠或展开，也可选择列表或图标布局。两项选择分别保存。','Drag files or folders into the organizer, drag icons to reorder them, and double-click to open. Right-click an empty area and choose Display to collapse or expand the organizer or switch between list and icon layouts. Each choice is saved separately.')}</p>
      <p>点击分类可筛选当前标签。右键图标或按 Delete，选择「仅从收纳移除」会保留源文件，选择「删除源文件」需要确认。整理桌面后移除图标不会自动把文件移回桌面，仍可使用「还原到桌面」。</p>
      <p>${t('开启「同步新图标」后，新建的个人桌面文件、文件夹和快捷方式会在确认文件名后自动归类并移动到已设置的收纳目录；重名尝试编号，未设置目录或文件被占用时保留在原位。关闭时，新项目留在 Windows 桌面，可手动拖入篮中或使用一键收纳。','With Collect new icons enabled, newly created personal desktop items are classified and moved into the configured archive after naming. Duplicate names are numbered when possible. Items stay in place if no folder is configured or they are in use. Turn it off to leave new items on the Windows desktop and collect them manually.')}</p>
    </div>`;
  return settingsFrame({title:t('图标收纳','Icon organizer'),description,tab,body,status:organizerStatus(state),error:state.organizerStatus==='error',scope:'organizer'});
}
const titleEdits=new WeakMap();
const canEditTitle=state=>!['loading','saving','unavailable'].includes(state.organizerStatus) && !!state.organizer.selectedCollectionId;

function closeTitleEditor(input,restoreFocus=false) {
  titleEdits.delete(input);
  const label=input.previousElementSibling;
  label.hidden=false;
  input.hidden=true;
  if(restoreFocus)label.focus();
}

export function mountOrganizerTitleEditor(root,{getState,save}) {
  const begin=label=>{
    const state=getState();
    if(!canEditTitle(state)||label.hidden)return;
    const input=label.nextElementSibling;
    const {selectedCollectionId,title}=state.organizer;
    titleEdits.set(input,{selectedCollectionId,title});
    input.value=title;
    input.setCustomValidity('');
    input.hidden=false;
    label.hidden=true;
    input.focus();
    input.select();
  };
  const end=(input,{commit,restoreFocus})=>{
    const edit=titleEdits.get(input);
    if(!edit)return;
    const state=getState(),name=input.value.trim();
    if(commit && [...name].length>80 && restoreFocus) {
      input.setCustomValidity(t('名称不能超过 80 个字符','The name must be 80 characters or fewer'));
      input.reportValidity();
      return;
    }
    closeTitleEditor(input,restoreFocus);
    if(commit && name && [...name].length<=80 && name!==edit.title && canEditTitle(state) &&
      state.organizer.selectedCollectionId===edit.selectedCollectionId && state.organizer.title===edit.title)
      save(edit.selectedCollectionId,name);
  };
  const dblclick=event=>{
    const label=event.target.closest?.('[data-organizer-title]');
    if(label && event.button===0)begin(label);
  };
  const click=event=>{
    const label=event.target.closest?.('[data-organizer-title]');
    if(label && event.detail===0)begin(label);
  };
  const keydown=event=>{
    if(event.isComposing||event.keyCode===229)return;
    if(event.target.matches?.('[data-organizer-title-input]') && ['Enter','Escape'].includes(event.key)) {
      event.preventDefault();
      end(event.target,{commit:event.key==='Enter',restoreFocus:true});
    } else if(event.target.matches?.('[data-organizer-title]') && event.key==='F2') {
      event.preventDefault();
      begin(event.target);
    }
  };
  const focusout=event=>{
    if(titleEdits.has(event.target))end(event.target,{commit:true,restoreFocus:false});
  };
  const input=event=>{
    if(titleEdits.has(event.target))event.target.setCustomValidity('');
  };
  const handlers={dblclick,click,keydown,focusout,input};
  for(const [event,handler] of Object.entries(handlers))root.addEventListener(event,handler);
  return ()=>{for(const [event,handler] of Object.entries(handlers))root.removeEventListener(event,handler);};
}

export function syncOrganizerControls(root,state){
  const disabled=state.organizerStatus==='saving';
  root.querySelectorAll('[data-action="organizer-toggle"]').forEach(button=>{
    const enabled=organizerDisplayedEnabled(state);
    button.classList.toggle('checked',enabled);button.setAttribute('aria-checked',String(enabled));button.disabled=disabled;
    button.setAttribute('aria-busy',String(disabled));
    button.title=disabled?organizerStatus(state):'';
  });
  root.querySelectorAll('[data-organizer-pending]').forEach(label=>{
    label.textContent=disabled?organizerStatus(state):'';label.hidden=!disabled;
  });
  syncSettingsSelect(root,'organizer-material',glassMaterialValue('organizer',state.organizer.material),materials(),disabled);
  const title=root.querySelector('[data-organizer-title]');
  if(title) {
    if(title.textContent!==state.organizer.title)title.textContent=state.organizer.title;
    const input=title.nextElementSibling,editing=input&&titleEdits.get(input);
    const editable=canEditTitle(state);
    if(editing && (!editable || editing.selectedCollectionId!==state.organizer.selectedCollectionId ||
      editing.title!==state.organizer.title))closeTitleEditor(input);
    syncSettingsControlBusy(title,!editable);
  }
  syncSettingsRange(root,'organizer-icon-scale',state.organizer.iconScale??70,50,120,'%',disabled);
  syncSettingsRange(root,'organizer-icon-spacing',state.organizer.iconSpacing??8,0,24,' px',disabled);
  syncSettingsRange(root,'organizer-icon-row-spacing',state.organizer.iconRowSpacing??state.organizer.iconSpacing??8,0,24,' px',disabled);
  root.querySelectorAll('[data-action="organizer-show-names"]').forEach(button=>{
    const enabled=state.organizer.showNames??true;
    button.classList.toggle('checked',enabled);button.setAttribute('aria-checked',String(enabled));button.disabled=disabled;
  });
  root.querySelectorAll('[data-action="organizer-collect-new"]').forEach(button=>{
    const enabled=state.organizer.collectNew??true;
    button.classList.toggle('checked',enabled);button.setAttribute('aria-checked',String(enabled));button.disabled=disabled;
  });
  const archive=root.querySelector('[data-organizer-archive-path]');
  if(archive){archive.textContent=archivePath(state);archive.title=archivePath(state);}
  root.querySelectorAll('[data-action="organizer-archive-choose"],[data-action="organizer-archive-refresh"]')
    .forEach(button=>syncSettingsControlBusy(button,archiveBlocked(state)));
  const reset=root.querySelector('[data-action="organizer-reset"]');if(reset)reset.disabled=disabled;
  const status=root.querySelector('[data-settings-scope="organizer"] .status');
  if(status){status.textContent=organizerStatus(state);status.hidden=!status.textContent;status.setAttribute('role',state.organizerStatus==='error'?'alert':'status');status.classList.toggle('error',state.organizerStatus==='error');}
}
