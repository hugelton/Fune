// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
// The web app in a real (headless) browser: boot at a phone's, a tablet's and a desktop's size, a touch that changes a value, play,
// a second finger, a scene, SAVE and a reload from the browser's storage, a file out and in, Web MIDI's bytes, and (--shots DIR) a
// screenshot of each main page. Run after build.sh:   node platforms/web/e2e_test.mjs [--shots docs/screens/web]
// Needs Playwright (npm i playwright; or PLAYWRIGHT_DIR=<a node_modules folder that has it>); without it the test says so and skips.
import { createRequire } from 'node:module';
import { createServer } from 'node:http';
import { readFileSync, existsSync, mkdirSync, readdirSync } from 'node:fs';
import { join, extname, dirname } from 'node:path';
import { homedir } from 'node:os';
import { fileURLToPath } from 'node:url';
import assert from 'node:assert/strict';

const here = dirname(fileURLToPath(import.meta.url));
const shotsAt = process.argv.includes('--shots') ? process.argv[process.argv.indexOf('--shots') + 1] : null;
let pw = null;
{
  const dirs = [process.env.PLAYWRIGHT_DIR, join(here, 'node_modules'), join(here, '../../node_modules')].filter(Boolean);
  const npx = join(homedir(), '.npm/_npx');
  if (existsSync(npx)) for (const d of readdirSync(npx)) dirs.push(join(npx, d, 'node_modules'));
  for (const d of dirs) { try { const m = createRequire(join(d, 'x.js'))('playwright'); pw = m; break; } catch (e) { /* next */ } }
  if (!pw) { try { pw = createRequire(import.meta.url)('playwright'); } catch (e) { /* none */ } }
}
if (!pw) { console.log('web e2e test: SKIPPED (no playwright: npm i playwright)'); process.exit(0); }

const TYPES = { '.html': 'text/html', '.js': 'text/javascript', '.png': 'image/png', '.svg': 'image/svg+xml', '.webmanifest': 'application/manifest+json' };
const srv = createServer((q, r) => {
  const p = new URL(q.url, 'http://x').pathname.replace(/^\/$/, '/app.html');
  const f = join(here, p);
  if (!f.startsWith(here) || !existsSync(f)) { r.writeHead(404); r.end(); return; }
  r.writeHead(200, { 'content-type': TYPES[extname(f)] || 'application/octet-stream', 'cache-control': 'no-store' }); r.end(readFileSync(f));
});
await new Promise(ok => srv.listen(0, '127.0.0.1', ok));
const base = 'http://127.0.0.1:' + srv.address().port + '/app.html';
// the browser: CHROME_PATH, else Playwright's own, else any Chromium in its cache (a version of Playwright and of the cache may differ)
function findChrome() {
  if (process.env.CHROME_PATH) return process.env.CHROME_PATH;
  try { if (existsSync(pw.chromium.executablePath())) return undefined; } catch (e) { /* look */ }
  const cache = join(homedir(), 'Library/Caches/ms-playwright'), alt = join(homedir(), '.cache/ms-playwright');
  for (const c of [cache, alt]) if (existsSync(c)) for (const d of readdirSync(c).sort().reverse()) {
    for (const rel of ['chrome-headless-shell-mac-arm64/chrome-headless-shell', 'chrome-mac-arm64/Google Chrome for Testing.app/Contents/MacOS/Google Chrome for Testing', 'chrome-linux/chrome', 'chrome-headless-shell-linux64/chrome-headless-shell'])
      if (d.startsWith('chromium') && existsSync(join(c, d, rel))) return join(c, d, rel);
  }
  return undefined;
}
const browser = await pw.chromium.launch({ executablePath: findChrome(), args: ['--autoplay-policy=no-user-gesture-required'] });
const SIZES = { phone: [844, 390, true, 2], tablet: [1180, 820, true, 1], desktop: [1440, 900, false, 1] };
if (shotsAt) mkdirSync(shotsAt, { recursive: true });

async function open(size, ctxOpts = {}) {
  const [w, h, touch, dpr] = SIZES[size];
  const ctx = await browser.newContext({ viewport: { width: w, height: h }, hasTouch: touch, isMobile: touch, deviceScaleFactor: shotsAt ? 1 : dpr, acceptDownloads: true, ...ctxOpts });
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(String(e)));
  page.on('console', m => { if (m.type() === 'error') errors.push(m.text()); });
  await page.goto(base);
  await page.waitForFunction(() => window.fune && window.fune.f.frame, null, { timeout: 15000 });
  await page.waitForTimeout(300);
  return { ctx, page, errors, size };
}
// a song with notes, scenes and a drum track, opened as a file is (tests/fixtures: Fune itself starts with an empty song)
const FIXTURE = [...readFileSync(join(here, '../../tests/fixtures/coldwire.krs'))];
const songIn = page => page.evaluate(b => { const M = window.fune.M; M.HEAPU8.set(b, M.cwrap('kw_xbuf', 'number', [])()); return M.cwrap('kw_import', 'number', ['number'])(b.length); }, FIXTURE)
  .then(rc => assert.equal(rc, 0, 'the fixture song opens'));
const call = (page, name, ...args) => page.evaluate(([n, a]) => window.fune.M.cwrap('kw_' + n, 'number', a.map(() => 'number'))(...a), [name, args]);
const str = (page, name, ...args) => page.evaluate(([n, a]) => window.fune.M.UTF8ToString(window.fune.M.cwrap('kw_' + n, 'number', a.map(() => 'number'))(...a)), [name, args]);
const units = (page, x, y) => page.evaluate(([x, y]) => { const r = document.getElementById('screen').getBoundingClientRect(), U = window.fune.U(); return [r.left + x / U.w * r.width, r.top + y / U.h * r.height]; }, [x, y]);
// fingers by hand (CDP): each of `pts` {id, x, y} in CSS px
async function fingers(page, type, pts) {
  const s = await page.context().newCDPSession(page);
  await s.send('Input.dispatchTouchEvent', { type, touchPoints: pts.map(p => ({ id: p.id, x: p.x, y: p.y })) });
  await s.detach();
}
async function touchHold(page) {   // a persistent CDP session for multi-finger sequences (each event carries only the finger it is about)
  const s = await page.context().newCDPSession(page);
  const ev = (type, id, x, y) => s.send('Input.dispatchTouchEvent', { type, touchPoints: [{ id, x, y }] });
  const at = new Map();
  return {
    async down(id, x, y) { at.set(id, [x, y]); await ev('touchStart', id, x, y); },
    async move(id, x, y) { at.set(id, [x, y]); await ev('touchMove', id, x, y); },
    async up(id) { const p = at.get(id) || [0, 0]; at.delete(id); await ev('touchEnd', id, p[0], p[1]); },
    async close() { await s.detach(); },
  };
}
let ran = 0;
const ok = (name) => { ran++; console.log('  ok  ' + name); };

// ---------------------------------------------------------------- boot at the three sizes
for (const size of Object.keys(SIZES)) {
  const { ctx, page, errors } = await open(size);
  const m = await page.evaluate(() => ({ U: window.fune.U(), cv: [document.getElementById('screen').width, document.getElementById('screen').height] }));
  assert(m.U.w >= 640 && m.U.h === 520, size + ': the screen is at least 640 x 520 units');
  assert(m.cv[0] === m.U.w * m.U.s, size + ': the canvas is at the scale');
  assert.equal(await str(page, 'page_name'), 'MIXER', size + ': starts on the mixer');
  assert.equal(await call(page, 'tempo'), 120, size + ': nothing saved: an empty song (the default tempo)');
  assert.equal(await call(page, 'playing'), 0, size + ': nothing plays at start');
  assert.deepEqual(errors, [], size + ': no errors in the console');
  ok('boot ' + size + ' (' + m.U.w + ' x ' + m.U.h + ' units at ' + m.U.s + 'x)');
  await ctx.close();
}

