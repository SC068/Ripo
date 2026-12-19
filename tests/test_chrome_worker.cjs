const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const {test} = require('node:test');
const path = require('node:path');

function worker(fetch, options = {}) {
  let listener;
  const calls = [];
  const connections = [];
  const storage = options.storage || {};
  let pushStatus;
  const chrome = {
    declarativeNetRequest: options.dnr,
    tabs:{sendMessage(tabId,message,options_,callback) {callback(options.document ? options.document(message,tabId,options_) : {ok:false});}},
    storage: {local: {
      async get(key) {return {[key]: storage[key] ? structuredClone(storage[key]) : undefined};},
      async set(values) {Object.assign(storage, structuredClone(values));}
    }},
    runtime: {id: 'test-id', lastError: null,
      getURL: name => (options.scheme || 'chrome-extension://') + 'test-id/' + name,
      sendNativeMessage(host, message, callback) {if(message.action==="browser-ready"){connections.push(message);callback({ok:true});return;} calls.push({host, message});callback(options.native ? options.native(message) : {ok: true}); },
      onMessage: {addListener(callback) { listener = callback; }},
      onInstalled: {addListener() {}}},
    contextMenus: {onClicked: {addListener() {}}}
  };
  if (options.watch) chrome.runtime.connectNative = () => ({
    onMessage:{addListener(fn) {pushStatus=fn;}},onDisconnect:{addListener() {}},postMessage(message) {connections.push(message);}
  });
  const context = vm.createContext({chrome, fetch, URL, AbortSignal, Uint8Array,navigator:{userAgent:options.userAgent || 'Chrome'},
    ...(options.browserAlias ? {browser:chrome} : {}),
    btoa: value => Buffer.from(value, 'binary').toString('base64')});
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../chrome-extension/i18n.js'), 'utf8'), context);
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../chrome-extension/xiaohongshu.js'), 'utf8'), context);
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../chrome-extension/bilibili-links.js'), 'utf8'), context);
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../chrome-extension/design-links.js'), 'utf8'), context);
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../chrome-extension/artwork-resolver.js'), 'utf8'), context);
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../chrome-extension/background.js'), 'utf8'), context);
  return {calls, connections, pushStatus: status => pushStatus({action:'folder-status',status}), request(message, sender = {id: 'test-id'}) {
    return new Promise(resolve => { const pending = listener(message, sender, resolve);if (!pending) resolve(null); });
  }};
}

test('blob bytes are forwarded with the selected library and folder', async () => {
  const w = worker(() => { throw Error('should use supplied bytes'); });
  const result = await w.request({action: 'save', libraryId: 42, folder: 'Artwork',
    image: {src: 'blob:https://example.test/abc', data: 'data:application/octet-stream;base64,aW1hZ2U=',
      pageUrl: 'https://example.test/gallery', title: 'Reference'}});
  assert.equal(result.ok, true);
  assert.equal(w.calls[0].host, 'com.foldera.collector');
  assert.equal(w.calls[0].message.folder, 'Artwork');
  assert.equal(w.calls[0].message.libraryId, 42);
  assert.equal(w.calls[0].message.image.pageUrl, 'https://example.test/gallery');
  assert.equal(w.calls[0].message.image.data, 'data:application/octet-stream;base64,aW1hZ2U=');
});

test('downloaded binary is preserved in the native request', async () => {
  const image = new Uint8Array([0, 128, 255, 13, 10]);
  let yielded = false;
  const w = worker(async () => ({ok: true, headers: new Map(), body: {getReader: () => ({
    async read() { if (yielded) return {done: true};yielded = true;return {done: false, value: image}; },
    async cancel() {}})}}));
  await w.request({action: 'save', libraryId: 1, folder: '', image: {src: 'https://example.test/a.png'}});
  assert.deepEqual(Buffer.from(w.calls[0].message.image.data.split(',')[1], 'base64'), Buffer.from(image));
});

test('blocked browser downloads fall back to the native Referer downloader', async () => {
  const w = worker(async () => { throw Error('fetch blocked'); });
  const result = await w.request({action: 'save', libraryId: 1, folder: '',
    image: {src: 'https://example.test/a.png', pageUrl: 'https://example.test/gallery'}});
  assert.equal(result.ok, true);
  assert.equal(w.calls[0].message.image.data, undefined);
  assert.equal(w.calls[0].message.image.src, 'https://example.test/a.png');
});

