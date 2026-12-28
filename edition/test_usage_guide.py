"""Actual manager-to-guide smoke test using an isolated Headless Edge/WebView bridge fixture."""
import functools
import html
import http.server
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading

ROOT = Path(__file__).resolve().parents[1] / "native-rebuild" / "ui"
JS = r"""
const result=[];
const done=()=>document.documentElement.setAttribute("data-guide-test",JSON.stringify(result));
const check=(condition,label)=>{if(!condition)throw new Error(label);result.push(label)};
window.addEventListener("error",event=>{result.push("ERROR "+event.message+" at "+event.filename+":"+event.lineno+":"+event.colno);done()});
window.addEventListener("unhandledrejection",event=>{result.push("ERROR "+String(event.reason));done()});
window.chrome=window.chrome||{};
const api=window.chrome.webview=new EventTarget();
let settings={version:1,type:"app-settings-state",revision:1,language:"zh-CN",
 uiTheme:"dark-violet",performanceSettings:{fullscreenBehavior:"pause",focusBehavior:"ignore",
 batteryBehavior:"ignore",powerSaverBehavior:"ignore",remoteDesktopBehavior:"pause",
 restartAfterLockScreen:false,displayPausePolicy:"per-display",algorithm:"grid"},
 autostart:false,updateReminders:true,busy:false,error:"",update:{status:"idle",version:"",progress:0}};
const updateCommands=[];
const receive=data=>api.dispatchEvent(new MessageEvent("message",{data}));
api.postMessage=command=>{
 if(command==="v1|ready"||(command?.scope==="app-settings"&&command.action==="snapshot")) {
   queueMicrotask(()=>receive(settings));
   if(command==="v1|ready")result.push("ready");
 }else if(command?.scope==="app-settings"){
   updateCommands.push(command);
   if(command.action==="updateReminders"){
     settings={...settings,revision:settings.revision+1,updateReminders:command.value};
     queueMicrotask(()=>receive(settings));
   }else if(command.action==="checkUpdate"){
     settings={...settings,revision:settings.revision+1,update:{status:"available",version:"1.0.2.2",progress:0}};
     queueMicrotask(()=>receive(settings));
   }else if(command.action==="downloadUpdate"){
     settings={...settings,revision:settings.revision+1,busy:true,update:{status:"downloading",version:"1.0.2.2",progress:53}};
     queueMicrotask(()=>receive(settings));
   }else if(command.action==="installUpdate"){
     settings={...settings,revision:settings.revision+1,busy:false,update:{status:"installing",version:"1.0.2.2",progress:100}};
     queueMicrotask(()=>receive(settings));
   }
 }
};
const q=selector=>document.querySelector(selector);
const active=()=>q('[data-settings-panel="guide"]');
const guide=()=>active()?.textContent||"";
const tick=ms=>new Promise(resolve=>setTimeout(resolve,ms));
window.requestAnimationFrame=cb=>setTimeout(()=>cb(performance.now()),16);
window.cancelAnimationFrame=id=>clearTimeout(id);
window.addEventListener("load",async()=>{
 try{
  await tick(100);
  check(q('[data-titlebar-settings]'),"home button");
  q('[data-titlebar-settings]').click();
  await tick(150);
  check(q('[data-setting=updateReminders]').checked,"auto check switch enabled");
  q('[data-setting=updateReminders]').click();
  await tick(70);
  check(!q('[data-setting=updateReminders]').checked&&updateCommands.some(c=>c.action==="updateReminders"&&c.value===false),"automatic checks can be disabled");
  q('[data-settings-section=about]').click();
  await tick(70);
  q('[data-settings-action=checkUpdate]').click();
  await tick(70);
  check(updateCommands.some(c=>c.action==="checkUpdate")&&q('[data-update-status]').textContent.includes("1.0.2.2"),"manual update checks and result");
  q('[data-settings-action=openRelease]').click();
  q('[data-settings-action=rollback]').click();
  check(updateCommands.some(c=>c.action==="openRelease")&&updateCommands.some(c=>c.action==="rollback"),"official fallback and rollback commands");
  document.hasFocus=()=>true;
  q('[data-settings-action=downloadUpdate]').click();
  await tick(120);
  check(updateCommands.some(c=>c.action==="downloadUpdate"),"manual in-app download command");
  check(q('.lume-modal').open&&q('[data-lume-modal-progress]').value===53&&!q('[data-lume-modal-progress]').hidden,"download progress shown in small dialog");
  check(!q('[data-update-progress]')&&!q('[data-update-status]').textContent.includes("53%"),"no duplicate progress in About");
  check(!updateCommands.some(c=>c.action==="installUpdate"),"downloading never triggers install");
  q('[data-lume-modal-secondary]').click();
  await tick(40);
  check(!q('.lume-modal').open&&!q('[data-view-update-progress]').hidden,"continue download in background");
  q('[data-view-update-progress]').click();
  await tick(40);
  check(q('.lume-modal').open&&q('[data-lume-modal-progress]').value===53,"reopen live download progress");
  settings={...settings,revision:settings.revision+1,busy:false,update:{status:"ready",version:"1.0.2.2",progress:100}};
  receive(settings);
  await tick(80);
  check(q('.lume-modal').open&&q('[data-lume-modal-progress]').hidden&&!q('[data-lume-modal-primary]').disabled,"verified ready prompts for explicit install");
  q('[data-lume-modal-secondary]').click();
  check(!updateCommands.some(c=>c.action==="installUpdate"),"later does not run installer");
  q('[data-settings-action=installUpdate]').click();
  await tick(80);
  check(updateCommands.filter(c=>c.action==="installUpdate").length===1,"explicit update command only once");
  if(q('.lume-modal').open)q('[data-lume-modal-close]').click();
  settings={...settings,revision:settings.revision+1,busy:true,update:{status:"downloading",version:"1.0.2.2",progress:20}};
  receive(settings);
  await tick(80);
  settings={...settings,revision:settings.revision+1,busy:false,error:"update-timeout",update:{status:"error",version:"1.0.2.2",progress:0}};
  receive(settings);
  await tick(80);
  check(q('.lume-modal').open&&q('[data-lume-modal-body]').textContent.includes("GitHub"),"update failure dialog explains manual GitHub fallback");
  q('[data-lume-modal-primary]').click();
  check(q('[data-update-status]').textContent.includes("GitHub")&&!q('[data-settings-action=openRelease]').disabled,"About failure explains manual GitHub fallback");
  settings={...settings,error:""};
  settings={...settings,revision:settings.revision+1,busy:false,update:{status:"idle",version:"",progress:0}};
  receive(settings);
  await tick(70);
  check(q('[data-settings-section=guide]'),"guide entry");
  q('[data-settings-section=guide]').click();
  await tick(150);
  check(active()&&!active().hidden&&active().dataset.guideLanguage==="zh-CN","Chinese guide panel open");
  check(guide().includes("智能切换模式、Windows 原生模式或大 Dock 模式")&&!guide().includes("紧凑 Dock"),"current taskbar modes");
  check(guide().includes("确认文件名后自动归类并移动")&&guide().includes("关闭时，新项目留在桌面"),"automatic and manual mode");
  check(guide().includes("不要公开上传完整报告"),"diagnostics privacy");
  check(["环形应用选择器","灵动收纳盒","游戏展示卡","联网","Alt ×2","剪切板历史","调整层级"].every(topic=>guide().includes(topic)),"expanded guide covers currently released components and controls");

  check(active().querySelectorAll("details").length===8,"eight guide sections");
  active().querySelectorAll("details")[1].querySelector("summary").click();
  await tick(30);
  check(active().querySelectorAll("details")[1].open,"guide section expands");
  q('[data-settings-section=support]').click();
  await tick(100);
  check(q('[data-support-action=open-help]'),"local support link");
  q('[data-support-action=open-help]').click();
  await tick(100);
  check(!active().hidden,"support returns to guide");
  settings={...settings,revision:settings.revision+1,language:"en"};
  receive(settings);
  await tick(100);
  check(active().dataset.guideLanguage==="en"&&guide().includes("Smart switching, Windows native mode and Large Dock mode")&&!guide().includes("Compact Dock"),"English guide updates");
  check(guide().includes("Do not upload full reports publicly"),"English diagnostic privacy");
  result.push("PASS");done();
 }catch(error){result.push("ERROR "+error.stack);done()}
});
"""