// ---------------------------------------------------------------- the phone: a touch, play, a second finger, a rail hold, the sound's mark
{
  const { ctx, page, errors } = await open('phone');
  await songIn(page); await call(page, 'select_track', 1);   // (a synth track in hand: the fixture's track 1 is a drum)
  await page.evaluate(() => { window.fune.f.value = window.fune.M.cwrap('kw_value', 'number', ['number', 'number']); });
  const vals = () => page.evaluate(() => [0, 1, 2, 3].map(i => window.fune.f.value(10, i)).join(','));
  const v0 = await vals();
  // drag a fader (track 1's level: a finger down on it, down the glass: it starts at its top)
  const [fx, fy] = await units(page, 308, 230);
  const t = await touchHold(page);
  await t.down(1, fx, fy); for (let i = 1; i <= 8; i++) { await t.move(1, fx, fy + i * 8); await page.waitForTimeout(30); } await t.up(1);
  await page.waitForTimeout(200);
  const v1 = await vals();
  assert.notEqual(v1, v0, 'a drag on the fader changes the level');
  ok('a touch changes a value (level ' + v0 + ' -> ' + v1 + ')');

  // play: the surface's play button
  const U = await page.evaluate(() => window.fune.U());
  const sf = await page.evaluate(() => { const r = document.getElementById('screen').getBoundingClientRect(), U = window.fune.U(); return { r: [r.left, r.top, r.width, r.height], U }; });
  const px = (ux, uy) => [sf.r[0] + ux / U.w * sf.r[2], sf.r[1] + uy / U.h * sf.r[3]];
  const [playX, playY] = px(U.w - 27, U.h - 160 + 20);   // (the column at the surface's right: its first button; the panel is 160 high)
  await page.touchscreen.tap(playX, playY);
  await page.waitForTimeout(600);
  assert.equal(await call(page, 'playing'), 1, 'the play button plays');
  await page.waitForFunction(() => window.funeAudio.ctx && window.funeAudio.ctx.state === 'running' && window.funeAudio.ready, null, { timeout: 8000 });
  ok('play, and the sound started on a touch');
  const mark = await page.evaluate(() => document.getElementById('b-snd').className);
  assert(!mark.includes('pulse'), 'the sound mark stops pulsing once it runs');
  const step = await page.evaluate(() => new Promise(r => { const a = window.fune.f.frame; setTimeout(() => r(window.fune.M.cwrap('kw_step', 'number', ['number'])(0)), 10); }));
  await page.touchscreen.tap(playX, playY); await page.waitForTimeout(200);
  assert.equal(await call(page, 'playing'), 0, 'play again stops');

  // two fingers on two keys at once (notes taken at the audio: the page's spy on take_note)
  await page.evaluate(() => { window.__notes = []; const f = window.fune.f, orig = f.take_note; f.take_note = () => { const n = orig(); if (n >= 0) window.__notes.push([(n >> 8) & 255, n & 255]); return n; }; });
  await call(page, 'open_page', 10);
  const [k1x, k1y] = px(250, U.h - 50), [k2x, k2y] = px(420, U.h - 50);
  await t.down(1, k1x, k1y); await t.down(2, k2x, k2y); await page.waitForTimeout(150);
  let on = await page.evaluate(() => window.__notes.filter(n => n[1] > 0).length);
  assert(on >= 2, 'two fingers play two keys at once (' + on + ' notes on)');
  await t.up(1); await t.up(2); await page.waitForTimeout(150);
  const offs = await page.evaluate(() => window.__notes.filter(n => n[1] === 0).length);
  assert(offs >= 2, 'both keys let go');
  ok('a second finger: two keys at once');
  // a knob held on the page while a key plays
  const [kx, ky] = await units(page, 308, 230);
  await page.evaluate(() => { window.__notes.length = 0; });
  const w0 = await vals();
  await t.down(1, kx, ky); await t.down(2, k1x, k1y); for (let i = 1; i <= 8; i++) await t.move(1, kx, ky - i * 8); await page.waitForTimeout(150);
  const w1 = await vals();
  on = await page.evaluate(() => window.__notes.filter(n => n[1] > 0).length);
  await t.up(2); await t.up(1);
  assert(on >= 1 && w1 !== w0, 'a fader dragged while a key plays (' + w0 + ' -> ' + w1 + ', ' + on + ' on)');
  ok('a fader held while a key plays');

  // the rail's Seq held with a tap on play taps the tempo (two taps half a second apart: 120)
  const rail = await page.evaluate(() => { const r = document.getElementById('b-seq').getBoundingClientRect(); return [r.left + r.width / 2, r.top + r.height / 2]; });
  await t.down(1, rail[0], rail[1]);
  await page.waitForTimeout(50);
  assert.equal(await call(page, 'group_held'), 0, 'Seq held by a finger');
  // (Seq held by one finger, Play tapped by another: tap tempo, about every 500 ms, near 120; no sound stays on: the transport is not started)
  for (let i = 0; i < 4; i++) { await t.down(2, playX, playY); await page.waitForTimeout(40); await t.up(2); await page.waitForTimeout(460); }
  { const bpm = await call(page, 'tempo'); assert(bpm !== 124 && bpm >= 90 && bpm <= 125, 'four taps about 500 ms apart set about 120 BPM (' + bpm + ')'); }
  assert.equal(await call(page, 'playing'), 0, 'tapping the tempo does not start the transport');
  await t.up(1); await page.waitForTimeout(50);
  assert.equal(await call(page, 'group_held'), -1, 'Seq let go');
  const hrail = await page.evaluate(() => { const r = document.getElementById('b-home').getBoundingClientRect(); return [r.left + r.width / 2, r.top + r.height / 2]; });
  await t.down(1, hrail[0], hrail[1]); await page.waitForTimeout(50);
  assert.equal(await call(page, 'home_held'), 1, 'Home held by a finger');
  await t.up(1); await page.waitForTimeout(50);
  assert.equal(await call(page, 'home_held'), 0, 'Home let go');
  await t.close();
  ok('the rail holds Seq, and Play beside it taps the tempo');
  assert.deepEqual(errors, [], 'no errors');
  await ctx.close();
}

// ---------------------------------------------------------------- a song saved by an older build (format 1) in the browser's storage: opens at start
{
  const u = readFileSync(join(here, '../../tests/fixtures/coldwire_format1.krs'));
  const [w, h] = SIZES.phone;
  const ctx = await browser.newContext({ viewport: { width: w, height: h }, hasTouch: true, isMobile: true });
  await ctx.addInitScript(b64 => { if (!localStorage.getItem('fune.seeded')) { localStorage.setItem('fune.slot.0.0', JSON.stringify(b64)); localStorage.setItem('fune.latest', '0'); localStorage.setItem('fune.seeded', '1'); } }, u.toString('base64'));
  const page = await ctx.newPage(); const errors = []; page.on('pageerror', e => errors.push(String(e)));
  await page.goto(base); await page.waitForFunction(() => window.fune && window.fune.f.frame); await page.waitForTimeout(300);
  assert.equal(await call(page, 'tempo'), 124, 'the format-1 song in storage is loaded at start (its tempo)');
  assert(await page.evaluate(() => localStorage.getItem('fune.slot.0.0').length > 100), 'and its bytes are kept');
  assert.deepEqual(errors, []);
  ok('a format-1 song saved in the browser opens at start');
  await ctx.close();
}

// ---------------------------------------------------------------- a song saved by a newer Fune (a newer format) in the browser: refused, said, kept
{
  const u = readFileSync(join(here, '../../tests/fixtures/coldwire.krs')); u[4] = 99;   // (the format: refused before its CRC is read)
  const [w, h] = SIZES.phone;
  const ctx = await browser.newContext({ viewport: { width: w, height: h }, hasTouch: true, isMobile: true });
  await ctx.addInitScript(b64 => { if (!localStorage.getItem('fune.seeded')) { localStorage.setItem('fune.slot.0.0', JSON.stringify(b64)); localStorage.setItem('fune.latest', '0'); localStorage.setItem('fune.seeded', '1'); } }, u.toString('base64'));
  const page = await ctx.newPage(); const errors = []; page.on('pageerror', e => errors.push(String(e)));
  await page.goto(base); await page.waitForFunction(() => window.fune && window.fune.f.frame); await page.waitForTimeout(300);
  assert.equal(await call(page, 'tempo'), 120, 'a newer song in storage: the app starts on the empty song');
  const note = await page.evaluate(() => { const t = document.getElementById('toast'); return [t.textContent, getComputedStyle(t).display]; });
  assert.deepEqual(note, ['Song made by a newer Fune', 'block'], 'and says so a moment (the toast)');
  assert.equal(await page.evaluate(() => JSON.parse(localStorage.getItem('fune.slot.0.0'))), u.toString('base64'), 'its bytes are kept as they were');
  assert.deepEqual(errors, []);
  ok('a song of a newer Fune in the browser: the empty song, a notice, the bytes kept');
  await ctx.close();
}
{ // nothing wrong saved: no notice
  const { ctx, page, errors } = await open('phone');
  assert.equal(await page.evaluate(() => getComputedStyle(document.getElementById('toast')).display), 'none', 'a first start: no notice');
  assert.deepEqual(errors, []);
  await ctx.close();
}

// ---------------------------------------------------------------- a value back to its default by touch: a double tap (HOME + its knob on the FM-1)
{
  const { ctx, page, errors } = await open('phone');   // (the empty song: every value at its default)
  await call(page, 'open_page', 5); await page.waitForTimeout(200);   // SOUND of track 1
  const vals = () => page.evaluate(() => { const v = window.fune.M.cwrap('kw_value', 'number', ['number', 'number']); return [0, 1, 2, 3, 4, 5, 6, 7].map(i => v(5, i)); });
  const U = await page.evaluate(() => window.fune.U());
  const v0 = await vals();
  const t = await touchHold(page);
  const drag = async (x, y, d) => { await t.down(1, x, y); for (let i = 1; i <= 6; i++) { await t.move(1, x, y - i * d); await page.waitForTimeout(20); } await t.up(1); await page.waitForTimeout(60); };
  let at = null;   // (a card: a point where a drag up turns a value)
  for (let uy = 90; uy < 330 && !at; uy += 40) for (let ux = 40; ux < U.w - 80 && !at; ux += 60) {
    const [x, y] = await units(page, ux, uy);
    await drag(x, y, 10);
    const v = await vals();
    if (v.some((n, i) => n !== v0[i])) at = [x, y]; else await page.waitForTimeout(450);   // (taps apart: no double tap while looking)
  }
  assert(at, 'a card on SOUND turns by a drag');
  await page.waitForTimeout(500);
  const turned = await vals();
  await drag(at[0], at[1], 10); await page.waitForTimeout(40); await drag(at[0], at[1], 10);   // two drags in a row: turned twice, not reset
  const twice = await vals();
  assert(twice.some((n, i) => n !== v0[i] && n !== turned[i]), 'two quick drags turn it on, they are no double tap');
  await page.waitForTimeout(500);
  await page.touchscreen.tap(at[0], at[1]); await page.waitForTimeout(150);
  assert.deepEqual(await vals(), twice, 'one tap changes nothing');
  await page.waitForTimeout(500);
  await page.touchscreen.tap(at[0], at[1]); await page.waitForTimeout(120); await page.touchscreen.tap(at[0], at[1]); await page.waitForTimeout(150);
  assert.deepEqual(await vals(), v0, 'a double tap: the value back at its default');
  await t.close();
  assert.deepEqual(errors, []);
  ok('a double tap on a card resets its value (' + twice.join(',') + ' -> ' + v0.join(',') + ')');
  await ctx.close();
}