test('untrusted senders cannot reach the native host', async () => {
  const w = worker();
  assert.equal(await w.request({action: 'status'}, {id: 'other-extension'}), null);
  assert.equal(w.calls.length, 0);
});

test('successful drops persist most recent folder first and keep libraries isolated', async () => {
  const storage = {};
  const options = {storage, native: message => message.action === 'status'
    ? {ok: true, library: {id: 1}, folders: []} : {ok: message.folder !== 'Failed'}};
  const w = worker(undefined, options);
  const drop = (folder, libraryId = 1) => w.request({action: 'save', folder, libraryId,
    image: {src: 'blob:https://example.test/image', data: 'data:image/png;base64,AA=='}});
  await drop('Temp');await drop('Other');await drop('Temp');await drop('');await drop('Failed');await drop('Separate', 2);
  const reopened = worker(undefined, options);
  const status = await reopened.request({action: 'status'});
  assert.deepEqual(Array.from(status.recent_folders), ['', 'Temp', 'Other']);
  assert.deepEqual(storage.recentFolderDrops['2'], ['Separate']);
});

test('concurrent successful drops retain both folders in completion order', async () => {
  const storage = {};
  const w = worker(undefined, {storage});
  const drop = folder => w.request({action: 'save', folder, libraryId: 1,
    image: {src: 'blob:https://example.test/image', data: 'data:image/png;base64,AA=='}});
  await Promise.all([drop('First'), drop('Second')]);
  assert.deepEqual(storage.recentFolderDrops['1'], ['Second', 'First']);
});

test('folder visits preserve successful drop history without adding or reordering entries', async () => {
  const storage={recentFolderDrops:{'1':['Saved','Other']}};
  let current='Unvisited';
  const w=worker(undefined,{storage,native: () => ({ok:true,library:{id:1},current_folder:current})});
  for (const folder of ['Unvisited','Other','']) {
    current=folder;
    const status=await w.request({action:'status'});
    assert.deepEqual(Array.from(status.recent_folders),['Saved','Other']);
    assert.deepEqual(storage.recentFolderDrops['1'],['Saved','Other']);
    assert.equal(status.current_folder,folder);
  }
});

test('successful drops retain only ten recent entries and ignore all-directory results', async () => {
  const storage={};let current='';
  const w=worker(undefined,{storage,native: () => ({ok:true,library:{id:1},current_folder:current,
    folders:[{name:'Unvisited',relative:'Unvisited'}]})});
  for (let i=0;i<15;i++) {
    current='Folder'+i;
    await w.request({action:'save',folder:current,libraryId:1,
      image:{src:'blob:https://example.test/image',data:'data:image/png;base64,AA=='}});
  }
  current='Folder10';
  const status=await w.request({action:'status'});
  assert.equal(status.recent_folders.length,10);
  assert.equal(storage.recentFolderDrops['1'].length,10);
  assert.deepEqual(Array.from(status.recent_folders).slice(0,3),['Folder14','Folder13','Folder12']);
  assert.equal(status.folders.length,0);
});

test('background native updates persist drag snapshots before any page requests status',async () => {
  const storage={};const w=worker(undefined,{storage,watch:true});
  w.pushStatus({ok:true,library:{id:1},current_folder:'First'});
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(storage.folderTargetSnapshot.current_folder,'First');
  w.pushStatus({ok:true,library:{id:1},current_folder:'Second'});
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(storage.folderTargetSnapshot.current_folder,'Second');
  assert.deepEqual(storage.folderTargetSnapshot.recent_folders,[]);
  assert.equal(storage.recentFolderDrops,undefined);
  assert.equal(w.calls.length,0);
});

