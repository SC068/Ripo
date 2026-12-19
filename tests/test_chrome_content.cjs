const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const {test} = require('node:test');

async function page(snapshot, cold=false, options={}) {
  class Element {
    constructor() {
      this.children = [];this.listeners = {};this.isConnected = false;
      this.style = {setProperty() {}};
      this.classList = {add() {}, remove() {}, toggle() {}, contains() {return false;}};
    }
    setAttribute() {}
    remove() {this.isConnected=false;}
    append(child) {this.children.push(child);child.isConnected = true;}
    replaceChildren() {this.children = [];}
    addEventListener(name, fn) {this.listeners[name] = fn;}
    getBoundingClientRect() {return {height: 350};}
    attachShadow() {this.shadow = new Element();return this.shadow;}
    querySelector(selector) {
      this.queries ||= {};
      return this.queries[selector] ||= new Element();
    }
  }
  class ImageElement extends Element {}
  const document = new Element();
  document.documentElement = new Element();document.createElement = () => new Element();
  let requests=0;const messages=[];
  let changed,receiver;
  const chrome = {
    storage:{local:{get: () => cold ? new Promise(() => {}) : Promise.resolve({folderTargetSnapshot:snapshot})},
      onChanged:{addListener(fn) {changed=fn;}}},
    runtime: {sendMessage(message, callback) {requests++;messages.push(message);chrome.runtime.lastError=options.error?.(message);callback(options.response?.(message) || {ok:true});chrome.runtime.lastError=null;}, onMessage: {addListener(fn) {receiver=fn;}}}};
  class FileReader {
    readAsDataURL(blob) {blob.arrayBuffer().then(bytes => {this.result='data:application/octet-stream;base64,'+Buffer.from(bytes).toString('base64');this.onload();});}
  }
  const windowListeners = new Map(), seenByPage = [];
  const window = {addEventListener(name, listener) {
    if (!windowListeners.has(name)) windowListeners.set(name, []);
    windowListeners.get(name).push(listener);
  }};
  const context = vm.createContext({document, chrome, HTMLImageElement: ImageElement, URL,
    location: options.location || new URL('https://example.test/'), innerWidth: 1200, innerHeight: 900,
    window, clearTimeout() {}, setTimeout() {}, fetch:options.fetch, AbortSignal, Blob, FileReader});
  if (options.pinterest) {
    const manifest = JSON.parse(fs.readFileSync(path.join(__dirname, '../chrome-extension/manifest.json'), 'utf8'));
    const early = manifest.content_scripts.find(script => script.matches.includes('*://*.pinterest.com/*'));
    assert.equal(early.run_at, 'document_start');
    for (const script of early.js) vm.runInContext(fs.readFileSync(path.join(__dirname, '../chrome-extension', script), 'utf8'), context);
    // The page adds its capture listeners before the idle collector runs.
    for (const name of ['dragstart','dragenter','dragover','dragleave','drop','dragend']) window.addEventListener(name, () => seenByPage.push(name), true);
  }
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../chrome-extension/i18n.js'), 'utf8'), context);
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../chrome-extension/xiaohongshu.js'), 'utf8'), context);
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../chrome-extension/bilibili-links.js'), 'utf8'), context);
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../chrome-extension/design-links.js'), 'utf8'), context);
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../chrome-extension/content.js'), 'utf8'), context);
  if (!cold) await new Promise(resolve => setImmediate(resolve));
  const image = new ImageElement();image.src = 'https://example.test/image.png';
  function emit(name, source, extra={}) {
    const event={composedPath:()=>[source],button:0,preventDefault(){this.defaultPrevented=true;},stopImmediatePropagation(){this.stopped=true;},...extra};
    for (const listener of windowListeners.get(name) || []) {
      listener(event);
      if (event.stopped) return event;
    }
    document.listeners[name]?.(event);
    return event;
  }
  return {
    messages, document, seenByPage, image, emit,
    toast() {return document.documentElement.children.at(-1).shadow.querySelector(".toast");},
    toastText() {return document.documentElement.children.at(-1).shadow.querySelector(".text").textContent;},
    async drop(index=0) {const shadow=document.documentElement.children.at(-1).shadow;await shadow.querySelector(".targets").children[index].listeners.drop({preventDefault(){},stopPropagation(){}});},
    receive(message) {return new Promise(resolve => {if (!receiver(message,{},resolve)) resolve(null);});},
    drag(source=image, uri='', extra={}) {
      const before=requests;
      emit('dragstart', source, {clientX:300,clientY:300,dataTransfer:{getData:()=>uri},...extra});
      const shadow=document.documentElement.children.at(-1).shadow;
      assert.equal(requests,before,'drag must not request status');
      if(!snapshot?.ok || !snapshot?.library) {assert.ok(shadow.querySelector('.note').textContent);assert.equal(shadow.querySelector('.targets').children.length,0);return [];}
      assert.equal(shadow.querySelector('.note').textContent,'');
      const targets=shadow.querySelector('.targets').children;
      assert.equal(targets[0].className,'target current');
      assert.equal(targets[0].children[2].textContent,'选中文件夹');
      assert.ok(targets.every(node => node.children[0].className==='folder-icon'));
      assert.ok(targets.every(node => node.children[0].style.color===(snapshot?.folder_colors?.[node.children[1].textContent.split(' / ').slice(1).join(' / ')] || '#a8afbd')));
      assert.ok(targets.slice(1).every(node => node.children.length===2),'history includes unambiguous library and folder paths');
      return shadow.querySelector('.targets').children.map(node => node.children[1].textContent);
    },
    update(value) {snapshot=value;changed({folderTargetSnapshot:{newValue:value}},'local');}
  };
}