class Handler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == "/test-guide.js":
            data = JS.encode("utf8")
            mime = "text/javascript"
        elif self.path == "/":
            template = (ROOT / "index.html").read_text(encoding="utf8")
            marker = '<script type="module" src="app.js">'
            assert template.count(marker) == 1
            data = template.replace(marker, '<script src="test-guide.js"></script>' + marker).encode("utf8")
            mime = "text/html"
        else:
            return super().do_GET()
        self.send_response(200)
        self.send_header("Content-Type", mime + "; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

def main():
    edge = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft/Edge/Application/msedge.exe"
    if not edge.is_file():
        raise RuntimeError("Microsoft Edge is required for the offline browser test.")
    handler = functools.partial(Handler, directory=str(ROOT))
    with tempfile.TemporaryDirectory(prefix="ayu-guide-test-") as profile:
        with http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler) as server:
            threading.Thread(target=server.serve_forever, daemon=True).start()
            try:
                res = subprocess.run(
                    [str(edge), "--headless", "--disable-extensions", "--disable-background-networking",
                     "--disable-sync", "--no-first-run", "--no-default-browser-check", "--disable-gpu",
                     "--no-proxy-server", "--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1",
                     "--window-size=1280,820", "--user-data-dir=" + profile, "--virtual-time-budget=6000",
                     "--dump-dom", f"http://127.0.0.1:{server.server_port}/"],
                    capture_output=True, timeout=45, creationflags=subprocess.CREATE_NO_WINDOW)
            finally:
                server.shutdown()
        doc = res.stdout.decode("utf8", "replace")
        match = re.search(r'data-guide-test="([^"]+)"', doc)
        value = html.unescape(match.group(1)) if match else ""
        print(value or "No guide result")
        return 0 if res.returncode==0 and '"PASS"' in value and "ERROR" not in value and '"ready"' in value else 1

if __name__ == "__main__":
    sys.exit(main())