test('artwork metadata is resolved to the site original instead of downloading its social thumbnail',async () => {
  for (const [link,cover,original] of [
    ['https://www.pinterest.com/pin/945193040519365651/','https://i.pinimg.com/236x/aa/bb/image.jpg','https://i.pinimg.com/originals/aa/bb/image.jpg'],
    ['https://www.artstation.com/artwork/abc123','https://cdna.artstation.com/p/assets/images/images/001/002/003/4k/art.jpg?1','https://cdna.artstation.com/p/assets/images/images/001/002/003/4k/art.jpg?1'],
    ['https://huaban.com/pins/123456/','https://hbimg.huaban.com/hash_fw658webp','https://hbimg.huaban.com/hash'],
    ['https://www.behance.net/gallery/123456/Project','https://mir-s3-cdn-cf.behance.net/project_modules/disp/image.jpg','https://mir-s3-cdn-cf.behance.net/project_modules/source/image.jpg'],
    ['https://dribbble.com/shots/123456-Design','https://cdn.dribbble.com/userupload/image.png?resize=400x300&amp;crop=center','https://cdn.dribbble.com/userupload/image.png']]) {
    const requests=[];
    const w=worker(async url => {
      requests.push(url);
      if (url===link) return {ok:true,url:link,text:async () => `<meta content="${cover}" property="og:image"><meta property='og:title' content='Artwork &amp; title'>`};
      throw Error('native image downloader fallback');
    });
    const result=await w.request({action:'save',libraryId:1,folder:'Art',image:{src:link,link}});
    assert.equal(result.ok,true);
    assert.equal(w.calls[0].message.image.src,original);
    assert.equal(w.calls[0].message.image.pageUrl,link);
    assert.equal(w.calls[0].message.image.title,'Artwork & title');
    assert.ok(requests.includes(link));
    if (cover!==original) assert.ok(!requests.includes(cover));
  }
});

test('unsupported or inaccessible artwork links never save a web page as an image or record history',async () => {
  for (const link of ['https://www.pinterest.com/pin/945193040519365651/',
    'https://www.pinterest.com/search/','https://artstation.com.evil.test/artwork/abc']) {
    const storage={};
    const w=worker(async () => ({ok:true,text:async () => '<html>Sign in</html>'}),{storage});
    const result=await w.request({action:'save',libraryId:1,folder:'Art',image:{src:link,link}});
    assert.equal(result.ok,false);
    assert.equal(w.calls.length,0);
    assert.equal(storage.recentFolderDrops,undefined);
  }
});

test('Pinterest card thumbnail downloads originals bytes without requesting the small file',async () => {
  const thumbnail='https://i.pinimg.com/236x/aa/bb/cc/art.jpg';
  const original='https://i.pinimg.com/originals/aa/bb/cc/art.jpg';
  const requests=[];
  const bytes=Buffer.from('original image bytes, not thumbnail bytes');
  let read=false;
  const w=worker(async url => {
    requests.push(url);assert.equal(url,original);
    return {ok:true,headers:new Map(),body:{getReader:() => ({
      async read() {if (read) return {done:true};read=true;return {done:false,value:new Uint8Array(bytes)};},
      async cancel() {}
    })}};
  });
  const result=await w.request({action:'save',libraryId:1,folder:'Art',image:{src:thumbnail,
    link:'https://www.pinterest.com/pin/945193040519365651/',data:'data:image/jpeg;base64,c21hbGw='}});
  assert.equal(result.ok,true);
  assert.deepEqual(requests,[original]);
  assert.deepEqual(Buffer.from(w.calls[0].message.image.data.split(',')[1],'base64'),bytes);
});

test('link-only Pinterest uses API orig URL including its real extension rather than the cover',async () => {
  const link='https://www.pinterest.com/pin/945193040519365651/';
  const original='https://i.pinimg.com/originals/aa/bb/cc/art.png';
  const w=worker(async url => {
    if (url.includes('/resource/PinResource/get/')) {
      assert.equal(JSON.parse(new URL(url).searchParams.get('data')).options.id,'945193040519365651');
      return {ok:true,json:async () => ({resource_response:{data:{images:{orig:{url:original}},title:'Original pin'}}})};
    }
    assert.equal(url,original);throw Error('native fallback');
  });
  const result=await w.request({action:'save',libraryId:1,image:{src:link,link}});
  assert.equal(result.ok,true);
  assert.equal(w.calls[0].message.image.src,original);
});

test('ArtStation API selects the dragged asset in a multi-image project at original size',async () => {
  const link='https://www.artstation.com/artwork/abc123';
  const thumbnail='https://cdnb.artstation.com/p/assets/images/images/001/002/004/small/second.jpg?123';
  const original='https://cdnb.artstation.com/p/assets/images/images/001/002/004/original/second.jpg?123';
  const w=worker(async url => {
    if (url==='https://www.artstation.com/projects/abc123.json') return {ok:true,json:async () => ({title:'Project',assets:[
      {asset_type:'image',image_url:'https://cdna.artstation.com/p/assets/images/images/001/002/003/large/first.jpg'},
      {asset_type:'image',image_url:thumbnail.replace('/small/','/large/'),original_image_url:original}
    ]})};
    assert.equal(url,original);throw Error('native fallback');
  });
  const result=await w.request({action:'save',libraryId:1,image:{src:thumbnail,link}});
  assert.equal(result.ok,true);
  assert.equal(w.calls[0].message.image.src,original);
});

