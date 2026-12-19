'use strict';
RipoI18n.apply(document);
function refresh() {
  const box = document.getElementById('status');box.textContent = RipoI18n.text("browser.fec9cb03a634");
  chrome.runtime.sendMessage({action: 'status'}, result => {
    RipoI18n.use(result?.language);RipoI18n.apply(document);
    const error = chrome.runtime.lastError;
    box.textContent = error ? RipoI18n.text("browser.1601f4f0137b") : !result?.ok ? result?.error || RipoI18n.text("browser.0765c4e23a9d") :
      result.library ? RipoI18n.text("browser.connected",result.library.name,result.current_folder || RipoI18n.text("browser.1adaedbee21c")) : RipoI18n.text("browser.b05b24f39579");
    box.style.whiteSpace = 'pre-line';
  });
}
document.getElementById('retry').onclick = refresh;
refresh();