// ---------------------------------------------------------------- the link: a pretend FM-1 (a second core in the page, its console in JS) on a fake port
{
  const { ctx, page, errors } = await open('desktop');
  await songIn(page);
  await page.evaluate(async (song) => {
    const D = await KreiselModule();   // the device: its own core, as the FM-1 has
    const c = (n, r, a) => D.cwrap('kw_' + n, r, a);
    c('init_touch', 'number', ['number', 'number', 'number'])(832, 520, 1);
    D.HEAPU8.set(song, c('xbuf', 'number', [])()); if (c('import', 'number', ['number'])(song.length) !== 0) throw new Error('the device: the fixture song does not open');
    const dev = { notes: [], D, c, linked: false, out: null, bytes: null, crcSent: 0, plugs: [], plugPlaying: 0 };
    const enc = new TextEncoder();
    const say = (t) => dev.out && dev.out.enqueue(enc.encode(t + '\r\n'));
    D.linkTx = (t, a, b, tr, pg) => say('a ' + t + ' ' + a + ' ' + b + ' ' + tr + ' ' + pg);
    D.linkShow = (k, a, b, tr) => say('e ' + k + ' ' + a + ' ' + b + ' ' + tr);   // (the FM-1's own playing: lit on the page only)
    let last = -2;
    dev.timer = setInterval(() => { if (!dev.linked) return; const st = c('playing', 'number', [])() ? c('step_now', 'number', [])() : -1; if (st !== last) { last = st; say('b ' + st + ' ' + c('playing', 'number', [])()); } c('frame', 'number', ['number'])(performance.now() | 0); }, 40);
    dev.dog = setInterval(() => { if (dev.linked && c('link_held', 'number', [])() && performance.now() - dev.rx > 3000) { c('link_release_all', null, ['number'])(performance.now() | 0); dev.linked = false; c('link_on', null, ['number'])(0); } }, 500);   // (the FM-1's watchdog)
    dev.crcTimer = setInterval(() => { if (dev.linked) say('c ' + (c('link_crc', 'number', [])() & 0xFFFF)); }, 1000);
    const crc32 = (b) => { let x = -1; for (const v of b) { x ^= v; for (let k = 0; k < 8; k++) x = x & 1 ? (x >>> 1) ^ 0xEDB88320 : x >>> 1; } return (x ^ -1) >>> 0; };
    const handle = (line) => {
      const w = line.trim().split(/\s+/);
      if (w[0] === 'link' && w[1] === 'on') { dev.linked = true; dev.rx = performance.now(); c('link_on', null, ['number'])(1); c('test_show_tx', null, ['number'])(1); say('ok link proto=' + c('link_proto', 'number', [])() + ' acts=' + c('link_acts', 'number', [])() + ' format=' + c('link_format', 'number', [])() + ' tracks=' + c('link_tracks', 'number', [])()); }
      else if (w[0] === 'link') { dev.linked = false; c('link_release_all', null, ['number'])(performance.now() | 0); c('link_on', null, ['number'])(0); c('test_show_tx', null, ['number'])(0); say('ok'); }
      else if (w[0] === 'songget') { const n = c('export', 'number', [])(); dev.bytes = D.HEAPU8.slice(c('xbuf', 'number', [])(), c('xbuf', 'number', [])() + n); say('ok bytes=' + n + ' crc=0x' + crc32(dev.bytes).toString(16).toUpperCase().padStart(8, '0')); }
      else if (w[0] === 'slotdata') { const o = +w[1]; say('ok ' + o + ' ' + Array.from(dev.bytes.slice(o, o + 64), x => x.toString(16).padStart(2, '0')).join('')); }
      else if (w[0] === 'act') { c('link_apply', null, ['number', 'number', 'number', 'number', 'number', 'number'])(+w[1], +w[2], +w[3], +w[4] || 0, +w[5] || 0, performance.now() | 0); say('ok'); }
      else if (w[0] === 'ev') { dev.rx = performance.now(); dev.notes.push(line.trim()); c('link_event', null, ['number', 'number', 'number', 'number', 'number'])(+w[1], +w[2], +w[3], w[4] === undefined ? -1 : +w[4], performance.now() | 0); say('ok'); }
      else if (w[0] === 'seqput') { dev.up = []; dev.upLen = +w[1]; say('ok'); }
      else if (w[0] === 'songdata') { for (let i = 0; i < w[1].length; i += 2) dev.up.push(parseInt(w[1].substr(i, 2), 16)); say('ok n=' + dev.up.length); }
      else if (w[0] === 'seqload') { D.HEAPU8.set(dev.up, c('seq_buf', 'number', [])()); const rc = c('seq_import', 'number', ['number', 'number'])(+w[1] - 1, dev.up.length); dev.rx = performance.now(); say(rc === 0 ? 'ok track=' + w[1] : 'err seqload ' + rc); }
      else if (w[0] === 'ping') { dev.rx = performance.now(); say('ok'); }
      else if (w[0] === 'stat') say('stat stage=9 playing=' + (dev.plugPlaying ? 1 : 0));   // (the plugins: fm1_console.c's replies, a little of them)
      else if (w[0] === 'plugs') { const P = dev.plugs; say('plugs n=' + P.length + ' live=' + P.filter(p => p.live).length + ' free=' + (299008 - P.length * 4096) + ' ram=0 pool=2048 boot=loaded xip=1');
        P.forEach((p, i) => say('plug ' + (i + 1) + ' at=0x' + (0x097000 + i * 4096).toString(16) + ' bytes=' + p.bytes + ' uid=' + p.uid + ' v=1 kind=0 ram=0 state=' + (p.live ? 'live' : p.on ? 'new' : 'off') + ' on=' + p.on + (p.live ? ' engine=9 name=' + p.uid.toUpperCase() : ''))); }
      else if (w[0] === 'plugput') { if (dev.plugPlaying) { say('err plugput playing (stop first)'); return; } dev.pin = { size: +w[1], data: [], base: 0x02093000 + dev.plugs.length * 4096 }; say('ok base=0x' + dev.pin.base.toString(16).toUpperCase().padStart(8, '0') + ' ram=0x00000000'); }
      else if (w[0] === 'plugdata') { for (let i = 0; i < w[1].length; i += 2) dev.pin.data.push(parseInt(w[1].substr(i, 2), 16)); say('ok n=' + dev.pin.data.length); }
      else if (w[0] === 'plugend') { const img = Uint8Array.from(dev.pin.data); if (crc32(img) !== parseInt(w[1], 16)) { say('err plugend crc'); return; } dev.received = img;
        const uid = String.fromCharCode(img[15], img[14], img[13], img[12]); dev.plugs.push({ uid, bytes: img.length, on: 1, live: 1 }); say('ok n=' + img.length + ' uid=' + uid + ' live=1'); }
      else if (/^plug(on|off)$/.test(w[0])) { if (dev.plugPlaying) { say('err playing (stop first)'); return; } dev.plugs[+w[1] - 1].on = w[0] === 'plugon' ? 1 : 0; say('ok'); }
      else say('err ?');
    };
    let buf = '';
    const makePort = () => ({
      async open() {}, async setSignals() {}, async close() { await new Promise(r => setTimeout(r, 30)); },   // (a real port takes a moment to close)
      readable: new ReadableStream({ start(ctl) { dev.out = ctl; } }),
      writable: new WritableStream({ write(chunk) { buf += new TextDecoder().decode(chunk); let i; while ((i = buf.indexOf('\r')) >= 0) { handle(buf.slice(0, i)); buf = buf.slice(i + 1); } } }),
    });
    dev.makePort = makePort;
    dev.dtrLost = () => { c('link_release_all', null, ['number'])(performance.now() | 0); dev.linked = false; c('link_on', null, ['number'])(0); };   // (the FM-1: the port closed)
    window.__dev = dev; window.__port = makePort();
  }, FIXTURE);
  // (the device's own step getter: playing steps come from its audio in the FM-1; here the picture's)
  await call(page, 'open_page', 10);
  const dc = (name, ...a) => page.evaluate(([n, a]) => window.__dev.c(n, 'number', a.map(() => 'number'))(...a), [name, a]);
  const devVal = () => page.evaluate(() => [0, 1, 2, 3].map(i => window.__dev.c('value', 'number', ['number', 'number'])(10, i)).join(','));
  const myVal = () => page.evaluate(() => [0, 1, 2, 3].map(i => window.fune.f.value ? window.fune.f.value(10, i) : window.fune.M.cwrap('kw_value', 'number', ['number', 'number'])(10, i)).join(','));
  // the browser's song is its own (changed from the device's song), kept before the FM-1's comes over
  await call(page, 'open_page', 1);
  await page.evaluate(() => window.fune.M.cwrap('kw_action', null, ['number', 'number', 'number', 'number'])(window.fune.M.cwrap('kw_action_id', 'number', ['number'])(11), 0, 9, 1));   // (BPM, on SEQ's page)
  await call(page, 'open_page', 10);
  const mine = await call(page, 'tempo');
  await page.evaluate(() => window.funeLink.start(window.__port));
  await page.waitForFunction(() => window.funeLink.state() === 'on', null, { timeout: 8000 });
  assert.notEqual(await call(page, 'tempo'), mine, 'the FM-1\'s song came over');
  assert.equal(await call(page, 'tempo'), await dc('tempo'), 'the same tempo');
  assert(await page.evaluate(() => !!localStorage.getItem('fune.backup')), 'this screen\'s own song was kept first');
  assert.equal(await call(page, 'link_crc') & 0xFFFF, (await dc('link_crc')) & 0xFFFF, 'the same song');
  ok('linked: the FM-1\'s song came over, this one kept');
  if (shotsAt) { await page.waitForTimeout(1200); await page.screenshot({ path: join(shotsAt, 'desktop_link_on.png') }); }
  // a value turned here reaches the device (a fader dragged), whatever page the device is on
  await dc('open_page', 1);
  const [fx, fy] = await units(page, 162, 176);
  const t = await touchHold(page);
  const before = await devVal();
  await page.mouse.move(fx, fy); await page.mouse.down(); for (let i = 1; i <= 8; i++) { await page.mouse.move(fx, fy + i * 8); await page.waitForTimeout(25); } await page.mouse.up();
  await page.waitForTimeout(300);
  assert.notEqual(await devVal(), before, 'a fader dragged here moves the value on the device');
  assert.equal(await dc('page'), 1, 'and the device stays on its page');
  assert.equal(await myVal(), await devVal(), 'the two agree');
  // sequencer edits made here reach the device (roll notes, drum lanes), and the CRC repair does not undo them
  const seqh = (side, t) => side === 'dev' ? dc('seq_hash', t) : call(page, 'seq_hash', t);
  const h0 = await seqh('dev', 0);
  await call(page, 'test_roll_add', 0, 0, 9, 64); await call(page, 'test_roll_add', 0, 2, 3, 59);
  const dr = await page.evaluate(() => { const M = window.fune.M; for (let t = 0; t < 4; t++) if (M.cwrap('kw_track_drum', 'number', ['number'])(t)) return t; return -1; });
  if (dr >= 0) { await call(page, 'test_lane_step', dr, 3, 6, 1); await call(page, 'test_lane_step', dr, 5, 11, 1); }
  const mineH = await seqh('me', 0);
  await page.waitForTimeout(700);
  assert.notEqual(await seqh('dev', 0), h0, 'the device\'s track changed');
  assert.equal(await seqh('dev', 0), mineH, 'a roll note added here is the device\'s too');
  if (dr >= 0) assert.equal(await seqh('dev', dr), await seqh('me', dr), 'a drum lane step too');
  await page.waitForTimeout(3600);   // (two CRC lines have come: this screen\'s edit is still its own)
  assert.equal(await seqh('me', 0), mineH, 'the CRC repair did not undo the edit');
  assert.equal(await seqh('dev', 0), mineH);
  ok('sequencer edits made here reach the FM-1 and stay');
  // an action on the device reaches this screen: Play
  await dc('action', 8, 0, 0, 0);   // (kw_action: PLAY, through k_dispatch: sent on)
  await page.waitForTimeout(300);
  assert.equal(await call(page, 'playing'), 1, 'Play on the device plays here');
  await dc('action', 8, 0, 0, 100); await page.waitForTimeout(300);
  assert.equal(await call(page, 'playing'), 0);
  await call(page, 'select_track', 1); await dc('select_track', 1);   // (a synth track in hand on both: the fixture's track 1 is a drum)
  await page.evaluate(() => window.funeMidi.msg([0x90, 62, 90]));   // (a key here: the FM-1 plays it)
  await page.waitForTimeout(150);
  assert((await page.evaluate(() => window.__dev.notes)).some(n => n.startsWith('ev 0 62 90')), 'a note played here goes to the FM-1');
  assert.notEqual(await dc('midi_on', 62), 0, 'and sounds there');
  await page.evaluate(() => window.funeMidi.msg([0x80, 62, 0]));
  await page.waitForTimeout(150);
  assert.equal(await dc('midi_on', 62), 0, 'and ends there');
  ok('a note played here sounds on the FM-1 and ends there');
  // a key played on the device lights here only: no note sounds here, nothing goes back (2026-11-22)
  {
    const KEY = await page.evaluate(() => window.fune.M.cwrap('kw_action_id', 'number', ['number'])(22));
    const pg0 = await dc('page'), tr0 = await dc('track');
    await dc('open_page', 10);
    { let syn = 0; while (syn < 3 && await dc('track_drum', syn)) syn++; while (await dc('track') !== syn) await dc('action', 9, syn > await dc('track') ? 1 : -1, 0, 0); }   // (a synth track on the device: its keys are notes)
    const n0 = (await page.evaluate(() => window.__dev.notes.length)), lit = (n) => call(page, 'link_shown_note', n);
    await dc('action', KEY, 4, 1, 0); await page.waitForTimeout(150);
    let note = -1; for (let n = 0; n < 128; n++) if (await lit(n)) { note = n; break; }
    assert(note >= 0, 'a key down on the FM-1 lights here');
    assert.equal(await call(page, 'midi_on', note), 0, 'and does not sound here');
    assert.equal(await page.evaluate(() => window.__dev.notes.length), n0, 'and nothing goes back to the FM-1');
    await dc('action', KEY, 4, 0, 0); await page.waitForTimeout(150);
    assert.equal(await lit(note), 0, 'let go there: dark here');
    await page.evaluate(() => { const d = window.__dev; d.D.HEAPU8.set([0x90, 70, 90], d.c('midi_buf', 'number', [])()); d.c('midi', null, ['number', 'number'])(3, performance.now() | 0); });   // (a note in on the FM-1, held)
    await page.waitForTimeout(150);
    assert.equal(await lit(70), 1, 'a note in on the FM-1 lights here too');
    while (await dc('track') !== tr0) await dc('action', 9, tr0 > await dc('track') ? 1 : -1, 0, 0);
    await dc('open_page', pg0);
    ok('a key played on the FM-1 lights here, silent, not sent back');
  }
  // bend and mod played here (MIDI in: pitch bend, CC 1) reach the device, and unlinking puts them back
  await page.evaluate(() => { window.funeMidi.msg([0xE0, 0x00, 0x60]); window.funeMidi.msg([0xB0, 1, 100]); });
  await page.waitForTimeout(150);
  const trk = await call(page, 'track');
  assert.notEqual(await dc('bend', trk), 0, 'a pitch bend played here bends there');
  assert.notEqual(await page.evaluate((t) => window.__dev.c('value', 'number', ['number', 'number'])(0, 0), trk), 0, 'the mod wheel moves Mod there');
  await page.evaluate(() => { window.funeMidi.msg([0xE0, 0x00, 0x40]); window.funeMidi.msg([0xB0, 1, 0]); });
  await page.waitForTimeout(150);
  assert.equal(await dc('bend', trk), 0, 'bend back at rest');
  // a change made behind the link's back: the CRC notices and this screen takes the device's song again
  await page.evaluate(() => { const D = window.__dev; D.c('link_on', null, ['number'])(0); });
  await dc('action', 11, 0, 7, 200);   // the device's tempo moved with the link's sender off
  await page.evaluate(() => { window.__dev.c('link_on', null, ['number'])(1); });
  assert.notEqual((await call(page, 'tempo')), await dc('tempo'), 'they differ for now');
  await page.waitForFunction(async () => window.fune.M.cwrap('kw_tempo', 'number', [])() === window.__dev.c('tempo', 'number', [])(), null, { timeout: 8000 });
  ok('a change the link missed is put right by the CRC');
  // the Plugins sheet on the Link's port: the list, the room, a .kpl dropped in and installed, switched off; nothing written while it plays
  await page.evaluate(() => window.funePlugins.open());
  await page.waitForFunction(() => window.funePlugins.state().dev, null, { timeout: 4000 });
  assert.equal(await page.evaluate(() => window.funePlugins.state().conn), 'link', 'the sheet uses the Link\'s port');
  await page.evaluate(async () => { const r = await fetch('fixtures/beep.kpl'); await window.funePlugins.takeFile(new File([await r.arrayBuffer()], 'beep.kpl')); });
  assert.equal(await page.evaluate(() => window.funePlugins.state().file), 'beep', 'the file is read');
  if (shotsAt) await page.screenshot({ path: join(shotsAt, 'desktop_plugins_file.png') });
  await page.click('#plugsheet .go');
  await page.waitForFunction(() => window.funePlugins.state().dev?.n === 1 && !window.funePlugins.state().busy, null, { timeout: 20000 });
  assert.equal(await page.evaluate(() => window.__dev.received.length), 4004, 'the image arrived whole');
  assert.equal(await page.locator('#plugsheet li').count(), 1, 'the list shows it');
  assert.match(await page.locator('#plugsheet li').innerText(), /BEEP/, 'by its name');
  await page.waitForTimeout(1900);
  if (shotsAt) await page.screenshot({ path: join(shotsAt, 'desktop_plugins_list.png') });
  await page.click('#plugsheet li .sw');
  await page.waitForFunction(() => window.funePlugins.state().dev?.plugs[0]?.on === false, null, { timeout: 4000 });
  await page.evaluate(() => { window.__dev.plugPlaying = 1; });
  await page.waitForFunction(() => window.funePlugins.state().playing === true, null, { timeout: 4000 });
  assert.equal(await page.locator('#plugsheet .stop').count(), 1, 'playing: the stop picture, no install');
  assert(await page.locator('#plugsheet li .sw').isDisabled(), 'playing: the switch waits');
  if (shotsAt) await page.screenshot({ path: join(shotsAt, 'desktop_plugins_playing.png') });
  await page.evaluate(() => { window.__dev.plugPlaying = 0; });
  await page.keyboard.press('Escape');
  assert.equal(await page.evaluate(() => window.funeLink.state()), 'on', 'closing the sheet keeps the Link');
  ok('plugins over the Link: listed, installed (' + 4004 + ' bytes), switched off, held while playing');
  // unplugging: the stream ends, this screen goes on alone
  await page.evaluate(() => window.funeMidi.msg([0x90, 66, 90])); await page.waitForTimeout(150);
  assert.notEqual(await dc('midi_on', 66), 0, 'a key is down when the cable goes');
  await page.evaluate(() => { window.__dev.out.close(); window.__dev.dtrLost(); });
  assert.equal(await dc('midi_on', 66), 0, 'the cable pulled: the FM-1 lets the key go');
  await page.waitForFunction(() => window.funeLink.state() !== 'on', null, { timeout: 4000 });
  await page.waitForTimeout(100);
  assert.equal(await call(page, 'link_is_on'), 0, 'the sender is off');
  assert.equal(await call(page, 'link_shown_note', 70), 0, 'and what the FM-1 held lit goes dark');
  ok('unplugged: this screen goes on, no note stuck on the FM-1');
  await page.evaluate(() => window.funeMidi.msg([0x80, 66, 0]));
  // linked again; a key down and the link switched off; and a key down with the host gone silent (3 s)
  await page.evaluate(() => window.funeLink.start(window.__dev.makePort()));
  await page.waitForFunction(() => window.funeLink.state() === 'on', null, { timeout: 8000 });
  await page.evaluate(() => window.funeMidi.msg([0x90, 64, 90])); await page.waitForTimeout(150);
  assert.notEqual(await dc('midi_on', 64), 0);
  await page.evaluate(() => { const b = document.querySelector('[aria-label="Link to an FM-1"]'); window.__marks = []; window.__mo = new MutationObserver(() => window.__marks.push(b.className)); window.__mo.observe(b, { attributes: true }); });
  await page.evaluate(() => window.funeLink.stop()); await page.waitForTimeout(300);
  assert.equal(await dc('midi_on', 64), 0, 'unlinking lets go every note the link turned on');
  assert.ok(!(await page.evaluate(() => { window.__mo.disconnect(); return window.__marks.join(' '); })).includes('lost'), 'switched off: never shown as a lost cable');
  await page.evaluate(() => window.funeMidi.msg([0x80, 64, 0]));
  await page.evaluate(() => window.funeLink.start(window.__dev.makePort()));
  await page.waitForFunction(() => window.funeLink.state() === 'on', null, { timeout: 8000 });
  await page.evaluate(() => window.funeMidi.msg([0x90, 65, 90])); await page.waitForTimeout(150);
  assert.notEqual(await dc('midi_on', 65), 0);
  await page.evaluate(() => window.funeLink.silence());   // (a hung page: no ping)
  await page.waitForTimeout(4200);
  assert.equal(await dc('midi_on', 65), 0, 'a host silent for 3 s: the FM-1 lets the key go');
  await page.evaluate(() => window.funeMidi.msg([0x80, 65, 0]));
  ok('a key down and the link switched off or the host silent: let go');
  await t.close();
  assert.deepEqual(errors, [], 'no errors');
  await ctx.close();
}