test('Huaban link uses the pin original file key',async () => {
  const link='https://huaban.com/pins/123456/';
  const w=worker(async url => {
    if (url==='https://huaban.com/pins/123456/?format=json') return {ok:true,json:async () => ({pin:{file:{key:'original-file-key'},raw_text:'Pin'}})};
    assert.equal(url,'https://hbimg.huaban.com/original-file-key');throw Error('native fallback');
  });
  const result=await w.request({action:'save',libraryId:1,image:{src:link,link}});
  assert.equal(result.ok,true);
  assert.equal(w.calls[0].message.image.src,'https://hbimg.huaban.com/original-file-key');
});

test('original download failure does not retry a thumbnail or write history',async () => {
  const storage={},requests=[];
  const original='https://hbimg.huaban.com/file-key';
  const w=worker(async url => {requests.push(url);return {ok:false,status:404};},
    {storage,native:() => ({ok:false,error:'Original unavailable'})});
  const result=await w.request({action:'save',libraryId:1,image:{
    src:'https://hbimg.huaban.com/file-key_fw236webp',link:'https://huaban.com/pins/123456/'}});
  assert.equal(result.ok,false);
  assert.deepEqual(requests,[original]);
  assert.equal(w.calls[0].message.image.src,original);
  assert.equal(storage.recentFolderDrops,undefined);
});

test('Pinterest page data selects this pin original instead of a recommended pin',async () => {
  const link='https://www.pinterest.com/pin/945193040519365651/';
  const original='https://i.pinimg.com/originals/aa/bb/right.png';
  const w=worker(async url => {
    if (url===link) return {ok:true,text:async () => `<script type="application/json">${JSON.stringify({pins:[
      {id:'945193040519365651',images:{orig:{url:original}}},
      {id:'999',images:{orig:{url:'https://i.pinimg.com/originals/wrong.png'}}}
    ]})}</script>`};
    if (url.includes('/resource/')) throw Error('API blocked');
    assert.equal(url,original);throw Error('native fallback');
  });
  const result=await w.request({action:'save',libraryId:1,image:{src:link,link}});
  assert.equal(result.ok,true);
  assert.equal(w.calls[0].message.image.src,original);
});

test('ArtStation downloads through the artwork document session when extension requests are forbidden',async () => {
  const link='https://www.artstation.com/artwork/abc123';
  const full='https://cdna.artstation.com/p/assets/images/images/001/002/003/4k/art.jpg?123';
  const data='data:application/octet-stream;base64,b3JpZ2luYWw=';
  let documentCalls=0;
  const w=worker(async url => {
    assert.equal(url,'https://www.artstation.com/projects/abc123.json');
    return {ok:true,json:async () => ({assets:[{asset_type:'image',image_url:full}]})};
  },{document:(message,tabId,options) => {
    documentCalls++;assert.equal(message.src,full);assert.equal(tabId,12);assert.equal(options.frameId,3);
    return {ok:true,data};
  }});
  const result=await w.request({action:'save',libraryId:1,image:{src:link,link}},
    {id:'test-id',tab:{id:12},frameId:3});
  assert.equal(result.ok,true);
  assert.equal(documentCalls,1);
  assert.equal(w.calls[0].message.image.data,data);
});

test('ArtStation 403 retries only published high-resolution addresses for the same asset',async () => {
  const link='https://www.artstation.com/artwork/abc123';
  const base='https://cdna.artstation.com/p/assets/images/images/001/002/003/';
  const storage={};
  const w=worker(async url => {
    if (url.endsWith('/projects/abc123.json')) return {ok:true,json:async () => ({assets:[{
      asset_type:'image',original_image_url:base+'original/art.jpg',image_url_4k:base+'4k/art.jpg',image_url:base+'large/art.jpg'
    }]})};
    return {ok:false,status:403};
  },{storage,native:message => message.image.src===base+'original/art.jpg'
    ? {ok:false,code:'download_failed',error:'403'} : {ok:true}});
  const result=await w.request({action:'save',libraryId:1,folder:'Art',image:{src:link,link}});
  assert.equal(result.ok,true);
  assert.deepEqual(w.calls.map(call => call.message.image.src),[base+'original/art.jpg',base+'4k/art.jpg']);
  assert.deepEqual(storage.recentFolderDrops['1'],['Art']);
});

