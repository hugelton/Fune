// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
// The web app's plugin installer (platforms/web/fm1_plugins.js) against fm1_plugin.py and a simulated FM-1 console:
// - a .kpl read as kpl_build.py reads it (BEEP, FLAT: platforms/web/fixtures, built by tools/kpl_build.py), damage refused;
// - linked for a base and a RAM address: the same bytes as fm1_plugin.py's link() (python3), RAM relocations too (FLAT's .bss);
// - over a pretend console (fm1_console.c's plugs, plugput, plugdata, plugend, plugoff, plugon, plugerase, stat): the list,
//   what fits, an install that arrives as fm1_plugin.py would send it, a second version of a live id, a refusal while playing,
//   no room, the eight images, off, on, an erase refused while live.
//   node tests/fm1_plugins_test.mjs [FILE.kpl ...]   (more .kpl files to compare with fm1_plugin.py, e.g. build/fm1/plugins/*.kpl)
import { readFileSync, existsSync } from "node:fs";
import { spawnSync } from "node:child_process";
import { fileURLToPath } from "node:url";
import { dirname, join } from "node:path";
import * as P from "../platforms/web/fm1_plugins.js";
import { crc32 } from "../platforms/web/transfer/transfer.js";

const root = join(dirname(fileURLToPath(import.meta.url)), "..");
let fails = 0;
const check = (ok, what) => { console.log(`${ok ? "ok  " : "FAIL"} ${what}`); if (!ok) fails++; };
const throwsCode = async (f, code, what) => {
  try { await f(); check(false, `${what}: no error`); } catch (e) { check(e.code === code, `${what} (${e.code})`); }
};
const hex = (b) => Buffer.from(b).toString("hex");
const fixtures = ["beep.kpl", "flat.kpl"].map((f) => join(root, "platforms/web/fixtures", f));
const files = [...fixtures, ...process.argv.slice(2)];

// ---- the file
const beep = new Uint8Array(readFileSync(fixtures[0])), flat = new Uint8Array(readFileSync(fixtures[1]));
const kb = P.parseKpl(beep), kf = P.parseKpl(flat);
check(kb.name === "BEEP" && kb.uidText === "beep" && kb.version === 1 && kb.kindText === "synth" && kb.sectors === 1 && kb.ramNeed === 0,
      `BEEP read: ${kb.name} '${kb.uidText}' v${kb.version} ${kb.kindText}, ${kb.size} bytes, ${kb.nreloc} relocations, interface ${kb.apiText}`);
check(kf.name === "FLAT" && kf.ramNeed > 0 && kf.sectors === 2, `FLAT read: RAM ${kf.data_size} + ${kf.bss_size}, ${kf.sectors} sectors`);
await throwsCode(() => P.parseKpl(beep.slice(0, 40)), "notkpl", "shorter than a header");
await throwsCode(() => P.parseKpl(new TextEncoder().encode("KRSG".padEnd(100, "x"))), "notkpl", "a song is not a plugin");
{ const d = beep.slice(); d[12] ^= 1; await throwsCode(() => P.parseKpl(d), "header", "a header byte changed"); }
{ const d = beep.slice(); d[200] ^= 1; await throwsCode(() => P.parseKpl(d), "damaged", "a code byte changed"); }
await throwsCode(() => P.parseKpl(beep.slice(0, beep.length - 4)), "short", "a relocation cut off");
{ const l = P.linkKpl(beep, 0x02093000, 0x01C08000); await throwsCode(() => P.parseKpl(l), "linked", "a linked image is not a file to send"); }
await throwsCode(() => P.linkKpl(flat, 0x02093000, 0), "noram", "FLAT needs RAM; none given");

// ---- linked: the same bytes as fm1_plugin.py's link()
const PY = `import sys
sys.path.insert(0, ${JSON.stringify(join(root, "platforms/fm1hw"))}); sys.path.insert(0, ${JSON.stringify(join(root, "tools"))})
from fm1_plugin import load, link
data, h = load(sys.argv[1])
sys.stdout.write(link(data, h, int(sys.argv[2], 0), int(sys.argv[3], 0)).hex())`;
const places = [[0x02093000, 0x01C08000], [0x020A1000, 0x01C08010], [0x020DF000, 0x01C087FC]];
const py = spawnSync("python3", ["-c", "import struct, zlib"], { encoding: "utf8" });
if (py.status !== 0) console.log("skip fm1_plugin.py comparison (no python3)");
else for (const f of files) {
  if (!existsSync(f)) { check(false, `${f}: no such file`); continue; }
  const d = new Uint8Array(readFileSync(f));
  for (const [base, ram] of places) {
    const r = spawnSync("python3", ["-c", PY, f, String(base), String(ram)], { encoding: "utf8" });
    if (r.status !== 0) { check(false, `fm1_plugin.py on ${f}: ${r.stderr.trim()}`); continue; }
    const mine = hex(P.linkKpl(d, base, ram));
    check(mine === r.stdout, `${f.replace(root + "/", "")} at 0x${P.hex8(base)} ram 0x${P.hex8(ram)}: the same ${mine.length / 2} bytes as fm1_plugin.py`);
  }
}

