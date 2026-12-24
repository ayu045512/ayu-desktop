import test from 'node:test';
import assert from 'node:assert/strict';
import {createBridge} from '../bridge.js';
import {initialState,reduce} from '../state.js';
import {dockPage,validDockState} from '../dock.js';

const snapshot=(fields={})=>({version:1,type:'dock-state',enabled:false,running:false,material:'liquid-glass',reflection:false,systemTray:false,
  summonEnabled:false,summonShortcutCode:0,summonHotkeyRegistered:false,iconScale:100,
  position:50,bottomOffset:0,iconSpacing:10,
  pinned:0,added:0,materialStatus:'inactive',loadStatus:'fresh',error:'',result:'snapshot',saved:false,...fields});

test('three taskbar modes and explanatory text appear; compact settings are retired',()=>{
  const state=reduce(initialState(),{type:'host',message:snapshot({iconSpacing:13})});
  assert.equal(state.dock.iconSpacing,13);
  assert.equal(Object.hasOwn(state.dock,'compactOpacity'),false);
  assert.equal(Object.hasOwn(state.dock,'compactIconSpacing'),false);
  const saved=globalThis.document;
  globalThis.document={documentElement:{dataset:{ayuTaskbarMode:'windows'}}};
  let markup;
  try {markup=dockPage(state,'dock');} finally {if(saved===undefined)delete globalThis.document;else globalThis.document=saved;}
  assert.match(markup,/<option value="native"/);
  assert.match(markup,/<option value="none"/);
  assert.match(markup,/<option value="windows" selected/);
  assert.match(markup,/id="ayu-taskbar-mode-help"/);
  assert.doesNotMatch(markup,/<option value="compact"/);
  assert.doesNotMatch(markup,/data-numeric-key="compactOpacity"/);
  assert.doesNotMatch(markup,/data-numeric-key="compactIconSpacing"/);
  for(const old of [{compactOpacity:0},{compactIconSpacing:24}])
    assert.equal(validDockState(snapshot(old)),false);
});
test('retired compact commands are rejected',()=>{
  const seen=[];
  const bridge=createBridge({postMessage:value=>seen.push(value)});
  assert.equal(bridge.send('dock','compactOpacity',0),false);
  assert.equal(bridge.send('dock','compactIconSpacing',24),false);
  assert.deepEqual(seen,[]);
});