test('ArtStation uses the published large URL without inventing an original directory',async () => {
  const link='https://www.artstation.com/artwork/abc123';
  const full='https://cdna.artstation.com/p/assets/images/images/001/002/003/large/art.jpg?123';
  const w=worker(async url => {
    if (url.endsWith('/projects/abc123.json')) return {ok:true,json:async () => ({assets:[{asset_type:'image',image_url:full}]})};
    assert.equal(url,full);throw Error('native fallback');
  });
  await w.request({action:'save',libraryId:1,image:{src:link,link}});
  assert.equal(w.calls[0].message.image.src,full);
});

test('folder/library errors stop retries and do not create history',async () => {
  const link='https://www.artstation.com/artwork/abc123';
  const base='https://cdna.artstation.com/p/assets/images/images/001/002/003/';
  const storage={};
  const w=worker(async url => {
    if (url.endsWith('/projects/abc123.json')) return {ok:true,json:async () => ({assets:[{
      asset_type:'image',original_image_url:base+'original/art.jpg',image_url:base+'large/art.jpg'
    }]})};
    throw Error('native fallback');
  },{storage,native:() => ({ok:false,error:'映集当前素材库已改变，请重新拖动图片'})});
  const result=await w.request({action:'save',libraryId:1,image:{src:link,link}});
  assert.equal(result.ok,false);assert.equal(w.calls.length,1);
  assert.equal(storage.recentFolderDrops,undefined);
});

test('unresolved native 403 is explained and does not record a successful drop',async () => {
  const storage={};
  const w=worker(async () => {throw Error('blocked');},{storage,native:() => ({ok:false,error:'HTTP Error 403: Forbidden'})});
  const result=await w.request({action:'save',libraryId:1,image:{src:'https://example.test/art.jpg'}});
  assert.equal(result.ok,false);assert.match(result.error,/完成登录或验证/);
  assert.equal(storage.recentFolderDrops,undefined);
});

test('ArtStation API 403 can recover through the source document and download the published image',async () => {
  const link='https://www.artstation.com/artwork/Qxmxex';
  const full='https://cdna.artstation.com/p/assets/images/images/001/002/003/large/art.jpg';
  const actions=[];
  const w=worker(async () => ({ok:false,status:403}),{document:message => {
    actions.push(message.action);
    if (message.action==='artwork-json') return {ok:true,json:{assets:[{asset_type:'image',image_url:full}]}};
    assert.equal(message.src,full);
    return {ok:true,data:'data:image/jpeg;base64,b3JpZ2luYWw='};
  }});
  const result=await w.request({action:'save',libraryId:1,image:{src:link,link}}, {id:'test-id',tab:{id:12}});
  assert.equal(result.ok,true);
  assert.deepEqual(actions,['artwork-json','download-image']);
  assert.equal(w.calls[0].message.image.src,full);
});


test('Pinterest CDN download installs a referrer rule scoped to this extension only', async () => {
  const rules=[];
  const w=worker(async () => {throw Error('native fallback');}, {dnr:{async updateSessionRules(rule) {rules.push(rule);}}});
  for (let i=0;i<2;i++) await w.request({action:'save',libraryId:1,image:{src:'https://i.pinimg.com/originals/aa/bb/image.jpg'}});
  assert.equal(rules.length,1);
  const rule=rules[0].addRules[0];
  assert.deepEqual(Array.from(rule.condition.initiatorDomains),['test-id']);
  assert.deepEqual(Array.from(rule.condition.requestDomains),['pinimg.com']);
  assert.equal(rule.action.requestHeaders[0].header,'Referer');
  assert.equal(rule.action.requestHeaders[0].value,'https://www.pinterest.com/');
});