// ---------------------------------------------------------------- the desktop: keyboard and mouse, scenes, files, SAVE and reload, MIDI
{
  const { ctx, page, errors } = await open('desktop');
  await songIn(page);
  // the backquote held and a letter: a scene (the fixture song has scenes)
  await page.keyboard.down('`'); await page.waitForTimeout(40);
  assert.equal(await call(page, 'group_held'), 1, 'backquote holds Glo');
  const sceneKeys = ['q', 'w', 'e', 'r', 't', 'y', 'u', 'i'];
  let launched = -2;
  for (const k of sceneKeys) { await page.keyboard.press(k); await page.waitForTimeout(30); launched = await call(page, 'scene_now'); if (launched >= 0) break; }
  await page.keyboard.up('`'); await page.waitForTimeout(40);
  assert.equal(await call(page, 'group_held'), -1, 'backquote let go');
  assert(launched >= 0, 'GLO + a letter launches a scene');
  ok('scene ' + (launched + 1) + ' launched from the keyboard');
  // a click on the strip's square (SONG docks the strip): another scene
  await call(page, 'open_page', 4); await page.waitForTimeout(300);
  // MIDI bytes: a note on the track in hand reaches the audio, the clock (start) starts the transport only from a MIDI clock source
  await page.evaluate(() => { window.__notes = []; const f = window.fune.f, orig = f.take_note; f.take_note = () => { const n = orig(); if (n >= 0) window.__notes.push([(n >> 8) & 255, n & 255]); return n; }; });
  await call(page, 'select_track', 1);   // (a synth track in hand: the fixture's track 1 is a drum)
  await page.evaluate(() => window.funeMidi.msg([0x90, 64, 100]));
  await page.evaluate(() => window.funeMidi.msg([0x80, 64, 0]));
  const midiNotes = await page.evaluate(() => window.__notes.map(n => n.join(':')));
  assert(midiNotes.some(n => n.startsWith('64:')) && midiNotes.length >= 2, 'MIDI note on and off reach the audio: ' + midiNotes);
  ok('Web MIDI bytes: a note on and off');
  // SAVE: the same keys as the Mac app's (Cmd+S) then the actions, as the smoke test; the browser keeps it
  const id = n => page.evaluate(n => window.fune.M.cwrap('kw_action_id', 'number', ['number'])(n), n);
  const act = async (t, a, b) => page.evaluate(([t, a, b]) => window.fune.M.cwrap('kw_action', null, ['number', 'number', 'number', 'number'])(t, a, b, performance.now() | 0), [t, a, b]);
  await act(await id(19), 0, 0);   // SAVE
  await act(await id(11), 1, 1);   // K2 arms SAVE
  await act(await id(19), 0, 0);   // SAVE (OK): the NAME screen
  await act(await id(19), 0, 0);   // SAVE (OK): written
  const kept = await page.evaluate(() => localStorage.getItem('fune.slot.0.0'));
  assert(kept && kept.length > 100, 'the song is in localStorage');
  await page.reload(); await page.waitForFunction(() => window.fune && window.fune.f.frame); await page.waitForTimeout(300);
  const tempo = await call(page, 'tempo');
  assert(tempo >= 40 && tempo <= 240, 'the song loaded from storage after a reload (tempo ' + tempo + ')');
  assert.equal(await call(page, 'song_changed'), 0, 'and it is as saved');
  ok('SAVE, reload, loaded from the browser');
  // a file out and in
  const dl = page.waitForEvent('download');
  await page.click('#b-file'); await page.click('#f-out');
  const d = await dl; const path = await d.path(); const bytes = readFileSync(path);
  assert.equal(bytes.subarray(0, 4).toString(), 'KRSG', 'the file is a KRSG song');
  assert(d.suggestedFilename().endsWith('.fune'), 'named .fune (' + d.suggestedFilename() + ')');
  // change the tempo (a value key), import the file again: the tempo is the file's
  const t0 = await call(page, 'tempo');
  await page.evaluate(() => window.fune.M.cwrap('kw_action', null, ['number', 'number', 'number', 'number'])(window.fune.M.cwrap('kw_action_id', 'number', ['number'])(10), 5, 0, 0));
  await page.click('#b-file');
  await page.setInputFiles('#f-pick', path);
  await page.waitForTimeout(300);
  assert.equal(await call(page, 'tempo'), t0, 'the file imported gives the song back');
  const bad = join(here, 'dist/version.js');   // (a file that is not a song)
  await page.setInputFiles('#f-pick', bad); await page.waitForTimeout(200);
  assert((await page.textContent('#toast')).includes('Not a Fune file'), 'a file that is not a song is refused');
  ok('export and import of a .fune (' + bytes.length + ' bytes)');
  // tooltips: a mouse resting on a rail button for half a second
  await page.evaluate(() => { document.getElementById('toast').style.display = 'none'; });
  await page.hover('#b-glo'); await page.waitForTimeout(800);
  assert((await page.textContent('#tip')).startsWith('Glo'), 'the rail button says what it is');
  assert.equal(await page.evaluate(() => getComputedStyle(document.getElementById('tip')).display), 'block');
  if (shotsAt) await page.screenshot({ path: join(shotsAt, 'desktop_tooltip.png') });
  await page.mouse.move(700, 500); await page.waitForTimeout(100);
  assert.equal(await page.evaluate(() => getComputedStyle(document.getElementById('tip')).display), 'none', 'and goes when the pointer moves');
  ok('tooltips: a mouse at rest names a control');
  // the rest of the main pages, for the owner's eyes
  assert.deepEqual(errors, [], 'no errors');
  await ctx.close();
}

