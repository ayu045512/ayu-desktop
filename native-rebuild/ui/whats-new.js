const languages = ["zh-CN","zh-TW","en"];
const labels = {
  "zh-CN": {version:"当前版本", close:"关闭", okay:"知道了"},
  "zh-TW": {version:"目前版本", close:"關閉", okay:"知道了"},
  en:{version:"Version", close:"Close", okay:"Got it"},
};
export function validWhatsNewRelease(release) {
  return typeof release==="string" && /^(0|[1-9][0-9]{0,9})(\.(0|[1-9][0-9]{0,9})){3}$/.test(release) &&
    release.split(".").every(part=>Number(part)<=0xffffffff);
}
const localized = (object, valid) => !!object && typeof object==="object" &&
  !Array.isArray(object) && languages.every(lang=>Object.hasOwn(object,lang)&&valid(object[lang]));
const boundedText=(value,limit)=>typeof value==="string"&&value.length>0&&value.length<=limit&&
  !/[\u0000-\u001f\u007f]/.test(value);
export function validWhatsNewState(m) {
  return !!m && m.version===1 && m.type==="whats-new-state" &&
    validWhatsNewRelease(m.release) && m.displayVersion===m.release.split(".").slice(0,3).join(".") &&
    localized(m.title,value=>boundedText(value,100)) &&
    localized(m.bullets,items=>Array.isArray(items)&&items.length>=1&&items.length<=12&&
      items.every(item=>boundedText(item,350)));
}
// Mount once outside the rerendered manager content (document.body). Browser
// dialogs trap focus natively; no data-driven HTML or external resource loads.
export function mountWhatsNew(root,{ack=()=>false,language="zh-CN"}={}) {
  const doc=root?.nodeType===9?root:root?.ownerDocument;
  const parent=root?.nodeType===9?root.body:root;
  if(!doc||!parent)throw new TypeError("What's new needs a document root");
  const make=(tag,cls)=>{const node=doc.createElement(tag);if(cls)node.className=cls;return node;};
  const dialog=make("dialog","ayu-whats-new");
  dialog.setAttribute("aria-modal","true");
  dialog.setAttribute("aria-labelledby","ayu-whats-new-title");
  dialog.setAttribute("aria-describedby","ayu-whats-new-list");
  const panel=make("section","ayu-whats-new__surface");
  const header=make("header","ayu-whats-new__header");
  const title=make("h2","ayu-whats-new__title");title.id="ayu-whats-new-title";
  const close=make("button","ayu-whats-new__close");close.type="button";close.textContent="×";
  header.append(title,close);
  const version=make("p","ayu-whats-new__version");
  const list=make("ul","ayu-whats-new__list");list.id="ayu-whats-new-list";
  const actions=make("footer","ayu-whats-new__actions");
  const okay=make("button","ayu-whats-new__okay");okay.type="button";actions.append(okay);
  panel.append(header,version,list,actions);dialog.append(panel);parent.append(dialog);
  const shown=new Set();
  let active=null,priorFocus=null,disposed=false;
  const normalize=value=>languages.includes(value)?value:"zh-CN";
  const redraw=()=>{
    if(!active)return;
    const lang=normalize(language),copy=labels[lang];
    title.textContent=active.title[lang];
    version.textContent=copy.version+" "+active.displayVersion;
    list.replaceChildren(...active.bullets[lang].map(item=>{const li=make("li");li.textContent=item;return li;}));
    close.setAttribute("aria-label",copy.close);okay.textContent=copy.okay;
  };
  const isOpen=()=>dialog.open||dialog.hasAttribute("open");
  const shut=()=>{
    if(!isOpen())return;
    if(typeof dialog.close==="function")dialog.close();
    else dialog.removeAttribute("open");
  };
  const restoreFocus=()=>{
    if(priorFocus?.isConnected!==false)priorFocus?.focus?.();
    priorFocus=null;
  };
  const dismiss=()=>{
    if(disposed||!active)return false;
    const release=active.release;
    active=null; // A queued browser close event cannot repeat acknowledgment.
    shut();restoreFocus();
    try{ack(release);}catch{/* Do not turn a local write error into a crash. */}
    return true;
  };
  close.addEventListener("click",dismiss);
  okay.addEventListener("click",dismiss);
  dialog.addEventListener("cancel",event=>{event.preventDefault();dismiss();});
  dialog.addEventListener("close",()=>{if(active&&!isOpen())dismiss();});
  return {
    show(message){
      if(disposed||active||!validWhatsNewState(message)||shown.has(message.release))return false;
      active=message;shown.add(message.release);priorFocus=doc.activeElement;
      redraw();
      if(typeof dialog.showModal==="function"){
        try{dialog.showModal();}catch{dialog.setAttribute("open","");}
      }else dialog.setAttribute("open","");
      okay.focus();
      return true;
    },
    setLanguage(value){language=normalize(value);redraw();},
    dismiss,
    dispose(){
      if(disposed)return;disposed=true;active=null;shut();restoreFocus();dialog.remove();
    },
  };
}
