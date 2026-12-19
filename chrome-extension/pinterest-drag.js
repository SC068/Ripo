(() => {
  'use strict';
  // Register before Pinterest's window listeners, then connect the collector when it loads.
  let handlers;
  for (const type of ['dragstart', 'dragenter', 'dragover', 'dragleave', 'drop', 'dragend', 'pointerdown']) {
    window.addEventListener(type, event => handlers?.[type]?.(event), true);
  }
  globalThis.folderaPinterestDrag = collector => { handlers = collector; };
})();