test('drag synchronously renders cached current folder and history without any status request', async () => {
  const p=await page({ok:true,library:{id:1,name:'Library'},current_folder:'Current',recent_folders:['Temp',''],folder_colors:{Current:'#ff6600',Temp:'#22aaff'}});
  assert.deepEqual(p.drag(),['Library / Current','Library / Temp','Library / 根目录']);
  p.update({ok:true,library:{id:1,name:'Library'},current_folder:'Other',recent_folders:['Current','Temp']});
  assert.deepEqual(p.drag(),['Library / Other','Library / Current','Library / Temp']);
});

test('cold status never offers a fictitious current-folder target',async () => {
  const p=await page(null,true);
  assert.deepEqual(p.drag(),[]);
});

test('Pinterest link drag opens targets even when the event contains no image',async () => {
  const p=await page({ok:true,library:{id:9,name:"Art"},current_folder:"Images"});
  const link={href:'https://www.pinterest.com/pin/945193040519365651/',
    matches:selector => selector==='a[href]',querySelector:() => null};
  assert.deepEqual(p.drag(link),['Art / Images']);
});

test('Pinterest collection hides the drag from page listeners and saves to the chosen Ripo folder', async () => {
  const p = await page({ok:true,library:{id:9,name:'Art'},current_folder:'Images',recent_folders:['Reference']},
    false,{location:new URL('https://www.pinterest.com/'),pinterest:true});
  const pin = 'https://www.pinterest.com/pin/945193040519365651/';
  p.image.src = 'https://i.pinimg.com/736x/example.jpg';
  const link = {href:pin,matches:selector=>selector==='a[href]'};
  assert.deepEqual(p.drag(p.image,'',{composedPath:()=>[p.image,link]}),['Art / Images','Art / Reference']);
  const host = p.document.documentElement.children.at(-1);
  const chosen = host.shadow.querySelector('.targets').children[1], highlight = new Set();
  chosen.classList.add = name => highlight.add(name);
  chosen.classList.remove = name => highlight.delete(name);
  host.shadow.elementFromPoint = (x,y) => x===320 && y===340 ? {closest:()=>chosen} : null;
  const point = {clientX:320,clientY:340,dataTransfer:{}};
  assert.ok(p.emit('dragenter',{},point).stopped);
  assert.ok(p.emit('dragover',host,point).defaultPrevented);
  assert.equal(point.dataTransfer.dropEffect,'copy');
  assert.ok(highlight.has('over'));
  p.emit('dragleave',host,point);
  assert.equal(highlight.size,0);
  assert.ok(p.emit('drop',host,point).defaultPrevented);
  await new Promise(resolve => setImmediate(resolve));
  const request = p.messages.find(message=>message.action==='save');
  assert.equal(request.folder,'Reference');
  assert.equal(request.image.src,p.image.src);
  assert.equal(request.image.link,pin);
  assert.ok(p.emit('dragend',p.image).stopped);
  assert.deepEqual(p.seenByPage,[]);
  assert.equal(host.isConnected,false);
});

