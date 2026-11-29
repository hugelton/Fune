// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
// The Plugins sheet of the web app (app.html, Chrome and Edge: Web Serial): the outside plugins in a connected FM-1's flash, each
// switched on or off or erased, and a .kpl installed (picked, or dropped anywhere on the page). The console is the Link's while it
// is linked (window.funeLink.io: no second port), else a port of its own, closed with the sheet. The work is fm1_plugins.js.
// Reached from the file mark's menu (a "Plugins" button this adds) or by dropping a .kpl. States are pictures: the FM-1 playing
// (writes wait for the stop), the room in its flash, its RAM pool and its eight places, the install's ring.
import * as P from "./fm1_plugins.js";

const FLASH = 0x49000;   // the FM-1's region for images (0x097000 .. 0x0DFFFF): kpl_build.py REGION
const CSS = `
#plugsheet { position: fixed; inset: 0; z-index: 20; display: none; align-items: center; justify-content: center; background: rgba(5,5,6,.72);
  font: 14px/1.35 -apple-system, system-ui, sans-serif; color: #e8e9eb; -webkit-user-select: none; user-select: none; }
#plugsheet.open { display: flex; }
#plugsheet .ps { box-sizing: border-box; width: min(600px, calc(100vw - 32px)); max-height: calc(100vh - 32px); overflow: auto; background: #1b1c1f;
  border-radius: 12px; padding: 14px 16px 16px; box-shadow: 0 12px 40px rgba(0,0,0,.5); }
#plugsheet .ps.drag { outline: 2px dashed #c2c6cc; outline-offset: -6px; }
#plugsheet .hd { display: flex; align-items: center; gap: 10px; margin-bottom: 12px; }
#plugsheet .hd h2 { all: unset; font-weight: 600; font-size: 16px; flex: 1; }
#plugsheet button { all: unset; box-sizing: border-box; cursor: pointer; border-radius: 8px; display: inline-flex; align-items: center; justify-content: center; }
#plugsheet button:focus-visible { outline: 2px solid #c2c6cc; outline-offset: 2px; }
#plugsheet button[disabled] { cursor: default; opacity: .35; }
#plugsheet svg { width: 18px; height: 18px; fill: none; stroke: currentColor; stroke-width: 1.8; stroke-linecap: round; stroke-linejoin: round; }
#plugsheet .x { width: 32px; height: 32px; color: #c2c6cc; }
#plugsheet .conn { display: inline-flex; align-items: center; gap: 6px; color: #8b8f96; font-size: 12px; }
#plugsheet .conn.on { color: #e8e9eb; }
#plugsheet .conn.lost { color: #e5484d; }
#plugsheet .room { display: grid; grid-template-columns: 44px 1fr auto; gap: 6px 10px; align-items: center; font-size: 12px; color: #8b8f96; margin-bottom: 12px; }
#plugsheet .bar { position: relative; height: 10px; border-radius: 5px; background: #111214; overflow: hidden; display: flex; }
#plugsheet .bar i { display: block; height: 100%; min-width: 4px; background: #6b6f76; border-right: 1px solid #111214; box-sizing: border-box; }
#plugsheet .bar i.off { background: #3a3c42; }
#plugsheet .bar i.add { min-width: 8px; background: repeating-linear-gradient(135deg, #c2c6cc 0 3px, #8b8f96 3px 6px); }
#plugsheet .bar i.add.no { background: repeating-linear-gradient(135deg, #e5484d 0 3px, #a3282c 3px 6px); }
#plugsheet .bar.no { box-shadow: 0 0 0 1px #e5484d; animation: psshake .3s; }
#plugsheet .num { font-variant-numeric: tabular-nums; text-align: right; white-space: nowrap; }
#plugsheet .num.no { color: #e5484d; }
#plugsheet .dots { display: flex; gap: 5px; }
#plugsheet .dots b { width: 10px; height: 10px; border-radius: 50%; background: #111214; box-shadow: inset 0 0 0 1px #3a3c42; }
#plugsheet .dots b.f { background: #c2c6cc; box-shadow: none; }
#plugsheet .dots b.add { background: repeating-linear-gradient(135deg, #c2c6cc 0 2px, #6b6f76 2px 4px); box-shadow: none; }
#plugsheet .dots b.add.no, #plugsheet .dots.no b.f { background: #e5484d; }
@keyframes psshake { 25% { transform: translateX(-3px); } 75% { transform: translateX(3px); } }
#plugsheet ul { list-style: none; margin: 0 0 12px; padding: 0; border-top: 1px solid #2a2b30; }
#plugsheet li { display: grid; grid-template-columns: 22px minmax(0, 1fr) auto auto auto; gap: 10px; align-items: center; padding: 8px 2px; border-bottom: 1px solid #2a2b30; }
#plugsheet li.fresh { animation: psfresh 1.6s; }
@keyframes psfresh { 0% { background: #3a3c42; } 100% { background: transparent; } }
#plugsheet li .k { color: #8b8f96; }
#plugsheet li .nm { min-width: 0; }
#plugsheet li .nm b { font-weight: 600; }
#plugsheet li .nm small { display: block; color: #8b8f96; font-size: 12px; font-variant-numeric: tabular-nums; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
#plugsheet .chip { font-size: 12px; padding: 2px 8px; border-radius: 10px; background: #2a2b30; color: #c2c6cc; display: inline-flex; align-items: center; gap: 4px; white-space: nowrap; }
#plugsheet .chip.live { background: #e8e9eb; color: #0b0b0c; }
#plugsheet .chip.bad, #plugsheet .chip.refused { background: #3b1a1c; color: #e5484d; }
#plugsheet .chip svg { width: 12px; height: 12px; }
#plugsheet .sw { width: 40px; height: 24px; border-radius: 12px; background: #3a3c42; position: relative; }
#plugsheet .sw::after { content: ""; position: absolute; left: 3px; top: 3px; width: 18px; height: 18px; border-radius: 9px; background: #8b8f96; transition: left .15s; }
#plugsheet .sw.on { background: #c2c6cc; }
#plugsheet .sw.on::after { left: 19px; background: #0b0b0c; }
#plugsheet .er { height: 28px; min-width: 28px; padding: 0 4px; color: #8b8f96; }
#plugsheet .er.armed { background: #e5484d; color: #fff; padding: 0 10px; font-weight: 600; font-size: 13px; }
#plugsheet .empty { color: #5a5d63; padding: 18px 0; text-align: center; border-bottom: 1px solid #2a2b30; }
#plugsheet .empty svg { width: 32px; height: 32px; }
#plugsheet .ft { display: flex; align-items: center; gap: 12px; min-height: 52px; }
#plugsheet .file { flex: 1; min-width: 0; display: flex; align-items: center; gap: 10px; padding: 6px 10px; border-radius: 8px; background: #111214; color: #8b8f96; min-height: 40px; box-sizing: border-box; }
#plugsheet .file b { color: #e8e9eb; font-weight: 600; }
#plugsheet .file .nm { min-width: 0; }
#plugsheet .file small { display: block; font-size: 12px; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; font-variant-numeric: tabular-nums; }
#plugsheet .file.no { box-shadow: inset 0 0 0 1px #e5484d; }
#plugsheet .pick { height: 40px; padding: 0 12px; background: #2a2b30; color: #e8e9eb; gap: 6px; font-weight: 600; }
#plugsheet .go { position: relative; width: 52px; height: 52px; border-radius: 26px; background: #e8e9eb; color: #0b0b0c; }
#plugsheet .go svg { width: 22px; height: 22px; }
#plugsheet .go .ring { position: absolute; inset: -4px; width: 60px; height: 60px; transform: rotate(-90deg); pointer-events: none; }
#plugsheet .go .ring circle { stroke: #c2c6cc; stroke-width: 3; fill: none; }
#plugsheet .go.busy { background: #2a2b30; color: #c2c6cc; }
#plugsheet .go.done { background: #c2c6cc; }
#plugsheet .stop { display: flex; align-items: center; gap: 8px; color: #c2c6cc; padding: 0 4px; }
#plugsheet .stop .key { width: 34px; height: 34px; border-radius: 8px; background: #2a2b30; display: flex; align-items: center; justify-content: center; }
#plugsheet .stop .key.lit { background: #3d8b4f; color: #fff; animation: pspulse 1.2s ease-in-out infinite; }
@keyframes pspulse { 50% { background: #2a5e36; } }
#plugsheet .stop svg.arrow { width: 22px; height: 22px; color: #5a5d63; }
#plugsheet .fail { display: flex; align-items: center; gap: 8px; color: #e5484d; font-size: 12px; margin-top: 10px; }
#plugsheet .fail code { font: 12px/1.3 ui-monospace, Menlo, monospace; color: #c2c6cc; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
#plugsheet .connect { display: flex; flex-direction: column; align-items: center; gap: 14px; padding: 18px 0 8px; color: #5a5d63; }
#plugsheet .connect svg.big { width: 120px; height: 40px; stroke-width: 1.4; }
#plugsheet .connect button { height: 40px; padding: 0 18px; background: #e8e9eb; color: #0b0b0c; font-weight: 600; }
@media (max-width: 480px) { #plugsheet li { grid-template-columns: 22px minmax(0, 1fr) auto auto; } #plugsheet li .chip { display: none; } }
`;
const I = {   // icons, 24 x 24 strokes
  x: '<path d="M6 6l12 12M18 6L6 18"/>',
  link: '<circle cx="8.5" cy="12" r="5"/><circle cx="15.5" cy="12" r="5"/>',
  cable: '<path d="M4 12h6M14 9v6M10 8h4v8h-4zM14 10h3M14 14h3M17 10v4"/>',
  synth: '<path d="M3 12c2.5-7 5-7 7.5 0s5 7 7.5 0 2.5-2 3-2"/>',
  drum: '<ellipse cx="12" cy="8" rx="8" ry="3"/><path d="M4 8v8c0 1.7 3.6 3 8 3s8-1.3 8-3V8"/>',
  effect: '<circle cx="12" cy="12" r="7"/><path d="M12 12l3.5-4"/><path d="M12 2v2M2 12h2M20 12h2"/>',
  trash: '<path d="M5 7h14M10 7V5h4v2M7 7l1 12h8l1-12"/>',
  down: '<path d="M12 4v12M7 11l5 5 5-5M5 20h14"/>',
  file: '<path d="M7 3h7l4 4v14H7z"/><path d="M14 3v4h4"/>',
  play: '<path d="M8 5l11 7-11 7z" fill="currentColor"/>',
  stopsq: '<rect x="6" y="6" width="12" height="12" rx="1.5" fill="currentColor"/>',
  arrow: '<path d="M4 12h15M14 7l5 5-5 5"/>',
  restart: '<path d="M4 12a8 8 0 1 0 2.4-5.7"/><path d="M4 4v4h4"/>',
  check: '<path d="M5 12.5l4.5 4.5L19 7.5"/>',
  warn: '<circle cx="12" cy="12" r="9"/><path d="M12 7v6M12 16.5v.5"/>',
  box: '<path d="M4 8l8-4 8 4v8l-8 4-8-4z"/><path d="M4 8l8 4 8-4M12 12v8"/>',
};
const svg = (k, cls = "") => `<svg viewBox="0 0 24 24"${cls ? ` class="${cls}"` : ""} aria-hidden="true">${I[k]}</svg>`;
const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);
const kb = (n) => n >= 1024 ? (n / 1024).toFixed(n >= 10240 ? 0 : 1) + " KB" : n + " B";
const STATE_WORD = { live: "Live", off: "Off", new: "Next start", skipped: "Skipped", bad: "Bad", older: "Older", refused: "Refused" };
const cap = (s) => s.charAt(0).toUpperCase() + s.slice(1);

