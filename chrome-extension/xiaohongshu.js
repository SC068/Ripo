(() => {
  'use strict';
  const NOTE = /^\/(?:explore|discovery\/item|user\/profile\/[0-9a-f]{24})\/([0-9a-f]{24})\/?$/i;
  function link(value) {
    try {
      const url = new URL(String(value));
      if (!['https:', 'http:'].includes(url.protocol) || url.username || url.password || (url.port && url.port !== '443')) return '';
      if (url.hostname === 'xhslink.com' && /^\/(?:(?:a|o)\/)?[a-z0-9]+\/?$/i.test(url.pathname)) {
        url.protocol = 'https:';url.hash = '';return url.href;
      }
      if (!['xiaohongshu.com', 'www.xiaohongshu.com'].includes(url.hostname) || !NOTE.test(url.pathname)) return '';
      const result = new URL('https://www.xiaohongshu.com/explore/' + NOTE.exec(url.pathname)[1].toLowerCase());
      for (const key of ['xsec_token', 'xsec_source']) if (url.searchParams.has(key)) result.searchParams.set(key, url.searchParams.get(key));
      return result.href;
    } catch (_) { return ''; }
  }
  function id(value) { try { return NOTE.exec(new URL(value).pathname)?.[1]?.toLowerCase() || ''; } catch (_) { return ''; } }
  function mediaUrl(value) {
    try {
      const url = new URL(String(value).startsWith('//') ? 'https:' + value : String(value));
      if (url.protocol === 'http:') url.protocol = 'https:';
      if (url.protocol !== 'https:' || url.username || url.password || (url.port && url.port !== '443')) return '';
      if (!['xhscdn.com', 'xiaohongshu.com'].some(host => url.hostname === host || url.hostname.endsWith('.' + host))) return '';
      url.hash = '';return url.href;
    } catch (_) { return ''; }
  }
  // Parse the site's data serializer, including collection literals, without evaluating page code.
  function parseState(script) {
    const marker = /(?:window\.)?__INITIAL_STATE__\s*=\s*/.exec(script);
    if (!marker || script.length > 8 * 1024 * 1024) return null;
    let at = marker.index + marker[0].length;
    const space = () => { while (/\s/.test(script[at] || '') && at < script.length) at++; };
    const take = token => { space();if (!script.startsWith(token, at)) throw Error('Invalid state data');at += token.length; };
    function string() {
      space();const start = at;take('"');let escaped = false;
      while (at < script.length) {
        const c = script[at++];
        if (escaped) escaped = false;
        else if (c === '\\') escaped = true;
        else if (c === '"') return JSON.parse(script.slice(start, at));
      }
      throw Error('Unterminated state string');
    }
    function value(depth) {
      if (depth > 128) throw Error('State nesting limit');
      space();const c = script[at];
      if (c === '"') return string();
      if (c === '{') {
        at++;const object = Object.create(null);space();
        if (script[at] === '}') {at++;return object;}
        while (at < script.length) {
          const key = string();take(':');object[key] = value(depth + 1);space();
          if (script[at] === '}') {at++;return object;}
          take(',');
        }
      } else if (c === '[') {
        at++;const array = [];space();
        if (script[at] === ']') {at++;return array;}
        while (at < script.length) {
          array.push(value(depth + 1));space();
          if (script[at] === ']') {at++;return array;}
          take(',');
        }
      } else {
        const literal = /^(true|false|null|undefined)\b/.exec(script.slice(at));
        if (literal) {at += literal[0].length;return literal[1] === 'true' ? true : literal[1] === 'false' ? false : null;}
        const collection = /^new\s+(Map|Set)\s*\(/.exec(script.slice(at));
        if (collection) {
          at += collection[0].length;const entries = value(depth + 1);take(')');
          if (!Array.isArray(entries)) throw Error('Invalid collection data');
          if (collection[1] === 'Set') return new Set(entries);
          if (!entries.every(entry => Array.isArray(entry) && entry.length === 2)) throw Error('Invalid map entry');
          return new Map(entries);
        }
        const number = /^-?(?:0|[1-9]\d*)(?:\.\d+)?(?:[eE][+-]?\d+)?/.exec(script.slice(at));
        if (number) {at += number[0].length;const result = Number(number[0]);if (Number.isFinite(result)) return result;}
      }
      throw Error('Unsupported state expression');
    }
    try {space();if (script[at] !== '{') return null;return value(0);} catch (_) {return null;}
  }
  function resolveState(state, source) {
    const noteId = id(source), map = state?.note?.noteDetailMap;
    if (!noteId || !map || typeof map !== 'object') return null;
    const entry = map[noteId] || Object.values(map).find(item => String(item?.note?.noteId || item?.note?.id || "").toLowerCase() === noteId);
    const note = entry?.note;
    if (!note || (note.noteId && String(note.noteId).toLowerCase() !== noteId)) return null;
    const title = String(note.title || note.desc || noteId).slice(0, 2000);
    let candidates = [], type, audioUrls, coverUrl;
    if (note.type === 'video') {
      type = 'video';
      const first = note.imageList?.[0], info = Array.isArray(first?.infoList) ? first.infoList : [];
      coverUrl = [info.find(item => item.imageScene === 'WB_DFT')?.url, first?.urlDefault,
        ...info.map(item => item.url), first?.urlPre, note.video?.coverUrl, note.video?.image?.url].map(mediaUrl).find(Boolean);
      // Some hydrated notes expose only CDN file IDs for their published cover.
      if (!coverUrl) {
        const file = note.video?.image?.thumbnailFileid || note.video?.image?.firstFrameFileid;
        if (typeof file === 'string' && /^frame\/[a-z0-9_./-]+\.(?:webp|jpe?g|png)$/i.test(file) && !file.includes('..'))
          coverUrl = mediaUrl('https://sns-img-bd.xhscdn.com/' + file);
      }
      let media = note.video?.media || {};
      if (typeof note.video?.mediaV2 === 'string' && note.video.mediaV2.length <= 2 * 1024 * 1024) {
        try {const data = JSON.parse(note.video.mediaV2);if (data?.stream) media = data;} catch (_) { /* Older notes still expose media. */ }
      }
      const urlsFor = stream => [...new Set([stream?.masterUrl, stream?.master_url,
        ...(Array.isArray(stream?.backupUrls) ? stream.backupUrls : []),
        ...(Array.isArray(stream?.backup_urls) ? stream.backup_urls : [])].map(mediaUrl)
        .filter(url => url && !/\.m3u8(?:[?#]|$)/i.test(url)))];
      const numeric = (stream, camel, snake) => Number(stream[camel] ?? stream[snake]) || 0;
      const audio = Object.values(media.audioStream || media.audio_stream || {}).filter(Array.isArray).flat()
        .map(stream => ({stream, urls: urlsFor(stream)})).filter(item => item.urls.length);
      audio.sort((a, b) => numeric(b.stream, 'audioBitrate', 'audio_bitrate') - numeric(a.stream, 'audioBitrate', 'audio_bitrate'));
      const list = Object.values(media.stream || {}).filter(Array.isArray).flat().map(stream => {
        const urls = urlsFor(stream);
        const separate = /^(?:fmp4|m4s)$/i.test(stream.format || '') || urls.some(url => /\.m4s(?:[?#]|$)/i.test(url));
        return {stream, urls, separate};
      }).filter(item => item.urls.length && (!item.separate || audio.length));
      list.sort((a, b) => (Number(b.stream.width) * Number(b.stream.height) || 0) - (Number(a.stream.width) * Number(a.stream.height) || 0) ||
        numeric(b.stream, 'avgBitrate', 'avg_bitrate') - numeric(a.stream, 'avgBitrate', 'avg_bitrate'));
      if (list.length) {
        const selected = list[0];
        candidates = list.filter(item => item.separate === selected.separate).flatMap(item => item.urls);
        if (selected.separate) audioUrls = audio[0].urls.slice(0, 6);
      } else candidates.push(note.video?.url, note.video?.playUrl);
    } else if (note.type === 'normal') {
      type = 'image';
      const first = note.imageList?.[0];
      if (!first) return null;
      // Only the first item's alternatives are allowed. Never substitute another slide.
      const info = Array.isArray(first.infoList) ? first.infoList : [];
      candidates = [info.find(item => item.imageScene === 'WB_DFT')?.url, first.urlDefault,
        ...info.map(item => item.url), first.urlPre];
    } else return null;
    candidates = [...new Set(candidates.map(mediaUrl).filter(url => url && !/\.m3u8(?:[?#]|$)/i.test(url)))].slice(0, 6);
    return candidates.length ? {type, title, source: link(source), noteId, urls: candidates, ...(audioUrls ? {audioUrls} : {}), ...(coverUrl ? {coverUrl} : {})} : null;
  }
  function resolveHtml(html, source) {
    if (typeof html !== 'string' || html.length > 8 * 1024 * 1024) return null;
    for (const match of html.matchAll(/<script\b[^>]*>([\s\S]*?)<\/script\s*>/gi)) {
      const state = parseState(match[1]);
      const result = state && resolveState(state, source);
      if (result) return result;
    }
    return null;
  }
  function resolveDocument(document, source) {
    for (const script of document.querySelectorAll('script')) {
      const state = parseState(script.textContent || '');
      const result = state && resolveState(state, source);
      if (result) return result;
    }
    return null;
  }
  async function resolve(source, fetchDocument, current) {
    const normalized = link(source);
    if (!normalized) throw Error(RipoI18n.text('xhs.invalid'));
    if (current && current.source && id(current.source) === id(normalized)) {
      // Revalidate the page's descriptor at the background boundary.
      if (['image', 'video'].includes(current.type) && Array.isArray(current.urls)) {
        const urls = [...new Set(current.urls.map(mediaUrl).filter(Boolean))].slice(0, 6);
        let audioUrls;
        if (current.audioUrls !== undefined) {
          if (current.type !== 'video' || !Array.isArray(current.audioUrls)) return resolve(source, fetchDocument);
          audioUrls = [...new Set(current.audioUrls.map(mediaUrl).filter(Boolean))].slice(0, 6);
          if (!audioUrls.length) return resolve(source, fetchDocument);
        }
        const coverUrl = current.type === 'video' ? mediaUrl(current.coverUrl || '') : '';
        if (urls.length) {const result = {...current, source: normalized, noteId: id(normalized), urls, ...(audioUrls ? {audioUrls} : {})};
          delete result.coverUrl;if (coverUrl) result.coverUrl = coverUrl;return result;}
      }
    }
    const response = await fetchDocument(normalized);
    const final = link(response.url || normalized);
    if (!final || !id(final) || (id(normalized) && id(final) !== id(normalized))) throw Error(RipoI18n.text('xhs.unavailable'));
    const result = resolveHtml(response.html, final);
    if (!result) throw Error(RipoI18n.text('xhs.unavailable'));
    return result;
  }
  globalThis.folderaXhs = {link, id, mediaUrl, parseState, resolveState, resolveHtml, resolveDocument, resolve};
})();
