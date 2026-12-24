import test from 'node:test';
import assert from 'node:assert/strict';
import {createBridge,validHostMessage} from '../bridge.js';
import {createComponentSettingsCommands} from '../component-settings-commands.js';
import {initialState,reduce} from '../state.js';
import {organizerPage} from '../organizer.js';

const snapshot=archiveDirectory=>({
  version:1,type:'organizer-state',enabled:false,running:false,locked:false,
  material:'liquid-glass',materialStatus:'inactive',loadStatus:'loaded',error:'',
  width:420,height:392,result:'snapshot',saved:false,title:'Organized',count:0,mode:'expanded',layout:'icons',
  collections:[{id:'default',title:'Organized',enabled:false,running:false,count:0}],archiveDirectory
});

test('organizer settings route only the folder picker and refresh',()=>{
  const sent=[];
  const bridge=createBridge({postMessage:msg=>sent.push(msg)});
  const ctrl=createComponentSettingsCommands({getState:initialState,send:bridge.send,request:()=>assert.fail('picker cancellation must not leave the page busy')});
  assert.equal(ctrl.action('organizer-archive-choose'),true);
  assert.equal(ctrl.action('organizer-archive-refresh'),true);
  assert.equal(bridge.send('organizer','archiveDirectory',String.raw`D:\Archive`),false);
  assert.deepEqual(sent,['v1|organizer|archiveDirectory|choose','v1|organizer|archiveDirectory|refresh']);
});

test('organizer settings render the resolved archive path safely',()=>{
  const path=String.raw`D:\旧目录 & 家庭\阿虞收纳`;
  const host=snapshot(path);
  assert.equal(validHostMessage(host),true);
  assert.equal(validHostMessage(snapshot(42)),false);
  assert.equal(validHostMessage(snapshot('bad\0path')),false);
  const state=reduce(initialState(),{type:'host',message:host});
  assert.equal(state.organizer.archiveDirectory,path);
  const html=organizerPage(state);
  assert.match(html,/data-action="organizer-archive-choose"/);
  assert.match(html,/data-action="organizer-archive-refresh"/);
  assert.ok(html.includes(String.raw`D:\旧目录 &amp; 家庭\阿虞收纳`));
});

test('a fresh organizer shows that no location was selected and offers the picker',()=>{
  const host={...snapshot(''),archiveDirectorySelected:false};
  assert.equal(validHostMessage(host),true);
  assert.equal(validHostMessage({...host,archiveDirectorySelected:'false'}),false);
  const state=reduce(initialState(),{type:'host',message:host});
  const html=organizerPage(state);
  assert.match(html,/data-organizer-archive-path[^>]*>尚未选择存储位置<\/output>/);
  assert.match(html,/<button type="button" data-action="organizer-archive-choose"\s*>/);
});

test('the existing read location does not imply consent for first use',()=>{
  const path=String.raw`D:\Legacy`;
  const readOnly=reduce(initialState(),{type:'host',message:{...snapshot(path),archiveDirectorySelected:false}});
  assert.ok(organizerPage(readOnly).includes('尚未选择存储位置（当前读取：'+path+'）'));
  const selected=reduce(readOnly,{type:'host',message:{...snapshot(path),archiveDirectorySelected:true}});
  assert.ok(organizerPage(selected).includes('>'+path+'</output>'));
});
