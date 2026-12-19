'use strict';
RipoI18n.apply(document);
const revision = new URL(location.href).searchParams.get('revision');
chrome.management.getSelf(self => {
  if (self.installType !== 'development' || !/^[a-f0-9]{32}$/.test(revision || '')) {
    document.getElementById('status').textContent = RipoI18n.text("browser.dev.use_script");
    return;
  }
  chrome.runtime.sendNativeMessage('com.foldera.collector',
    {action: 'development-bootstrap', revision}, result => {
      const error = chrome.runtime.lastError;
      if (error || !result?.ok) {
        document.getElementById('status').textContent = error?.message || result?.error || RipoI18n.text("browser.dev.unavailable");
        return;
      }
      document.getElementById('status').textContent = RipoI18n.text("browser.dev.reloading");
      chrome.runtime.reload();
    });
});