const S = { open: false, io: null, via: null, dev: null, playing: null, file: null, busy: null, fail: null, armed: 0, fresh: 0, poll: 0, conn: "none" };
let root, pickEl;

function mount() {
  if (root) return;
  const st = document.createElement("style"); st.textContent = CSS; document.head.appendChild(st);
  root = document.createElement("div"); root.id = "plugsheet"; root.setAttribute("role", "dialog"); root.setAttribute("aria-label", "Plugins");
  document.body.appendChild(root);
  pickEl = document.createElement("input"); pickEl.type = "file"; pickEl.accept = ".kpl"; pickEl.style.display = "none";
  document.body.appendChild(pickEl);
  pickEl.addEventListener("change", () => { const fl = pickEl.files[0]; pickEl.value = ""; if (fl) takeFile(fl); });
  root.addEventListener("pointerdown", (e) => { if (e.target === root) close(); });
  root.addEventListener("click", onClick);
  root.addEventListener("dragover", (e) => { e.preventDefault(); e.stopPropagation(); root.querySelector(".ps")?.classList.add("drag"); });
  root.addEventListener("dragleave", (e) => { if (e.target === root || !root.contains(e.relatedTarget)) root.querySelector(".ps")?.classList.remove("drag"); });
  root.addEventListener("drop", (e) => { e.preventDefault(); e.stopPropagation(); const fl = e.dataTransfer?.files[0]; if (fl) takeFile(fl); render(); });
  // while it is open, the keys are its own (not the app's), Escape closes it
  addEventListener("keydown", (e) => { if (!S.open) return; if (e.key === "Escape") close(); e.stopImmediatePropagation(); }, true);   // (a button's Enter and Tab still work: defaults)
  addEventListener("keyup", (e) => { if (S.open) e.stopImmediatePropagation(); }, true);
}