// ---------------------------------------------------------------- the desktop's mouse and keys
{
  const { ctx, page, errors } = await open('desktop');
  await songIn(page);
  const K = { param: await call(page, 'node_kind', 0), track: await call(page, 'node_kind', 1), step: await call(page, 'node_kind', 2) };
  const P = { sound: await call(page, 'page_id', 0), mixer: await call(page, 'page_id', 1), tracks: await call(page, 'page_id', 2) };
  const settle = () => page.waitForTimeout(120);
  const node = async (kind, i) => { const x = await call(page, 'node_at', kind, i, 0), y = await call(page, 'node_at', kind, i, 1); return x < 0 ? null : units(page, x, y); };
  // D1: a double click on a track (a mixer strip's name, a TRACKS tile, a tracker column's head) opens its Sound; a single click only takes it
  await call(page, 'select_track', 0); await call(page, 'open_page', P.mixer); await page.waitForTimeout(250);
  let at = await node(K.track, 2); assert(at, 'the mixer has track 3\'s strip');
  await page.mouse.click(at[0], at[1]); await settle();
  assert.equal(await call(page, 'track_now'), 2, 'a click on a strip takes its track');
  assert.equal(await call(page, 'page'), P.mixer, 'and stays on the mixer');
  await page.waitForTimeout(450);
  at = await node(K.track, 1); await page.mouse.dblclick(at[0], at[1]); await settle();
  assert.equal(await call(page, 'page'), P.sound, 'a double click on a strip: its Sound');
  assert.equal(await call(page, 'track_now'), 1, 'of that track');
  await call(page, 'open_page', P.tracks); await page.waitForTimeout(250);
  at = await node(K.track, 3); assert(at, 'TRACKS has the fourth tile');
  await page.mouse.dblclick(at[0], at[1]); await settle();
  assert.equal(await call(page, 'page'), P.sound, 'a double click on a tile: its Sound');
  assert.equal(await call(page, 'track_now'), 3, 'of that tile\'s track');
  await call(page, 'select_track', 0); await call(page, 'open_tracker'); await page.waitForTimeout(250);
  const hx = await call(page, 'rows_head_at', 2, 0), hy = await call(page, 'rows_head_at', 2, 1);
  assert(hx >= 0, 'the tracker shows track 3\'s column'); at = await units(page, hx, hy);
  await page.mouse.click(at[0], at[1]); await settle();
  assert.equal(await call(page, 'track_now'), 2, 'a click on a tracker head takes its track');
  await page.waitForTimeout(450);
  await page.mouse.dblclick(at[0], at[1]); await settle();
  assert.equal(await call(page, 'page'), P.sound, 'a double click on a tracker head: its Sound');
  ok('D1: a double click on a strip, a tile, a tracker head opens that track\'s Sound');
  // D3: a double click on a card: its default; Shift drags and wheels finely
  await call(page, 'select_track', 1); await call(page, 'open_page', P.sound); await page.waitForTimeout(250);
  const item = 0, vx = await call(page, 'node_at', K.param, item, 0), vy = await call(page, 'node_at', K.param, item, 1), wide = await call(page, 'node_wide', K.param, item);
  assert(vx >= 0, 'SOUND has its first card');
  const [cx, cy] = await units(page, vx, vy), val = () => call(page, 'value', P.sound, item);
  await page.mouse.dblclick(cx, cy); await settle();
  const def = await val();
  const drag = async (shift, units_) => {   // a drag of `units_` along the card's way (up, or right for a wide card), a unit at a time
    const [x1, y1] = await units(page, vx + (wide ? units_ : 0), vy - (wide ? 0 : units_)), n = Math.abs(units_);
    if (shift) await page.keyboard.down('Shift');
    await page.mouse.move(cx, cy); await page.mouse.down();
    for (let i = 1; i <= n; i++) await page.mouse.move(cx + (x1 - cx) * i / n, cy + (y1 - cy) * i / n);
    await page.mouse.up();
    if (shift) await page.keyboard.up('Shift');
    await settle();
  };
  const v0 = await val(); await drag(false, def > 60 ? -32 : 32); const moved = Math.abs(await val() - v0);
  await page.waitForTimeout(450); await page.mouse.dblclick(cx, cy); await settle();
  assert.equal(await val(), def, 'a double click puts the card back at its default');
  await page.waitForTimeout(450);
  const v1 = await val(); await drag(true, def > 60 ? -32 : 32); const fineMoved = Math.abs(await val() - v1);
  assert(moved > 0 && fineMoved > 0 && fineMoved < moved, 'Shift drags finely (' + fineMoved + ' against ' + moved + ')');
  await page.waitForTimeout(450); await page.mouse.dblclick(cx, cy); await settle();
  await page.mouse.move(cx, cy); const w0 = await val(), dir = def > 60 ? 100 : -100;
  for (let i = 0; i < 4; i++) { await page.mouse.wheel(0, dir); await page.waitForTimeout(30); }
  const wheelMoved = Math.abs(await val() - w0);
  await page.mouse.dblclick(cx, cy); await settle(); const w1 = await val();
  await page.keyboard.down('Shift');
  for (let i = 0; i < 4; i++) { await page.mouse.wheel(0, dir); await page.waitForTimeout(30); }
  await page.keyboard.up('Shift');
  const fineWheel = Math.abs(await val() - w1);
  assert(wheelMoved >= 2 && fineWheel >= 1 && fineWheel < wheelMoved, 'Shift wheels finely (' + fineWheel + ' against ' + wheelMoved + ')');
  ok('D3: double click to the default, Shift drags (' + fineMoved + '/' + moved + ') and wheels (' + fineWheel + '/' + wheelMoved + ') finely');
  // D9: over a card the wheel's mark (its edge lit), over a mixer knob a ring, over a step none; a rail button lighter
  await page.mouse.move(cx, cy); await settle();
  assert.equal(await call(page, 'hover_wheel'), 1, 'over a card: the wheel\'s mark');
  if (shotsAt) await page.screenshot({ path: join(shotsAt, 'desktop_hover_card.png') });
  await call(page, 'open_page', P.mixer); await page.waitForTimeout(250);
  const kx = await call(page, 'mix_ctl_at', 1, 1, 0), ky = await call(page, 'mix_ctl_at', 1, 1, 1);
  assert(kx >= 0, 'the mixer\'s pan knob'); at = await units(page, kx, ky);
  await page.mouse.move(at[0], at[1]); await settle();
  assert.equal(await call(page, 'hover_wheel'), 2, 'over the strip in hand\'s knob: its ring');
  if (shotsAt) await page.screenshot({ path: join(shotsAt, 'desktop_hover_knob.png') });
  await call(page, 'open_page', 1); await page.waitForTimeout(250);
  at = await node(K.step, 0);
  if (at) { await page.mouse.move(at[0], at[1]); await settle(); assert.equal(await call(page, 'hover_wheel'), 0, 'over a step: a press, no wheel'); }
  const bg = () => page.evaluate(() => getComputedStyle(document.getElementById('t-fx')).backgroundColor);
  await page.mouse.move(5, 890); const bg0 = await bg();
  await page.hover('#t-fx'); await settle();
  assert.notEqual(await bg(), bg0, 'a rail button is lighter under the mouse');
  ok('D9: hover marks: a card\'s edge, a knob\'s ring, a rail button');
  // D8: Esc closes, Tab and Shift+Tab walk the page tabs, Cmd+number takes a track
  await page.mouse.move(700, 880);
  await call(page, 'open_page', P.mixer); await settle();
  await page.keyboard.press('Tab'); await settle();
  assert.equal(await page.evaluate(() => document.querySelector('#rail .lit') && document.querySelector('#rail .lit').id), 'b-seq', 'Tab: the next tab (Seq)');
  await page.keyboard.press('Tab'); await settle();
  assert.equal(await call(page, 'page'), P.sound, 'Tab again: Sound');
  await page.keyboard.press('Shift+Tab'); await page.keyboard.press('Shift+Tab'); await settle();
  assert.equal(await page.evaluate(() => document.querySelector('#rail .lit').id), 'b-home', 'Shift+Tab twice: back to Home');
  await page.keyboard.press('0'); await settle();
  assert.equal(await call(page, 'menu_is_open'), 1, '0 opens the page list');
  await page.keyboard.press('Escape'); await settle();
  assert.equal(await call(page, 'menu_is_open'), 0, 'Esc closes it');
  await page.click('#b-live'); await settle();
  assert.equal(await call(page, 'live', -1), 1, 'Live is up');
  await page.keyboard.press('Escape'); await page.waitForTimeout(200);
  assert.equal(await call(page, 'live', -1), 0, 'Esc closes Live');
  assert.equal(await page.evaluate(() => document.getElementById('b-live').classList.contains('on')), false, 'and its button goes out');
  await page.click('#b-file'); await page.keyboard.press('Escape'); await settle();
  assert.equal(await page.evaluate(() => document.getElementById('filemenu').classList.contains('open')), false, 'Esc closes the file menu');
  await page.keyboard.press('Meta+3'); await settle();
  assert.equal(await call(page, 'track_now'), 2, 'Cmd+3: the third track');
  await page.keyboard.press('Control+2'); await settle();
  assert.equal(await call(page, 'track_now'), 1, 'Ctrl+2: the second');
  ok('D8: Esc closes, Tab walks the tabs, Cmd+number takes a track');
  assert.deepEqual(errors, [], 'no errors');
  await ctx.close();
}

