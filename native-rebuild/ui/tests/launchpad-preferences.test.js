import test from 'node:test';
import assert from 'node:assert/strict';
import {createBridge,validHostMessage} from '../bridge.js';
import {initialState,reduce} from '../state.js';
import {dockPage} from '../dock.js';

test('independent launchpad preferences reach the page and host',()=>{
  const message={version:1,type:'dock-state',enabled:true,running:true,material:'liquid-glass',reflection:false,systemTray:false,
    iconScale:100,position:50,bottomOffset:0,iconSpacing:10,pinned:0,added:0,materialStatus:'inactive',loadStatus:'loaded',
    error:'',result:'snapshot',saved:false,launchpadScale:83,launchpadIconScale:99,
    launchpadSpacingX:3,launchpadSpacingY:21,launchpadList:true,launchpadShowNames:false};
  assert.equal(validHostMessage(message),true);
  const state=reduce(initialState(),{type:'host',message});
  for(const key of ['launchpadScale','launchpadIconScale','launchpadSpacingX','launchpadSpacingY','launchpadList','launchpadShowNames'])
    assert.equal(state.dock[key],message[key]);
  const settings=dockPage(state,'settings');
  assert.match(settings,/id="dock-launchpad-spacing-x-number"[^>]*value="3"/);
  assert.match(settings,/id="dock-launchpad-spacing-y-number"[^>]*value="21"/);
  assert.match(settings,/data-action="dock-launchpad-list"/);
  assert.match(settings,/data-action="dock-launchpad-names"/);
  const sent=[],bridge=createBridge({postMessage:value=>sent.push(value)});
  for(const key of ['launchpadSpacingX','launchpadSpacingY','launchpadList','launchpadShowNames'])
    assert.equal(bridge.send('dock',key,message[key]),true);
  assert.equal(sent.length,4);
  for(const [key,value] of [['launchpadSpacingX',25],['launchpadSpacingY',-1],['launchpadList','true'],['launchpadShowNames',1]]){
    assert.equal(bridge.send('dock',key,value),false);
    assert.equal(validHostMessage({...message,[key]:value}),false);
  }
});

