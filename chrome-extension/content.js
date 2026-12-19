(() => {
  'use strict';
  if (globalThis.__folderaCollector) return;
  globalThis.__folderaCollector = true;
  let host, shadow, panel, image, status, anchor, generation = 0, toastHost, toastTimer;
  const SNAPSHOT_KEY = 'folderTargetSnapshot';
  let cachedStatus = null, snapshotChanged = false;
  const connectionError = error => /Extension context invalidated/i.test(error?.message || String(error))
    ? RipoI18n.text("browser.19dbcf201742") : RipoI18n.text("browser.d52410972dba");
  const message = data => new Promise((resolve, reject) => {
    try { chrome.runtime.sendMessage(data, result => {
      const error = chrome.runtime.lastError;
      if (error) reject(Error(connectionError(error))); else resolve(result);
    }); } catch (error) { reject(Error(connectionError(error))); }
  });
  chrome.storage.onChanged.addListener((changes, area) => {
    if (area === 'local' && changes[SNAPSHOT_KEY]) {
      snapshotChanged = true;cachedStatus = changes[SNAPSHOT_KEY].newValue;RipoI18n.use(cachedStatus?.language);
    }
  });
  chrome.storage.local.get(SNAPSHOT_KEY).then(stored => {
    if (!snapshotChanged) cachedStatus = stored[SNAPSHOT_KEY] || null;RipoI18n.use(cachedStatus?.language);
  }).catch(() => {});
  // Start synchronization when the page loads. Dragging only reads the local snapshot.
  message({action:'watch-status'}).catch(() => {});
  function mount() {
    if (host?.isConnected) return;
    host = document.createElement('div');
    host.style.cssText = 'all:initial!important;position:fixed!important;width:300px!important;z-index:2147483647!important;display:block!important;';
    shadow = host.attachShadow({mode: 'closed'});
    shadow.innerHTML = `<style>
      :host{color-scheme:dark}*{box-sizing:border-box}section{font:13px/1.5 system-ui,"Microsoft YaHei",sans-serif;color:#e9ebef;background:#24272d;border:1px solid #454b57;border-radius:16px;box-shadow:0 18px 60px #0006;overflow:hidden;max-height:calc(100vh - 24px);display:flex;flex-direction:column}
      header{display:flex;align-items:center;justify-content:space-between;padding:16px 18px 10px;font-weight:650;font-size:15px;flex-shrink:0}header span{color:#a9c4ff}button{border:0;background:transparent;color:#adb5c5;cursor:pointer;font-size:19px}p{margin:0;padding:0 18px 12px;color:#a8afbd;font-size:12px;flex-shrink:0}.targets{max-height:370px;min-height:0;overflow:auto;padding:0 10px 10px}.target{padding:13px 12px;margin:5px 0;border:1px dashed #5a6477;border-radius:10px;overflow-wrap:anywhere;cursor:copy}.target strong{display:block;font-weight:550}.target small{color:#a8afbd}.target.over{background:#33435e;border:1px solid #9dbfff}.note{padding:8px 18px 16px;color:#b5caff;overflow-wrap:anywhere;flex-shrink:0}.error{color:#ffb4ad}
      .targets{color-scheme:dark;scrollbar-width:thin;scrollbar-color:#555d6a #24272d}.targets::-webkit-scrollbar{width:8px}.targets::-webkit-scrollbar-track{background:#24272d}.targets::-webkit-scrollbar-thumb{background:#555d6a;border:2px solid #24272d;border-radius:8px}.targets::-webkit-scrollbar-thumb:hover{background:#6a7484}.note:empty{display:none}
      .target{display:flex;align-items:center;gap:12px}.target strong{min-width:0;flex:1}.target.current{border:1px solid #739fff}.target .current-label{margin-left:auto;flex-shrink:0;color:#a8afbd;font-size:12px;font-weight:400}
      .folder-icon{display:flex;align-items:center;flex-shrink:0;width:18px;height:18px}.folder-icon svg{display:block;width:100%;height:100%}
      </style><section><header><span>▧ Ripo</span><button type="button" >×</button></header><div class="targets"></div><div class="note"></div></section>`;
    document.documentElement.append(host);
    panel = shadow.querySelector('section');
    shadow.querySelector('button').setAttribute('aria-label',RipoI18n.text('browser.3fd47edce45b'));
    shadow.querySelector('button').onclick = hide;
    panel.addEventListener('dragover', event => { event.preventDefault(); });
    position();
  }
  function position() {
    if (!host?.isConnected || !anchor) return;
    const margin = 12, width = Math.min(300, Math.max(0, innerWidth - margin * 2));
    host.style.setProperty('width', `${width}px`, 'important');
    const height = host.getBoundingClientRect().height;
    const right = anchor.x + 22;
    const x = right + width <= innerWidth - margin ? right : anchor.x - width - 22;
    const y = anchor.y - 72;
    host.style.setProperty('left', `${Math.max(margin, Math.min(x, innerWidth - width - margin))}px`, 'important');
    host.style.setProperty('top', `${Math.max(margin, Math.min(y, innerHeight - height - margin))}px`, 'important');
  }
  function hide() { host?.remove();image = null;status = null;generation++; }
  function note(text, error = false) {
    if (!host?.isConnected) return;
    const box = shadow.querySelector('.note');
    box.textContent = text;
    box.classList.toggle('error', error);
    position();
  }
  function toast(text, state = 'pending', retry) {
    clearTimeout(toastTimer);toastHost?.remove();
    toastHost = document.createElement('div');
    toastHost.style.cssText = 'all:initial!important;position:fixed!important;bottom:22px!important;left:50%!important;transform:translateX(-50%)!important;max-width:calc(100vw - 32px)!important;width:max-content!important;z-index:2147483647!important;display:block!important;pointer-events:auto!important;';
    const root = toastHost.attachShadow({mode: 'closed'});
    root.innerHTML = `<style>*{box-sizing:border-box}.toast{display:flex;align-items:center;gap:9px;max-width:480px;padding:10px 15px;border:1px solid #505866;border-radius:10px;background:#24272df2;box-shadow:0 4px 18px #0003;font:13px/1.5 system-ui,"Microsoft YaHei",sans-serif;color:#e9ebef;overflow-wrap:anywhere}.icon{color:#b5caff;flex-shrink:0}button{font:inherit;background:#33435e;color:#e9ebef;border:1px solid #66738b;border-radius:5px;padding:3px 8px;cursor:pointer}button:hover{background:#435675}button:focus-visible{outline:2px solid #b5caff}.success{color:#a5dcb3}.error{color:#ffb4ad}</style><div class="toast" role="status" aria-live="polite" aria-atomic="true"><span class="icon" aria-hidden="true"></span><span class="text"></span></div>`;
    const icon = root.querySelector('.icon');
    icon.textContent = state === 'success' ? '✓' : state === 'error' ? '!' : '⋯';
    if (state !== 'pending') icon.classList.add(state);
    root.querySelector('.text').textContent = text;
    document.documentElement.append(toastHost);
    const dismiss = document.createElement('button');dismiss.textContent='×';dismiss.setAttribute('aria-label',RipoI18n.text("browser.d301bc125833"));dismiss.onclick=()=>toastHost?.remove();root.querySelector('.toast').append(dismiss);
    if (state==='error' && retry) {const button=document.createElement('button');button.textContent=RipoI18n.text("browser.b8784c8dd563");button.onclick=retry;root.querySelector('.toast').append(button);}
    if (state === 'success') toastTimer = setTimeout(() => toastHost?.remove(), 3000);
  }
  function resultToast(result, retry, destination='', xhs=false) {
    toast(result?.ok ? (result.queued ? xhs ? RipoI18n.text('xhs.queued') : RipoI18n.text('browser.bili_queued') : RipoI18n.text("browser.saved",result.folder,result.name)) : (result?.error || RipoI18n.text("browser.37a615195930"))+(destination ? RipoI18n.text("browser.destination",destination) : ''),result?.ok?'success':'error',retry);
  }
  async function saveTarget(selected, libraryId, relative, destination) {
    toast(RipoI18n.text("browser.saving",destination));
    if(selected.noteUrl){const retry=()=>saveTarget(selected,libraryId,relative,destination);try {resultToast(await message({action:'xhs-download',libraryId,folder:relative,noteUrl:selected.noteUrl}),retry,destination,true);}catch(error){toast(error.message,'error',retry);}return;}
    if(selected.videoUrl){const retry=()=>saveTarget(selected,libraryId,relative,destination);try {resultToast(await message({action:'bili-download',libraryId,folder:relative,videoUrl:selected.videoUrl}),retry,destination);}catch(error){toast(error.message,'error',retry);}return;}
    const retry=()=>saveTarget(selected,libraryId,relative,destination);
    try {const data=selected.dataPromise ? await selected.dataPromise : selected.data;
      const result=await message({action:'save',libraryId,folder:relative,currentFolder:false,image:{src:selected.src,link:selected.link,title:selected.title,pageUrl:selected.pageUrl,data}});
      resultToast(result,retry,destination);
    } catch(error) {toast(error.message+RipoI18n.text("browser.18774990ac12")+destination,'error',retry);}
  }
  const targetFolders = new WeakMap();
  async function dropTarget(node) {
    node.classList.remove('over');
    if (!image || !status?.ok || !status?.library) return;
    const relative = targetFolders.get(node);
    const selected=image,libraryId=status.library.id,destination=status.library.name+' / '+(relative || RipoI18n.text("browser.42ee2863b6d7"));hide();
    await saveTarget(selected,libraryId,relative,destination);
  }
  function target(label, relative, currentFolder = false) {
    const node = document.createElement('div');
    node.className = currentFolder ? 'target current' : 'target';
    const icon = document.createElement('span');icon.className = 'folder-icon';
    const color = status?.folder_colors?.[relative];
    icon.style.color = /^#[0-9a-f]{6}$/i.test(color || '') ? color : '#a8afbd';
    icon.innerHTML = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M3 7a2 2 0 0 1 2-2h5l2 2h7a2 2 0 0 1 2 2v10a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2Z"/></svg>';
    node.append(icon);
    const title = document.createElement('strong');title.textContent = label;node.append(title);
    if (currentFolder) {
      const marker = document.createElement('span');marker.className = 'current-label';
      marker.textContent = RipoI18n.text("browser.8cfd6403f606");node.append(marker);
    }
    node.addEventListener('dragenter', event => { event.preventDefault(); node.classList.add('over'); });
    node.addEventListener('dragleave', event => { if (!node.contains(event.relatedTarget)) node.classList.remove('over'); });
    node.addEventListener('dragover', event => { event.preventDefault(); event.dataTransfer.dropEffect = 'copy'; });
    targetFolders.set(node, relative);
    node.addEventListener('drop', event => {
      event.preventDefault();event.stopPropagation();
      return dropTarget(node);
    });
    shadow.querySelector('.targets').append(node);
  }
  function start(selected, point) {
    if (!/^(https?:|blob:|data:image\/)/i.test(selected.src)) return false;
    anchor = point;status = cachedStatus;RipoI18n.use(status?.language);
    image = selected;
    if (/^(blob:|data:)/i.test(image.src)) {
      const src = image.src;
      image.dataPromise = (async () => {
        const response = await fetch(src);
        const blob = await response.blob();
        if (blob.size > 32 * 1024 * 1024) throw Error(RipoI18n.text("browser.d278f3d759b2"));
        return new Promise((resolve, reject) => { const reader = new FileReader();reader.onload = () => resolve(reader.result);reader.onerror = () => reject(Error(RipoI18n.text("browser.6e0025786a68")));reader.readAsDataURL(blob); });
      })();
      image.dataPromise.catch(() => {});
    }
    mount();
    shadow.querySelector('.targets').replaceChildren();
    if (!status?.ok || !status?.library) {note(status?.ok ? RipoI18n.text("browser.7e1a8bdff251") : RipoI18n.text("browser.b62049dc38ec"),true);return true;}
    const current = status.current_folder || '';
    target(status.library.name+' / '+(current || RipoI18n.text("browser.42ee2863b6d7")), current, true);
    const recent = status?.library && Array.isArray(status.recent_folders) ? status.recent_folders : [];
    for (const relative of [...new Set(recent)].filter(path => typeof path === 'string' && path !== current).slice(0, 10)) {
      target(status.library.name+' / '+(relative || RipoI18n.text("browser.42ee2863b6d7")), relative);
    }
    note('');
    return true;
  }
  // Note galleries and video players disable native dragging and cover their media with layers.
  // Arm the element actually pressed, before the gallery or player can cancel the browser gesture.
  let armedXhsMedia;
  function xhsMediaSurface(node) {
    if (!globalThis.folderaXhs?.id(globalThis.folderaXhs.link(location.href))) return null;
    if (node?.closest?.('a,button,input,textarea,select,[role="button"],[contenteditable],.swiper-button-prev,.swiper-button-next,.swiper-pagination,.arrow-controller,.slider-pagination-container,[role="slider"],[role="menu"],[role="menuitem"],xg-controls,xg-start,xg-setting,xg-panel,xg-replay,xg-error,.xgplayer-controls,.xgplayer-start,.xgplayer-setting,.xgplayer-toparea,.xgplayer-rightarea')) return null;
    const detail = node?.closest?.('#noteContainer,.note-detail');
    const media = node?.closest?.('.note-slider,.media-container');
    return detail && media && detail.contains(media) && (media.querySelector('img') || media.querySelector('video')) ? node : null;
  }
  function restoreXhsMedia() {
    if (!armedXhsMedia) return;
    const {node, draggable, styles} = armedXhsMedia;
    if (draggable === null) node.removeAttribute('draggable');else node.setAttribute('draggable', draggable);
    for (const [name, value, priority] of styles) {
      if (value) node.style.setProperty(name, value, priority);else node.style.removeProperty(name);
    }
    armedXhsMedia = null;
  }
  function armXhsMedia(event) {
    if (event.button !== 0 || (event.pointerType && event.pointerType !== 'mouse')) return;
    const node = xhsMediaSurface(event.composedPath()[0]);
    if (!node) return;
    if (armedXhsMedia?.node !== node) {
      restoreXhsMedia();
      const styles = ['-webkit-user-drag', 'user-select'].map(name => [name, node.style.getPropertyValue(name), node.style.getPropertyPriority(name)]);
      armedXhsMedia = {node, draggable: node.getAttribute('draggable'), styles};
      node.setAttribute('draggable', 'true');
      node.style.setProperty('-webkit-user-drag', 'element', 'important');
      node.style.setProperty('user-select', 'none', 'important');
    }
    event.stopImmediatePropagation();
  }
  document.addEventListener('pointerdown', armXhsMedia, true);
  document.addEventListener('mousedown', armXhsMedia, true);
  document.addEventListener('pointerup', restoreXhsMedia, true);
  document.addEventListener('mouseup', restoreXhsMedia, true);
  document.addEventListener('pointercancel', restoreXhsMedia, true);
  window.addEventListener('blur', restoreXhsMedia);
  function collectDrag(event) {
    const path = event.composedPath();
    const element = path.find(node => node instanceof HTMLImageElement);
    const linkNode = path.find(node => node?.matches?.('a[href]'));
    let uri = '';
    try { uri = (event.dataTransfer?.getData('text/uri-list') || '').split(/\r?\n/).find(line => line && !line.startsWith('#')) || event.dataTransfer?.getData('text/plain') || ''; } catch (_) {}
    const noteCard = path.find(node => node?.closest?.('section.note-item'))?.closest('section.note-item');
    const noteMedia = xhsMediaSurface(path[0]);
    const noteLink = globalThis.folderaXhs?.link(linkNode?.href) || globalThis.folderaXhs?.link(uri) ||
      Array.from(noteCard?.querySelectorAll('a[href]') || [], node => globalThis.folderaXhs?.link(node.href)).find(Boolean) ||
      ((noteMedia || element || path.some(node=>node?.tagName==='VIDEO')) ? globalThis.folderaXhs?.link(location.href) : '');
    if(noteLink){
      if (noteMedia) {
        event.dataTransfer?.setData('text/uri-list', noteLink);
        event.dataTransfer?.setData('text/plain', noteLink);
        if (event.dataTransfer) event.dataTransfer.effectAllowed = 'copy';
        event.stopImmediatePropagation();
      }
      return start({src:noteLink,noteUrl:noteLink,title:linkNode?.textContent?.trim()||document.title,pageUrl:noteLink},{x:event.clientX,y:event.clientY});
    }
    const bili=globalThis.folderaBilibiliLink?.(linkNode?.href || uri) || (path.some(node=>node?.tagName==='VIDEO'||node?.classList?.contains('bpx-player-container')) ? globalThis.folderaBilibiliLink?.(location.href) : '');
    if(bili)return start({src:bili,videoUrl:bili,title:linkNode?.textContent?.trim()||document.title,pageUrl:bili},{x:event.clientX,y:event.clientY});
    const link = globalThis.folderaDesignLink?.(linkNode?.href || uri) || '';
    // A dragged link often wraps its thumbnail rather than including the img in the event path.
    const thumbnail = element || (link ? linkNode?.querySelector?.('img') : null);
    const src = thumbnail?.currentSrc || thumbnail?.src;
    if (src) return start({src,link,title:thumbnail.alt || document.title,pageUrl:link || location.href}, {x:event.clientX,y:event.clientY});
    if (link) return start({src:link,link,title:linkNode?.textContent?.trim() || document.title,pageUrl:link}, {x:event.clientX,y:event.clientY});
    return false;
  }
  function endDrag() {hide();restoreXhsMedia();}
  if (globalThis.folderaPinterestDrag) {
    let collecting = false, hoveredTarget = null;
    const highlight = node => {
      if (hoveredTarget === node) return;
      hoveredTarget?.classList.remove('over');
      hoveredTarget = node;
      hoveredTarget?.classList.add('over');
    };
    const hit = event => image && host?.isConnected && event.composedPath().includes(host)
      ? shadow.elementFromPoint(event.clientX, event.clientY)?.closest('.target') || null
      : null;
    const track = event => {
      if (!collecting) return;
      // Window capture keeps Pinterest's upload search from seeing Ripo's native drag.
      // Route directly into our shadow root, since propagation stops before it.
      event.stopImmediatePropagation();
      const node = hit(event);
      highlight(node);
      if (node) {
        event.preventDefault();
        if (event.dataTransfer) event.dataTransfer.dropEffect = 'copy';
      }
    };
    const finish = () => {
      if (!collecting) return;
      collecting = false;
      highlight(null);
      endDrag();
    };
    globalThis.folderaPinterestDrag({
      dragstart(event) {
        finish();
        collecting = collectDrag(event);
        if (collecting) event.stopImmediatePropagation();
      },
      dragenter: track,
      dragover: track,
      dragleave(event) {
        if (!collecting) return;
        event.stopImmediatePropagation();
        if (event.composedPath().includes(host)) highlight(null);
      },
      drop(event) {
        if (!collecting) return;
        event.stopImmediatePropagation();
        event.preventDefault();
        const node = hit(event);
        highlight(null);
        if (node) void dropTarget(node);
      },
      dragend(event) {
        if (collecting) event.stopImmediatePropagation();
        finish();
      },
      pointerdown: finish
    });
  } else {
    document.addEventListener('dragstart', collectDrag, true);
    document.addEventListener('dragend', endDrag, true);
  }
  document.addEventListener('keydown', event => { if (event.key === 'Escape') {hide();restoreXhsMedia();} }, true);
  window.addEventListener('resize', position);
  async function downloadImage(src) {
    const url=new URL(src);
    if (!['https:','http:'].includes(url.protocol)) throw Error(RipoI18n.text("browser.026afc832e45"));
    // Fetch from the actual artwork document so browser session and Referer stay intact.
    const response=await fetch(url.href,{credentials:'include',signal:AbortSignal.timeout(25000)});
    if (!response.ok) return {ok:false,status:response.status};
    if (Number(response.headers.get('content-length'))>32*1024*1024) throw Error(RipoI18n.text("browser.d278f3d759b2"));
    if (/text\/html/i.test(response.headers.get('content-type') || '')) return {ok:false,status:403};
    const reader=response.body.getReader(),chunks=[];let size=0;
    try {
      while (true) {
        const {done,value}=await reader.read();if (done) break;
        size+=value.byteLength;if (size>32*1024*1024) throw Error(RipoI18n.text("browser.d278f3d759b2"));
        chunks.push(value);
      }
    } finally { await reader.cancel(); }
    const encoded=await new Promise((resolve,reject) => {
      const file=new FileReader();file.onload=() => resolve(file.result);file.onerror=() => reject(Error(RipoI18n.text("browser.ddc0de2f423d")));
      file.readAsDataURL(new Blob(chunks,{type:'application/octet-stream'}));
    });
    return {ok:true,data:encoded};
  }
  async function liveXhsNote(source) {
    const id=globalThis.folderaXhs.id(source);
    const staticNote=globalThis.folderaXhs.resolveDocument(document,source);
    if(staticNote)return staticNote;
    const loaded=await new Promise(resolve=>{
      const nonce=crypto.randomUUID();
      const receive=event=>{
        if(event.source!==window || event.data?.type!=='ripo-xhs-note-response' || event.data.nonce!==nonce || event.data.noteId!==id)return;
        clearTimeout(timer);window.removeEventListener('message',receive);resolve(event.data.note);
      };
      const timer=setTimeout(()=>{window.removeEventListener('message',receive);resolve(null);},1200);
      window.addEventListener('message',receive);
      window.postMessage({type:'ripo-xhs-note-request',nonce,noteId:id},location.origin);
    });
    if(loaded) {
      const resolved=globalThis.folderaXhs.resolveState({note:{noteDetailMap:{[id]:{note:loaded}}}},source);
      if(resolved)return resolved;
    }
    if(globalThis.folderaXhs.id(location.href)!==id)return null;
    const detail=document.querySelector('#noteContainer,.note-detail-mask .note-detail,.note-detail');
    if(!detail)return null;
    const video=detail.querySelector('video');
    const title=detail.querySelector('#detail-title,.title')?.textContent?.trim() || document.title;
    if(video) {
      const src=globalThis.folderaXhs.mediaUrl(video.currentSrc || video.src || video.querySelector('source')?.src);
      const coverUrl=globalThis.folderaXhs.mediaUrl(video.poster);
      return src ? {type:'video',title,source,noteId:id,urls:[src],...(coverUrl?{coverUrl}:{})} : null;
    }
    const first=detail.querySelector('.swiper-slide[data-swiper-slide-index="0"] img,.swiper-slide[data-index="0"] img') ||
      detail.querySelector('.note-slider .swiper-slide:not(.swiper-slide-duplicate) img');
    const src=globalThis.folderaXhs.mediaUrl(first?.currentSrc || first?.src);
    return src ? {type:'image',title,source,noteId:id,urls:[src]} : null;
  }
  chrome.runtime.onMessage.addListener((data,sender,reply) => {
    if (data.action==='xhs-note') {
      const source=globalThis.folderaXhs?.link(data.source);
      if (!source || globalThis.folderaXhs.id(source)!==globalThis.folderaXhs.id(location.href)) {reply({ok:false});return false;}
      liveXhsNote(source).then(note=>reply({ok:!!note,note})).catch(()=>reply({ok:false}));return true;
    }
    if (data.action==='xhs-document') {
      const source=globalThis.folderaXhs?.link(data.source);
      if(!source || new URL(source).hostname!=='www.xiaohongshu.com' ||
         !['xiaohongshu.com','www.xiaohongshu.com'].includes(location.hostname)) {reply({ok:false});return false;}
      fetch(source,{credentials:'include',signal:AbortSignal.timeout(25000)}).then(async response=>{
        if(!response.ok || Number(response.headers.get('content-length'))>8*1024*1024)return {ok:false};
        const html=await response.text();return html.length<=8*1024*1024?{ok:true,url:response.url,html}:{ok:false};
      }).then(reply).catch(()=>reply({ok:false}));return true;
    }
    if (data.action==='artwork-json') {
      const url=new URL(data.src);
      if (url.hostname!=='www.artstation.com' || url.protocol!=='https:' || !/^\/projects\/[a-z0-9]+\.json$/i.test(url.pathname)) return false;
      fetch(url.href,{credentials:'include',signal:AbortSignal.timeout(15000)})
        .then(async response => response.ok ? {ok:true,json:await response.json()} : {ok:false,status:response.status})
        .then(reply).catch(error => reply({ok:false,error:error.message}));
      return true;
    }
    if (data.action==='download-image') {
      downloadImage(data.src).then(reply).catch(error => reply({ok:false,error:error.message}));
      return true;
    }
    if (data.action !== 'result') return;
    const retry=data.retry ? ()=>saveTarget(data.retry.image,data.retry.libraryId,data.retry.folder,data.retry.destination) : undefined;
    resultToast(data.result,retry,data.retry?.destination);
  });
})();
