// Offline regression tests: selection and manifest integrity, no serial writes.
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const assert = require('node:assert/strict');
const docs = path.resolve(__dirname, '../docs');
const elements = new Map();
function element(id) {
  if (!elements.has(id)) elements.set(id, {
    textContent: '', lastChild: {textContent: ''}, disabled: false, dataset: {},
    classList: {toggle() {}, add() {}, remove() {}},
    setAttribute() {}, addEventListener() {}, style: {}, scrollIntoView() {}
  });
  return elements.get(id);
}
const cards = ['book32','sticky','lilygo','metalio'].map(id => Object.assign(element(id), {dataset: {profile: id}}));
// The optional apps' checkboxes (the eReader is always installed).
const appCards = [['todo',1],['klipper',2],['inkade',4],['music',8]].map(([app,bit]) => {
  const input = {checked: true, value: String(bit), disabled: false};
  return Object.assign(element('app-'+app), {dataset: {app}, querySelector: () => input, input});
});
const sandbox = {
  document: {querySelector: element, querySelectorAll: selector => selector.includes('data-app') ? appCards : cards},
  navigator: {serial: {}},
  window: {isSecureContext: true, location: {href: 'https://example.test/', search: ''}, history: {replaceState() {}}},
  URL, URLSearchParams, console, setTimeout, Uint8Array, Uint32Array, DataView, TextEncoder, crypto,
};
vm.createContext(sandbox);
vm.runInContext(fs.readFileSync(path.join(docs, 'installer.js'),'utf8'),sandbox);
const release = vm.runInContext('RELEASE_VERSION', sandbox);
// The Metalio's ESP32-S31 has its bootloader at 0x2000.
const expected = {book32: [release,0x510000,16], sticky: [release,0x810000,32], lilygo: [release,0x810000,16], metalio: [release,0x810000,16,0x2000]};
for (const [id,[version,fsOffset,flashMB,bootOffset=0]] of Object.entries(expected)) {
  vm.runInContext(`selectDevice('${id}')`, sandbox);
  const profile = vm.runInContext(`profiles.${id}`,sandbox);
  assert.equal(profile.version,version);
  assert.equal(element('#release-name').textContent,`InkDeck ${version}`);
  assert.equal(element('#flash-button').lastChild.textContent,` Flash InkDeck ${version}`);
  assert.equal(element('#flash-button').disabled,false);
  const manifest = JSON.parse(fs.readFileSync(path.join(docs,profile.manifest),'utf8'));
  assert.equal(manifest.version,version);
  const parts = manifest.builds[0].parts;
  assert.deepEqual(parts.map(p => p.offset),[bootOffset,0x8000,0xe000,0x10000,fsOffset]);
  for (let i=0; i<parts.length; i++) {
    const part=parts[i];
    const size=fs.statSync(path.join(docs,part.path)).size;
    assert(size>0);
    assert(part.offset+size <= (parts[i+1]?.offset ?? flashMB*1024*1024),part.path+' overlaps next partition');
  }
  // Every device is a stable release.
  assert.notEqual(profile.experimental, true);
  // Inkade and Music are unticked on a board without them.
  if (!profile.apps.includes('inkade')) assert.equal(appCards[2].input.checked, false);
  if (!profile.apps.includes('music')) assert.equal(appCards[3].input.checked, false);
  assert.equal(profile.apps.includes('music'), id==='metalio', 'only the Metalio has Music');
}
// The app record: magic, version 1, the ticked apps, and a CRC over 16 bytes.
for (const card of appCards) card.input.checked = true;
const book32Apps = vm.runInContext("selectedApps(profiles.book32)", sandbox);
assert.equal(book32Apps, 1 | 2, 'the Book32 has no Inkade');
assert.equal(vm.runInContext("selectedApps(profiles.lilygo)", sandbox), 1 | 2 | 4, 'the LILYGO has no Music');
assert.equal(vm.runInContext("selectedApps(profiles.metalio)", sandbox), 1 | 2 | 4 | 8, 'the Metalio has every app');
const record = vm.runInContext("appRecord(5)", sandbox);
assert.equal(Buffer.from(record.subarray(0,8)).toString(), 'INKAPPS1');
assert.equal(record[8], 1);
assert.equal(record[9], 5);
assert.equal(record.length, 4096);
assert(fs.readFileSync(path.join(docs,'index.html'),'utf8').includes('data-profile="lilygo"'));
// The unlisted test build: only with ?test=, only the Sticky, only its firmware file.
function installerAt(search) {
  for (const card of appCards) card.input.checked = false;
  const box = {...sandbox, window: {...sandbox.window, location: {href: 'https://example.test/' + search, search}}};
  vm.createContext(box);
  vm.runInContext(fs.readFileSync(path.join(docs, 'installer.js'),'utf8'), box);
  return box;
}
for (const search of ['', '?hardware=sticky', '?test=nope', '?test=constructor']) {
  assert.equal(vm.runInContext('profiles.sticky.version', installerAt(search)), release, search);
  assert.equal(appCards[2].input.checked, false);
}
const test = installerAt('?test=sticky-vcom');
assert.equal(vm.runInContext('selectedProfile', test), 'sticky');
assert.equal(appCards[2].input.checked, true, 'Inkade is ticked for the test');
for (const id of ['book32','lilygo','metalio']) assert.equal(vm.runInContext(`profiles.${id}.version`, test), release);
const testManifest = JSON.parse(fs.readFileSync(path.join(docs, vm.runInContext('profiles.sticky.manifest', test)),'utf8'));
assert.equal(testManifest.version, vm.runInContext('profiles.sticky.version', test));
const stable = JSON.parse(fs.readFileSync(path.join(docs, `manifest-sticky-update-v1.5.7.json`),'utf8')).builds[0].parts;
testManifest.builds[0].parts.forEach((part, i) => {
  assert.equal(part.offset, stable[i].offset);
  const size = fs.statSync(path.join(docs, part.path)).size;
  if (part.offset === 0x10000) assert(size > 0x100000 && part.offset + size <= vm.runInContext('profiles.sticky.appRecordAddress', test));
  else assert.equal(part.path, stable[i].path);
});
assert(!fs.readFileSync(path.join(docs,'index.html'),'utf8').includes('vcom'), 'nothing links to the test build');
console.log('PASS: all four profile selections, versions, file offsets, assets and app records');
