// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
// The Library of the web app: the official plugin catalog (hugelton/fune-plugins, built by its tools/catalog.py) as cards: a
// picture of its screens, its name, author, licence, words (English or Japanese, as the browser), the devices it runs on, what it
// costs the FM-1, a sound to hear; filtered by kind and tag. "Install to FM-1" hands the image to the Plugins sheet
// (fm1_plugins_sheet.js, P1: the room checked first, the FM-1 linked or on its own port).
// Nothing from the catalog is used unchecked: index.json must carry a valid ECDSA P-256 signature (index.json.sig) by a key built
// in here, its serial must not go back, and every file fetched must have the size and SHA-256 the index says (WebCrypto).
// Reached from the file mark's menu (a "Library" button this adds) and, on a tablet or a desktop, a shelf mark in the rail.
import { parseKpl } from "./fm1_plugins.js";

/* ---- the one place that says where the catalog is and whom to trust ---- */
const LOCAL = ["localhost", "127.0.0.1", "[::1]", "::1"].includes(location.hostname);
export const CATALOG = {
  // published: the plugins repository's catalog/ (raw.githubusercontent.com serves it with CORS; GitHub Pages would do the same:
  // https://hugelton.github.io/fune-plugins/catalog/). On this machine (serve.py): catalog/, the local build. ?catalog=URL overrides.
  url: new URLSearchParams(location.search).get("catalog") || (LOCAL ? "catalog/" : "https://raw.githubusercontent.com/hugelton/fune-plugins/main/catalog/"),
  // the public half of the signing key (base64 SPKI DER; the private half stays with the owner, outside every repository)
  keys: ["MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEjXK35o7uMcKrlxapAWHVVm6dwEWcnCYdT7mQBAtStB81e3D5p0itnKdOIdzosVZiUOcAmrFp8oBsHsgSBLda2Q=="],
  // on this machine only: the catalog's own dev-public-key.txt (catalog.py --dev-key-file) is trusted too, for testing
  devKey: LOCAL,
};

