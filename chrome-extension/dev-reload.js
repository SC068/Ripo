'use strict';
// getSelf does not need the management permission. Store installations never watch.
if (chrome.management?.getSelf && chrome.runtime.connectNative) {
  chrome.management.getSelf(self => {
    if (self.installType !== 'development') return;
    let port;
    function connect() {
      port = chrome.runtime.connectNative('com.foldera.collector');
      port.onMessage.addListener(message => {
        if (message.action === 'development-reload') chrome.runtime.reload();
      });
      port.onDisconnect.addListener(() => {
        void chrome.runtime.lastError;
        setTimeout(connect, 1500);
      });
      port.postMessage({action: 'development-watch', revision: globalThis.FOLDERA_DEV_REVISION});
    }
    connect();
  });
}
