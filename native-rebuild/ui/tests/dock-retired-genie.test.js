import test from "node:test";
import assert from "node:assert/strict";
import {initialState,reduce} from "../state.js";
import {dockPage,validDockState} from "../dock.js";
import {createBridge,validHostMessage} from "../bridge.js";
import {setLanguage} from "../localization.js";

const retired=["animation","animateRestore","animateLaunch","animateClose","animationDuration"];
test("Dock settings no longer expose retired Genie controls in either language",()=>{
  try {
    for(const language of ["zh-CN","en"]){
      setLanguage(language);
      const state=initialState();
      for(const key of retired)assert.equal(Object.hasOwn(state.dock,key),false);
      const html=dockPage(state,"settings");
      assert.doesNotMatch(html,/data-action="dock-(animation|animateRestore|animateLaunch|animateClose)"|dock-animation-duration|data-dock-animation-options|Genie animation/);
      assert.match(html,/dock-launchpad-enabled/);
      assert.match(html,/dock-show-running/);
    }
  }finally{setLanguage("zh-CN");}
});
test("Retired Genie bridge rejects old commands while Dock enable remains functional",()=>{
  const sent=[],bridge=createBridge({postMessage:value=>sent.push(value)});
  for(const key of retired)assert.equal(bridge.send("dock",key,key==="animationDuration"?400:true),false);
  assert.equal(bridge.send("dock","enabled",true),true);
  assert.deepEqual(sent,["v1|dock|enabled|true"]);
  const message={version:1,type:"dock-state",enabled:true,running:true,material:"liquid-glass",reflection:false,systemTray:false,summonEnabled:false,summonShortcutCode:0,summonHotkeyRegistered:false,iconScale:100,position:50,bottomOffset:0,iconSpacing:10,pinned:0,added:0,materialStatus:"inactive",loadStatus:"loaded",error:"",result:"applied",saved:true};
  assert.equal(validDockState(message),true);
  assert.equal(validHostMessage(message),true);
  const state=reduce(initialState(),{type:"host",message});
  assert.equal(state.dock.running,true);
  for(const key of retired)assert.equal(Object.hasOwn(state.dock,key),false);
});