const CSS = `
#libsheet { position: fixed; inset: 0; z-index: 19; display: none; background: #0b0b0c; color: #e8e9eb;
  font: 14px/1.35 -apple-system, system-ui, "Hiragino Sans", sans-serif; -webkit-user-select: none; user-select: none; }
#libsheet.open { display: flex; flex-direction: column; }
#libsheet button { all: unset; box-sizing: border-box; cursor: pointer; border-radius: 8px; display: inline-flex; align-items: center; justify-content: center; gap: 6px; }
#libsheet button:focus-visible { outline: 2px solid #c2c6cc; outline-offset: 2px; }
#libsheet button[disabled] { cursor: default; opacity: .35; }
#libsheet svg { width: 18px; height: 18px; fill: none; stroke: currentColor; stroke-width: 1.8; stroke-linecap: round; stroke-linejoin: round; flex: none; }
#libsheet .hd { display: flex; align-items: center; gap: 12px; padding: calc(env(safe-area-inset-top) + 12px) 16px 10px; border-bottom: 1px solid #1f2023; }
#libsheet .hd h2 { all: unset; font-weight: 600; font-size: 17px; }
#libsheet .hd .sp { flex: 1; }
#libsheet .hd .seal { color: #8b8f96; font-size: 12px; display: inline-flex; align-items: center; gap: 4px; font-variant-numeric: tabular-nums; }
#libsheet .hd .seal.ok { color: #52d67b; }
#libsheet .x { width: 36px; height: 36px; color: #c2c6cc; }
#libsheet .flt { display: flex; gap: 6px; padding: 10px 16px; overflow-x: auto; scrollbar-width: none; flex: none; }
#libsheet .flt::-webkit-scrollbar { display: none; }
#libsheet .flt .sep { width: 1px; background: #2a2b30; margin: 4px 4px; flex: none; }
#libsheet .chip { height: 30px; padding: 0 12px; border-radius: 15px; background: #1b1c1f; color: #c2c6cc; font-size: 13px; white-space: nowrap; flex: none; }
#libsheet .chip.on { background: #e8e9eb; color: #0b0b0c; }
#libsheet .chip svg { width: 15px; height: 15px; }
#libsheet .body { flex: 1; overflow: auto; padding: 4px 16px calc(env(safe-area-inset-bottom) + 20px); }
#libsheet .grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(300px, 1fr)); gap: 14px; }
#libsheet .card { background: #1b1c1f; border-radius: 12px; overflow: hidden; display: flex; flex-direction: column; min-width: 0; }
#libsheet .card.gone { display: none; }
#libsheet .pic { position: relative; aspect-ratio: 920 / 360; background: #111214; }
#libsheet .pic img { width: 100%; height: 100%; display: block; image-rendering: auto; }
#libsheet .pic .play { position: absolute; right: 10px; bottom: 10px; width: 44px; height: 44px; border-radius: 22px; background: rgba(232,233,235,.94); color: #0b0b0c; }
#libsheet .pic .play svg { width: 18px; height: 18px; }
#libsheet .pic .play .ring { position: absolute; inset: -3px; width: 50px; height: 50px; transform: rotate(-90deg); pointer-events: none; }
#libsheet .pic .play .ring circle { stroke: #e8e9eb; stroke-width: 3; fill: none; }
#libsheet .pic .play.on { background: #0b0b0c; color: #e8e9eb; }
#libsheet .pic .play.bad { background: #3b1a1c; color: #e5484d; }
#libsheet .tx { padding: 12px 14px 0; display: flex; flex-direction: column; gap: 6px; flex: 1; }
#libsheet .nm { display: flex; align-items: baseline; gap: 8px; min-width: 0; }
#libsheet .nm b { font-size: 16px; font-weight: 600; }
#libsheet .nm .v { color: #8b8f96; font-size: 12px; font-variant-numeric: tabular-nums; }
#libsheet .nm .lic { margin-left: auto; font-size: 11px; padding: 2px 7px; border-radius: 9px; background: #2a2b30; color: #c2c6cc; white-space: nowrap; }
#libsheet .by { color: #8b8f96; font-size: 12px; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
#libsheet .sum { color: #c2c6cc; font-size: 13px; }
#libsheet .meta { display: flex; flex-wrap: wrap; gap: 6px 12px; align-items: center; color: #8b8f96; font-size: 12px; margin-top: 2px; }
#libsheet .dev { display: inline-flex; gap: 4px; }
#libsheet .dev i { font-style: normal; padding: 1px 6px; border-radius: 4px; background: #111214; color: #c2c6cc; font-size: 11px; }
#libsheet .cost { display: inline-flex; align-items: center; gap: 6px; font-variant-numeric: tabular-nums; }
#libsheet .cost .bar { width: 42px; height: 6px; border-radius: 3px; background: #111214; overflow: hidden; }
#libsheet .cost .bar b { display: block; height: 100%; background: #c2c6cc; }
#libsheet .note { color: #8b8f96; font-size: 12px; }
#libsheet .ft { display: flex; align-items: center; gap: 8px; padding: 12px 14px 14px; }
#libsheet .ft .tags { flex: 1; min-width: 0; color: #5a5d63; font-size: 12px; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
#libsheet .inst { height: 36px; padding: 0 14px; background: #e8e9eb; color: #0b0b0c; font-weight: 600; font-size: 13px; }
#libsheet .inst.busy { background: #2a2b30; color: #c2c6cc; }
#libsheet .inst.bad { background: #3b1a1c; color: #e5484d; }
#libsheet .state { display: flex; flex-direction: column; align-items: center; gap: 12px; padding: 60px 16px; color: #5a5d63; text-align: center; }
#libsheet .state svg { width: 40px; height: 40px; stroke-width: 1.4; }
#libsheet .state.bad { color: #e5484d; }
#libsheet .state code { font: 12px/1.3 ui-monospace, Menlo, monospace; color: #8b8f96; }
#libsheet .state button { height: 36px; padding: 0 16px; background: #2a2b30; color: #e8e9eb; font-weight: 600; }
#libsheet .spin { animation: libspin .9s linear infinite; }
@keyframes libspin { to { transform: rotate(360deg); } }
#libsheet .skel { background: linear-gradient(90deg, #1b1c1f 0, #232428 50%, #1b1c1f 100%); background-size: 200% 100%; animation: libskel 1.4s linear infinite; }
@keyframes libskel { to { background-position: -200% 0; } }
@media (max-width: 480px) { #libsheet .grid { grid-template-columns: 1fr; } #libsheet .hd .seal span { display: none; } }
#rail #b-lib svg { width: calc(var(--u) * 14); height: calc(var(--u) * 14); }
`;
const I = {   // 24 x 24 strokes (the Plugins sheet's set)
  x: '<path d="M6 6l12 12M18 6L6 18"/>',
  shelf: '<path d="M4 4v16M9 4v16M4 20h16"/><path d="M13.5 5.2l4.3-1.2 3.2 15.2-4.3 1.2z"/>',
  play: '<path d="M8 5l11 7-11 7z" fill="currentColor"/>',
  stopsq: '<rect x="7" y="7" width="10" height="10" rx="1.5" fill="currentColor"/>',
  down: '<path d="M12 4v12M7 11l5 5 5-5M5 20h14"/>',
  seal: '<path d="M12 3l7 3v5c0 4.5-3 8-7 10-4-2-7-5.5-7-10V6z"/><path d="M8.5 12l2.5 2.5 4.5-5"/>',
  warn: '<circle cx="12" cy="12" r="9"/><path d="M12 7v6M12 16.5v.5"/>',
  cable: '<path d="M4 12h6M14 9v6M10 8h4v8h-4zM14 10h3M14 14h3M17 10v4"/>',
  restart: '<path d="M4 12a8 8 0 1 0 2.4-5.7"/><path d="M4 4v4h4"/>',
  synth: '<path d="M3 12c2.5-7 5-7 7.5 0s5 7 7.5 0 2.5-2 3-2"/>',
  drum: '<ellipse cx="12" cy="8" rx="8" ry="3"/><path d="M4 8v8c0 1.7 3.6 3 8 3s8-1.3 8-3V8"/>',
  effect: '<circle cx="12" cy="12" r="7"/><path d="M12 12l3.5-4"/><path d="M12 2v2M2 12h2M20 12h2"/>',
  circle: '<circle cx="12" cy="12" r="8"/>',
};
const svg = (k, cls = "") => `<svg viewBox="0 0 24 24"${cls ? ` class="${cls}"` : ""} aria-hidden="true">${I[k]}</svg>`;
const esc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);
const kb = (n) => n >= 1024 ? (n / 1024).toFixed(n >= 10240 ? 0 : 1) + " KB" : n + " B";
const JA = /^ja\b/i.test(navigator.language || "");
const say = (o) => (o && (JA ? o.ja || o.en : o.en || o.ja)) || "";
const DEV_WORD = { fm1: "FM-1", desktop: "Desktop", zero: "Zero", web: "Web" };
const KIND_WORD = { synth: "Synth", drum: "Drum", effect: "Effect" };
const BLOCK_US = 32 / 44100 * 1e6;   // one block of 32 samples at 44.1 kHz: the FM-1's time for it (a plugin's cost is per voice per block)

