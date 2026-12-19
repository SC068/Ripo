const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const {test} = require('node:test');
const source = fs.readFileSync(path.join(__dirname, '../chrome-extension/dev-reload.js'), 'utf8');

function start(installType) {
  let receive, disconnect, reloads = 0;
  const sent = [], reconnects = [];
  const chrome = {
    management: {getSelf(callback) {callback({installType});}},
    runtime: {
      reload() {reloads++;},
      connectNative(host) {
        assert.equal(host, 'com.foldera.collector');
        return {onMessage: {addListener(fn) {receive = fn;}},
          onDisconnect: {addListener(fn) {disconnect = fn;}}, postMessage(message) {sent.push(message);}};
      }
    }
  };
  vm.runInNewContext(source, {chrome, FOLDERA_DEV_REVISION: 'current', setTimeout(fn) {reconnects.push(fn);}});
  return {sent, reconnects, receive: message => receive(message), disconnect: () => disconnect(), reloads: () => reloads};
}

test('development connection reports loaded revision and reloads on local request', () => {
  const worker = start('development');
  assert.equal(worker.sent[0].revision, 'current');
  worker.receive({action: 'development-ready'});
  assert.equal(worker.reloads(), 0);
  worker.receive({action: 'development-reload'});
  assert.equal(worker.reloads(), 1);
  worker.disconnect();
  assert.equal(worker.reconnects.length, 1);
});

test('store installed copies never start the development watcher', () => {
  assert.equal(start('normal').sent.length, 0);
});
