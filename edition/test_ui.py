"""Offline Edge headless smoke test of the manager using a mock native WebView2 bridge."""
import os,subprocess,pathlib,threading,http.server,re,sys,tempfile,html
from pathlib import Path
root=Path(__file__).resolve().parents[1]/"native-rebuild"/"ui"
js="""
const check=(b,m)=>{if(!b)throw new Error(m)};
const $=s=>document.querySelector(s);
window.chrome=window.chrome||{};
const api=window.chrome.webview=new EventTarget();
// Edge dump-dom can finish virtual time before painting the second frame.
window.requestAnimationFrame=cb=>window.setTimeout(()=>cb(performance.now()),16);
window.cancelAnimationFrame=id=>clearTimeout(id);
const results=[];
const done=()=>document.documentElement.setAttribute("data-test",JSON.stringify(results));
const fail=m=>{results.push('ERROR '+m);done()};
window.addEventListener("error",e=>fail(e.message+' '+e.filename+':'+e.lineno));
window.addEventListener("unhandledrejection",e=>fail(e.reason));
const qy={bound:true,mods:3,vk:84,locked:false,launch:true,widgets:true,launchAlpha:87,widgetAlpha:81,blur:72,error:""};
api.postMessage=m=>{
 if(typeof m==='string'&&m.includes('ready')){results.push('ready');done()}
 if(m.type==='ayu-archive'){results.push(m.action);return}
 if(m.type!=='qy-command')return;
 if(m.action==='toggle')qy.locked=!qy.locked;
 if(m.action==='bind'){qy.mods=m.mods;qy.vk=m.vk}
 if(m.action==='style'){qy.launchAlpha=m.launchAlpha;qy.widgetAlpha=m.widgetAlpha;qy.blur=m.blur}
 api.dispatchEvent(new MessageEvent("message",{data:{type:"taskbar-state",qy,applying:false,fullyHidden:qy.locked,hideApplied:qy.locked}}));
};
window.addEventListener("load",()=>{
 try{
 check($('[data-qy-open]')&&$('[data-open=dock]')&&!document.body.innerText.includes("壁纸"),'catalog');
 results.push('home');
 $('[data-qy-open]').click();
 check($('#qy-settings').open&&$('#qy-state').textContent.includes('Ctrl + Alt + T'),'open manager');
 $('#qy-toggle').click();check(qy.locked&&$('#qy-toggle').textContent==='解除锁定','lock');
 $('#qy-toggle').click();check(!qy.locked,'unlock');
 $('#qy-settings select').value='89'; $('#qy-bind').click();check(qy.vk===89,'bind');
 $('#qy-launchAlpha').value=55;$('#qy-launchAlpha').dispatchEvent(new Event('change',{bubbles:true}));
 check(qy.launchAlpha==55&&qy.widgetAlpha==81,'glass');
 $('#qy-settings [data-qy-close]').click();check(!$('#qy-settings').open,'close');
 for(const action of ['store','restore']){
  $('[data-qy-open]').click();$('[data-archive='+action+']').click();
  check(!$('#qy-settings').open&&results.includes(action),'archive action');
 }
 check(!document.body.innerText.includes('登录')&&!document.querySelector('[data-settings-section=account]'),'login removed');
 results.push('settings');
 $('[data-open=widgets]').click();check($('[data-open=organizer]'),'organizer list');
 $('[data-open=organizer]').click();
 check($('.ayu-organize [data-archive=store]')&&$('.ayu-organize [data-archive=restore]'),'organizer controls');
 $('[data-action=back]').click();
 $('[data-titlebar-settings]').click();check($('[data-settings-section=general]')&&!document.body.innerText.includes('壁纸'),'general');
 $('[data-settings-section=about]').click();check(document.body.innerText.includes('AGPL'),'attribution');
 results.push('PASS');
 done();
 }catch(e){fail(e.stack)}
});
"""
class Handler(http.server.SimpleHTTPRequestHandler):
 def __init__(self,*args,**kw):super().__init__(*args,directory=str(root),**kw)
 def log_message(self,*args):pass
 def do_GET(self):
  if self.path=="/test.js":
   b=js.encode("utf8");mime="text/javascript"
  elif self.path=="/":
   b=(root/"index.html").read_text(encoding="utf8").replace('<script type="module" src="app.js">','<script src="test.js"></script><script type="module" src="app.js">').encode("utf8")
   mime="text/html"
  else:return super().do_GET()
  self.send_response(200);self.send_header("Content-type",mime+"; charset=utf-8");self.send_header('Content-Length',str(len(b)));self.end_headers();self.wfile.write(b)
with http.server.ThreadingHTTPServer(("127.0.0.1",0),Handler) as server:
 threading.Thread(target=server.serve_forever,daemon=True).start()
 directory=Path(tempfile.mkdtemp(dir=Path.cwd(),prefix="test-profile-"))
 edge=Path(os.environ["ProgramFiles(x86)"])/"Microsoft/Edge/Application/msedge.exe"
 res=subprocess.run([str(edge),"--headless","--disable-extensions","--disable-background-networking","--disable-sync",
   "--no-first-run","--no-default-browser-check","--disable-gpu","--window-size=1280,820","--user-data-dir="+str(directory),
   "--virtual-time-budget=4500","--dump-dom","http://127.0.0.1:"+str(server.server_port)+"/"],capture_output=True,timeout=38)
 doc=res.stdout.decode("utf8","replace");m=re.search('data-test="([^"]+)"',doc)
 print(html.unescape(m.group(1)) if m else (res.stderr.decode("utf8","replace")[-580:],doc[:140]))
 server.shutdown()
 if not m or 'ERROR' in m[1] or 'PASS' not in m[1] or 'ready' not in m[1]:sys.exit(1)