test('Pinterest still receives external file drags and unrelated in-page drags', async () => {
  const p = await page({ok:true,library:{id:9,name:'Art'},current_folder:'Images'},
    false,{location:new URL('https://www.pinterest.com/'),pinterest:true});
  p.drag();
  assert.ok(p.emit('dragend',p.image).stopped);
  const file = {dataTransfer:{types:['Files']}};
  for (const type of ['dragenter','dragover','drop']) assert.equal(p.emit(type,{},file).stopped,undefined);
  const nav = {href:'https://www.pinterest.com/settings/',matches:selector=>selector==='a[href]'};
  for (const type of ['dragstart','dragenter','drop','dragend']) assert.equal(p.emit(type,nav).stopped,undefined);
  assert.deepEqual(p.seenByPage,['dragenter','dragover','drop','dragstart','dragenter','drop','dragend']);
  assert.equal(p.messages.some(message=>message.action==='save'),false);
});

test('artwork links in drag data open targets for mainstream design sites',async () => {
  for (const url of ['https://www.artstation.com/artwork/abc123','https://huaban.com/pins/123456/',
    'https://www.behance.net/gallery/123456/Project','https://dribbble.com/shots/123456-Design']) {
    const p=await page({ok:true,library:{id:9,name:"Art"},current_folder:"Images"});
    assert.deepEqual(p.drag({},url),['Art / Images']);
  }
});

test('dragged artwork anchor can supply its nested thumbnail',async () => {
  const p=await page({ok:true,library:{id:9,name:"Art"},current_folder:"Images"});
  assert.deepEqual(p.drag({href:'https://www.pinterest.com/pin/945193040519365651/',
    matches:() => true,querySelector:() => ({src:'https://i.pinimg.com/736x/example.jpg',alt:'Artwork'})}),['Art / Images']);
});

test('document downloader returns exact image bytes using the page session',async () => {
  const bytes=new Uint8Array([0,128,255,13,10]);let read=false;
  const p=await page(null,true,{fetch:async (url,options) => {
    assert.equal(url,'https://cdna.artstation.com/full.jpg');assert.equal(options.credentials,'include');
    return {ok:true,headers:new Map([['content-type','image/jpeg']]),body:{getReader:() => ({
      async read() {if (read) return {done:true};read=true;return {done:false,value:bytes};},async cancel() {}
    })}};
  }});
  const result=await p.receive({action:'download-image',src:'https://cdna.artstation.com/full.jpg'});
  assert.equal(result.ok,true);
  assert.deepEqual(Buffer.from(result.data.split(',')[1],'base64'),Buffer.from(bytes));
});

test('document downloader rejects 403 and HTML challenge pages',async () => {
  for (const response of [{ok:false,status:403},{ok:true,headers:new Map([['content-type','text/html']])}]) {
    const p=await page(null,true,{fetch:async () => response});
    const result=await p.receive({action:'download-image',src:'https://cdna.artstation.com/full.jpg'});
    assert.equal(result.ok,false);assert.equal(result.status,403);assert.equal(result.data,undefined);
  }
});

