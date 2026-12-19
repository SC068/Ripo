(() => {
  'use strict';
  // This script has no extension APIs. It exposes only the requested note's public media metadata.
  const unwrap = value => value?.__v_isRef ? value.value : value;
  function requestedNote(module, id) {
    const map=unwrap(unwrap(module)?.noteDetailMap);
    if (!map || typeof map !== 'object') return null;
    for (const [key,entry] of Object.entries(map)) {
      const note=unwrap(unwrap(entry)?.note);
      if (!note || String(note.noteId || note.id || key).toLowerCase()!==id) continue;
      const data={noteId:id,type:note.type,title:note.title,desc:note.desc,imageList:note.imageList,video:note.video};
      try {const json=JSON.stringify(data);return json.length<=2*1024*1024 ? JSON.parse(json) : null;} catch (_) {return null;}
    }
    return null;
  }
  window.addEventListener('message',event => {
    if (event.source!==window || event.data?.type!=='ripo-xhs-note-request' ||
        !/^[0-9a-f]{24}$/.test(event.data.noteId) || typeof event.data.nonce!=='string' || event.data.nonce.length>100) return;
    const id=event.data.noteId;
    let note=requestedNote(window.__INITIAL_STATE__?.note,id);
    if (!note) {
      for (const root of document.querySelectorAll('#app,#__nuxt,[data-v-app]')) {
        const context=root.__vue_app__?._context || root.__vueParentComponent?.appContext;
        const candidates=[context?.config?.globalProperties?.$pinia];
        if(context?.provides)for(const key of Reflect.ownKeys(context.provides))candidates.push(context.provides[key]);
        for(const pinia of candidates) {
          if(!pinia || !pinia.state || !pinia._s)continue;
          note=requestedNote(unwrap(pinia.state)?.note,id);
          if(!note && typeof pinia._s.values==='function')for(const store of pinia._s.values()) {note=requestedNote(store,id);if(note)break;}
          if(note)break;
        }
        if(note)break;
      }
    }
    window.postMessage({type:'ripo-xhs-note-response',nonce:event.data.nonce,noteId:id,note},location.origin);
  });
})();
