// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
// The Library page (fune_library.js) in a real headless browser against a local plugin catalog (fune-plugins' tools/catalog.py,
// signed with a key of this machine and --dev-key-file): the catalog's plugins listed with their pictures, filtered by tag and
// kind, a preview played; a changed index (bad signature), a changed image (bad SHA-256) and a changed picture refused;
// Install to FM-1 checked and handed to the Plugins sheet, which installs it on a pretend FM-1 on a fake Web Serial port (the
// console replies of tests/fm1_plugins_test.mjs); a phone reaches it from the file menu.
//   node platforms/web/library_test.mjs [--catalog DIR] [--shots DIR]     (after build.sh; DIR default FUNE_CATALOG, else
//   extern/fune-plugins/catalog). Needs Playwright as e2e_test.mjs does; without it, or without a catalog, it says so and skips.
import { createRequire } from 'node:module';
import { createServer } from 'node:http';
import { readFileSync, existsSync, mkdirSync, readdirSync } from 'node:fs';
import { join, extname, dirname, normalize } from 'node:path';
import { homedir } from 'node:os';
import { fileURLToPath } from 'node:url';
import assert from 'node:assert/strict';

const here = dirname(fileURLToPath(import.meta.url));
const arg = (k) => process.argv.includes(k) ? process.argv[process.argv.indexOf(k) + 1] : null;
const shotsAt = arg('--shots');
const catalog = arg('--catalog') || process.env.FUNE_CATALOG || join(here, '../../extern/fune-plugins/catalog');
if (!existsSync(join(catalog, 'index.json')) || !existsSync(join(catalog, 'dev-public-key.txt'))) {
  console.log(`library test: SKIPPED (no catalog with dev-public-key.txt at ${catalog}: tools/catalog.py --key K --dev-key-file in fune-plugins)`);
  process.exit(0);
}
let pw = null;
{
  const dirs = [process.env.PLAYWRIGHT_DIR, join(here, 'node_modules'), join(here, '../../node_modules')].filter(Boolean);
  const npx = join(homedir(), '.npm/_npx');
  if (existsSync(npx)) for (const d of readdirSync(npx)) dirs.push(join(npx, d, 'node_modules'));
  for (const d of dirs) { try { pw = createRequire(join(d, 'x.js'))('playwright'); break; } catch (e) { /* next */ } }
}
if (!pw) { console.log('library test: SKIPPED (no playwright: npm i playwright)'); process.exit(0); }

const index = JSON.parse(readFileSync(join(catalog, 'index.json'), 'utf8'));
const newest = new Map();
for (const e of index.plugins) if (!newest.has(e.id) || newest.get(e.id).version < e.version) newest.set(e.id, e);
const IDS = [...newest.keys()].sort();

const TYPES = { '.html': 'text/html', '.js': 'text/javascript', '.png': 'image/png', '.svg': 'image/svg+xml', '.json': 'application/json', '.opus': 'audio/ogg', '.webmanifest': 'application/manifest+json' };
const srv = createServer((q, r) => {
  let p = new URL(q.url, 'http://x').pathname.replace(/^\/$/, '/app.html');
  let root = here;
  if (p.startsWith('/catalog/')) { root = catalog; p = p.slice('/catalog'.length); }
  const f = normalize(join(root, p));
  if (!f.startsWith(root) || !existsSync(f)) { r.writeHead(404); r.end(); return; }
  r.writeHead(200, { 'content-type': TYPES[extname(f)] || 'application/octet-stream', 'cache-control': 'no-store' }); r.end(readFileSync(f));
});
await new Promise(ok => srv.listen(0, '127.0.0.1', ok));
const base = 'http://127.0.0.1:' + srv.address().port + '/app.html';
function findChrome() {
  if (process.env.CHROME_PATH) return process.env.CHROME_PATH;
  try { if (existsSync(pw.chromium.executablePath())) return undefined; } catch (e) { /* look */ }
  for (const c of [join(homedir(), 'Library/Caches/ms-playwright'), join(homedir(), '.cache/ms-playwright')]) if (existsSync(c)) for (const d of readdirSync(c).sort().reverse()) {
    for (const rel of ['chrome-headless-shell-mac-arm64/chrome-headless-shell', 'chrome-mac-arm64/Google Chrome for Testing.app/Contents/MacOS/Google Chrome for Testing', 'chrome-linux/chrome', 'chrome-headless-shell-linux64/chrome-headless-shell'])
      if (d.startsWith('chromium') && existsSync(join(c, d, rel))) return join(c, d, rel);
  }
  return undefined;
}
const browser = await pw.chromium.launch({ executablePath: findChrome(), args: ['--autoplay-policy=no-user-gesture-required'] });
if (shotsAt) mkdirSync(shotsAt, { recursive: true });
let n = 0;
const ok = (what) => console.log(`ok ${++n} ${what}`);