async function takeFile(fl) {
  S.fail = null; S.busy = null;
  try {
    const data = new Uint8Array(await fl.arrayBuffer());
    S.file = { name: fl.name, data, k: P.parseKpl(data) };
  } catch (e) { S.file = { name: fl.name, bad: e.code || "notkpl" }; }
  if (!S.open) await open();
  render();
}

function fitNow() { return S.file?.k && S.dev ? P.fits(S.file.k, S.dev) : null; }

function roomHtml() {
  const d = S.dev, f = fitNow();
  if (!d) return "";
  const used = d.plugs.reduce((s, p) => s + Math.ceil(p.bytes / P.SECTOR) * P.SECTOR, 0), total = Math.max(FLASH, used + d.free);
  const seg = (bytes, cls) => `<i class="${cls}" style="width:${(100 * bytes / total).toFixed(2)}%"></i>`;
  let flash = d.plugs.map((p) => seg(Math.ceil(p.bytes / P.SECTOR) * P.SECTOR, p.state === "live" ? "" : "off")).join("");
  if (f) flash += seg(Math.min(f.flash.need, total - used), "add" + (f.flash.ok ? "" : " no"));
  const pool = Math.max(d.pool, 1);
  let ram = d.ram ? `<i style="width:${(100 * d.ram / pool).toFixed(2)}%"></i>` : "";
  if (f && f.ram.need) ram += `<i class="add${f.ram.ok ? "" : " no"}" style="width:${(100 * Math.min(f.ram.need, Math.max(pool - d.ram, 0)) / pool).toFixed(2)}%"></i>`;
  const dots = Array.from({ length: P.MAX_IMAGES }, (_, i) => `<b class="${i < d.n ? "f" : i === d.n && f ? "add" : ""}"></b>`).join("");
  const no = (k) => (f && !f[k].ok) || S.fail?.code === { flash: "noroom", ram: "noram", slots: "full" }[k];
  return `<div class="room">
    <span>Flash</span><div class="bar${no("flash") ? " no" : ""}" aria-label="Flash">${flash}</div><span class="num${no("flash") ? " no" : ""}">${kb(total - d.free)} / ${kb(total)}</span>
    <span>RAM</span><div class="bar${no("ram") ? " no" : ""}" aria-label="RAM">${ram}</div><span class="num${no("ram") ? " no" : ""}">${d.ram + (f ? f.ram.need : 0)} / ${d.pool} B</span>
    <span>Places</span><div class="dots${no("slots") ? " no" : ""}" aria-label="Places">${dots}</div><span class="num${no("slots") ? " no" : ""}">${d.n + (f ? 1 : 0)} / ${P.MAX_IMAGES}</span>
  </div>`;
}

