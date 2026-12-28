import test from "node:test";
import assert from "node:assert/strict";
import {mountWhatsNew,validWhatsNewRelease,validWhatsNewState} from "../whats-new.js";
const note={version:1,type:"whats-new-state",release:"1.0.1.2",displayVersion:"1.0.1",
  title:{"zh-CN":"更新内容","zh-TW":"更新內容",en:"What's new"},
  bullets:{"zh-CN":["<script>text only</script>"],"zh-TW":["更新"],en:["<img src=x> text only"]}};
class Node extends EventTarget {
  constructor(doc,tag){super();this.ownerDocument=doc;this.tagName=tag;this.children=[];this.attrs=new Map();this.isConnected=true;this.textContent="";}
  append(...nodes){for(const node of nodes){node.parent=this;this.children.push(node);}}
  replaceChildren(...nodes){this.children=[];this.append(...nodes);}
  setAttribute(key,value){this.attrs.set(key,value);}
  hasAttribute(key){return this.attrs.has(key);}
  removeAttribute(key){this.attrs.delete(key);}
  showModal(){this.open=true;this.setAttribute("open","");}
  close(){this.open=false;this.removeAttribute("open");this.dispatchEvent(new Event("close"));}
  focus(){this.ownerDocument.activeElement=this;}
  remove(){this.isConnected=false;this.parent.children=this.parent.children.filter(node=>node!==this);}
  get cls(){return this.className;}
}
function fixture(){
  const doc={nodeType:9,activeElement:null,createElement(tag){return new Node(doc,tag);}};
  doc.body=doc.createElement("body");
  const prior=doc.createElement("button");doc.body.append(prior);prior.focus();
  return {doc,prior};
}
function find(node,cls){
  if(node.cls===cls)return node;
  for(const child of node.children){const result=find(child,cls);if(result)return result;}
}
test("strict release identity and bounded localized message",()=>{
  assert(validWhatsNewRelease("1.0.1.2"));
  for(const bad of ["1.0.1","01.0.1.2","1.0.1.2.3","1.0.1.4294967296","1.0.1.-1","1.0.1.2x",""])assert(!validWhatsNewRelease(bad));
  assert(validWhatsNewState(note));
  assert(!validWhatsNewState({...note,displayVersion:"1.0.2"}));
  assert(!validWhatsNewState({...note,bullets:{...note.bullets,en:["x".repeat(351)]}}));
  assert(!validWhatsNewState({...note,title:{"zh-CN":"x"}}));
});
test("one modal and one explicit acknowledgment despite duplicate messages and close events",()=>{
  const {doc,prior}=fixture(),acked=[];
  const controller=mountWhatsNew(doc.body,{ack:release=>acked.push(release)});
  const dialog=find(doc.body,"ayu-whats-new"),list=find(doc.body,"ayu-whats-new__list");
  assert(controller.show(note));
  assert.equal(dialog.open,true);
  assert.equal(list.children[0].tagName,"li");
  assert.equal(list.children[0].textContent,"<script>text only</script>");
  assert.equal(controller.show(note),false);
  controller.setLanguage("en");
  assert.equal(list.children[0].textContent,"<img src=x> text only");
  find(doc.body,"ayu-whats-new__okay").dispatchEvent(new Event("click"));
  assert.deepEqual(acked,["1.0.1.2"]);
  assert.equal(dialog.open,false);
  assert.equal(doc.activeElement,prior);
  dialog.dispatchEvent(new Event("close"));
  assert.equal(controller.show(note),false);
  assert.equal(controller.dismiss(),false);
  assert.deepEqual(acked,["1.0.1.2"]);
  const next={...note,release:"1.0.1.3"};
  assert(controller.show(next));
  const escape=new Event("cancel",{cancelable:true});dialog.dispatchEvent(escape);
  assert(escape.defaultPrevented);
  assert.deepEqual(acked,["1.0.1.2","1.0.1.3"]);
  controller.dispose();
});
test("closing manager without dismissing is not a fabricated acknowledgment",()=>{
  const {doc}=fixture(),acked=[];
  const controller=mountWhatsNew(doc,{ack:release=>acked.push(release)});
  assert(controller.show(note));controller.dispose();
  assert.equal(find(doc.body,"ayu-whats-new"),undefined);
  assert.deepEqual(acked,[]);
  assert(!controller.show(note));
});