const err = (code, more) => Object.assign(new Error(code + (more ? ": " + more : "")), { code });
const hex = (buf) => Array.from(new Uint8Array(buf), (x) => x.toString(16).padStart(2, "0")).join("");
const unb64 = (t) => Uint8Array.from(atob(t.trim()), (c) => c.charCodeAt(0));

/* ---- checking ---- */
// a DER ECDSA signature (SEQUENCE { INTEGER r, INTEGER s }, as openssl writes it) -> r || s, 32 bytes each (WebCrypto's form)
export function derToRaw(der) {
  const d = der instanceof Uint8Array ? der : new Uint8Array(der);
  let i = 0;
  const take = () => { if (d[i++] !== 0x02) throw err("sig"); const n = d[i++]; let v = d.subarray(i, i + n); i += n; while (v.length > 32 && v[0] === 0) v = v.subarray(1); if (v.length > 32) throw err("sig"); const o = new Uint8Array(32); o.set(v, 32 - v.length); return o; };
  if (d[i++] !== 0x30) throw err("sig");
  if (d[i] & 0x80) i += 1 + (d[i] & 0x7f); else i++;
  const r = take(), s = take(), out = new Uint8Array(64);
  out.set(r, 0); out.set(s, 32);
  return out;
}
export async function verifySig(bytes, sigB64, keysB64) {
  let raw;
  try { raw = derToRaw(unb64(sigB64)); } catch (e) { return false; }
  for (const k of keysB64) {
    try {
      const key = await crypto.subtle.importKey("spki", unb64(k), { name: "ECDSA", namedCurve: "P-256" }, false, ["verify"]);
      if (await crypto.subtle.verify({ name: "ECDSA", hash: "SHA-256" }, key, raw, bytes)) return true;
    } catch (e) { /* the next key */ }
  }
  return false;
}
async function getBytes(url) {
  const r = await fetch(url, { cache: "no-cache" });
  if (!r.ok) throw err("fetch", url + " " + r.status);
  return new Uint8Array(await r.arrayBuffer());
}
// a file of the index, checked: its size and SHA-256 as the index says, or refused (code "hash")
export async function getChecked(base, f) {
  const b = await getBytes(new URL(f.file, base).href);
  if (b.length !== f.size) throw err("hash", `${f.file}: ${b.length} bytes, the index says ${f.size}`);
  const h = hex(await crypto.subtle.digest("SHA-256", b));
  if (h !== f.sha256) throw err("hash", `${f.file}: SHA-256 is not the index's`);
  return b;
}
const SERIAL_KEY = "fune.library.serial";
const lastSerial = (u) => { try { return JSON.parse(localStorage.getItem(SERIAL_KEY) || "{}")[u] || 0; } catch (e) { return 0; } };
const keepSerial = (u, s) => { try { const o = JSON.parse(localStorage.getItem(SERIAL_KEY) || "{}"); o[u] = s; localStorage.setItem(SERIAL_KEY, JSON.stringify(o)); } catch (e) { /* not kept */ } };
// the index, fetched and checked (codes: fetch, unsigned, sig, format, older)
export async function loadIndex(base = CATALOG.url) {
  base = new URL(base, location.href).href;
  const bytes = await getBytes(new URL("index.json", base).href);
  let sig;
  try { sig = new TextDecoder().decode(await getBytes(new URL("index.json.sig", base).href)); } catch (e) { throw err("unsigned"); }
  const keys = [...CATALOG.keys];
  if (CATALOG.devKey && new URL(base).origin === location.origin) {
    try { keys.push(new TextDecoder().decode(await getBytes(new URL("dev-public-key.txt", base).href)).trim()); } catch (e) { /* none */ }
  }
  if (!keys.length || !(await verifySig(bytes, sig, keys))) throw err("sig");
  let ix;
  try { ix = JSON.parse(new TextDecoder().decode(bytes)); } catch (e) { throw err("format"); }
  if (ix.format !== 1 || !Array.isArray(ix.plugins)) throw err("format");
  if (ix.serial < lastSerial(base)) throw err("older", `serial ${ix.serial}, seen ${lastSerial(base)}`);
  keepSerial(base, ix.serial);
  // the newest version of each id
  const best = new Map();
  for (const e of ix.plugins) if (!best.has(e.id) || best.get(e.id).version < e.version) best.set(e.id, e);
  return { base, serial: ix.serial, all: ix.plugins, plugins: [...best.values()] };
}