// a pretend FM-1 behind a fake Web Serial port (fm1_console.c's replies for the plugins, a little of them)
function fakeSerial() {
  const crc32 = (b) => { let x = -1; for (const v of b) { x ^= v; for (let k = 0; k < 8; k++) x = x & 1 ? (x >>> 1) ^ 0xEDB88320 : x >>> 1; } return (x ^ -1) >>> 0; };
  const dev = { images: [], received: [], free: 73 * 4096, pool: 2048, pin: null, log: [] };
  window.__fm1 = dev;
  const answer = (cmd) => {
    const w = cmd.trim().split(/\s+/);
    dev.log.push(w[0]);
    if (w[0] === 'stat') return 'stat stage=9 up_ms=1 playing=0 step=-1';
    if (w[0] === 'plugs') {
      const used = dev.images.reduce((s, i) => s + Math.ceil(i.bytes / 4096) * 4096, 0);
      return [`plugs n=${dev.images.length} live=${dev.images.length} free=${dev.free - used} ram=0 pool=${dev.pool} boot=loaded xip=1`,
        ...dev.images.map((i, k) => `plug ${k + 1} at=0x${(0x097000 + k * 4096).toString(16).toUpperCase()} bytes=${i.bytes} uid=${i.uid} v=${i.v} kind=0 ram=${i.ram} state=live on=1 engine=${12 + k} name=${i.uid.toUpperCase()}`)].join('\r\n');
    }
    if (w[0] === 'plugput') { dev.pin = { size: +w[1], data: [] }; return 'ok base=0x' + (0x02093000 + dev.images.length * 0x10000).toString(16).toUpperCase().padStart(8, '0') + ' ram=0x' + (+w[2] ? '01C08000' : '00000000'); }
    if (w[0] === 'plugdata') { for (let i = 0; i < w[1].length; i += 2) dev.pin.data.push(parseInt(w[1].substr(i, 2), 16)); return 'ok n=' + dev.pin.data.length; }
    if (w[0] === 'plugend') {
      const img = Uint8Array.from(dev.pin.data);
      if (img.length !== dev.pin.size || crc32(img) !== parseInt(w[1], 16)) return 'err plugend crc';
      const uid = String.fromCharCode(img[15], img[14], img[13], img[12]);
      dev.received.push(img); dev.images.push({ uid, bytes: img.length, v: img[10], ram: 0 }); dev.pin = null;
      return 'ok n=' + img.length + ' uid=' + uid + ' live=1';
    }
    return 'err unknown';
  };
  const port = {
    async open() {
      const enc = new TextEncoder(); let ctl, line = '';
      this.readable = new ReadableStream({ start(c) { ctl = c; } });
      this.writable = new WritableStream({ write(chunk) {
        line += new TextDecoder().decode(chunk);
        let i;
        while ((i = line.indexOf('\r')) >= 0) { const c = line.slice(0, i); line = line.slice(i + 1); const r = answer(c); setTimeout(() => ctl.enqueue(enc.encode(r + '\r\n')), 1); }
      } });
    },
    async close() {}, async setSignals() {}, getInfo: () => ({ usbVendorId: 0x1a86 }),
  };
  Object.defineProperty(navigator, 'serial', { value: { getPorts: async () => [port], requestPort: async () => port, addEventListener() {} } });
}

async function open(size) {
  const S = { phone: [844, 390, true], desktop: [1440, 900, false] }[size];
  const ctx = await browser.newContext({ viewport: { width: S[0], height: S[1] }, hasTouch: S[2], isMobile: S[2], deviceScaleFactor: 1, locale: 'en-US', serviceWorkers: 'block' });   // (page.route does not see a service worker's fetches)
  await ctx.addInitScript(fakeSerial);
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(String(e)));
  page.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push(m.text()); });
  await page.goto(base);
  await page.waitForFunction(() => window.fune && window.fune.f.frame && window.funeLibrary, null, { timeout: 15000 });
  return { ctx, page, errors };
}
const libState = (page) => page.evaluate(() => window.funeLibrary.state());
async function libOpen(page) {
  await page.evaluate(() => window.funeLibrary.open());
  await page.waitForFunction(() => ['ok', 'bad'].includes(window.funeLibrary.state().state), null, { timeout: 10000 });
}