// ---------------------------------------------------------------- the desktop: names in place, the right click's menu, steps painted (D2 D4 D5)
{
  const { ctx, page, errors } = await open('desktop');
  await songIn(page);
  const K = { param: await call(page, 'node_kind', 0), track: await call(page, 'node_kind', 1), step: await call(page, 'node_kind', 2) };
  const P = { sound: await call(page, 'page_id', 0), mixer: await call(page, 'page_id', 1) };
  const settle = () => page.waitForTimeout(150);
  const node = async (kind, i) => { const x = await call(page, 'node_at', kind, i, 0), y = await call(page, 'node_at', kind, i, 1); return x < 0 ? null : units(page, x, y); };
  const shown = () => page.evaluate(() => getComputedStyle(document.getElementById('rename')).display !== 'none');
  // D2: the preset's name in the header, double clicked: written in place; Enter keeps it, Esc lets it go
  await call(page, 'select_track', 1); await call(page, 'open_page', P.sound); await settle();
  const before = await str(page, 'track_preset', 1);
  let at = await units(page, await call(page, 'name_at', 0, 0), await call(page, 'name_at', 0, 1));
  await page.mouse.dblclick(at[0], at[1]); await settle();
  assert(await shown(), 'a double click on the preset\'s name: a field over it');
  assert.equal(await call(page, 'popup_open'), 0, 'and no list');
  await page.keyboard.press('Meta+a'); await page.keyboard.type('bass 7'); await page.keyboard.press('Escape'); await settle();
  assert(!(await shown()), 'Esc: the field goes');
  assert.equal(await str(page, 'track_preset', 1), before, 'and the name is as it was');
  await page.mouse.dblclick(at[0], at[1]); await settle();
  await page.keyboard.press('Meta+a'); await page.keyboard.type('bass 7!'); await page.keyboard.press('Enter'); await settle();
  assert.equal(await str(page, 'track_preset', 1), 'BASS 7', 'Enter: the name kept (capitals, the letters a name takes)');
  if (shotsAt) { await page.mouse.dblclick(at[0], at[1]); await settle(); await page.screenshot({ path: join(shotsAt, 'desktop_rename.png') }); await page.keyboard.press('Escape'); await settle(); }
  // the song's name on SAVE's sheet
  await call(page, 'open_page', P.mixer); await page.keyboard.press('Meta+s'); await settle();   // (on a sound page SAVE opens on Sound)
  const sx = await call(page, 'name_at', 1, 0), sy = await call(page, 'name_at', 1, 1);
  assert(sx >= 0, 'SAVE shows the song\'s name');
  at = await units(page, sx, sy);
  await page.mouse.dblclick(at[0], at[1]); await settle();
  assert(await shown(), 'the song\'s name on SAVE: a field (' + sx + ',' + sy + ')');
  await page.keyboard.press('Meta+a'); await page.keyboard.type('night run'); await page.keyboard.press('Enter'); await settle();
  assert.equal(await str(page, 'file_name'), 'NIGHT RUN', 'the song is named');
  await page.keyboard.press('Escape'); await settle();
  ok('D2: the preset\'s and the song\'s names written in place (Enter keeps, Esc lets go)');
  // D4: a right click on a track: Name, Copy, Paste, Duplicate, Clear, Mute, Solo
  await call(page, 'open_page', P.mixer); await settle();
  at = await node(K.track, 2);
  await page.mouse.click(at[0], at[1], { button: 'right' }); await settle();
  assert.equal(await call(page, 'popup_open'), 1, 'a right click on a strip: its menu');
  if (shotsAt) await page.screenshot({ path: join(shotsAt, 'desktop_track_menu.png') });
  const rows = await page.evaluate(() => { const M = window.fune.M, out = []; for (let i = 0; i < 40; i++) out.push(M.UTF8ToString(M.cwrap('kw_popup_label', 'number', ['number'])(i))); return out; });
  for (const w of ['Name', 'Copy sound', 'Paste sound', 'Clear notes', 'Mute', 'Solo']) assert(rows.includes(w), 'the menu has ' + w + ': ' + rows);
  assert(rows.some(r => r.startsWith('Duplicate')), 'and Duplicate');
  const clickRow = async (label) => { const i = rows.indexOf(label); const p = await units(page, await call(page, 'popup_row', i, 0), await call(page, 'popup_row', i, 1)); await page.mouse.click(p[0], p[1]); await settle(); };
  await clickRow('Mute');
  assert.equal(await call(page, 'track_muted', 2), 1, 'Mute: the track is muted');
  await page.mouse.click(at[0], at[1], { button: 'right' }); await settle(); await clickRow('Mute');
  assert.equal(await call(page, 'track_muted', 2), 0, 'again: not');
  await page.mouse.click(at[0], at[1], { button: 'right' }); await settle(); await clickRow('Name');
  assert(await shown(), 'Name: a field over the strip\'s name');
  await page.keyboard.press('Meta+a'); await page.keyboard.type('keys'); await page.keyboard.press('Enter'); await settle();
  assert.equal(await str(page, 'track_preset', 2), 'KEYS', 'the track named');
  // a card's menu keeps its rows (default, copy, paste)
  await call(page, 'open_page', P.sound); await settle();
  at = await node(K.param, 0);
  await page.mouse.click(at[0], at[1], { button: 'right' }); await settle();
  const crow = await page.evaluate(() => { const M = window.fune.M, out = []; for (let i = 0; i < 40; i++) out.push(M.UTF8ToString(M.cwrap('kw_popup_label', 'number', ['number'])(i))); return out; });
  assert(crow.includes('Reset to default') && crow.includes('Copy value') && crow.includes('Paste value'), 'a card: default, copy, paste: ' + crow);
  await page.keyboard.press('Escape'); await settle();
  assert.equal(await call(page, 'popup_open'), 0, 'Esc closes the menu');
  ok('D4: the right click\'s menu on a track (Name, Copy, Paste, Duplicate, Clear, Mute, Solo) and on a card');
  // D5: steps painted by a drag (the first step's opposite), a Shift click for a range
  await call(page, 'select_track', 1); await call(page, 'open_page', 1); await settle();
  await call(page, 'clear_steps');
  const s0 = await node(K.step, 0), s5 = await node(K.step, 5);
  assert(s0 && s5, 'STEP shows its steps');
  await page.mouse.move(s0[0], s0[1]); await page.mouse.down();
  for (let i = 1; i <= 10; i++) await page.mouse.move(s0[0] + (s5[0] - s0[0]) * i / 10, s0[1] + (s5[1] - s0[1]) * i / 10);
  await page.mouse.up(); await settle();
  for (let i = 0; i <= 5; i++) assert.equal(await call(page, 'step_on', i), 1, 'painted on: step ' + (i + 1));
  await page.waitForTimeout(450);
  await page.mouse.move(s0[0], s0[1]); await page.mouse.down();
  for (let i = 1; i <= 10; i++) await page.mouse.move(s0[0] + (s5[0] - s0[0]) * i / 10 * 0.6, s0[1] + (s5[1] - s0[1]) * i / 10 * 0.6);
  await page.mouse.up(); await settle();
  assert.equal(await call(page, 'step_on', 0), 0, 'from an on step: painted off');
  assert.equal(await call(page, 'step_on', 5), 1, 'only as far as the drag went');
  await call(page, 'clear_steps'); await page.waitForTimeout(450);
  const s2 = await node(K.step, 2), s9 = await node(K.step, 9);
  await page.mouse.click(s2[0], s2[1]); await settle();
  await page.keyboard.down('Shift'); await page.mouse.click(s9[0], s9[1]); await page.keyboard.up('Shift'); await settle();
  for (let i = 0; i < 16; i++) assert.equal(await call(page, 'step_on', i), i >= 2 && i <= 9 ? 1 : 0, 'Shift-click: steps 3..10 on (step ' + (i + 1) + ')');
  ok('D5: steps painted by a drag, a Shift click fills the range');
  assert.deepEqual(errors, [], 'no errors');
  await ctx.close();
}