/* ---- the sheet ---- */
const S = { open: false, state: "none", ix: null, fail: null, kind: "", tag: "", playing: null, audio: null, thumbs: new Map(), inst: new Map() };
let root;

function mount() {
  if (root) return;
  const st = document.createElement("style"); st.textContent = CSS; document.head.appendChild(st);
  root = document.createElement("div"); root.id = "libsheet"; root.setAttribute("role", "dialog"); root.setAttribute("aria-label", "Library");
  document.body.appendChild(root);
  root.addEventListener("click", onClick);
  addEventListener("keydown", (e) => {
    if (!S.open || document.getElementById("plugsheet")?.classList.contains("open")) return;   // (the Plugins sheet over it has the keys)
    if (e.key === "Escape") close();
    e.stopImmediatePropagation();
  }, true);
  addEventListener("keyup", (e) => { if (S.open && !document.getElementById("plugsheet")?.classList.contains("open")) e.stopImmediatePropagation(); }, true);
}

const kinds = () => [...new Set(S.ix.plugins.map((p) => p.kind))];
const tags = () => [...new Set(S.ix.plugins.flatMap((p) => p.tags))].sort();
const shown = (p) => (!S.kind || p.kind === S.kind) && (!S.tag || p.tags.includes(S.tag));

function costHtml(p) {
  const f = p.fm1;
  if (!f) return "";
  const pct = f.cost ? Math.max(1, Math.round(100 * f.cost / BLOCK_US)) : 0;
  return `<span class="cost" title="FM-1: flash ${kb(f.flash)}, RAM ${f.ram} B, ${f.cost} \u00b5s a voice / 32 samples">
    <span>FM-1</span>${pct ? `<span class="bar"><b style="width:${Math.min(100, pct)}%"></b></span><span>${pct}%</span>` : ""}<span>${kb(f.flash)}</span>${f.ram ? `<span>RAM ${f.ram} B</span>` : ""}</span>`;
}