function listHtml() {
  const d = S.dev;
  if (!d) return "";
  if (!d.plugs.length) return `<div class="empty">${svg("box")}</div>`;
  const lock = S.busy || S.playing;
  return "<ul>" + d.plugs.map((p) => {
    const kind = P.KINDS[p.kind] || "synth", word = STATE_WORD[p.state] || cap(p.state);
    const chip = `<span class="chip ${p.state}">${p.state === "new" || (p.state === "live" && !p.on) || (p.state === "off" && p.on) ? svg("restart") : ""}${word}${p.err != null && p.state !== "older" ? " " + p.err : ""}</span>`;
    const armed = S.armed === p.n;
    return `<li class="${S.fresh === p.n ? "fresh" : ""}" data-n="${p.n}">
      <span class="k" title="${cap(kind)}">${svg(I[kind] ? kind : "synth")}</span>
      <span class="nm"><b>${esc(p.name || p.uid)}</b><small>'${esc(p.uid)}' &middot; v${p.v} &middot; ${cap(kind)} &middot; ${kb(p.bytes)}${p.ram ? " &middot; RAM " + p.ram + " B" : ""}</small></span>
      ${chip}
      <button class="sw${p.on ? " on" : ""}" data-act="${p.on ? "off" : "on"}" role="switch" aria-checked="${p.on}" aria-label="On"${lock || p.state === "bad" ? " disabled" : ""}></button>
      <button class="er${armed ? " armed" : ""}" data-act="erase" aria-label="Erase"${lock || p.state === "live" ? " disabled" : ""}>${armed ? "Erase" : svg("trash")}</button>
    </li>`;
  }).join("") + "</ul>";
}