// ---------------------------------------------------------------- the desktop's piano roll (D6): drag, size, a frame, Delete, Cmd+A, Cmd+D, the arrows
{
  const { ctx, page, errors } = await open('desktop');
  await songIn(page);
  const settle = () => page.waitForTimeout(150);
  await call(page, 'select_track', 1); await call(page, 'open_page', 3); await settle();
  await call(page, 'clear_steps'); await settle();
  const cell = async (st, n) => { const x = await call(page, 'roll_cell_at', st, n, 0), y = await call(page, 'roll_cell_at', st, n, 1); assert(x >= 0, 'cell ' + st + ',' + n + ' in view'); return units(page, x, y); };
  const notes = () => call(page, 'roll_notes', 0), steps = () => call(page, 'roll_notes', 1), pitches = () => call(page, 'roll_notes', 2);
  // the rows in view: pick a pitch near the middle of what is drawn
  let base = -1; for (let n = 40; n < 90 && base < 0; n++) if (await call(page, 'roll_cell_at', 0, n, 0) >= 0 && await call(page, 'roll_cell_at', 0, n + 14, 0) >= 0) base = n;
  assert(base >= 0, 'ROLL shows 15 rows');
  // a click on the empty grid: a note, selected
  for (const [st, d] of [[0, 0], [2, 2], [4, 4]]) { const [x, y] = await cell(st, base + d); await page.mouse.click(x, y); await page.waitForTimeout(80); }
  await page.waitForTimeout(450);
  assert.equal(await notes(), 3, 'three clicks: three notes');
  assert.equal(await call(page, 'roll_selected'), 1, 'the last one selected');
  // a click on a note selects it (a mouse does not take it away)
  let [x, y] = await cell(0, base); await page.mouse.click(x, y); await settle();
  assert.equal(await notes(), 3, 'a click on a note keeps it');
  // a frame round two of them, then a drag moves both
  const [fx0, fy0] = await cell(1, base + 5), [fx1, fy1] = await cell(5, base + 1);
  await page.waitForTimeout(450);
  await page.mouse.move(fx0, fy0); await page.mouse.down(); await page.mouse.move(fx1, fy1, { steps: 6 }); await page.mouse.up(); await settle();
  assert.equal(await call(page, 'roll_selected'), 2, 'the frame selects the notes it touches');
  if (shotsAt) await page.screenshot({ path: join(shotsAt, 'desktop_roll_select.png') });
  const s0 = await steps(), p0 = await pitches();
  [x, y] = await cell(2, base + 2); const [x2, y2] = await cell(5, base + 3);
  await page.waitForTimeout(450);
  await page.mouse.move(x, y); await page.mouse.down(); await page.mouse.move(x2, y2, { steps: 6 }); await page.mouse.up(); await settle();
  assert.equal(await steps(), s0 + 6, 'a drag moves both three steps on');
  assert.equal(await pitches(), p0 + 2, 'and a semitone up');
  // the arrows: a step, a semitone, Shift: an octave
  await page.keyboard.press('ArrowLeft'); await settle();
  assert.equal(await steps(), s0 + 4, 'Left: a step earlier');
  await page.keyboard.press('Shift+ArrowDown'); await settle();
  assert.equal(await pitches(), p0 + 2 - 24, 'Shift+Down: an octave down');
  // Cmd+D: the selection again after it; Delete; Cmd+A
  await page.keyboard.press('Meta+d'); await settle();
  assert.equal(await notes(), 5, 'Cmd+D: two more');
  assert.equal(await call(page, 'roll_selected'), 2, 'the copies selected');
  await page.keyboard.press('Delete'); await settle();
  assert.equal(await notes(), 3, 'Delete: the copies gone');
  await page.keyboard.press('Meta+a'); await settle();
  assert.equal(await call(page, 'roll_selected'), 3, 'Cmd+A: every note of the pattern');
  await page.keyboard.press('Escape'); await settle();
  assert.equal(await call(page, 'roll_selected'), 0, 'Esc: none selected');
  // the right end of a note sized
  const before = await notes(), len0 = await call(page, 'roll_notes', 3);
  [x, y] = await cell(0, base); const [rx] = await cell(1, base), cw = rx - x;
  await page.waitForTimeout(450);
  await page.mouse.move(x + cw * 0.42, y); await page.mouse.down(); await page.mouse.move(x + cw * 2.4, y, { steps: 5 }); await page.mouse.up(); await settle();
  assert.equal(await notes(), before, 'sizing keeps the notes');
  assert(await call(page, 'roll_notes', 3) > len0, 'and the right end dragged makes it longer');
  ok('D6: ROLL by mouse: click, frame, drag, arrows, Cmd+D, Delete, Cmd+A, Esc');
  assert.deepEqual(errors, [], 'no errors');
  await ctx.close();
}

// ---------------------------------------------------------------- the desktop's undo (D7): Cmd+Z as often as you like, Cmd+Shift+Z forward
{
  const { ctx, page, errors } = await open('desktop');
  await songIn(page);
  const settle = () => page.waitForTimeout(150);
  const PARAM = await call(page, 'node_kind', 0), SOUND = await call(page, 'page_id', 0);
  await call(page, 'select_track', 1); await call(page, 'open_page', SOUND); await settle();
  const vx = await call(page, 'node_at', PARAM, 0, 0), vy = await call(page, 'node_at', PARAM, 0, 1), [cx, cy] = await units(page, vx, vy);
  const val = () => call(page, 'value', SOUND, 0);
  const v0 = await val();
  await page.mouse.move(cx, cy);
  const dir = v0 > 60 ? 100 : -100;
  for (let i = 0; i < 4; i++) { await page.mouse.wheel(0, dir); await page.waitForTimeout(30); }   // (one turn)
  const v1 = await val();
  await page.waitForTimeout(1500);
  for (let i = 0; i < 3; i++) { await page.mouse.wheel(0, dir); await page.waitForTimeout(30); }   // (a second turn, later)
  const v2 = await val();
  assert(v1 !== v0 && v2 !== v1, 'two turns: ' + [v0, v1, v2]);
  await page.mouse.move(700, 880);
  await page.keyboard.press('Meta+z'); await settle();
  assert.equal(await val(), v1, 'Cmd+Z: the second turn undone, all of it');
  await page.keyboard.press('Meta+z'); await settle();
  assert.equal(await val(), v0, 'Cmd+Z again: the first');
  await page.keyboard.press('Meta+Shift+z'); await settle();
  assert.equal(await val(), v1, 'Cmd+Shift+Z: forward');
  // a step too, whatever page is in hand when it is undone
  await call(page, 'open_page', 1); await settle(); await call(page, 'clear_steps'); await settle();
  const s0 = await call(page, 'node_at', await call(page, 'node_kind', 2), 4, 0), s0y = await call(page, 'node_at', await call(page, 'node_kind', 2), 4, 1);
  const [sx, sy] = await units(page, s0, s0y);
  await page.mouse.click(sx, sy); await settle();
  assert.equal(await call(page, 'step_on', 4), 1, 'a step on');
  await call(page, 'open_page', SOUND); await settle();
  await page.keyboard.press('Meta+z'); await settle();
  assert.equal(await call(page, 'step_on', 4), 0, 'Cmd+Z on another page: the step off again');
  ok('D7: Cmd+Z a step back each time (a turn, a step), Cmd+Shift+Z forward');
  assert.deepEqual(errors, [], 'no errors');
  await ctx.close();
}