test('Pinterest forbidden guessed original retries the real PNG published by this pin',async () => {
  const link='https://www.pinterest.com/pin/945193040519365651/';
  const thumbnail='https://i.pinimg.com/236x/aa/bb/art.jpg';
  const guessed='https://i.pinimg.com/originals/aa/bb/art.jpg';
  const actual='https://i.pinimg.com/originals/aa/bb/art.png';
  const w=worker(async url => {
    if (url.includes('/resource/PinResource/get/')) return {ok:true,json:async () => ({resource_response:{data:{images:{orig:{url:actual}}}}})};
    return {ok:false,status:403};
  },{native:message => message.image.src===actual ? {ok:true} : {ok:false,code:'download_failed',error:'Forbidden'}});
  const result=await w.request({action:'save',libraryId:1,image:{src:thumbnail,link}});
  assert.equal(result.ok,true);
  assert.deepEqual(w.calls.map(call=>call.message.image.src),[guessed,actual]);
});

test('Pinterest 403 falls back to the exact displayed picture when metadata is blocked',async () => {
  const thumbnail='https://i.pinimg.com/736x/aa/bb/art.jpg?token=keep';
  const guessed='https://i.pinimg.com/originals/aa/bb/art.jpg';
  const w=worker(async () => ({ok:false,status:403}),{native:message => message.image.src===thumbnail
    ? {ok:true} : {ok:false,code:'download_failed',error:'Forbidden'}});
  const result=await w.request({action:'save',libraryId:1,image:{src:thumbnail,link:'https://www.pinterest.com/pin/945193040519365651/'}});
  assert.equal(result.ok,true);
  assert.deepEqual(w.calls.map(call=>call.message.image.src),[guessed,thumbnail]);
});


test('ArtStation fallback never substitutes a different cover for a precise dragged image',async () => {
  const hint='https://cdna.artstation.com/p/assets/images/images/002/second/small/detail.jpg';
  const cover='https://cdna.artstation.com/p/assets/images/images/001/first/large/cover.jpg';
  const w=worker(async url => {
    if(String(url).endsWith('.json'))throw Error('403');
    return {ok:true,url:String(url),text:async()=>'<meta property="og:image" content="'+cover+'">'};
  });
  const result=await w.request({action:'save',libraryId:1,image:{src:hint,link:'https://www.artstation.com/artwork/abc123'}});
  assert.equal(result.ok,false);
  assert.equal(w.calls.filter(call=>call.message.action==='save').length,0);
});


test('ArtStation cannot use the first asset when the dragged picture has an unresolvable identity',async () => {
  const context=vm.createContext({URL,AbortSignal,fetch:async url=>({ok:true,url:String(url),json:async()=>({assets:[{asset_type:'image',image_url:'https://cdna.artstation.com/p/assets/images/images/001/first/large/cover.jpg'}]}),text:async()=>''})});
  for(const file of ['design-links.js','artwork-resolver.js'])vm.runInContext(fs.readFileSync(path.join(__dirname,'../chrome-extension/'+file),'utf8'),context);
  await assert.rejects(context.folderaResolveArtwork('https://www.artstation.com/artwork/abc123','blob:https://www.artstation.com/second'));
});


test('browser namespace aliases do not misidentify Chromium as Firefox', () => {
  for (const [expected, userAgent, scheme, browserAlias] of [
    ['chrome', 'Mozilla/5.0 Chrome/156.0.0.0 Safari/537.36', 'chrome-extension://', true],
    ['edge', 'Mozilla/5.0 Chrome/156.0.0.0 Safari/537.36 Edg/156.0.0.0', 'chrome-extension://', true],
    ['chrome', 'Chrome/130.0.0.0', 'chrome-extension://', false],
    ['firefox', 'Mozilla/5.0 Firefox/144.0', 'moz-extension://', true]
  ]) {
    const w = worker(undefined, {watch:true, userAgent, scheme, browserAlias});
    assert.equal(w.connections.length, 2);
    for (const connection of w.connections) {
      assert.equal(connection.browser, expected);
      assert.equal(connection.extensionId, 'test-id');
    }
  }
});