// ---------------------------------------------------------------- the list, filters, a preview, Install
{
  const { ctx, page, errors } = await open('desktop');
  assert.equal(await page.locator('#rail #b-lib').count(), 1, 'a desktop: the shelf mark in the rail');
  await page.click('#rail #b-lib');
  await page.waitForFunction(() => window.funeLibrary.state().state === 'ok', null, { timeout: 10000 });
  const st = await libState(page);
  assert.deepEqual([...st.ids].sort(), IDS, 'every plugin of the catalog, its newest version');
  assert.equal(st.serial, index.serial, 'the index\'s serial');
  ok(`listed ${IDS.length} plugins from a signed local catalog (serial ${st.serial}): ${IDS.join(' ')}`);
  await page.waitForFunction((n) => document.querySelectorAll('#libsheet .card .pic img').length === n, IDS.length, { timeout: 10000 });
  assert.equal(await page.locator('#libsheet .card').count(), IDS.length);
  for (const id of IDS) {
    const e = newest.get(id), card = page.locator(`#libsheet .card[data-id="${id}"]`);
    const t = await card.innerText();
    for (const w of [e.name, e.license, e.summary.en, 'v' + e.version]) assert(t.includes(w), `${id}'s card says ${w}`);
    assert(t.includes('FM-1'), `${id}: its FM-1 cost`);
  }
  ok('each card: its picture (checked), name, version, licence, summary, devices, FM-1 cost');
  await page.locator('#libsheet .chip', { hasText: /^bass$/ }).click();
  const bass = IDS.filter(id => newest.get(id).tags.includes('bass'));
  assert.deepEqual((await libState(page)).shown.sort(), bass, 'the tag bass');
  assert.equal(await page.locator('#libsheet .card:not(.gone)').count(), bass.length);
  await page.locator('#libsheet .chip', { hasText: /^bass$/ }).click();
  await page.locator('#libsheet .chip', { hasText: /^Synth$/ }).click();
  assert.equal((await libState(page)).shown.length, IDS.filter(id => newest.get(id).kind === 'synth').length, 'the kind synth');
  await page.locator('#libsheet .chip', { hasText: /^All$/ }).click();
  ok(`filtered: bass -> ${bass.join(' ')}; synth; all`);
  const first = IDS[0];
  await page.click(`#libsheet .card[data-id="${first}"] .play`);
  await page.waitForFunction((id) => window.funeLibrary.state().playing === id, first, { timeout: 5000 });
  ok(`a preview plays (${first})`);
  if (shotsAt) { await page.waitForTimeout(400); await page.screenshot({ path: join(shotsAt, 'desktop_library.png') }); }
  await page.click(`#libsheet .card[data-id="${first}"] .play`);
  assert.equal((await libState(page)).playing, null, 'and stops');

  const id = newest.has('acid') ? 'acid' : IDS[0], e = newest.get(id);
  await page.click(`#libsheet .card[data-id="${id}"] .inst`);
  await page.waitForFunction(() => window.funePlugins.state().file && window.funePlugins.state().dev, null, { timeout: 8000 });
  const ps = await page.evaluate(() => window.funePlugins.state());
  assert.equal(ps.file, id, 'the Plugins sheet has the image');
  assert.equal(ps.conn, 'own', 'on the FM-1\'s port');
  if (shotsAt) await page.screenshot({ path: join(shotsAt, 'desktop_library_install.png') });
  await page.click('#plugsheet .go');
  await page.waitForFunction(() => window.funePlugins.state().dev?.n === 1 && !window.funePlugins.state().busy, null, { timeout: 30000 });
  const got = await page.evaluate(() => ({ n: window.__fm1.received.length, len: window.__fm1.received[0].length, log: [...new Set(window.__fm1.log)] }));
  const kpl = readFileSync(join(catalog, e.fm1.file));
  assert.equal(got.n, 1); assert.equal(got.len, kpl.length - 4 * kpl.readUInt32LE(44), 'the image arrived whole (linked: no relocations)');
  assert(['plugs', 'plugput', 'plugdata', 'plugend'].every(c => got.log.includes(c)), 'through P1\'s commands');
  ok(`Install to FM-1: ${id} v${e.version} checked, the Plugins sheet showed the room and installed it (${got.len} bytes; ${got.log.join(' ')})`);
  if (shotsAt) await page.screenshot({ path: join(shotsAt, 'desktop_library_installed.png') });
  await page.keyboard.press('Escape');   // the sheet
  await page.keyboard.press('Escape');   // the Library
  assert(!(await page.locator('#libsheet').isVisible()), 'Escape closes them');
  assert.deepEqual(errors, [], 'no page errors');
  await ctx.close();
}

