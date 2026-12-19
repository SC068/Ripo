'use strict';
if (typeof importScripts === 'function') importScripts('dev-revision.js', 'dev-reload.js');
if (typeof importScripts === 'function') importScripts('i18n.js','xiaohongshu.js','bilibili-links.js','design-links.js', 'artwork-resolver.js');
const HOST = 'com.foldera.collector';
const browserConnection = {browser: chrome.runtime.getURL('').startsWith('moz-extension://') ? 'firefox' : /Edg\//.test(navigator.userAgent) ? 'edge' : 'chrome', extensionId: chrome.runtime.id};
function reportBrowserConnection() {
  chrome.runtime.sendNativeMessage(HOST, {action: 'browser-ready', ...browserConnection}, () => void chrome.runtime.lastError);
}
reportBrowserConnection();
const LIMIT = 32 * 1024 * 1024;
const RECENT_KEY = 'recentFolderDrops';
const SNAPSHOT_KEY = 'folderTargetSnapshot';
let recentQueue = Promise.resolve();
let pendingStatus;
let syncQueue = Promise.resolve();
let statusPort;

async function publishStatus(result) {
  if(result?.language) {RipoI18n.use(result.language);if(chrome.contextMenus?.update)chrome.contextMenus.update("foldera-save",{title:RipoI18n.text("browser.9a2ecda77a3a")},()=>void chrome.runtime.lastError); }
  if (!result?.ok) {
    await chrome.storage.local.set({[SNAPSHOT_KEY]: {ok:false, library:null, error:result?.error}});
    return result;
  }
  await recentQueue.catch(() => {});
  const stored = await chrome.storage.local.get(RECENT_KEY);
  const recent = result.library ? (stored[RECENT_KEY]?.[String(result.library.id)] || []) : [];
  const snapshot = {...result, folders: [], recent_folders: recent};
  await chrome.storage.local.set({[SNAPSHOT_KEY]: snapshot});
  return snapshot;
}

function watchStatus() {
  const port = statusPort = chrome.runtime.connectNative(HOST);
  port.onMessage.addListener(result => {
    if (result.action !== 'folder-status') return;
    syncQueue = syncQueue.catch(() => {}).then(() => publishStatus(result.status));
  });
  port.onDisconnect.addListener(() => {
    if (statusPort === port) statusPort = null;
    void chrome.runtime.lastError;
    syncQueue=syncQueue.catch(()=>{}).then(()=>publishStatus({ok:false,library:null,error:RipoI18n.text("browser.f6ac6b78091e")}));
    setTimeout(watchStatus, 1500);
  });
  port.postMessage({action:'watch-status', ...browserConnection});
}
if (chrome.runtime.connectNative) watchStatus();

async function folderStatus() {
  if (pendingStatus) return pendingStatus;
  pendingStatus = (async () => {
    const result = await native({action: 'status'});
    return publishStatus(result);
  })();
  try { return await pendingStatus; }
  finally { pendingStatus = null; }
}

function rememberFolder(libraryId, folder) {
  recentQueue = recentQueue.catch(() => {}).then(async () => {
    const stored = await chrome.storage.local.get(RECENT_KEY);
    const recent = stored[RECENT_KEY] || {};
    const key = String(libraryId);
    recent[key] = [folder, ...(recent[key] || []).filter(path => path !== folder)].slice(0, 10);
    await chrome.storage.local.set({[RECENT_KEY]: recent});
    return recent[key];
  });
  return recentQueue;
}

function native(message) {
  return new Promise(resolve => {
    chrome.runtime.sendNativeMessage(HOST, message, response => {
      const error = chrome.runtime.lastError;
      resolve(error ? {ok: false, error: RipoI18n.text("browser.f71de6ec25ee")} : response);
    });
  });
}

let pinterestHeaders;
async function preparePinterestDownload(url) {
  if (!/(^|\.)pinimg\.com$/.test(url.hostname) || !chrome.declarativeNetRequest) return;
  // Only extension-initiated CDN downloads receive this public site referrer.
  // Keep the session rule installed so concurrent downloads cannot remove each other's rule.
  if (!pinterestHeaders) pinterestHeaders = chrome.declarativeNetRequest.updateSessionRules({
    removeRuleIds: [40301],
    addRules: [{id:40301, priority:1,
      action:{type:'modifyHeaders',requestHeaders:[{header:'Referer',operation:'set',value:'https://www.pinterest.com/'}]},
      condition:{requestDomains:['pinimg.com'],initiatorDomains:[chrome.runtime.id],resourceTypes:['xmlhttprequest']}
    }]
  }).catch(error => {pinterestHeaders=null;throw error;});
  await pinterestHeaders;
}

async function bytesFor(image) {
  if (typeof image.data === 'string' && image.data.startsWith('data:')) return image.data;
  const url = new URL(image.src);
  if (!['https:', 'http:'].includes(url.protocol)) throw Error(RipoI18n.text("browser.d56014499c43"));
  await preparePinterestDownload(url);
  const response = await fetch(url.href, {credentials: 'include', signal: AbortSignal.timeout(30000)});
  if (!response.ok) throw Error(RipoI18n.text("browser.download_failed",response.status));
  if (/text\/html/i.test(response.headers.get('content-type') || '')) throw Error(RipoI18n.text("browser.6cc2e6dd9ce9"));
  if (Number(response.headers.get('content-length')) > LIMIT) throw Object.assign(Error(RipoI18n.text("browser.d278f3d759b2")),{code:"image_too_large"});
  const chunks = [];
  const reader = response.body.getReader();
  let size = 0;
  try {
    while (true) {
      const {done, value} = await reader.read();
      if (done) break;
      size += value.byteLength;
      if (size > LIMIT) throw Object.assign(Error(RipoI18n.text("browser.d278f3d759b2")),{code:"image_too_large"});
      chunks.push(value);
    }
  } finally { await reader.cancel(); }
  const bytes = new Uint8Array(size);
  let offset = 0;
  for (const chunk of chunks) { bytes.set(chunk, offset); offset += chunk.length; }
  const strings = [];
  for (let i = 0; i < bytes.length; i += 32768) strings.push(String.fromCharCode(...bytes.subarray(i, i + 32768)));
  return 'data:application/octet-stream;base64,' + btoa(strings.join(''));
}

async function documentRequest(sender,message) {
  if (!sender?.tab?.id || !chrome.tabs?.sendMessage) return;
  return new Promise(resolve => {
    chrome.tabs.sendMessage(sender.tab.id,message,
      {frameId:sender.frameId || 0},result => {
        if (chrome.runtime.lastError) {resolve();return;}
        resolve(result);
      });
  });
}

async function documentBytes(image,sender) {
  const result=await documentRequest(sender,{action:'download-image',src:image.src});
  return result?.ok && typeof result.data==='string' && result.data.startsWith('data:') ? result.data : undefined;
}

async function saveXiaohongshu(message, sender) {
  const source = globalThis.folderaXhs.link(message.noteUrl);
  if (!source) throw Error(RipoI18n.text('xhs.invalid'));
  const current = await documentRequest(sender, {action:'xhs-note', source});
  const note = await globalThis.folderaXhs.resolve(source, async url => {
    const document=await documentRequest(sender,{action:'xhs-document',source:url});
    if(document?.ok && typeof document.html==='string')return {url:document.url,html:document.html};
    const response = await fetch(url, {credentials:'include', signal:AbortSignal.timeout(25000)});
    if (!response.ok || Number(response.headers.get('content-length')) > 8 * 1024 * 1024) throw Error(RipoI18n.text('xhs.unavailable'));
    return {url:response.url, html:await response.text()};
  }, current?.ok ? current.note : null);
  const result = await native({action:'xhs-download', note, libraryId:message.libraryId, folder:message.folder});
  if (result?.ok && result.queued) {
    try {const recent=await rememberFolder(message.libraryId,message.folder || '');const stored=await chrome.storage.local.get(SNAPSHOT_KEY);if(stored[SNAPSHOT_KEY]?.library?.id===message.libraryId)await chrome.storage.local.set({[SNAPSHOT_KEY]:{...stored[SNAPSHOT_KEY],recent_folders:recent}});}catch (_) { /* The desktop accepted the download. */ }
  }
  return result;
}
async function saveBilibili(message) {
  const url=globalThis.folderaBilibiliLink?.(message.videoUrl);
  if(!url)throw Error(RipoI18n.text("browser.bili_invalid"));
  const result=await native({action:'bili-download',url,libraryId:message.libraryId,folder:message.folder});
  if(result?.ok&&result.queued) {
    try {const recent=await rememberFolder(message.libraryId,message.folder || '');const stored=await chrome.storage.local.get(SNAPSHOT_KEY);const snapshot=stored[SNAPSHOT_KEY];if(snapshot?.library?.id===message.libraryId)await chrome.storage.local.set({[SNAPSHOT_KEY]:{...snapshot,recent_folders:recent}});}catch (_) { /* The desktop has already accepted this job. */ }
    return {...result,folder:message.folder || ''};
  }
  return result;
}
async function save(message,sender) {
  const image = {...message.image};
  const draggedSource = image.src;
  let candidates=[];
  const link=image.link || globalThis.folderaDesignLink?.(image.pageUrl);
  if (link) {
    const artwork = await globalThis.folderaResolveArtwork(link,image.src===link ? '' : image.src,async url => {
      const result=await documentRequest(sender,{action:'artwork-json',src:url});
      if (!result?.ok || !result.json) throw Error(RipoI18n.text("browser.18cf4e09209e"));
      return result.json;
    });
    image.src = artwork.src;image.pageUrl = link;
    image.title = artwork.title || image.title;delete image.data;
    candidates=artwork.candidates || [];
  } else {
    const original=globalThis.folderaOriginalImage(image.src);
    if (original) { image.src=original;delete image.data; }
  }
  // A guessed /originals/ URL can be forbidden even while the exact dragged file is public.
  // Retain only that same picture as a last fallback; never use recommended pin images.
  try {
    const dragged = new URL(draggedSource), resolved = new URL(image.src);
    if (/(^|\.)pinimg\.com$/.test(dragged.hostname) && /(^|\.)pinimg\.com$/.test(resolved.hostname)
        && dragged.pathname.split('/').slice(2).join('/') === resolved.pathname.split('/').slice(2).join('/')) {
      candidates.push(dragged.href);
    }
  } catch (_) {}
  if (!image || typeof image.src !== 'string') throw Error(RipoI18n.text("browser.cc1bc51fcb38"));
  if ((image.data || '').length > 45 * 1024 * 1024) throw Object.assign(Error(RipoI18n.text("browser.d278f3d759b2")),{code:"image_too_large"});
  let result;
  const sources = [...new Set([image.src,...candidates])];
  for (let attempt=0; attempt<sources.length && attempt<3; attempt++) {
    const src=sources[attempt];
    const selected={...image,src};
    // ArtStation often permits the image in the artwork document but rejects extension/native requests.
    const triedDocument=/^https?:\/\/(?:[^/]+\.)?artstation\.com\//i.test(src);
    let data=triedDocument ? await documentBytes(selected,sender) : undefined;
    if (!data) {
      try { data=await bytesFor(selected); }
      catch (error) {
        if (!/^https?:\/\//i.test(src) || error.code==="image_too_large") throw error;
        if (!triedDocument) data=await documentBytes(selected,sender);
      }
    }
    result=await native({action:'save',image:{src,data,
      pageUrl:String(image.pageUrl || '').slice(0,16384),title:String(image.title || '').slice(0,2000)},
      libraryId:message.libraryId,folder:message.folder,currentFolder:message.currentFolder===true});
    if (result?.ok || !(result?.code==='download_failed' || /HTTP Error (?:403|404)/i.test(result?.error || ''))) break;
    if (attempt===0 && link && /(^|\.)pinimg\.com$/.test(new URL(src).hostname)) {
      try {
        // Pinterest can publish PNG/GIF originals for a JPG/WebP card. Ask for the
        // pin's real original after a guessed URL fails, before falling back to the card.
        const artwork=await globalThis.folderaResolveArtwork(link,'');
        const actual=new URL(artwork.src);
        if (/(^|\.)pinimg\.com$/.test(actual.hostname) && !sources.includes(actual.href)) sources.splice(attempt+1,0,actual.href);
      } catch (_) { /* The exact displayed file remains available as the final fallback. */ }
    }
  }
  if (!result?.ok && /HTTP Error 403|Forbidden/i.test(result?.error || '')) {
    result={...result,error:RipoI18n.text("browser.34c087781244")};
  }
  if (result?.ok) {
    try {
      const libraryId=result.libraryId ?? message.libraryId;
      const recent=await rememberFolder(libraryId, result.relative ?? message.folder ?? '');
      const stored=await chrome.storage.local.get(SNAPSHOT_KEY);
      const snapshot=stored[SNAPSHOT_KEY];
      if (snapshot?.library?.id===libraryId) await chrome.storage.local.set({[SNAPSHOT_KEY]: {...snapshot,recent_folders:recent}});
    } catch (_) { /* Saving the image already succeeded. */ }
  }
  return result;
}

chrome.runtime.onMessage.addListener((message, sender, reply) => {
  if (sender.id !== chrome.runtime.id || !['status', 'save', 'watch-status', 'bili-download', 'xhs-download'].includes(message?.action)) return false;
  if (message.action === 'watch-status') {reply({ok:true});return false;}
  const job = message.action === 'status' ? folderStatus() : message.action==='bili-download' ? saveBilibili(message) : message.action==='xhs-download' ? saveXiaohongshu(message,sender) : save(message,sender);
  job.then(reply).catch(error => reply({ok: false, error: error.message}));
  return true;
});

chrome.runtime.onInstalled.addListener(() => {
  chrome.contextMenus.removeAll(() => chrome.contextMenus.create({
    id: 'foldera-save', title: RipoI18n.text("browser.9a2ecda77a3a"), contexts: ['image']
  }));
});
chrome.contextMenus.onClicked.addListener(async (info, tab) => {
  if (info.menuItemId !== 'foldera-save' || !tab?.id) return;
  let response, retry;
  try {
    const status = await native({action: 'status'});
    if (!status.ok || !status.library) throw Error(status.error || RipoI18n.text("browser.7e1a8bdff251"));
    retry={image:{src:info.srcUrl,pageUrl:info.pageUrl,title:tab.title},libraryId:status.library.id,folder:status.current_folder || '',destination:status.library.name+' / '+(status.current_folder || RipoI18n.text("browser.42ee2863b6d7"))};
    response=await save(retry,{tab,frameId:info.frameId || 0});
  } catch (error) { response = {ok: false, error: error.message}; }
  chrome.tabs.sendMessage(tab.id, {action: 'result', result: response, retry:response?.ok?undefined:retry}, {frameId: info.frameId || 0}, () => void chrome.runtime.lastError);
});