// ---- a pretend FM-1 console (the replies fm1_console.c gives)
function fakeFm1() {
  const dev = { playing: 0, images: [], free: 73 * 4096, pool: 2048, pin: null, log: [], received: [] };
  const used = () => dev.images.reduce((s, i) => s + Math.ceil(i.bytes / 4096) * 4096, 0);
  const ramUsed = () => dev.images.reduce((s, i) => s + ((i.ram + 3) & ~3), 0);
  dev.answer = (cmd) => {
    dev.log.push(cmd.split(" ")[0]);
    const w = cmd.trim().split(/\s+/);
    if (w[0] === "stat") return `stat stage=9 up_ms=1 playing=${dev.playing} step=-1`;
    if (w[0] === "plugs") {
      const lines = [`plugs n=${dev.images.length} live=${dev.images.filter((i) => i.state === "live").length} free=${dev.free - used()} ram=${ramUsed()} pool=${dev.pool} boot=loaded xip=1`];
      dev.images.forEach((i, k) => lines.push(`plug ${k + 1} at=0x${(0x097000 + i.off).toString(16).toUpperCase()} bytes=${i.bytes} uid=${i.uid} v=${i.v} kind=${i.kind} ram=${i.ram} state=${i.state} on=${i.on}` +
        (i.state === "live" ? ` engine=${12 + k} name=${i.name}` : "")));
      return lines.join("\r\n");
    }
    if (w[0] === "plugput") {
      const a = +w[1], b = +w[2];
      if (dev.playing) return "err plugput playing (stop first)";
      if (dev.images.length >= 8) return "err plugput full (plugerase one)";
      if (Math.ceil(a / 4096) * 4096 > dev.free - used()) return "err plugput no room";
      if (b && ramUsed() + b > dev.pool) return "err plugput no RAM";
      const off = used();
      dev.pin = { off, size: a, base: 0x02093000 + off, ram: b ? 0x01C08000 + ramUsed() : 0, data: [] };
      return `ok base=0x${P.hex8(dev.pin.base)} ram=0x${P.hex8(dev.pin.ram)}`;
    }
    if (w[0] === "plugdata") {
      if (!dev.pin) return "err plugdata HEX (after plugput)";
      for (let i = 0; i < w[1].length; i += 2) dev.pin.data.push(parseInt(w[1].slice(i, i + 2), 16));
      return `ok n=${dev.pin.data.length}`;
    }
    if (w[0] === "plugend") {
      const p = dev.pin, img = Uint8Array.from(p?.data || []);
      if (!p || img.length !== p.size) return "err plugend CRC (after plugput and all its plugdata)";
      if (crc32(img) !== parseInt(w[1], 16)) return "err plugend crc";
      const h = P.header(img);
      if (h.base !== p.base || h.hcrc !== P.hcrc(img) || h.nreloc !== 0 || crc32(img.subarray(64)) !== h.crc) return "err plugend not linked for the place plugput gave";
      const uid = P.uidStr(h.uid), older = dev.images.find((i) => i.uid === uid && i.state === "live");
      dev.received.push({ img, base: p.base, ram: p.ram });
      dev.images.push({ off: p.off, bytes: h.size, uid, v: h.version, kind: h.kind, ram: h.data_size + h.bss_size, state: older ? "new" : "live", on: 1, name: uid.toUpperCase() });
      dev.pin = null;
      return `ok n=${img.length} uid=${uid} live=${older ? 0 : 1}`;
    }
    const m = /^plug(on|off|erase)$/.exec(w[0]);
    if (m) {
      const i = dev.images[+w[1] - 1];
      if (!i) return "err plug number (plugs)";
      if (dev.playing) return "err playing (stop first)";
      if (m[1] === "erase") { if (i.state === "live") return "err plugerase live (plugoff N, restart, then plugerase N) -1"; dev.images.splice(+w[1] - 1, 1); return "ok erased"; }
      i.on = m[1] === "on" ? 1 : 0;
      if (i.state !== "live") i.state = i.on ? "new" : "off";
      return "ok on=" + i.on;
    }
    return "err unknown";
  };
  return dev;
}
function simPort(answer) {   // a port as Web Serial gives it (tests/transfer_test.mjs)
  let ctl;
  const readable = new ReadableStream({ start(c) { ctl = c; } });
  const enc = new TextEncoder();
  let line = "";
  const writable = new WritableStream({
    write(chunk) {
      line += new TextDecoder().decode(chunk);
      let i;
      while ((i = line.indexOf("\r")) >= 0) {
        const cmd = line.slice(0, i); line = line.slice(i + 1);
        const r = answer(cmd);
        if (r !== null) setTimeout(() => ctl.enqueue(enc.encode(r + "\r\n")), 1);
      }
    },
  });
  return { open: async () => {}, close: async () => {}, setSignals: async () => {}, readable, writable };
}