test('document can read the public project API with its existing session',async () => {
  const p=await page(null,true,{fetch:async (url,options) => {
    assert.equal(url,'https://www.artstation.com/projects/Qxmxex.json');
    assert.equal(options.credentials,'include');
    return {ok:true,json:async () => ({assets:[{asset_type:'image',image_url:'https://cdna.artstation.com/full.jpg'}]})};
  }});
  const result=await p.receive({action:'artwork-json',src:'https://www.artstation.com/projects/Qxmxex.json'});
  assert.equal(result.ok,true);assert.equal(result.json.assets.length,1);
});


test('failed saves retain retry and its original library and folder after navigation changes',async()=>{
  let saves=0;const p=await page({ok:true,library:{id:7,name:'Library'},current_folder:'A/Reference'},false,{response:message=>message.action==='save'?(++saves===1?{ok:false,error:'软件未连接，请打开软件后重试'}:{ok:true,folder:'A/Reference',name:'image.png'}):{ok:true}});
  p.drag();await p.drop();assert.ok(p.toastText().includes('目标：Library / A/Reference'));
  const retry=p.toast().children.find(button=>button.textContent==='重试');assert.ok(retry);
  p.update({ok:true,library:{id:99,name:'Other'},current_folder:'Elsewhere'});await retry.onclick();
  const requests=p.messages.filter(message=>message.action==='save');assert.equal(requests.length,2);
  for(const request of requests){assert.equal(request.libraryId,7);assert.equal(request.folder,'A/Reference');assert.equal(request.currentFolder,false);}
  assert.match(p.toastText(),/已保存到/);
});

test('page script failures distinguish invalidated context from connection failures',async()=>{
  for(const [message,expected] of [['Extension context invalidated',/刷新此网页/],['Could not establish connection',/检查连接/]]){
    const p=await page({ok:true,library:{id:7,name:'Library'},current_folder:''},false,{error:request=>request.action==='save'?{message}:null});p.drag();await p.drop();assert.match(p.toastText(),expected);assert.ok(p.toast().children.some(button=>button.textContent==='重试'));
  }
});


test('Bilibili link drop forwards the exact part to the captured virtual folder',async () => {
  const p=await page({ok:true,library:{id:33,name:'Films'},current_folder:'Selected'},false,{fetch(){throw Error('must not fetch cover');},response:m=>m.action==='bili-download'?{ok:true,queued:true,ticket:'bili'}:{ok:true}});
  p.drag({href:'https://www.bilibili.com/video/BV1xx411c7mD?p=2&spm=discard',matches:s=>s==='a[href]',textContent:'Episode',querySelector:()=>({src:'https://i0.hdslb.com/cover.jpg'})});
  await p.drop();const message=p.messages.find(m=>m.action==='bili-download');
  assert.equal(message.videoUrl,'https://www.bilibili.com/video/BV1xx411c7mD?p=2');assert.equal(message.libraryId,33);assert.equal(message.folder,'Selected');assert.equal(message.image,undefined);assert.match(p.toastText(),/分 P/);
});

test('Xiaohongshu note drag queues the note rather than its dragged cover',async()=>{
 const p=await page({ok:true,library:{id:4,name:'Library'},current_folder:'Notes'},false,{response:m=>m.action==='xhs-download'?{ok:true,queued:true}:{ok:true}});
 p.drag({href:'https://www.xiaohongshu.com/explore/67201234567890abcdef1234?xsec_token=access',matches:s=>s==='a[href]',querySelector:()=>({src:'https://sns-img-bd.xhscdn.com/cover.jpg'})});
 await p.drop();const m=p.messages.find(m=>m.action==='xhs-download');assert.ok(m);assert.equal(m.folder,'Notes');assert.equal(m.libraryId,4);assert.equal(m.image,undefined);assert.match(p.toastText(),/第一张/);
});

