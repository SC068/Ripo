(() => {
  'use strict';
  function link(value) {
    if (typeof value !== 'string' || value.length > 16384) return '';
    let url;try {url=new URL(value);} catch (_) {return '';}
    if (!['https:','http:'].includes(url.protocol) || url.username || url.password || (url.port && url.port !== '443')) return '';
    const host=url.hostname.toLowerCase();
    if (['b23.tv','bili2233.cn'].includes(host)) {url.protocol='https:';return url.pathname.length>1 ? url.href : '';}
    if (host==='space.bilibili.com') {const m=url.pathname.match(/^\/([1-9]\d*)\/lists\/([1-9]\d*)\/?$/);if(!m)return '';return 'https://www.bilibili.com/lists/'+m[1]+'?sid='+m[2]+'&type='+(url.searchParams.get('type')==='series'?'series':'season');}
    if (!['www.bilibili.com','m.bilibili.com','bilibili.com'].includes(host)) return '';
    const video=url.pathname.match(/^\/video\/(BV[0-9A-Za-z]{10}|av[1-9]\d{0,15})(?:\/|$)/i);
    if(video) {const p=url.searchParams.get('p');if(p!==null&&!/^[1-9]\d{0,5}$/.test(p))return '';if(p!==null&&Number(p)>100000)return '';return 'https://www.bilibili.com/video/'+video[1]+(p===null?'':'?p='+Number(p));}
    const list=url.pathname.match(/^\/(lists\/[1-9]\d*|medialist\/play\/[1-9]\d*)\/?$/);
    if(!list)return '';const legacy=list[1].startsWith('medialist/');const id=url.searchParams.get(legacy?'business_id':'sid');const business=url.searchParams.get('business');if(!/^[1-9]\d*$/.test(id || '')||(legacy&&!['space_collection','space_series'].includes(business)))return '';
    return 'https://www.bilibili.com/'+list[1]+'?'+(legacy?'business_id=':'sid=')+id+(legacy?'&business='+business:'&type='+(url.searchParams.get('type')==='series'?'series':'season'));
  }
  globalThis.folderaBilibiliLink=link;
  if(typeof module!=='undefined')module.exports=link;
})();