const dev = fakeFm1();
const io = await P.consoleIo(simPort(dev.answer));
let s = await P.listPlugs(io);
check(s.n === 0 && s.free === 73 * 4096 && s.pool === 2048 && s.plugs.length === 0, `an empty FM-1: free ${s.free}, pool ${s.pool}`);
let f = P.fits(kb, s);
check(f.ok && f.flash.need === 4096 && f.ram.need === 0 && !f.later, "BEEP fits: one sector, no RAM");
const prog = [];
let r = await P.install(io, beep, (x) => prog.push(x));
check(r.live && r.base === 0x02093000, `BEEP installed at 0x${P.hex8(r.base)}, live`);
check(prog[0] === 0 && prog[prog.length - 1] === 1 && prog.every((x, i) => !i || x >= prog[i - 1]), `progress rises 0 .. 1 (${prog.length} steps)`);
check(dev.log.filter((c) => c === "plugdata").length === Math.ceil(kb.size / P.LINE), `${Math.ceil(kb.size / P.LINE)} plugdata lines of ${P.LINE} bytes`);
check(hex(dev.received[0].img) === hex(P.linkKpl(beep, 0x02093000, 0)), "what arrived is the file linked for the place given");
r = await P.install(io, flat);
check(r.live && r.ram === 0x01C08000 && dev.received[1].ram === 0x01C08000, `FLAT installed, its RAM at 0x${P.hex8(r.ram)}`);
s = await P.listPlugs(io);
check(s.n === 2 && s.plugs[0].uid === "beep" && s.plugs[0].name === "BEEP" && s.plugs[0].state === "live" && s.plugs[0].on && s.plugs[1].bytes === kf.size,
      `the list: ${s.plugs.map((p) => `${p.n} ${p.name} '${p.uid}' v${p.v} ${p.kindText} ${p.bytes} ${p.state}`).join(", ")}`);
f = P.fits(kb, s);
check(f.ok && f.later && f.same.length === 1, "BEEP again: fits, plays from the next start (its id is live)");
r = await P.install(io, beep);
check(!r.live, "the second BEEP is written, not live");
dev.playing = 1;
check(await P.isPlaying(io) === true, "stat says it plays");
await throwsCode(() => P.install(io, beep), "playing", "an install while it plays");
await throwsCode(() => P.plugCmd(io, "off", 1), "playing", "off while it plays");
dev.playing = 0;
await throwsCode(() => P.plugCmd(io, "erase", 1), "live", "erase of a live one");
check((await P.plugCmd(io, "off", 3)).startsWith("ok"), "off");
s = await P.listPlugs(io);
check(s.plugs[2].state === "off" && !s.plugs[2].on, "the list says off");
check((await P.plugCmd(io, "on", 3)).startsWith("ok"), "on again");
check((await P.plugCmd(io, "erase", 3)).startsWith("ok") && (await P.listPlugs(io)).n === 2, "erased: two left");
dev.free = 3 * 4096;
s = await P.listPlugs(io);
f = P.fits(kf, s);
check(!f.ok && !f.flash.ok && f.flash.free === 0, "no room left: the check says so before sending");
await throwsCode(() => P.install(io, flat), "noroom", "and the FM-1 says no room");
dev.free = 73 * 4096; dev.pool = 4;   // FLAT's 4 bytes taken already
check(!P.fits(kf, await P.listPlugs(io)).ram.ok, "the RAM pool full: the check says so");
await throwsCode(() => P.install(io, flat), "noram", "and the FM-1 says no RAM");
dev.pool = 2048;
for (let i = (await P.listPlugs(io)).n; i < 8; i++) await P.install(io, beep);
s = await P.listPlugs(io);
check(s.n === 8 && !P.fits(kb, s).slots.ok, "eight images: the list is full");
await throwsCode(() => P.install(io, beep), "full", "and the FM-1 says full");
await io.close();

console.log(fails ? `${fails} FAILED` : "fm1_plugins_test: all ok");
process.exit(fails ? 1 : 0);
