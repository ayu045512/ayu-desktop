import test from 'node:test';
import assert from 'node:assert/strict';
import {createBridge} from '../bridge.js';
import {initialState,reduce} from '../state.js';
import {dockPage,validDockState} from '../dock.js';

const snapshot=(fields={})=>({version:1,type:'dock-state',enabled:false,running:false,material:'liquid-glass',reflection:false,systemTray:false,
  summonEnabled:false,summonShortcutCode:0,summonHotkeyRegistered:false,iconScale:100,
  position:50,bottomOffset:0,iconSpacing:10,
  pinned:0,added:0,materialStatus:'inactive',loadStatus:'fresh',error:'',result:'snapshot',saved:false,...fields});

test('retired compact preferences remain readable but the controls are not public',()=>{
  const older=reduce(initialState(),{type:'host',message:snapshot()});
  assert.equal(older.dock.compactOpacity,95); assert.equal(older.dock.compactIconSpacing,4);
  const state=reduce(older,{type:'host',message:snapshot({compactOpacity:0,compactIconSpacing:24,iconSpacing:13})});
  assert.equal(state.dock.compactOpacity,0);assert.equal(state.dock.compactIconSpacing,24);assert.equal(state.dock.iconSpacing,13);
  const saved=globalThis.document;
  globalThis.document={documentElement:{dataset:{ayuTaskbarMode:'native'}}};
  let markup;
  try {markup=dockPage(state,'dock');} finally {if(saved===undefined)delete globalThis.document;else globalThis.document=saved;}
  assert.match(markup,/<option value="native">/);
  assert.match(markup,/<option value="none"/);
  assert.doesNotMatch(markup,/<option value="compact"/);
  assert.doesNotMatch(markup,/data-numeric-key="compactOpacity"/);
  assert.doesNotMatch(markup,/data-numeric-key="compactIconSpacing"/);
  for(const invalid of [{compactOpacity:101},{compactIconSpacing:25},{compactOpacity:'0'}])
    assert.equal(validDockState(snapshot(invalid)),false);
});

test('compact sliders send their actual commands and reject invalid numbers',()=>{
  const seen=[];
  const bridge=createBridge({postMessage:value=>seen.push(value)});
  assert.ok(bridge.send('dock','compactOpacity',0));
  assert.ok(bridge.send('dock','compactIconSpacing',24));
  assert.equal(bridge.send('dock','compactOpacity',101),false);
  assert.equal(bridge.send('dock','compactIconSpacing',25),false);
  assert.deepEqual(seen,['v1|dock|compactOpacity|0','v1|dock|compactIconSpacing|24']);
});
