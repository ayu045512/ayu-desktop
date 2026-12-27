import test from "node:test";
import assert from "node:assert/strict";
import {validCanvasState,validCanvasCommand,validCanvasSettingsState,validCanvasSettingsCommand,canvasIds,canvasStateOf,canvasCard,canvasSettingsContent,canvasSettingsPage,canvasMaterials} from "../canvas-components.js";
import {validHostMessage,createBridge} from "../bridge.js";

const base={enabled:false,running:false,material:"liquid-glass",width:340,height:270,error:""};
const coverInstances={instance:0,instances:[{slot:0,...base}]};
const sample={version:1,type:"canvas-state",items:canvasIds.map(id=>({id,...base,...(id==="canvasGameCover"?coverInstances:{})}))};
const sizes={canvasRing:[240,1000,240,1000],canvasSystem:[140,1400,120,700],canvasSteam:[300,1600,220,1100],canvasGameCover:[140,1600,160,1100],canvasContainer:[120,1200,112,1000]};
const data={
 canvasRing:{items:Array.from({length:8},(_,index)=>({index,name:index===0?"Fake <app>":"",path:index===0?"C:\\Apps\\fake.exe":"",empty:index!==0}))},
 canvasSystem:{count:3,slots:["recycle","wifi","volume"],choices:[{id:"recycle",label:"Recycle bin"},{id:"wifi",label:"Wi-Fi"},{id:"volume",label:"Volume"}]},
 canvasSteam:{folders:["D:\\Steam","E:\\SteamLibrary"],folder:"D:\\Steam",games:[{id:"123",name:"Fake <game>",hidden:false,hasCover:false,customCover:"",customCoverReady:false,coverSource:""},{id:"456",name:"Hidden game",hidden:true,hasCover:true,customCover:"selected",customCoverReady:true,coverSource:"custom"}],visibleCount:1,hiddenCount:1,detected:true,loading:false,error:"",automatic:false},
 canvasGameCover:{folders:["D:\\Steam"],folder:"D:\\Steam",games:[{id:"123",name:"Game <name>",hasCover:true,alias:"游戏甲"}],selectedId:"123",programPath:"",selectedAlias:"游戏甲",selectedTitle:"游戏甲",selectedAvailable:true,coverReady:true,coverLoading:false,detected:true,loading:false,error:"",automatic:false,customCover:"",customCoverReady:false,coverSource:"steam"},
 canvasContainer:{name:"Fixture <name>",folder:"D:\\Items",layout:"grid",items:[{index:0,name:"Item <name>",path:"D:\\Items\\item.txt",mapped:true}]},
};
function details(id,settings=data[id]){
 const [minWidth,maxWidth,minHeight,maxHeight]=sizes[id];
 return {version:1,type:"canvas-settings-state",id,ok:true,settings,geometry:{x:-50,y:60,width:minWidth,height:minHeight},limits:{minWidth,maxWidth,minHeight,maxHeight},...(id==="canvasGameCover"?coverInstances:{})};
}
test("strict five new widgets state",()=>{
 assert(validCanvasState(sample));assert(validHostMessage(sample));
 assert.equal(Object.keys(canvasStateOf(sample)).length,5);
 assert(!validCanvasState({...sample,items:[null,...sample.items.slice(1)]}));
 assert(!validCanvasState({...sample,items:[sample.items[1],...sample.items.slice(1)]}));
 assert(!validCanvasState({...sample,items:sample.items.map(v=>({...v,material:"invalid"}))}));
});
test("widget commands allow only known actions and material values",()=>{
 const sent=[],bridge=createBridge({postMessage:m=>sent.push(m)});
 for(const id of canvasIds){assert(bridge.send(id,"enabled",true));assert(bridge.send(id,"enabled",false));assert(bridge.send(id,"configure"));assert(bridge.send(id,"material","frosted-glass"));}
 assert.equal(sent.length,20);assert.equal(sent[0],"v1|canvasRing|enabled|true");
 assert(!bridge.send("canvasRing","delete","C:\\"));
 assert(!bridge.send("canvasOther","configure"));assert(!validCanvasCommand("canvasSteam","material","invalid",3));
 assert(validCanvasCommand("canvasSteam","material","blur-glass",3));
 assert.deepEqual(canvasMaterials().map(v=>v[0]),["liquid-glass","frosted-glass","blur-glass","acrylic","none"]);
});
test("five cards match the existing catalog hierarchy; no material choice or preview",()=>{
 for(const id of canvasIds){
  const html=canvasCard({id,title:"test",description:"fixture"}, {...sample.items[0],enabled:true,material:"frosted-glass"});
  assert.equal([...html.matchAll(/data-component-settings="([^"]+)"/g)].map(m=>m[1]).join(),id);
  assert(html.includes('data-open="'+id+'"'));
  assert.equal((html.match(/data-canvas-action="configure"/g)||[]).length,2);
  assert.match(html,/class="CardSettings canvas-settings-button"/);
  assert.match(html,/class="Toggle"><button [^>]*role="switch" aria-checked="true"/);
  assert.equal((html.match(/data-canvas-action="toggle"/g)||[]).length,1);
  assert(!html.includes("canvas-preview"));assert(!html.includes("data-canvas-material"));assert(!html.includes("<select"));
 }
});
test("strict settings messages include real feature schemas and reject malformed or overlarge data",()=>{
 for(const id of canvasIds){assert(validCanvasSettingsState(details(id)));assert(validHostMessage(details(id)));}
 assert(!validCanvasSettingsState(details("canvasSteam",{...data.canvasSteam,folders:["D:\\Steam","d:\\steam"]})));
 assert(!validCanvasSettingsState({...details("canvasRing"),geometry:{x:0,y:0,width:1,height:240}}));
 assert(!validCanvasSettingsState(details("canvasRing",{items:data.canvasRing.items.slice(1)})));
 assert(!validCanvasSettingsState(details("canvasRing",{items:data.canvasRing.items.map(i=>({...i,path:"https://bad.invalid"}))})));
 assert(!validCanvasSettingsState(details("canvasSystem",{...data.canvasSystem,slots:["fake","wifi","volume"]})));
 for(const count of [1,2,3])assert(validCanvasSettingsState(details("canvasSystem",{...data.canvasSystem,count})));
 assert(!validCanvasSettingsState(details("canvasSystem",{...data.canvasSystem,count:0})));assert(!validCanvasSettingsState(details("canvasSystem",{...data.canvasSystem,count:4})));
 assert(!validCanvasSettingsState(details("canvasSteam",{...data.canvasSteam,hiddenCount:0})));
 assert(validCanvasSettingsState(details("canvasSteam",{...data.canvasSteam,folders:[],folder:"",automatic:false})));
 assert(!validCanvasSettingsState(details("canvasSteam",{...data.canvasSteam,games:[{id:"4294967296",name:"x",hidden:false}]})));
 assert(!validCanvasSettingsState(details("canvasContainer",{...data.canvasContainer,name:"",layout:"other"})));
 assert(validCanvasSettingsState(details("canvasContainer",{...data.canvasContainer,layout:"preview"})));
});
test("settings commands validate exact fields and local reference bounds",()=>{
 const v=validCanvasSettingsCommand;
 for(const id of canvasIds){assert(v(id,"snapshot",{}));assert(!v(id,"snapshot",{path:"C:\\"}));assert(v(id,"geometry",details(id).geometry));assert(!v(id,"geometry",{...details(id).geometry,foo:1}));}
 assert(v("canvasRing","pick",{index:7}));assert(!v("canvasRing","pick",{index:8}));assert(!v("canvasRing","pick",{index:0,path:"C:\\test.exe"}));
 assert(v("canvasRing","move",{from:0,to:7}));assert(!v("canvasRing","move",{from:"0",to:1}));
 assert(v("canvasSystem","select",{slot:2,id:"wifi"}));assert(!v("canvasSystem","select",{slot:2,id:"fake"}));
 assert(v("canvasSystem","swap",{from:0,to:2}));assert(v("canvasSystem","reset",{}));
 for(const count of [1,2,3])assert(v("canvasSystem","setCount",{count}));
 assert(!v("canvasSystem","setCount",{count:0}));assert(!v("canvasSystem","setCount",{count:"2"}));assert(!v("canvasSystem","setCount",{count:4}));assert(!v("canvasSystem","setCount",{count:2,slot:0}));
 assert(v("canvasSteam","pickCover",{id:"123"}));assert(v("canvasSteam","resetCover",{id:"456"}));assert(!v("canvasSteam","pickCover",{id:"123",path:"D:\\fake.png"}));assert(!v("canvasSteam","resetCover",{}));
 assert(v("canvasSteam","hide",{id:"123"}));assert(v("canvasSteam","move",{from:"123",to:"456"}));assert(!v("canvasSteam","hide",{id:"001"}));
 assert(v("canvasSteam","chooseFolder",{}));assert(v("canvasSteam","addFolder",{}));assert(v("canvasSteam","removeFolder",{index:1}));assert(!v("canvasSteam","removeFolder",{index:32}));assert(!v("canvasSteam","chooseFolder",{folder:"D:\\Steam"}));
 assert(v("canvasGameCover","createInstance",{}));assert(v("canvasGameCover","selectInstance",{slot:15}));assert(!v("canvasGameCover","selectInstance",{slot:16}));
 assert(v("canvasGameCover","setInstanceEnabled",{enabled:true}));assert(v("canvasGameCover","selectGame",{id:"123"}));assert(v("canvasGameCover","pickProgram",{}));assert(!v("canvasGameCover","pickProgram",{path:"C:\\test.exe"}));assert(v("canvasGameCover","setAlias",{id:"local",value:"Local title"}));assert(v("canvasGameCover","setAlias",{id:"123",value:"中文名"}));assert(!v("canvasGameCover","setAlias",{id:"123",value:"a".repeat(129)}));
 assert(v("canvasGameCover","pickCover",{}));assert(!v("canvasGameCover","pickCover",{path:"D:\\image.png"}));assert(v("canvasGameCover","resetCover",{}));assert(v("canvasGameCover","setCoverSize",{orientation:"landscape"}));assert(!v("canvasGameCover","setCoverSize",{orientation:"other"}));
 assert(v("canvasContainer","rename",{value:"Name"}));assert(!v("canvasContainer","rename",{value:" "}));
 assert(v("canvasContainer","addItem",{kind:"folder"}));assert(!v("canvasContainer","addItem",{kind:"folder",path:"D:\\test"}));
 assert(v("canvasContainer","setLayout",{value:"list"}));assert(v("canvasContainer","setLayout",{value:"preview"}));assert(!v("canvasContainer","setLayout",{value:"collapsed"}));assert(!v("canvasContainer","setLayout",{value:"preview",path:"C:\\x"}));
 assert(v("canvasContainer","remove",{index:0}));assert(!v("canvasContainer","remove",{index:256}));
 assert(v("canvasContainer","remove",{path:"D:\\existing.txt"}));assert(!v("canvasContainer","remove",{path:"https://invalid"}));
});
test("settings content escaping and event contract",()=>{
 const ring=canvasSettingsContent("canvasRing",details("canvasRing"));
 assert(ring.includes('data-canvas-op="pick"'));assert(ring.includes('data-canvas-drag="7"'));assert(ring.includes('Fake &lt;app&gt;'));assert(!ring.includes('Fake <app>'));
 const system=canvasSettingsContent("canvasSystem",details("canvasSystem"));
 assert(system.includes('id="canvas-slot-2"'));assert(system.includes('data-canvas-op="swap"'));
 assert.equal((system.match(/data-canvas-op="setCount"/g)||[]).length,3);
 for(const count of [1,2]){const shorter=canvasSettingsContent("canvasSystem",details("canvasSystem",{...data.canvasSystem,count}));assert(shorter.includes('id="canvas-slot-0"'));assert.equal(shorter.includes('id="canvas-slot-1"'),count===2);assert(!shorter.includes('id="canvas-slot-2"'));assert(shorter.includes('data-canvas-op="setCount" data-value="'+count+'" aria-pressed="true"'));}
 const steam=canvasSettingsContent("canvasSteam",details("canvasSteam"));
 assert(steam.includes('data-canvas-op="addFolder"'));assert(steam.includes('data-canvas-op="removeFolder"'));assert(steam.includes('data-index="1"'));assert(steam.includes('data-item-id="123"'));assert(steam.includes('data-canvas-op="hide"'));assert(steam.includes('data-canvas-op="restore"'));assert(steam.includes('data-canvas-drag="456"'));
 assert(steam.includes('data-canvas-op="pickCover" data-item-id="123"'));assert(steam.includes('data-canvas-op="resetCover" data-item-id="123" disabled'));assert(steam.includes('data-canvas-op="resetCover" data-item-id="456"'));assert(steam.includes('暂无封面'));assert(steam.includes('自定义封面'));assert(!steam.includes('D:\\Cover.jpg'));assert(!steam.includes(' · selected'));
 const unavailable={...data.canvasSteam,games:data.canvasSteam.games.map((g,i)=>i===0?{...g,hasCover:true,customCover:"selected",customCoverReady:false,coverSource:"steam"}:g)};
 assert(validCanvasSettingsState(details("canvasSteam",unavailable)));
 assert(canvasSettingsContent("canvasSteam",details("canvasSteam",unavailable)).includes("自定义封面不可用，使用原封面"));
 assert(!validCanvasSettingsState(details("canvasSteam",{...unavailable,games:unavailable.games.map(g=>({...g,coverSource:"external"}))})));
 assert(!validCanvasSettingsState(details("canvasSteam",{...unavailable,games:unavailable.games.map(g=>({...g,customCover:"https://invalid.example"}))})));
 assert(!validCanvasSettingsState(details("canvasSteam",{...unavailable,games:unavailable.games.map(g=>({...g,customCover:"D:\\PrivateCover.png"}))})));
 const wallPage=canvasSettingsPage("canvasSteam",sample.items[2],details("canvasSteam"),"settings");
 assert(!wallPage.includes('id="canvas-material-canvasSteam"'));assert(wallPage.includes('data-glass-key="cornerRadius"'));assert(!wallPage.includes('data-glass-groups'));
 const cover=canvasSettingsContent("canvasGameCover",details("canvasGameCover"));
 assert(cover.includes('data-canvas-op="pickProgram"'));assert(cover.includes('data-canvas-op="createInstance"'));assert(cover.includes('data-canvas-op="selectInstance"'));assert(cover.includes('data-cover-alias'));assert(cover.includes('data-canvas-op="pickCover"'));assert(cover.includes('data-canvas-op="resetCover"'));assert(cover.includes("游戏甲"));assert(cover.includes("Game &lt;name&gt;"));
 for(const [source,label] of [["custom","自定义封面"],["installed","本地游戏目录"],["steam","Steam 海报"],["","无封面"]]){
  const state=details("canvasGameCover",{...data.canvasGameCover,coverSource:source,coverReady:!!source,customCover:source==="custom"?"D:\\Image.png":"",customCoverReady:source==="custom"});
  assert(validCanvasSettingsState(state));assert(canvasSettingsContent("canvasGameCover",state).includes(label));
 }
 const local={...data.canvasGameCover,selectedId:"local",programPath:"D:\\Games\\Local.exe",selectedTitle:"Local <title>",coverSource:"installed"};
 assert(validCanvasSettingsState(details("canvasGameCover",local)));
 const localView=canvasSettingsContent("canvasGameCover",details("canvasGameCover",local));
 assert(localView.includes("Local &lt;title&gt;")&&localView.includes('data-item-id="local"')&&localView.includes('data-canvas-op="pickProgram"'));
 assert(!validCanvasSettingsState(details("canvasGameCover",{...local,programPath:"https://invalid.example/game.exe"})));
 assert(!validCanvasSettingsState(details("canvasGameCover",{...local,programPath:"D:\\Games\\bad.txt"})));
 assert(!validCanvasSettingsState(details("canvasGameCover",{...local,selectedId:"123"})));
 assert(!validCanvasSettingsState(details("canvasGameCover",{...data.canvasGameCover,coverSource:"external"})));
 const container=canvasSettingsContent("canvasContainer",details("canvasContainer"));
 assert(container.includes('data-canvas-name'));assert(container.includes('data-canvas-op="setLayout" data-value="preview"'));const quick=canvasSettingsContent("canvasContainer",details("canvasContainer",{...data.canvasContainer,layout:"preview"}));assert(quick.includes('data-canvas-op="setLayout" data-value="preview" aria-pressed="true"'));assert(!quick.includes("缩成图标"));assert(container.includes('data-canvas-kind'));assert(container.includes('data-canvas-op="addItem"'));assert(container.includes('data-canvas-op="unlink"'));assert(!container.includes('collapsed'));assert(!container.includes("缩成图标"));
 assert(container.includes('data-canvas-geometry="x"'));assert(container.includes('data-canvas-op="geometry"'));assert(container.includes('value="Fixture &lt;name&gt;"'));
 const page=canvasSettingsPage("canvasContainer",sample.items[3],details("canvasContainer"),"settings");
 assert(page.includes('data-settings-scope="canvasContainer"'));assert(page.includes('id="canvas-material-canvasContainer"'));assert(page.includes('data-glass-settings="canvasContainer"'));assert(page.includes('data-tab="details"'));
});


test("folder-first card and hybrid game wall commands and state",()=>{
 const id="local-1",entry={id,name:"Imported game",hidden:false,hasCover:true,customCover:"",customCoverReady:false,coverSource:"installed",programPath:"D:\\\\Games\\\\Game.exe",alias:""};
 const wall={...data.canvasSteam,games:[entry],visibleCount:1,hiddenCount:0,importAdded:1,importSkipped:2};
 assert(validCanvasSettingsState(details("canvasSteam",wall)));
 const view=canvasSettingsContent("canvasSteam",details("canvasSteam",wall));assert(view.includes('data-canvas-op="importFolder"')&&view.includes('data-canvas-op="removeProgram"')&&view.includes("Imported game"));
 assert(validCanvasSettingsCommand("canvasSteam","importFolder",{}));
 assert(validCanvasSettingsCommand("canvasSteam","pickProgram",{}));
 assert(validCanvasSettingsCommand("canvasSteam","move",{from:id,to:"123"}));
 assert(validCanvasSettingsCommand("canvasSteam","removeProgram",{id}));
 assert(!validCanvasSettingsCommand("canvasSteam","removeProgram",{id:"123"}));
 assert(!validCanvasSettingsCommand("canvasSteam","pickProgram",{path:"D:\\\\test.exe"}));
 assert(!validCanvasSettingsState(details("canvasSteam",{...wall,games:[{...entry,programPath:"https://invalid.example/x.exe"}]})));
 const card={...data.canvasGameCover,folderCandidates:["Game A","Game B"],importSkipped:1};
 assert(validCanvasSettingsState(details("canvasGameCover",card)));
 const html=canvasSettingsContent("canvasGameCover",details("canvasGameCover",card));assert(html.includes('data-canvas-op="importFolder"')&&html.includes('data-canvas-op="selectFolderGame"')&&html.includes("Game B"));
 assert(validCanvasSettingsCommand("canvasGameCover","selectFolderGame",{index:1}));
 assert(!validCanvasSettingsCommand("canvasGameCover","selectFolderGame",{index:128}));
});

test("online cover search/replace requires bounded candidate and does not accept URLs or paths",()=>{
 const wall={...data.canvasSteam,importAdded:0,importSkipped:0,online:{gameId:'456',query:'Portal 2',mode:'idle',error:'',saved:false,candidates:[{id:'620',name:'Portal 2'}]}};
 assert(validCanvasSettingsState(details("canvasSteam",wall)));
 const content=canvasSettingsContent("canvasSteam",details("canvasSteam",wall));
 const previewContent=canvasSettingsContent("canvasSteam",details("canvasSteam",{...wall,online:{...wall.online,preview:{id:"620",image:"data:image/jpeg;base64,/9j/2Q=="}}}));
 assert(previewContent.includes('data-online-poster-preview')&&previewContent.includes('data-canvas-op="downloadOnlineCover"'));
 assert(content.includes('data-canvas-op="downloadOnlineCover"'));
 assert(content.includes('data-wall-online-query')&&content.includes('data-canvas-op="previewOnlineCover"')&&content.includes('data-candidate-id="620"'));
 assert(content.includes('data-canvas-op="searchOnlineCover" data-item-id="456"'));
 assert(!content.includes('data-canvas-op="pickCover" data-item-id="456"'));
 assert(validCanvasSettingsCommand("canvasSteam","searchOnlineCover",{id:"456",query:"Portal 2"}));
 assert(!validCanvasSettingsCommand("canvasSteam","searchOnlineCover",{id:"456",query:"C:\\\\Private\\\\Game.exe"}));
 assert(!validCanvasSettingsCommand("canvasSteam","searchOnlineCover",{id:"456",query:"https://invalid.example"}));
 assert(validCanvasSettingsCommand("canvasSteam","downloadOnlineCover",{id:"456",candidate:"620"}));
 assert(!validCanvasSettingsCommand("canvasSteam","downloadOnlineCover",{id:"456",candidate:"https://invalid.example"}));
 assert(!validCanvasSettingsCommand("canvasSteam","downloadOnlineCover",{id:"456",candidate:"620",url:"https://evil.invalid"}));
 assert(!validCanvasSettingsState(details("canvasSteam",{...wall,online:{...wall.online,candidates:[{id:"1",name:"x",url:"https://evil.invalid"}]}})));
 const many=Array.from({length:24},(_,i)=>({id:"gog-"+(100+i),name:"GOG "+i}));
 assert(validCanvasSettingsState(details("canvasSteam",{...wall,online:{...wall.online,source:"all",orientation:"landscape",candidates:many}})));
 assert(!validCanvasSettingsState(details("canvasSteam",{...wall,online:{...wall.online,candidates:[...many,{id:"999",name:"extra"}]}})));
 assert(validCanvasSettingsCommand("canvasSteam","previewOnlineCover",{id:"456",candidate:"gog-100",orientation:"landscape"}));

});

test("online candidate thumbnails and explicit Downloads fallback validate safely",()=>{
 const online={gameId:'456',query:'Portal 2',mode:'idle',error:'save-image',saved:false,savedLocation:'',source:'all',orientation:'portrait',
 candidates:[{id:'620',name:'Portal 2',thumb:{state:'ready',image:'data:image/jpeg;base64,/9j/2Q=='}}],fallback:{candidate:'620',name:''}};
 const wall={...data.canvasSteam,importAdded:0,importSkipped:0,online};
 assert(validCanvasSettingsState(details('canvasSteam',wall)));
 const html=canvasSettingsContent('canvasSteam',details('canvasSteam',wall));
 assert(html.includes('data-online-thumb src=')&&html.includes('data-canvas-op="previewOnlineCover"')&&html.includes('data-canvas-op="downloadOnlineCover"'));
 assert(!html.includes('Save to desktop')&&!html.includes('保存到桌面')&&!html.includes('automatic desktop organization'));
 assert(html.includes('dialog role="alertdialog"')&&html.includes('data-canvas-op="saveOnlineDownloads"')&&html.includes('data-canvas-op="openOnlineGameFolder"'));
 assert(!html.includes('data-canvas-op="loadOnlineMoved"'));
 const moved={...wall,online:{...online,error:'',savedLocation:'downloads',fallback:{candidate:'620',name:'Ayu-620.jpg'}}};
 assert(validCanvasSettingsState(details('canvasSteam',moved)));
 const recovery=canvasSettingsContent('canvasSteam',details('canvasSteam',moved));
 assert(recovery.includes('Ayu-620.jpg')&&recovery.includes('data-canvas-op="loadOnlineMoved"'));
 assert(!recovery.includes('data-canvas-op="saveOnlineDownloads"'));
 assert(!validCanvasSettingsState(details('canvasSteam',{...wall,online:{...online,fallback:{candidate:'620',name:'../x.jpg'}}})));
 for(const thumb of [{state:'ready',image:'https://invalid.example'},{state:'loading',image:'data:image/jpeg;base64,/9j/2Q=='},{state:'ready',image:'data:image/jpeg;base64,'+'A'.repeat(16400)}]){
  assert(!validCanvasSettingsState(details('canvasSteam',{...wall,online:{...online,candidates:[{id:'620',name:'Portal 2',thumb}]}})));
 }
 for(const [id,game] of [['canvasSteam','456'],['canvasGameCover','local']]){
  assert(validCanvasSettingsCommand(id,'loadOnlineThumbs',{id:game,orientation:'portrait',ids:['620','gog-1']}));
  assert(!validCanvasSettingsCommand(id,'loadOnlineThumbs',{id:game,orientation:'portrait',ids:['620','620']}));
  assert(!validCanvasSettingsCommand(id,'loadOnlineThumbs',{id:game,orientation:'portrait',ids:['1','2','3','4']}));
  assert(validCanvasSettingsCommand(id,'saveOnlineDownloads',{id:game,candidate:'620',orientation:'portrait'}));
  assert(validCanvasSettingsCommand(id,'openOnlineGameFolder',{id:game}));
  assert(validCanvasSettingsCommand(id,'loadOnlineMoved',{id:game,candidate:'620',orientation:'portrait'}));
 }
});

test("game cover card removal is slot-specific, empty state is valid and online search stays in cover settings",()=>{
 const populated=details('canvasGameCover');
 assert(validCanvasSettingsCommand('canvasGameCover','deleteInstance',{slot:0}));
 assert(!validCanvasSettingsCommand('canvasGameCover','deleteInstance',{slot:16}));
 assert(!validCanvasSettingsCommand('canvasGameCover','deleteInstance',{slot:0,path:'D:\\Games\\game.exe'}));
 assert(!validCanvasSettingsCommand('canvasSteam','deleteInstance',{slot:0}));
 const empty={...populated,instance:0,instances:[]};
 assert(validCanvasSettingsState(empty)&&validHostMessage(empty));
 assert(!validCanvasSettingsState({...empty,instance:1}));
 assert(validCanvasState({...sample,items:sample.items.map(x=>x.id==='canvasGameCover'?{...x,instance:0,instances:[]}:x)}));
 const markup=canvasSettingsContent('canvasGameCover',populated);
 assert(markup.includes('data-canvas-op="deleteInstance" data-slot="0"'));
 const blank=canvasSettingsContent('canvasGameCover',empty);
 assert(blank.includes('data-canvas-op="createInstance"'));
 for(const action of ['deleteInstance','pickCover','searchOnlineCover','setInstanceEnabled','geometry'])assert(!blank.includes('data-canvas-op="'+action+'"'));
 assert(canvasSettingsPage('canvasGameCover',sample.items.at(-2),empty).includes('data-canvas-cover-appearance hidden'));
 const online={gameId:'123',query:'Game',mode:'idle',error:'',saved:false,candidates:[{id:'123',name:'Game'}],source:'all',orientation:'portrait'};
 const cover={...data.canvasGameCover,folderCandidates:[],importSkipped:0,online};
 const full=canvasSettingsContent('canvasGameCover',details('canvasGameCover',cover));
 assert(full.indexOf('data-canvas-op="pickCover"')<full.indexOf('data-cover-online-wrap'));
 assert(full.indexOf('data-cover-online-wrap')<full.indexOf('data-wall-online-query'));
});
