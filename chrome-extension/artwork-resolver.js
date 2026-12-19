'use strict';
(() => {
  const http = value => {
    try { const url=new URL(value);return /^https?:$/.test(url.protocol) ? url : null; }
    catch (_) { return null; }
  };
  const domain = (host, site) => host===site || host.endsWith('.'+site);

  // CDN transformations refer to the same file, never a different work from the page.
  function originalImage(value) {
    const url=http(value);
    if (!url) return '';
    const host=url.hostname;
    if (domain(host,'pinimg.com') && /^\/(?:\d+x(?:\d+)?(?:_[^/]+)?|originals)\//.test(url.pathname)) {
      url.pathname=url.pathname.replace(/^\/[^/]+\//,'/originals/');
      url.search='';
    } else if (domain(host,'artstation.com') && /\/images\/(?:images|artworks)\//.test(url.pathname)) {
      // ArtStation does not expose /original/ for every asset. Keep published full-size URLs.
      if (!/\/(?:large|4k|original)\//.test(url.pathname)) return '';
    } else if (domain(host,'hbimg.cn') || domain(host,'hbimg.huaban.com')) {
      url.pathname=url.pathname.replace(/_(?:fw|sq)\d+[^/]*$/,'');
      url.search='';
    } else if (domain(host,'behance.net') && /\/project_modules\//.test(url.pathname)) {
      url.pathname=url.pathname.replace(/(\/project_modules\/)[^/]+\//,'$1source/');
    } else if (domain(host,'cdn.dribbble.com')) {
      for (const key of ['resize','crop','fit','w','h','width','height','quality','q','format','dpr']) url.searchParams.delete(key);
      url.pathname=url.pathname.replace(/_(?:teaser|1x|2x)(?=\.[^.]+$)/,'');
    } else return '';
    return url.href;
  }
  globalThis.folderaOriginalImage=originalImage;

  const decode = value => value.replace(/&(?:amp|quot|apos|lt|gt|#\d+|#x[0-9a-f]+);/gi, entity => {
    const named={'&amp;':'&','&quot;':'"','&apos;':"'",'&lt;':'<','&gt;':'>'};
    if (named[entity.toLowerCase()]) return named[entity.toLowerCase()];
    const number=entity.slice(2,-1);
    const code=number[0].toLowerCase()==='x' ? parseInt(number.slice(1),16) : Number(number);
    return code>0 && code<=0x10ffff ? String.fromCodePoint(code) : '';
  });
  function pageData(html) {
    const meta=new Map(), data=[];
    for (const tag of html.match(/<meta\b[^>]*>/gi) || []) {
      const attrs={};
      for (const match of tag.matchAll(/([\w:-]+)\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s>]+))/g)) {
        attrs[match[1].toLowerCase()]=decode(match[2] ?? match[3] ?? match[4]);
      }
      const key=(attrs.property || attrs.name || '').toLowerCase();
      if (!meta.has(key) && attrs.content) meta.set(key,attrs.content);
    }
    for (const match of html.matchAll(/<script\b[^>]*\btype\s*=\s*["']application\/(?:ld\+)?json["'][^>]*>([\s\S]*?)<\/script>/gi)) {
      try { data.push(JSON.parse(match[1])); } catch (_) {}
    }
    return {meta,data};
  }
  function findObject(data, predicate) {
    const queue=[data];let visited=0;
    while (queue.length && visited++<50000) {
      const item=queue.pop();
      if (!item || typeof item!=='object') continue;
      if (predicate(item)) return item;
      queue.push(...Object.values(item).filter(value => value && typeof value==='object'));
    }
    return null;
  }
  async function json(url,documentJson) {
    try {
      const response=await fetch(url,{credentials:'include',signal:AbortSignal.timeout(15000)});
      if (!response.ok) throw Error(RipoI18n.text("browser.18cf4e09209e"));
      return await response.json();
    } catch (error) {
      if (!documentJson) throw error;
      return documentJson(url);
    }
  }
  const imageKey = value => {
    const url=http(value);
    return url ? url.pathname.replace(/\/(?:small|medium|large|4k|original)\//,'/').replace(/\.[^.\/]+$/,'') : '';
  };
  function artstationAsset(project,hint) {
    const assets=(project?.assets || []).filter(asset => asset.asset_type==='image' || asset.asset_type==='image_asset');
    if (!assets.length) return null;
    const key=imageKey(hint);
    if (hint && !key) return null;
    const asset=key ? assets.find(asset => imageKey(asset.image_url)===key || imageKey(asset.original_image_url)===key) : assets[0];
    if (!asset) return null; // Never substitute the project's first image for another dragged asset.
    const candidates=[asset.original_image_url,asset.image_url_4k,asset.image_url].filter(value => {
      const url=http(value);
      return url && domain(url.hostname,'artstation.com') && /\/(?:large|4k|original)\//.test(url.pathname);
    });
    const unique=[...new Set(candidates)];
    return unique.length ? {src:unique[0],candidates:unique} : null;
  }

  globalThis.folderaResolveArtwork=async (link,hint='',documentJson) => {
    if (!globalThis.folderaDesignLink?.(link)) throw Error(RipoI18n.text("browser.1ad6dbc5052b"));
    const url=new URL(link), host=url.hostname;
    const original=originalImage(hint);
    const id=url.pathname.split('/').filter(Boolean)[1];
    const pinterest=host.includes('pinterest.');
    const huaban=domain(host,'huaban.com');
    const artstation=domain(host,'artstation.com');
    // A known CDN file identifies the exact dragged picture, including multi-image works.
    if (original && !artstation) return {src:original};
    try {
      if (artstation) {
        const project=await json(`https://www.artstation.com/projects/${encodeURIComponent(id)}.json`,documentJson);
        const asset=artstationAsset(project,hint);
        if (asset) return {...asset,title:project.title};
      } else if (pinterest) {
        const endpoint=new URL('/resource/PinResource/get/',url.origin);
        endpoint.searchParams.set('source_url',url.pathname);
        endpoint.searchParams.set('data',JSON.stringify({options:{id,field_set_key:'detailed'},context:{}}));
        const pin=(await json(endpoint.href))?.resource_response?.data;
        const src=pin?.images?.orig?.url || pin?.images?.originals?.url;
        if (src) return {src,title:pin.title || pin.grid_title};
      } else if (huaban) {
        const result=await json(`https://huaban.com/pins/${encodeURIComponent(id)}/?format=json`);
        const pin=result.pin || result;
        if (pin.file?.key) return {src:`https://hbimg.huaban.com/${pin.file.key}`,title:pin.raw_text};
      }
    } catch (_) { /* Some sites block their JSON endpoint; the same original or page data can still be used. */ }
    if (original) return {src:original};

    const response=await fetch(link,{credentials:'include',signal:AbortSignal.timeout(30000)});
    if (!response.ok) throw Error(RipoI18n.text("browser.original_failed",response.status));
    const {meta,data}=pageData(await response.text());
    const title=meta.get('og:title') || meta.get('twitter:title');
    // Scope structured data to this pin; pages also contain unrelated recommended pins.
    if (pinterest) {
      const pin=findObject(data,item => String(item.id)===id && !!item.images);
      const src=pin?.images?.orig?.url || pin?.images?.originals?.url;
      if (src) return {src,title};
    } else if (huaban) {
      const pin=findObject(data,item => String(item.pin_id ?? item.id)===id && !!item.file?.key);
      if (pin) return {src:`https://hbimg.huaban.com/${pin.file.key}`,title};
    } else if (artstation) {
      const project=findObject(data,item => Array.isArray(item.assets) && (!item.hash_id || item.hash_id===id));
      const asset=artstationAsset(project,hint);
      if (asset) return {...asset,title};
    }
    const cover=meta.get('og:image:secure_url') || meta.get('og:image') || meta.get('twitter:image') || meta.get('twitter:image:src');
    const src=cover && originalImage(new URL(cover,response.url || link).href);
    if (src && (!artstation || !hint || imageKey(src)===imageKey(hint))) return {src,title};
    throw Error(RipoI18n.text("browser.156bc4f810f4"));
  };
})();