function cardHtml(p) {
  const th = S.thumbs.get(p.id), ins = S.inst.get(p.id) || {};
  const pic = th && th !== "bad" ? `<img src="${th}" alt="">` : `<div class="skel" style="position:absolute;inset:0"></div>`;
  const playing = S.playing === p.id;
  const C = 2 * Math.PI * 23;
  const play = `<button class="play${playing ? " on" : ""}${ins.prev === "bad" ? " bad" : ""}" data-act="play" aria-label="Preview">${playing ? svg("stopsq") : ins.prev === "bad" ? svg("warn") : svg("play")}${playing ? `<svg class="ring" viewBox="0 0 50 50"><circle cx="25" cy="25" r="23" stroke-dasharray="${C.toFixed(1)}" stroke-dashoffset="${C.toFixed(1)}"/></svg>` : ""}</button>`;
  const canFm1 = p.devices.includes("fm1") && p.fm1;
  const serial = !!(navigator.serial || window.__funePlugTest) && !!window.funePlugins;
  const word = ins.st === "busy" ? svg("circle", "spin") : ins.st === "bad" ? svg("warn") + "<span>Refused</span>" : svg("down") + "<span>Install to FM-1</span>";
  const inst = canFm1 ? `<button class="inst${ins.st ? " " + ins.st : ""}" data-act="install" aria-label="Install to FM-1"${serial && ins.st !== "busy" ? "" : " disabled"}${ins.why ? ` title="${esc(ins.why)}"` : ""}>${word}</button>` : "";
  return `<article class="card${shown(p) ? "" : " gone"}" data-id="${esc(p.id)}">
    <div class="pic">${pic}${play}</div>
    <div class="tx">
      <div class="nm"><b>${esc(p.name)}</b><span class="v">v${p.version}</span><span class="lic" title="Licence">${esc(p.license)}</span></div>
      <div class="by" title="${esc(p.author)}${p.credits ? " \u00b7 " + esc(p.credits) : ""}">${esc(p.author)}${p.credits ? " \u00b7 " + esc(p.credits) : ""}</div>
      <div class="sum">${esc(say(p.summary))}</div>
      <div class="meta"><span class="dev">${p.devices.map((d) => `<i>${esc(DEV_WORD[d] || d)}</i>`).join("")}</span>${costHtml(p)}</div>
      ${p.fm1?.note ? `<div class="note">${esc(say(p.fm1.note))}</div>` : ""}
    </div>
    <div class="ft"><span class="tags">${p.tags.map(esc).join(" \u00b7 ")}</span>${inst}</div>
  </article>`;
}