test('Bilibili drops forward only the exact URL and captured target without fetching media', async () => {
  const storage={};const w=worker(()=>{throw Error('no browser fetch');},{storage,native:message=>({ok:true,queued:true,ticket:'job',folder:message.folder})});
  const result=await w.request({action:'bili-download',videoUrl:'https://www.bilibili.com/video/BV1xx411c7mD/?p=2&spm_id_from=abc',libraryId:24,folder:'Films'});
  assert.equal(result.queued,true);assert.equal(result.indexed,undefined);
  assert.deepEqual(JSON.parse(JSON.stringify(w.calls[0].message)),{action:'bili-download',url:'https://www.bilibili.com/video/BV1xx411c7mD?p=2',libraryId:24,folder:'Films'});
  assert.deepEqual(storage.recentFolderDrops['24'],['Films']);
});
test('Bilibili validation rejects foreign hosts and invalid parts before native calls', async () => {
  const w=worker(()=>{throw Error('no fetch');});
  for(const url of ['https://www.bilibili.com.evil.test/video/BV1xx411c7mD','https://user@www.bilibili.com/video/BV1xx411c7mD','https://www.bilibili.com/video/BV1xx411c7mD?p=0']) {
    const result=await w.request({action:'bili-download',videoUrl:url,libraryId:24,folder:''});assert.equal(result.ok,false);
  }
  assert.equal(w.calls.length,0);
});
test('Bilibili collection links preserve list identity and type', () => {
  const link=require('../chrome-extension/bilibili-links.js');
  assert.equal(link('https://space.bilibili.com/123/lists/456?type=season'),'https://www.bilibili.com/lists/123?sid=456&type=season');
  assert.equal(link('https://www.bilibili.com/video/BV1xx411c7mD?p=3&collection_id=999'),'https://www.bilibili.com/video/BV1xx411c7mD?p=3');
  assert.equal(link('https://www.bilibili.com/medialist/play/123?business=space_series&business_id=456'),'https://www.bilibili.com/medialist/play/123?business_id=456&business=space_series');
});

test('accepted Bilibili jobs remain accepted if recent-folder storage fails',async () => {
  const storage={};const w=worker(undefined,{storage,native:()=>({ok:true,queued:true,ticket:'accepted'})});
  Object.defineProperty(storage,'recentFolderDrops',{get(){throw Error('storage unavailable');}});
  const result=await w.request({action:'bili-download',videoUrl:'https://www.bilibili.com/video/BV1xx411c7mD?p=1',libraryId:7,folder:'Videos'});
  assert.equal(result.ok,true);assert.equal(result.ticket,'accepted');assert.equal(w.calls.length,1);
});

test('Xiaohongshu current-note video is queued without transferring a cover or media through messaging',async()=>{
 const source='https://www.xiaohongshu.com/explore/67201234567890abcdef1234?xsec_token=access';
 const w=worker(()=>{throw Error('must not fetch current-note cover');},{document:m=>m.action==='xhs-note'?{ok:true,note:{type:'video',title:'Note',source,urls:['https://sns-video-bd.xhscdn.com/note.mp4']}}:{ok:false},native:m=>({ok:true,queued:true})});
 const result=await w.request({action:'xhs-download',noteUrl:source,libraryId:5,folder:'Notes'},{id:'test-id',tab:{id:1}});
 assert.equal(result.queued,true);assert.equal(w.calls.length,1);assert.equal(w.calls[0].message.action,'xhs-download');assert.equal(w.calls[0].message.note.type,'video');assert.equal(w.calls[0].message.folder,'Notes');assert.equal(w.calls[0].message.libraryId,5);
});
test('Xiaohongshu fetched image group saves only its first image and reports inaccessible notes',async()=>{
 const id='67201234567890abcdef1234',source='https://www.xiaohongshu.com/explore/'+id;
 const state={note:{noteDetailMap:{[id]:{note:{type:'normal',imageList:[{urlDefault:'https://sns-img-bd.xhscdn.com/first.jpg'},{urlDefault:'https://sns-img-bd.xhscdn.com/second.jpg'}]}}}}};
 const w=worker(async url=>({ok:true,url,headers:new Map(),text:async()=>'<script>window.__INITIAL_STATE__='+JSON.stringify(state)+'</script>'}));
 await w.request({action:'xhs-download',noteUrl:source,libraryId:1,folder:''});assert.equal(w.calls[0].message.note.urls.length,1);assert.ok(w.calls[0].message.note.urls[0].endsWith('/first.jpg'));
 const blocked=worker(async()=>({ok:true,url:source,headers:new Map(),text:async()=>'<html>login</html>'}));
 assert.equal((await blocked.request({action:'xhs-download',noteUrl:source})).ok,false);assert.equal(blocked.calls.length,0);
});
