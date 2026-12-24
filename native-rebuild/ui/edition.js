// Ayu Desktop customization, 2026-12-21. AGPL-3.0.
const host=window.chrome?.webview;
const dialog=document.createElement("dialog");
dialog.id="qy-settings";
dialog.setAttribute("aria-labelledby","qy-title");
const keys=[..."ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"].map(x=>[x,x.charCodeAt(0)]);
for(let i=1;i<=11;i++)keys.push(["F"+i,111+i]);
const modifiers=[["Ctrl",2],["Alt",1],["Shift",4],["Win",8]];
function range(id,label,value,min=0){
  return `<label class="qy-range"><span>${label}</span><input type="range" id="qy-${id}" min="${min}" max="100" value="${value}"><output>${value}%</output></label>`;
}
dialog.innerHTML=`
<header><div><div class="qy-caption">阿虞桌面</div><h2 id="qy-title">桌面增强</h2></div><button data-qy-close aria-label="关闭设置">×</button></header>
<section>
  <div class="qy-row"><h3>Windows 任务栏</h3><button id="qy-toggle" disabled>锁定隐藏</button></div>
  <p id="qy-state" role="status">正在读取状态…</p>
  <div class="qy-keys" role="group" aria-label="锁定和解锁快捷键">
    ${modifiers.map(([label,bit])=>`<label><input type="checkbox" value="${bit}"><span>${label}</span></label>`).join("")}
    <span>+</span><select aria-label="主键">${keys.map(([label,code])=>`<option value="${code}">${label}</option>`).join("")}</select>
    <button id="qy-bind">保存快捷键</button>
  </div>
  <p>Dock 开启时，锁定后按窗口状态切换。可在 Dock 设置中选择最大化时使用的任务栏。解锁后始终使用 Windows 任务栏。</p>
</section>
<section>
  <div class="qy-row"><h3>磨砂玻璃</h3><button id="qy-default">恢复默认外观</button></div>
  <label class="qy-check"><input id="qy-launch" type="checkbox" role="switch" checked>启动台与文件夹面板</label>
  ${range("launchAlpha","背景不透明度",87,5)}
  <label class="qy-check"><input id="qy-widgets" type="checkbox" role="switch" checked>自定义组件玻璃背景不透明度</label>
  ${range("widgetAlpha","背景不透明度",81,5)}
  ${range("blur","启动台纹理柔化",72)}
  <p>各组件的材质和模糊程度在各自设置页调整。选择「无材质」时背景透明。</p>
</section>
<section>
  <h3>图标收纳 · 整理桌面</h3>
  <p>新收纳目录默认不占桌面。已有的「阿虞收纳」可点「移出桌面」迁移，原文件、收纳记录和快捷入口都会保留。公共快捷方式会单独确认。</p>
  <div class="qy-row"><button data-archive="store">整理到分类文件夹</button><button data-archive="restore">还原到桌面</button></div>
  <div class="qy-row" style="margin-top:10px"><button data-archive="relocate">移出桌面</button><button data-archive="open">打开收纳目录</button></div>
  <p>拖动图标到分类标签可改分类。拖入启动台或 Dock 火箭图标会移走原快捷方式。</p>
</section>
<footer><span id="qy-result" aria-live="polite"></span><button data-qy-close>完成</button></footer>`;
document.body.append(dialog);
const $=s=>dialog.querySelector(s);
const switches=[...dialog.querySelectorAll(".qy-keys input")];
let edit=false,ready=false;
function send(action,fields={}){
  if(!host?.postMessage){$("#qy-result").textContent="未连接到桌面服务";return;}
  host.postMessage({version:1,type:"qy-command",action,...fields});
}
function ranges(){
  for(const id of ["launchAlpha","widgetAlpha","blur"]){
    const input=$("#qy-"+id);
    input.disabled=id==="blur"?!$("#qy-launch").checked:
      !$(id==="launchAlpha"?"#qy-launch":"#qy-widgets").checked;
    input.nextElementSibling.textContent=input.value+"%";
  }
}
function setStyle(q){
  for(const id of ["launch","widgets"])$("#qy-"+id).checked=q[id];
  for(const id of ["launchAlpha","widgetAlpha","blur"])$("#qy-"+id).value=q[id];
  ranges();
}
function saveStyle(){
  ranges();
  send("style",{launch:+$("#qy-launch").checked,widgets:+$("#qy-widgets").checked,
    launchAlpha:+$("#qy-launchAlpha").value,widgetAlpha:+$("#qy-widgetAlpha").value,blur:+$("#qy-blur").value});
}
function render(message){
  const q=message.qy;

  const mode=q.maximizedTaskbarMode===3?"windows":q.maximizedTaskbarMode===2?"none":"native";
  document.documentElement.dataset.ayuTaskbarMode=mode;
  const modeControl=document.getElementById("ayu-taskbar-mode");
  if(modeControl)modeControl.value=mode;
  if(!dialog.open)return;
  const status=$("#qy-state");
  const key=keys.find(([,vk])=>vk===q.vk)?.[0]||"?";
  const combo=[...modifiers.filter(([,bit])=>q.mods&bit).map(([name])=>name),key].join(" + ");
  const failed=q.locked&&(!q.automatic||q.dockOwns)&&!message.applying&&(!message.hideApplied||!message.fullyHidden);
  status.textContent=mode==="windows"?"Windows 原生模式，无需快捷键解锁。":!q.bound?"快捷键不可用，请更换组合后保存。":
    message.applying?"正在应用设置…":failed?"隐藏未生效，请先解锁并退出其他任务栏管理程序。":
    (q.automatic?(q.locked?"按窗口自动切换":"使用 Windows 任务栏"):(q.locked?"已锁定隐藏":"未锁定"))+"　·　"+combo;
  $("#qy-toggle").disabled=mode==="windows"||message.applying||(!q.bound&&!q.locked);
  $("#qy-toggle").textContent=mode==="windows"?"Windows 原生模式":q.automatic?(q.locked?"使用 Windows 任务栏":"恢复自动切换"):(q.locked?"解除锁定":"锁定隐藏");
  if(!edit){
    switches.forEach(el=>el.checked=!!(q.mods&Number(el.value)));
    $("select").value=q.vk;
  }
  if(!ready){setStyle(q);ready=true;}
  const errors={busy:"快捷键已占用，请换一个组合。",save:"无法保存设置，请重试。",invalid:"请至少选一个修饰键。",toggle:"操作失败，请重试。"};
  $("#qy-result").textContent=errors[q.error]||"";
}
host?.addEventListener?.("message",({data})=>{
  if(data?.type==="taskbar-state"&&data.qy)render(data);
});
document.addEventListener("change",e=>{
  if(e.target.id==="ayu-taskbar-mode")send("taskbar-mode",{mode:e.target.value==="windows"?3:e.target.value==="none"?2:1});
});
if(host)send("read");
document.addEventListener("click",e=>{
  const action=e.target.closest(".ayu-organize [data-archive]")?.dataset.archive;
  if(action&&host?.postMessage){host.postMessage({version:1,type:"ayu-archive",action});return;}
  if(!e.target.closest("[data-qy-open]"))return;
  ready=false;edit=false;
  dialog.showModal();send("read");
});
dialog.addEventListener("click",e=>{
  if(e.target.dataset.archive&&host?.postMessage){
    dialog.close();host.postMessage({version:1,type:"ayu-archive",action:e.target.dataset.archive});return;
  }
  if(e.target.closest("[data-qy-close]"))dialog.close();
  else if(e.target.id==="qy-toggle")send("toggle");
  else if(e.target.id==="qy-default"){
    setStyle({launch:true,widgets:true,launchAlpha:87,widgetAlpha:81,blur:72});saveStyle();
  }else if(e.target.id==="qy-bind"){
    const mods=switches.reduce((sum,el)=>el.checked?sum|Number(el.value):sum,0);
    if(!mods){$("#qy-result").textContent="请至少选一个修饰键。";return;}
    edit=false;send("bind",{mods,vk:+$("select").value});
  }
});
dialog.addEventListener("input",event=>{
  if(event.target.closest(".qy-keys"))edit=true;
  else ranges();
});
dialog.addEventListener("change",event=>{
  if(!event.target.closest(".qy-keys"))saveStyle();
});
