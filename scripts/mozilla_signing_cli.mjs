// Keep the signing tool unchanged; tolerate clock skew in short-lived API tokens.
import {createHmac,randomUUID} from 'node:crypto';
import {pathToFileURL} from 'node:url';
import {resolve} from 'node:path';
const root=resolve(import.meta.dirname,'..');
const {JwtApiAuth}=await import(pathToFileURL(resolve(root,'build/firefox-signing-tools/node_modules/web-ext/lib/util/submit-addon.js')));
JwtApiAuth.prototype.signJWT=async function() {
  const now=Math.floor(Date.now()/1000);
  const header=Buffer.from(JSON.stringify({typ:'JWT',alg:'HS256'})).toString('base64url');
  const body=Buffer.from(JSON.stringify({iss:process.env.WEB_EXT_API_KEY,jti:randomUUID(),iat:now-60,exp:now+120})).toString('base64url');
  const data=header+'.'+body;
  return data+'.'+createHmac('sha256',process.env.WEB_EXT_API_SECRET).update(data).digest('base64url');
};
await import(pathToFileURL(resolve(root,'build/firefox-signing-tools/node_modules/web-ext/bin/web-ext.js')));