test("actual manager changelog remains dark and legible in dark and light appearances",{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:30000
},async()=>{
  const {fileURLToPath}=await import('node:url');
  const {createBrowserHarness,createFixturePage}=await import('./component-settings-browser.mjs');
  const output=fileURLToPath(new URL('../../../build-artifacts/native-rebuild/whats-new-appearance-browser/',import.meta.url));
  const harness=await createBrowserHarness(output);
  try{
    const {context,page,report}=await createFixturePage(harness,{width:1100,height:720});
    try{
      for(const [appearance,release] of [['dark','1.0.1.8'],['light-blue','1.0.1.9']]){
        await page.evaluate(({appearance,message})=>{document.documentElement.dataset.uiTheme=appearance;componentFixture.receive(message);},{appearance,message:{...note,release}});
        const dialog=page.locator('.ayu-whats-new[open]');
        assert.equal(await dialog.isVisible(),true);
        const palette=await dialog.evaluate(node=>{
          const style=getComputedStyle(node),title=getComputedStyle(node.querySelector('h2')),body=getComputedStyle(node.querySelector('li'));
          return {background:style.backgroundColor,text:style.color,title:title.color,body:body.color};
        });
        assert.deepEqual(palette,{background:'rgb(25, 30, 40)',text:'rgb(245, 247, 252)',title:'rgb(245, 247, 252)',body:'rgb(245, 247, 252)'});
        await page.screenshot({path:output+appearance+'.png'});
        await dialog.locator('.ayu-whats-new__okay').click();
        // Repeat with realistic long release notes at a small viewport. The
        // user should see the text and action without losing the footer.
        await page.setViewportSize({width:620,height:500});
        const bullets=Array.from({length:10},(_,i)=>(i+1)+". \u4fee\u590d\u684c\u9762\u7ec4\u4ef6\u7684\u7a97\u53e3\u5c42\u7ea7\u3001\u5347\u7ea7\u63d0\u793a\u3001\u4e3b\u9898\u6750\u8d28\u548c\u9009\u62e9\u6846\u3002\u4fdd\u7559\u539f\u7248\u529f\u80fd\uff0c\u6d4b\u8bd5\u5355\u72ec\u8bbe\u7f6e\uff0c\u68c0\u67e5\u8fde\u7eed\u5207\u6362\u65f6\u7684\u52a8\u6548\u548c\u5b9e\u9645\u7a97\u53e3\u3002");
        const full={...note,release:release==='1.0.1.8'?'1.0.1.10':'1.0.1.11',bullets:{'zh-CN':bullets,'zh-TW':bullets,en:bullets}};
        await page.evaluate(message=>componentFixture.receive(message),full);
        const scroll=await dialog.evaluate(node=>{
          const list=node.querySelector('ul'),okay=node.querySelector('.ayu-whats-new__okay'),rect=okay.getBoundingClientRect();
          return {scrollable:list.scrollHeight>list.clientHeight,okayVisible:rect.top>=0&&rect.bottom<=innerHeight,rows:list.children.length};
        });
        assert.deepEqual(scroll,{scrollable:true,okayVisible:true,rows:10});
        await page.screenshot({path:output+appearance+'-compact.png'});
        await dialog.locator('.ayu-whats-new__okay').click();
        await page.setViewportSize({width:1100,height:720});
      }
      assert.deepEqual(report.errors,[]);
    }finally{await context.close();}
  }finally{await harness.close();}
});