// ---------------------------------------------------------------- refusals
{
  const { ctx, page } = await open('desktop');
  const id = newest.has('acid') ? 'acid' : IDS[0], e = newest.get(id);
  await page.route('**/catalog/' + e.fm1.file, async (route) => {
    const b = Buffer.from(readFileSync(join(catalog, e.fm1.file))); b[200] ^= 1;
    await route.fulfill({ status: 200, body: b, contentType: 'application/octet-stream' });
  });
  const pic = newest.get(IDS[IDS.length - 1]);
  await page.route('**/catalog/' + pic.thumb.file, (route) => route.fulfill({ status: 200, body: Buffer.from('not the picture'), contentType: 'image/png' }));
  await libOpen(page);
  await page.click(`#libsheet .card[data-id="${id}"] .inst`);
  await page.waitForFunction((id) => window.funeLibrary.state().inst[id] === 'bad', id, { timeout: 8000 });
  assert.equal(await page.evaluate(() => window.funePlugins.state().file), null, 'nothing handed to the Plugins sheet');
  assert(!(await page.locator('#plugsheet.open').count()), 'the sheet stays shut');
  assert.equal(await page.evaluate(() => window.__fm1.log.length), 0, 'the FM-1 heard nothing');
  ok(`an image whose SHA-256 is not the index's: refused (${id})`);
  await page.waitForTimeout(800);
  assert.equal(await page.locator(`#libsheet .card[data-id="${pic.id}"] .pic img`).count(), 0, 'a changed picture is not shown');
  ok(`a changed picture: not shown (${pic.id})`);
  if (shotsAt) await page.screenshot({ path: join(shotsAt, 'desktop_library_refused.png') });
  await ctx.close();
}
{
  const { ctx, page } = await open('desktop');
  await page.route('**/catalog/index.json', async (route) => {
    const t = readFileSync(join(catalog, 'index.json'), 'utf8').replace(/"sha256": "[0-9a-f]/, (m) => m.slice(0, -1) + (m.endsWith('0') ? '1' : '0'));
    await route.fulfill({ status: 200, body: t, contentType: 'application/json' });
  });
  await libOpen(page);
  const st = await libState(page);
  assert.equal(st.state, 'bad'); assert.equal(st.fail.code, 'sig', 'a changed index: the signature fails');
  ok('a changed index: refused (signature)');
  if (shotsAt) await page.screenshot({ path: join(shotsAt, 'desktop_library_badsig.png') });
  await page.unroute('**/catalog/index.json');
  await page.route('**/catalog/index.json.sig', (route) => route.fulfill({ status: 404, body: '' }));
  await page.click('#libsheet [data-act="reload"]');
  await page.waitForFunction(() => window.funeLibrary.state().state === 'bad', null, { timeout: 8000 });
  assert.equal((await libState(page)).fail.code, 'unsigned', 'no signature: refused');
  ok('no signature: refused');
  await ctx.close();
}

// ---------------------------------------------------------------- a phone: from the file menu
{
  const { ctx, page, errors } = await open('phone');
  assert.equal(await page.locator('#rail #b-lib').count(), 0, 'a phone: no shelf mark in the rail (the file menu has it)');
  await page.click('#b-file');
  await page.click('#f-lib');
  await page.waitForFunction(() => window.funeLibrary.state().state === 'ok', null, { timeout: 10000 });
  await page.waitForFunction((n) => document.querySelectorAll('#libsheet .card .pic img').length === n, IDS.length, { timeout: 10000 });
  ok('a phone: the Library from the file menu');
  if (shotsAt) await page.screenshot({ path: join(shotsAt, 'phone_library.png') });
  assert.deepEqual(errors, [], 'no page errors');
  await ctx.close();
}
{   // Japanese words for a Japanese browser
  const ctx = await browser.newContext({ viewport: { width: 1440, height: 900 }, locale: 'ja-JP', serviceWorkers: 'block' });
  await ctx.addInitScript(fakeSerial);
  const page = await ctx.newPage();
  await page.goto(base);
  await page.waitForFunction(() => window.fune && window.fune.f.frame && window.funeLibrary, null, { timeout: 15000 });
  await libOpen(page);
  const e = newest.get(IDS[0]);
  assert((await page.locator(`#libsheet .card[data-id="${IDS[0]}"]`).innerText()).includes(e.summary.ja), 'the summary in Japanese');
  ok('a Japanese browser: the summaries in Japanese');
  if (shotsAt) { await page.waitForFunction((n) => document.querySelectorAll('#libsheet .card .pic img').length === n, IDS.length, { timeout: 10000 }); await page.screenshot({ path: join(shotsAt, 'desktop_library_ja.png') }); }
  await ctx.close();
}
await browser.close();
srv.close();
console.log(`library test: all ${n} ok`);