function render() {
  if (!root) return;
  let seal = "", flt = "", body = "";
  if (S.state === "loading") body = `<div class="grid">${Array.from({ length: 6 }, () => `<div class="card"><div class="pic skel"></div><div class="tx" style="height:120px"></div></div>`).join("")}</div>`;
  else if (S.state === "bad") body = `<div class="state bad">${svg(S.fail?.code === "sig" || S.fail?.code === "unsigned" ? "seal" : "warn")}<code>${esc(S.fail?.message || "")}</code><button data-act="reload">${svg("restart")}<span>Again</span></button></div>`;
  else if (S.state === "ok") {
    seal = `<span class="seal ok" title="Signed, serial ${S.ix.serial}">${svg("seal")}<span>${S.ix.serial}</span></span>`;
    const chip = (attr, val, cur, label, icon) => `<button class="chip${cur === val ? " on" : ""}" data-${attr}="${esc(val)}" aria-pressed="${cur === val}">${icon ? svg(icon) : ""}${esc(label)}</button>`;
    flt = `<div class="flt" role="toolbar" aria-label="Filter">${chip("kind", "", S.kind, "All")}${kinds().map((k) => chip("kind", k, S.kind, KIND_WORD[k] || k, I[k] ? k : "")).join("")}<span class="sep"></span>${tags().map((t) => chip("tag", t, S.tag, t)).join("")}</div>`;
    body = `<div class="grid">${S.ix.plugins.map(cardHtml).join("")}</div>`;
  }
  const top = root.querySelector(".body")?.scrollTop || 0;
  root.innerHTML = `<div class="hd"><h2>Library</h2>${seal}<span class="sp"></span><button class="x" data-act="close" aria-label="Close">${svg("x")}</button></div>${flt}<div class="body">${body}</div>`;
  root.querySelector(".body").scrollTop = top;
}

