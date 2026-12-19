'use strict';
// Only artwork links are resolved as images; ordinary navigation links stay untouched.
globalThis.folderaDesignLink = value => {
  try {
    const url = new URL(value);
    if (!['https:', 'http:'].includes(url.protocol)) return '';
    const host = url.hostname.toLowerCase();
    const site = domain => host === domain || host.endsWith('.' + domain);
    const supported = (/^(?:[a-z0-9-]+\.)*pinterest\.(?:com|cn|co\.uk|jp|fr|de|ca|com\.au|es|it|co\.kr|com\.mx|com\.br)$/.test(host) && /^\/pin\/\d+\/?$/.test(url.pathname))
      || (site('artstation.com') && /^\/artwork\/[^/]+\/?$/.test(url.pathname))
      || (site('huaban.com') && /^\/pins\/\d+\/?$/.test(url.pathname))
      || (site('behance.net') && /^\/gallery\/\d+(?:\/|$)/.test(url.pathname))
      || (site('dribbble.com') && /^\/shots\/\d+/.test(url.pathname));
    return supported ? url.href : '';
  } catch (_) { return ''; }
};