function footHtml() {
  const f = fitNow(), file = S.file, b = S.busy;
  let card;
  if (!file) card = `<div class="file">${svg("file")}<span class="nm"><small>.kpl</small></span></div>`;
  else if (file.bad) card = `<div class="file no">${svg("warn")}<span class="nm"><b>${esc(file.name)}</b></span></div>`;
  else {
    const k = file.k;
    card = `<div class="file${f && !f.ok ? " no" : ""}">${svg(I[k.kindText] ? k.kindText : "synth")}<span class="nm"><b>${esc(k.name)}</b><small>'${esc(k.uidText)}' &middot; v${k.version} &middot; ${cap(k.kindText)} &middot; ${kb(k.size)}${f && f.later ? " &middot; " + svg("restart") : ""}</small></span></div>`;
  }
  const pick = `<button class="pick" data-act="pick">${svg("file")}<span>Choose</span></button>`;
  if (S.playing) return `<div class="ft">${card}<div class="stop" aria-label="Stop the FM-1"><span class="key lit">${svg("play")}</span>${svg("arrow", "arrow")}<span class="key">${svg("stopsq")}</span></div></div>`;
  const p = b ? b.p : 0, C = 2 * Math.PI * 28;
  const can = file?.k && S.dev && (!f || f.ok) && !b;
  const ring = `<svg class="ring" viewBox="0 0 60 60"><circle cx="30" cy="30" r="28" stroke-dasharray="${C.toFixed(1)}" stroke-dashoffset="${(C * (1 - p)).toFixed(1)}"/></svg>`;
  const go = `<button class="go${b ? " busy" : S.done ? " done" : ""}" data-act="install" aria-label="Install"${can ? "" : " disabled"}>${S.done && !b ? svg("check") : svg("down")}${b ? ring : ""}</button>`;
  return `<div class="ft">${card}${pick}${go}</div>`;
}

function render() {
  if (!root) return;
  const conn = S.conn === "link" ? `<span class="conn on">${svg("link")}</span>` : S.conn === "own" ? `<span class="conn on">${svg("cable")}</span>` :
    S.conn === "lost" ? `<span class="conn lost">${svg("cable")}</span>` : "";
  let body;
  if (S.conn === "none" || S.conn === "lost") body = `<div class="connect">${svg("cable", "big")}<button data-act="connect">Connect FM-1</button></div>`;
  else if (S.conn === "wait") body = `<div class="connect">${svg("link", "big")}</div>`;
  else body = roomHtml() + listHtml() + footHtml();
  const fail = S.fail && !["playing", "noroom", "noram", "full"].includes(S.fail.code) ?
    `<div class="fail">${svg("warn")}<code>${esc(S.fail.reply || S.fail.code)}</code></div>` : "";
  const hadDrag = root.querySelector(".ps.drag");
  root.innerHTML = `<div class="ps${hadDrag ? " drag" : ""}"><div class="hd"><h2>Plugins</h2>${conn}<button class="x" data-act="close" aria-label="Close">${svg("x")}</button></div>${body}${fail}</div>`;
}

async function refresh() {
  if (!S.io) return;
  try {
    S.dev = await P.listPlugs(S.io);
    S.playing = await P.isPlaying(S.io);
  } catch (e) { fault(e); }
  render();
}

function fault(e) {
  if (e.code === "noreply" || e.code === "lost") { if (S.via === "own") { S.conn = "lost"; dropOwn(); } }
  if (e.code === "playing") S.playing = true;
  S.fail = { code: e.code || "refused", reply: e.reply || e.message };
}

