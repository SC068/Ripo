const assert=require('node:assert/strict');
const fs=require('node:fs');const vm=require('node:vm');const path=require('node:path');const {test}=require('node:test');
const source=fs.readFileSync(path.join(__dirname,'../chrome-extension/i18n.js'),'utf8');
const context=vm.createContext({navigator:{language:'ru-RU'},console});vm.runInContext(source,context);const i18n=context.RipoI18n;
test('browser supports all nine displays and locale aliases',()=>{
 assert.equal(i18n.locale(),'ru');assert.equal(i18n.supportedLocales.length,9);
 assert.equal(i18n.use('zh-TW'),'zh-Hant');assert.equal(i18n.use('ja-JP'),'ja');assert.equal(i18n.use('xx'),'en');
 for(const code of i18n.supportedLocales){i18n.use(code);assert.ok(i18n.text('browser.popup.title').includes('Ripo'));assert.ok(!i18n.text('browser.popup.retry').startsWith('['));}
});
test('parameters remain data and do not recursively replace each other',()=>{
 i18n.use('en');assert.ok(i18n.text('browser.saved','%2','folder').includes('%2'));
 assert.ok(i18n.text('browser.saved','library','folder').includes('folder'));
});
test('translated HTML controls follow active locale',()=>{
 i18n.use('de');const node={getAttribute:()=> 'browser.popup.retry'};const root={documentElement:{},querySelectorAll:()=>[node]};i18n.apply(root);
 assert.equal(root.documentElement.lang,'de');assert.equal(node.textContent,i18n.text('browser.popup.retry'));
});