// ---------------------------------------------------------------- the desktop: a preset file dropped on a track goes into it (D10)
{
  const { ctx, page, errors } = await open('desktop');
  await songIn(page);
  const settle = () => page.waitForTimeout(200);
  const TRACK = await call(page, 'node_kind', 1), MIXER = await call(page, 'page_id', 1);
  // track 2's sound as a preset file (the bytes SAVE keeps), named
  await call(page, 'select_track', 1);
  const bytes = await page.evaluate(() => { const M = window.fune.M, n = M.cwrap('kw_preset_export', 'number', [])(); return Array.from(M.HEAPU8.slice(M.cwrap('kw_xbuf', 'number', [])(), M.cwrap('kw_xbuf', 'number', [])() + n)); });
  assert(bytes.length > 8 && String.fromCharCode(...bytes.slice(0, 4)) === 'KRSP', 'a preset file');
  const eng0 = await call(page, 'track_engine', 0), eng1 = await call(page, 'track_engine', 1), eng3 = await call(page, 'track_engine', 3);
  assert.notEqual(eng1, eng3, 'tracks 2 and 4 have other engines');
  await call(page, 'select_track', 0); await call(page, 'open_page', MIXER); await settle();
  const x = await call(page, 'node_at', TRACK, 3, 0), y = await call(page, 'node_at', TRACK, 3, 1), [px, py] = await units(page, x, y);
  const drop = (type) => page.evaluate(([b, px, py, type]) => {
    const dt = new DataTransfer(); dt.items.add(new File([new Uint8Array(b)], 'BASS.fune'));
    document.getElementById('screen').dispatchEvent(new DragEvent(type, { bubbles: true, cancelable: true, clientX: px, clientY: py, dataTransfer: dt }));
  }, [bytes, px, py, type]);
  await drop('dragover'); await settle();
  assert.equal(await call(page, 'hover_wheel'), 0, 'dragged over a strip: its name lit (a press, not a wheel)');
  await drop('drop'); await page.waitForTimeout(400);
  assert.equal(await call(page, 'track_engine', 3), eng1, 'the preset went into track 4 (its engine with it)');
  assert.equal(await call(page, 'track_now'), 3, 'and track 4 is in hand');
  assert.equal(await call(page, 'track_engine', 0), eng0, 'track 1 (in hand before) as it was');
  assert((await page.textContent('#toast')).includes('track 4'), 'the toast names the track');
  ok('D10: a preset file dropped on a track goes into that track');
  assert.deepEqual(errors, [], 'no errors');
  await ctx.close();
}

// ---------------------------------------------------------------- Live FX: the Live page, fingers on its pad (Low and Repeat picked at first)
for (const size of ['desktop', 'phone']) {
  const { ctx, page, errors } = await open(size);
  await songIn(page);
  const U = await page.evaluate(() => window.fune.U());
  const touch = SIZES[size][2];
  const tap = (x, y) => touch ? page.touchscreen.tap(x, y) : page.mouse.click(x, y);
  const [playX, playY] = await units(page, U.w - 27, U.h - 160 + 20);
  await tap(playX, playY); await page.waitForTimeout(300);
  const lv = await page.evaluate(() => { const r = document.getElementById('b-live').getBoundingClientRect(); return [r.left + r.width / 2, r.top + r.height / 2]; });
  await tap(lv[0], lv[1]); await page.waitForTimeout(300);
  assert.equal(await call(page, 'live', -1), 1, size + ': Live opens its page');
  if (shotsAt) { await page.waitForTimeout(1800); await page.screenshot({ path: join(shotsAt, size + '_live.png') }); }
  const pw = U.w - 60, y = r => 40 + 265 * (2 * r + 1) / 10;   // (the pad: the page's width, five rows of rates down it)
  const [ax, ay] = await units(page, pw * 0.72, y(2)), [bx, by] = await units(page, pw * 0.38, y(1));
  if (touch) {
    const t = await touchHold(page);
    await t.down(1, ax, ay); await page.waitForTimeout(150);
    assert.equal(await call(page, 'live_on'), 1, 'a finger on the pad: Low plays');
    await t.down(2, bx, by); await page.waitForTimeout(150);
    assert.equal(await call(page, 'live_on'), 1 | 8, 'a second finger: Repeat too');
    if (shotsAt) { await page.waitForTimeout(900); await page.screenshot({ path: join(shotsAt, size + '_live_two.png') }); }
    await t.up(2); await t.up(1); await page.waitForTimeout(150); await t.close();
  } else {
    await page.mouse.move(ax, ay); await page.mouse.down(); await page.waitForTimeout(150);
    assert.equal(await call(page, 'live_on'), 1, 'the mouse held on the pad: Low plays');
    await page.mouse.move(ax - 40, ay, { steps: 4 }); await page.waitForTimeout(100);
    if (shotsAt) { await page.waitForTimeout(900); await page.screenshot({ path: join(shotsAt, size + '_live_one.png') }); }
    await page.mouse.up(); await page.waitForTimeout(150);
  }
  assert.equal(await call(page, 'live_on'), 0, size + ': let go: nothing plays');
  await tap(lv[0], lv[1]); await page.waitForTimeout(200);
  assert.equal(await call(page, 'live', -1), 0, size + ': Live again closes it');
  assert.deepEqual(errors, [], size + ': no errors in the console');
  ok('Live page ' + size + ': the pad plays the picked effects, let go they stop');
  await ctx.close();
}

// ---------------------------------------------------------------- screenshots of the main pages at each size
if (shotsAt) {
  const PAGES = [['mixer', 10, null], ['tracks', 17, null], ['step', 1, null], ['roll', 3, null], ['song', 4, null], ['sound', 5, 0], ['edit', 18, 0], ['lfo', 13, 0], ['fx', 9, null], ['arp', 14, null], ['tracker', -1, null]];
  for (const size of Object.keys(SIZES)) {
    const { ctx, page } = await open(size);
    await songIn(page);
    const eng = await page.evaluate(() => { const M = window.fune.M, n = M.cwrap('kw_engine_count', 'number', [])(); for (let i = 0; i < n; i++) if (M.UTF8ToString(M.cwrap('kw_engine_name', 'number', ['number'])(i)).toLowerCase().includes('formant')) return i; return -1; });
    for (const [name, pg, formant] of PAGES) {
      if (formant === 0 && eng >= 0) await call(page, 'set_track_engine', 3, eng), await call(page, 'select_track', 3);
      if (pg < 0) { await call(page, 'select_track', 0); await call(page, 'open_tracker'); } else await call(page, 'open_page', pg);
      await page.waitForTimeout(350);
      await page.screenshot({ path: join(shotsAt, size + '_' + name + (formant === 0 ? '_formant' : '') + '.png') });
    }
    // LOFI's SOUND (the chip's own screen) and ORGAN's (its wood panel, a value under each knob)
    for (const want of ['lofi', 'organ']) {
      const eng = await page.evaluate((w) => { const M = window.fune.M, n = M.cwrap('kw_engine_count', 'number', [])(); for (let i = 0; i < n; i++) if (M.UTF8ToString(M.cwrap('kw_engine_name', 'number', ['number'])(i)).toLowerCase() === w) return i; return -1; }, want);
      if (eng >= 0) {
        await call(page, 'set_track_engine', 2, eng); await call(page, 'select_track', 2); await call(page, 'open_page', 5); await page.waitForTimeout(350);
        await page.screenshot({ path: join(shotsAt, size + '_sound_' + want + '.png') });
      }
    }
    // a held step (a lock on it, its marks), the keys with a scale on, a drum track's pads with a lane muted
    {
      const act = (t, a, b) => page.evaluate(([t, a, b]) => { const M = window.fune.M; M.cwrap('kw_action', null, ['number', 'number', 'number', 'number'])(M.cwrap('kw_action_id', 'number', ['number'])(t), a, b, performance.now() | 0); }, [t, a, b]);
      await call(page, 'select_track', 0); await call(page, 'open_page', 1); await page.waitForTimeout(200);
      await act(31, 2, 1); await act(11, 0, 3); await page.waitForTimeout(300);
      await page.screenshot({ path: join(shotsAt, size + '_step_held.png') });
      await act(31, 2, 0);
      await call(page, 'select_track', 1); await call(page, 'open_page', 15); await page.waitForTimeout(150);
      await act(11, 2, 1); await act(11, 1, 1); await page.waitForTimeout(300);   // SCL: QNT on (Snap), a scale
      await page.screenshot({ path: join(shotsAt, size + '_scale_keys.png') });
      const drum = await page.evaluate(() => { const M = window.fune.M, n = M.cwrap('kw_engine_count', 'number', [])(); for (let i = 0; i < n; i++) if (M.UTF8ToString(M.cwrap('kw_engine_name', 'number', ['number'])(i)).toLowerCase() === 'drum') return i; return -1; });
      if (drum >= 0) {
        await call(page, 'set_track_engine', 3, drum); await call(page, 'select_track', 3); await call(page, 'open_page', 2); await page.waitForTimeout(300);
        await call(page, 'hold', 0, 1, performance.now() | 0); await act(22, 17, 1); await act(22, 18, 1); await call(page, 'hold', 0, 0, performance.now() | 0);   // Seq held and two pads
        await page.waitForTimeout(300);
        await page.screenshot({ path: join(shotsAt, size + '_drum_mutes.png') });
      }
    }
    // the sheets: the page list, the tools (on SONG), Glo held (the strip, over the mixer)
    const U = await page.evaluate(() => window.fune.U());
    const tap = (x, y) => SIZES[size][2] ? page.touchscreen.tap(x, y) : page.mouse.click(x, y);
    const at = async (ux, uy) => { const [x, y] = await units(page, ux, uy); return [x, y]; };
    await call(page, 'open_page', 10); await page.waitForTimeout(200);
    const t = await touchHold(page);
    const gl = await page.evaluate(() => { const r = document.getElementById('b-glo').getBoundingClientRect(); return [r.left + r.width / 2, r.top + r.height / 2]; });
    await t.down(1, gl[0], gl[1]); await page.waitForTimeout(700);
    await page.screenshot({ path: join(shotsAt, size + '_glo_strip.png') });
    await t.up(1); await page.waitForTimeout(300);
    const [bx, by] = await at(U.w - 27, U.h - 160 + 20 + 3 * 23), [tx, ty] = await at(U.w - 27, U.h - 160 + 20 + 4 * 23);
    await tap(bx, by); await page.waitForTimeout(400);
    await page.screenshot({ path: join(shotsAt, size + '_page_list.png') });
    await tap(bx, by); await page.waitForTimeout(300);
    await call(page, 'open_page', 4); await page.waitForTimeout(200);
    await tap(tx, ty); await page.waitForTimeout(400);
    await page.screenshot({ path: join(shotsAt, size + '_song_tools.png') });
    await t.close();
    await ctx.close();
  }
}
await browser.close(); srv.close();
console.log('web e2e test: OK (' + ran + ' checks)');