async function connect(gesture) {
  S.fail = null;
  const L = window.funeLink;
  if (L && L.state() === "on" && L.io) { S.io = L.io; S.via = "link"; S.conn = "link"; }
  else if (L && L.state() === "sync") { S.conn = "wait"; render(); setTimeout(() => S.open && connect(false), 600); return; }
  else {
    if (!navigator.serial) { S.conn = "none"; render(); return; }
    let port = null;
    try {
      const known = await navigator.serial.getPorts();
      if (known.length === 1) port = known[0];
      if (!port && gesture) port = window.funePickPort ? await window.funePickPort() : await navigator.serial.requestPort({});
    } catch (e) {   /* the picker closed; or none can be shown here (the page's funePickPort) */
      if (e.code === "nopicker") { S.conn = "none"; S.fail = { code: "nopicker", reply: "This browser cannot reach USB: open Fune in Chrome or Edge" }; render(); return; }
    }
    if (!port) { S.conn = "none"; render(); return; }
    try { S.io = await P.consoleIo(port); S.via = "own"; S.conn = "own"; } catch (e) { S.conn = "none"; S.fail = { code: "port", reply: e.message }; render(); return; }
  }
  await refresh();
  clearInterval(S.poll);
  S.poll = setInterval(() => { if (S.open && S.io && !S.busy) P.isPlaying(S.io).then((p) => { if (p !== S.playing) { S.playing = p; if (!p && S.fail?.code === "playing") S.fail = null; render(); } }, () => {}); }, 1500);
}

function dropOwn() {
  clearInterval(S.poll);
  if (S.via === "own" && S.io) S.io.close().catch(() => {});
  S.io = null; S.via = null;
}

async function open(port, gesture = false) {
  mount();
  S.open = true; S.fail = null; S.armed = 0; S.done = false;
  root.classList.add("open");
  render();
  if (port) {   // (tests: a port-like object)
    S.io = await P.consoleIo(port); S.via = "own"; S.conn = "own"; await refresh();
  } else await connect(gesture);
}

function close() {
  if (S.busy) return;   // (an install on its way finishes first)
  S.open = false; root?.classList.remove("open");
  dropOwn(); S.conn = "none"; S.dev = null; S.file = null; S.fail = null;
}

async function onClick(e) {
  const btn = e.target.closest("button[data-act]");
  if (!btn || btn.disabled) return;
  const act = btn.dataset.act, li = btn.closest("li"), n = li ? +li.dataset.n : 0;
  if (act === "close") { close(); return; }
  if (act === "connect") { await connect(true); return; }
  if (act === "pick") { pickEl.click(); return; }
  if (act === "erase" && S.armed !== n) { S.armed = n; render(); setTimeout(() => { if (S.armed === n) { S.armed = 0; render(); } }, 3000); return; }
  S.armed = 0; S.fail = null;
  if (act === "install") {
    S.busy = { p: 0 }; S.done = false; render();
    try {
      await P.install(S.io, S.file.data, (p) => { S.busy.p = p; const c = root.querySelector(".go .ring circle"); if (c) { const C = 2 * Math.PI * 28; c.setAttribute("stroke-dashoffset", (C * (1 - p)).toFixed(1)); } });
      S.busy = null; S.file = null; S.done = true;
      await refresh();
      S.fresh = S.dev ? S.dev.n : 0; render(); setTimeout(() => { S.fresh = 0; S.done = false; if (S.open) render(); }, 1800);
    } catch (err) { S.busy = null; fault(err); await refresh(); }
    return;
  }
  if (act === "on" || act === "off" || act === "erase") {
    S.busy = { p: 0 }; render();
    try { await P.plugCmd(S.io, act, n); } catch (err) { fault(err); }
    S.busy = null; await refresh();
  }
}

// the file mark's menu gets a Plugins button (Web Serial only); a .kpl dropped on the page opens the sheet with it
function hook() {
  if (!navigator.serial && !window.__funePlugTest) return;
  const menu = document.getElementById("filemenu");
  if (menu && !document.getElementById("f-plugs")) {
    const b = document.createElement("button"); b.id = "f-plugs"; b.textContent = "Plugins";
    b.addEventListener("click", () => { menu.classList.remove("open"); open(null, true); });   // (a click: the port picker may open)
    menu.appendChild(b);
  }
  addEventListener("drop", (e) => {
    const fl = e.dataTransfer?.files[0];
    if (fl && /\.kpl$/i.test(fl.name)) { e.preventDefault(); e.stopImmediatePropagation(); takeFile(fl); }
  }, true);
}
hook();
window.funePlugins = { open, close, state: () => ({ conn: S.conn, dev: S.dev, playing: S.playing, busy: !!S.busy, fail: S.fail, file: S.file && (S.file.k?.uidText || S.file.bad) }), takeFile };