function gallerySurface(control='', video=null) {
 const values=new Map([['-webkit-user-drag',['none','']]]),attributes=new Map([['draggable','false']]);
 const gallery={querySelector:s=>video ? (s==='video'?video:null) : (s==='img'?{}:null)};
 const detail={contains:node=>node===gallery};
 const node={style:{getPropertyValue:name=>values.get(name)?.[0]||'',getPropertyPriority:name=>values.get(name)?.[1]||'',
   setProperty:(name,value,priority)=>values.set(name,[value,priority]),removeProperty:name=>values.delete(name)},
  getAttribute:name=>attributes.get(name)??null,setAttribute:(name,value)=>attributes.set(name,value),removeAttribute:name=>attributes.delete(name),
  closest(selector){
   if(selector==='#noteContainer,.note-detail')return detail;
   if(selector==='.note-slider,.media-container')return gallery;
   return control && selector.split(',').includes(control) ? this : null;
  }};
 return node;
}

test('both profile note links and card thumbnails queue the exact note and captured destination',async()=>{
 for(const noteId of ['6aec3dee000000001a03398d','689c0f10000000001d01f0ad']){
  const url=`https://www.xiaohongshu.com/user/profile/6668065f0000000007007433/${noteId}?xsec_token=access%3D&xsec_source=pc_user`;
  for(const card of [false,true]){
   const p=await page({ok:true,library:{id:4,name:'Library'},current_folder:'Notes'});
   const link={href:url,matches:s=>s==='a[href]'};
   const cover={closest:s=>s==='section.note-item'?{querySelectorAll:()=>[{href:'https://www.xiaohongshu.com/user/profile/6668065f0000000007007433'},link]}:null};
   p.drag(card?cover:link);await p.drop();
   const message=p.messages.find(m=>m.action==='xhs-download');assert.ok(message);
   const normalized=new URL(message.noteUrl);assert.equal(normalized.pathname,'/explore/'+noteId);assert.equal(normalized.searchParams.get('xsec_token'),'access=');
   assert.equal(message.libraryId,4);assert.equal(message.folder,'Notes');
  }
 }
});

test('gallery overlay starts native collection after SPA navigation and restores site attributes',async()=>{
 const location=new URL('https://www.xiaohongshu.com/user/profile/6668065f0000000007007433');
 const p=await page({ok:true,library:{id:17,name:'Art'},current_folder:'References'},false,{location});
 const surface=gallerySurface();
 assert.equal(p.emit('pointerdown',surface).stopped,undefined,'profile page itself is not a note');
 location.href+='/'+'689c0f10000000001d01f0ad'+'?xsec_token=access&xsec_source=pc_user';
 assert.equal(p.emit('pointerdown',surface,{pointerType:'mouse'}).stopped,true);
 assert.equal(p.emit('mousedown',surface).stopped,true);
 assert.equal(surface.getAttribute('draggable'),'true');assert.equal(surface.style.getPropertyValue('-webkit-user-drag'),'element');
 const data=new Map();let stopped=false;
 p.drag(surface,'',{dataTransfer:{getData:()=>'',setData:(name,value)=>data.set(name,value)},stopImmediatePropagation(){stopped=true;}});
 assert.equal(stopped,true);assert.match(data.get('text/uri-list'),/\/explore\/689c0f10000000001d01f0ad/);
 await p.drop();const message=p.messages.find(m=>m.action==='xhs-download');assert.equal(message.noteUrl,data.get('text/plain'));assert.equal(message.folder,'References');
 p.emit('dragend',surface);assert.equal(surface.getAttribute('draggable'),'false');assert.equal(surface.style.getPropertyValue('-webkit-user-drag'),'none');assert.equal(surface.style.getPropertyValue('user-select'),'');
});