async function load() {
  S.state = "loading"; S.fail = null; render();
  try {
    S.ix = await loadIndex();
    S.state = "ok";
    S.ix.plugins.sort((a, b) => a.name.localeCompare(b.name));
  } catch (e) { S.state = "bad"; S.fail = { code: e.code || "fetch", message: e.message }; render(); return; }
  render();
  for (const p of S.ix.plugins) {   // the pictures, each checked, one after another
    if (S.thumbs.has(p.id)) continue;
    try { const b = await getChecked(S.ix.base, p.thumb); S.thumbs.set(p.id, URL.createObjectURL(new Blob([b], { type: "image/png" }))); }
    catch (e) { S.thumbs.set(p.id, "bad"); }
    const img = root.querySelector(`.card[data-id="${CSS_ESC(p.id)}"] .pic`);
    if (img && S.open) { const t = S.thumbs.get(p.id); if (t !== "bad") { img.querySelector(".skel")?.remove(); if (!img.querySelector("img")) img.insertAdjacentHTML("afterbegin", `<img src="${t}" alt="">`); } }
  }
}
const CSS_ESC = (s) => (window.CSS && CSS.escape ? CSS.escape(s) : String(s).replace(/["\\]/g, "\\$&"));

function stopPreview() {
  if (S.audio) { S.audio.pause(); S.audio = null; }
  cancelAnimationFrame(S.raf);
  S.playing = null;
}
async function preview(p) {
  const was = S.playing === p.id;
  stopPreview();
  if (was) { render(); return; }
  const st = S.inst.get(p.id) || {};
  try {
    if (!st.prevUrl) { const b = await getChecked(S.ix.base, p.preview); st.prevUrl = URL.createObjectURL(new Blob([b], { type: "audio/ogg" })); }
    st.prev = null; S.inst.set(p.id, st);
    const a = new Audio(st.prevUrl);
    S.audio = a; S.playing = p.id; render();
    a.addEventListener("ended", () => { if (S.audio === a) { stopPreview(); render(); } });
    await a.play();
    const C = 2 * Math.PI * 23, tick = () => {
      const c = root.querySelector(`.card[data-id="${CSS_ESC(p.id)}"] .play .ring circle`);
      if (c && a.duration) c.setAttribute("stroke-dashoffset", (C * (1 - a.currentTime / a.duration)).toFixed(1));
      if (S.audio === a) S.raf = requestAnimationFrame(tick);
    };
    tick();
  } catch (e) { st.prev = "bad"; S.inst.set(p.id, st); stopPreview(); render(); }
}

// Install to FM-1: the image fetched and checked (size, SHA-256, a .kpl whose id and version are the index's), then the Plugins
// sheet takes it as a dropped file: it shows the room and installs on its own button (P1's flow)
export async function fetchKpl(p, base = S.ix?.base) {
  const b = await getChecked(base, p.fm1);
  const k = parseKpl(b);
  if (k.uidText !== p.id || k.version !== p.version) throw err("hash", `the image is '${k.uidText}' v${k.version}, the index '${p.id}' v${p.version}`);
  return b;
}
async function install(p) {
  const st = S.inst.get(p.id) || {};
  st.st = "busy"; st.why = ""; S.inst.set(p.id, st); render();
  try {
    const b = await fetchKpl(p);
    st.st = ""; render();
    stopPreview();
    await window.funePlugins.takeFile(new File([b], `${p.folder || p.id}-${p.version}.kpl`));
  } catch (e) { st.st = "bad"; st.why = e.message; render(); }
}

async function onClick(e) {
  const b = e.target.closest("button");
  if (!b || b.disabled) return;
  if (b.dataset.act === "close") { close(); return; }
  if (b.dataset.act === "reload") { load(); return; }
  if ("kind" in b.dataset) { S.kind = b.dataset.kind; render(); return; }
  if ("tag" in b.dataset) { S.tag = S.tag === b.dataset.tag ? "" : b.dataset.tag; render(); return; }
  const id = b.closest(".card")?.dataset.id, p = S.ix?.plugins.find((x) => x.id === id);
  if (!p) return;
  if (b.dataset.act === "play") preview(p);
  if (b.dataset.act === "install") install(p);
}

export async function open() {
  mount();
  S.open = true; root.classList.add("open");
  document.getElementById("b-lib")?.classList.add("on");
  if (S.state !== "ok") await load(); else render();
}
export function close() {
  stopPreview();
  S.open = false; root?.classList.remove("open");
  document.getElementById("b-lib")?.classList.remove("on");
}

// the file mark's menu gets a Library button; a tablet's and a desktop's rail a shelf mark before the file mark
function hook() {
  const menu = document.getElementById("filemenu");
  if (menu && !document.getElementById("f-lib")) {
    const b = document.createElement("button"); b.id = "f-lib"; b.textContent = "Library";
    b.addEventListener("click", () => { menu.classList.remove("open"); open(); });
    menu.appendChild(b);
  }
  const rail = document.getElementById("rail"), file = document.getElementById("b-file");
  if (rail && file && Math.min(innerWidth, innerHeight) >= 600 && !document.getElementById("b-lib")) {
    const b = document.createElement("button"); b.id = "b-lib"; b.setAttribute("aria-label", "Library"); b.title = "Library";
    b.innerHTML = `<svg viewBox="0 0 24 24">${I.shelf}</svg>`;
    b.addEventListener("click", () => (S.open ? close() : open()));
    rail.insertBefore(b, file);
  }
}
hook();
window.funeLibrary = { open, close, state: () => ({ state: S.state, fail: S.fail, serial: S.ix?.serial, ids: S.ix?.plugins.map((p) => p.id), shown: S.ix?.plugins.filter(shown).map((p) => p.id), playing: S.playing, inst: Object.fromEntries([...S.inst].map(([k, v]) => [k, v.st || ""])) }), CATALOG };