test('gallery controls, touch and right clicks retain their normal behavior; cancelled presses restore dragging',async()=>{
 const p=await page(null,true,{location:new URL('https://www.xiaohongshu.com/explore/689c0f10000000001d01f0ad')});
 const surface=gallerySurface();
 for(const [node,extra] of [[gallerySurface('button'),{}],[gallerySurface('.arrow-controller'),{}],[gallerySurface('.slider-pagination-container'),{}],[surface,{pointerType:'touch'}],[surface,{button:2}]]){
  assert.equal(p.emit('pointerdown',node,extra).stopped,undefined);assert.equal(node.getAttribute('draggable'),'false');
 }
 for(const ending of ['pointerup','mouseup','pointercancel','dragend']){
  p.emit('mousedown',surface);assert.equal(surface.getAttribute('draggable'),'true');p.emit(ending,surface);assert.equal(surface.getAttribute('draggable'),'false');
 }
});

test('playing video and its overlay collect the note after SPA navigation without changing playback',async()=>{
 for(const directVideo of [false,true]){
  const location=new URL('https://www.xiaohongshu.com/');
  const p=await page({ok:true,library:{id:17,name:'Art'},current_folder:'Videos'},false,{location,response:m=>m.action==='xhs-download'?{ok:true,queued:true}:{ok:true}});
  const playback={tagName:'VIDEO',paused:false,currentTime:18.5,currentSrc:'blob:https://www.xiaohongshu.com/playing',
   play(){throw Error('collection must not restart playback');},pause(){throw Error('collection must not pause playback');}};
  const surface=gallerySurface('',playback);
  if(directVideo)Object.assign(surface,playback);
  location.href='https://www.xiaohongshu.com/user/profile/6668065f0000000007007433/689c0f10000000001d01f0ad?xsec_token=video-access&xsec_source=pc_user';
  assert.equal(p.emit('pointerdown',surface,{pointerType:'mouse'}).stopped,true);
  assert.equal(surface.getAttribute('draggable'),'true');
  const data=new Map();let stopped=false;
  p.drag(surface,'',{dataTransfer:{getData:()=>playback.currentSrc,setData:(name,value)=>data.set(name,value)},stopImmediatePropagation(){stopped=true;}});
  assert.equal(stopped,true);assert.match(data.get('text/uri-list'),/\/explore\/689c0f10000000001d01f0ad\?xsec_token=video-access/);
  // Native HTML dragging cancels the pointer stream before the drop.
  p.emit('pointercancel',surface);await p.drop();
  const requests=p.messages.filter(m=>m.action==='xhs-download');assert.equal(requests.length,1);
  assert.equal(requests[0].noteUrl,data.get('text/uri-list'));assert.equal(requests[0].libraryId,17);assert.equal(requests[0].folder,'Videos');
  assert.equal(p.messages.some(m=>m.action==='save'),false,'never save the video poster or blob frame');
  assert.equal(playback.paused,false);assert.equal(playback.currentTime,18.5);
  assert.equal(surface.getAttribute('draggable'),'false');assert.equal(surface.style.getPropertyValue('-webkit-user-drag'),'none');
 }
});

test('video playback controls, progress and settings retain mouse gestures',async()=>{
 const p=await page(null,true,{location:new URL('https://www.xiaohongshu.com/explore/689c0f10000000001d01f0ad')});
 for(const control of ['button','[role="slider"]','[role="menu"]','xg-controls','xg-start','xg-setting','xg-panel','xg-replay','xg-error','.xgplayer-controls','.xgplayer-start','.xgplayer-setting','.xgplayer-toparea','.xgplayer-rightarea']){
  const node=gallerySurface(control,{paused:false});
  for(const event of ['pointerdown','mousedown'])assert.equal(p.emit(event,node).stopped,undefined,control);
  assert.equal(node.getAttribute('draggable'),'false',control);
 }
});
