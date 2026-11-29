// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
// Outside plugins on the FM-1 from the browser: what platforms/fm1hw/fm1_plugin.py does, over the same console (fm1_console.c:
// plugs, plugput, plugdata, plugend, plugoff, plugon, plugerase; docs/PLUGIN_SDK.md "On the FM-1"). A plugin is a .kpl file
// (tools/kpl_build.py; the format src/kreisel_plugin_image.h): an image linked at 0 and its relocations after it. The FM-1 names the
// place and the RAM (plugput); this links the file for them (k_image_link, fm1_plugin.py link()), sends it and the FM-1 writes the
// magic last. No DOM here: the sheet is fm1_plugins_sheet.js; tests/fm1_plugins_test.mjs runs this under Node.
//
// The console comes as an `io`: { ask(cmd, timeout) -> the reply line, askLines(cmd, more, timeout) -> [lines] (more(first line):
// how many lines follow it), run(fn) -> fn() while nothing else uses the console's one transfer buffer }. The Link's port gives
// one (app.html window.funeLink.io), a port of our own another (consoleIo).
import { Console, crc32 } from "./transfer/transfer.js";

export const HDR = 64, MAGIC = 0x4D49504B, FORMAT = 1, SECTOR = 4096, RELOC_RAM = 0x80000000, RELOC_OFF = 0x3FFFFFFF;
export const LINE = 27;        // bytes a plugdata line (a console line holds 63 characters)
export const MAX_IMAGES = 8;   // fm1_plugins.c PL_MAX
export const KINDS = ["synth", "drum", "effect"];
export const STATES = ["new", "live", "off", "skipped", "bad", "older", "refused"];   // con_plugs' words (K_IMG_*)

const err = (code, extra = {}) => Object.assign(new Error(code), { code, ...extra });
const u16 = (b, o) => b[o] | b[o + 1] << 8;
const u32 = (b, o) => (b[o] | b[o + 1] << 8 | b[o + 2] << 16 | b[o + 3] << 24) >>> 0;
const put32 = (b, o, v) => { b[o] = v & 255; b[o + 1] = (v >>> 8) & 255; b[o + 2] = (v >>> 16) & 255; b[o + 3] = (v >>> 24) & 255; };
export const uidStr = (u) => [24, 16, 8, 0].map((s) => String.fromCharCode((u >>> s) & 255)).join("");
export const hex8 = (v) => (v >>> 0).toString(16).toUpperCase().padStart(8, "0");

// the header's own CRC: bytes 4 .. 59 with flags (byte 7) as 0xFF (kpl_build.py hcrc)
export function hcrc(b) {
  const h = Uint8Array.from(b.subarray(4, 60));
  h[3] = 0xFF;
  return crc32(h);
}

// KImageHeader, field by field (kpl_build.py HDR_FMT)
export function header(b) {
  return {
    magic: u32(b, 0), hdr_size: u16(b, 4), format: b[6], flags: b[7], api: u16(b, 8), version: b[10], kind: b[11], uid: u32(b, 12),
    base: u32(b, 16), size: u32(b, 20), record: u32(b, 24), data_off: u32(b, 28), data_size: u32(b, 32), bss_size: u32(b, 36),
    ram: u32(b, 40), nreloc: u32(b, 44), crc: u32(b, 48), hcrc: u32(b, 60),
  };
}

// KEngine.name of the record, read from the image linked at 0 (KPlugin.desc at 12, KEngine.name at 0): kpl_build.py plugin_name
function pluginName(b, h) {
  const desc = h.record + 16 <= h.size ? u32(b, h.record + 12) : 0;
  const p = desc && desc + 4 <= h.size ? u32(b, desc) : 0;
  if (!p || p >= h.size) return "?";
  let s = "";
  for (let i = p; i < h.size && b[i]; i++) { if (b[i] < 32 || b[i] > 126 || s.length > 31) return "?"; s += String.fromCharCode(b[i]); }
  return s || "?";
}

// a .kpl as built, checked as kpl_build.py parse() checks it: { ...header, name, uidText, ramNeed, sectors }.
// Errors (code): notkpl, header, short, damaged, linked
export function parseKpl(data) {
  const b = data instanceof Uint8Array ? data : new Uint8Array(data);
  if (b.length < HDR) throw err("notkpl");
  const h = header(b);
  if (h.magic !== MAGIC || h.hdr_size !== HDR || h.format !== FORMAT) throw err("notkpl");
  if (h.hcrc !== hcrc(b)) throw err("header");
  if (h.size > b.length || b.length !== h.size + 4 * h.nreloc || h.size % 4) throw err("short");
  if (crc32(b.subarray(HDR, h.size)) !== h.crc) throw err("damaged");
  if (h.base) throw err("linked");
  return { ...h, name: pluginName(b, h), uidText: uidStr(h.uid), kindText: KINDS[h.kind] || String(h.kind),
           ramNeed: h.data_size + h.bss_size, sectors: Math.ceil(h.size / SECTOR), apiText: (h.api >> 8) + "." + (h.api & 255) };
}

// the file linked for base and ram: the image, its header sealed (k_image_link, fm1_plugin.py link()). Errors: reloc, noram
export function linkKpl(data, base, ram) {
  const b = data instanceof Uint8Array ? data : new Uint8Array(data);
  const h = parseKpl(b), size = h.size, img = b.slice(0, size);
  for (let i = 0; i < h.nreloc; i++) {
    const r = u32(b, size + 4 * i), off = r & RELOC_OFF;
    if (off < HDR || off > size - 4 || (r & 0x40000000)) throw err("reloc");
    const isRam = (r & RELOC_RAM) !== 0;
    if (isRam && !ram) throw err("noram");
    put32(img, off, (u32(img, off) + (isRam ? ram : base)) >>> 0);
  }
  put32(img, 16, base >>> 0);
  put32(img, 40, h.data_size + h.bss_size ? ram >>> 0 : 0);
  put32(img, 44, 0);
  put32(img, 48, crc32(img.subarray(HDR)));
  put32(img, 60, hcrc(img));
  return img;
}

// `plugs` and its lines (con_plugs): { n, live, free, ram, pool, boot, xip, plugs: [{ n, at, bytes, uid, v, kind, ram, state, on, err?, engine?, name? }] }
export function parsePlugs(lines) {
  const kv = (s) => { const o = {}; for (const m of s.matchAll(/(\w+)=(\S+)/g)) o[m[1]] = m[2]; return o; };
  const first = lines[0] || "";
  if (!/^plugs n=\d+/.test(first)) throw err("device", { reply: first });
  const a = kv(first);
  const out = { n: +a.n, live: +a.live, free: +a.free, ram: +a.ram, pool: +a.pool, boot: a.boot || "none", xip: +a.xip || 0, plugs: [] };
  for (const line of lines.slice(1)) {
    const m = /^plug (\d+) (.*)$/.exec(line);
    if (!m) continue;
    const nm = / name=(.*)$/.exec(m[2]), o = kv(m[2].replace(/ name=.*$/, ""));
    out.plugs.push({ n: +m[1], at: parseInt(o.at, 16) || 0, bytes: +o.bytes || 0, uid: o.uid || "????", v: +o.v || 0, kind: +o.kind || 0,
                     kindText: KINDS[+o.kind] || o.kind, ram: +o.ram || 0, state: o.state || "new", on: o.on === "1",
                     err: o.err !== undefined ? +o.err : null, engine: o.engine !== undefined ? +o.engine : null, name: nm ? nm[1].trim() : null });
  }
  return out;
}

// whether a parsed .kpl fits what `plugs` says: the flash (whole sectors), the RAM pool, the list of eight. Free bytes need not be in
// one run, so the FM-1 may still say "no room" (plugput): a yes here is "probably", a no is sure.
export function fits(k, dev) {
  const need = k.sectors * SECTOR, ramNeed = (k.ramNeed + 3) & ~3;
  const flash = { need, free: dev.free, ok: need <= dev.free };
  const ram = { need: ramNeed, used: dev.ram, pool: dev.pool, ok: ramNeed === 0 || dev.ram + ramNeed <= dev.pool };
  const slots = { n: dev.n, max: MAX_IMAGES, ok: dev.n < MAX_IMAGES };
  const same = dev.plugs.filter((p) => p.uid === k.uidText);
  const live = same.find((p) => p.state === "live");
  return { flash, ram, slots, same, later: !!live, ok: flash.ok && ram.ok && slots.ok };
}

const refusal = (r, what) => {
  if (/playing/.test(r)) return err("playing", { reply: r });
  if (/no room/.test(r)) return err("noroom", { reply: r });
  if (/no RAM/.test(r)) return err("noram", { reply: r });
  if (/full/.test(r)) return err("full", { reply: r });
  if (/plugerase live/.test(r)) return err("live", { reply: r });
  if (/no switch left/.test(r)) return err("noswitch", { reply: r });
  if (/crc|read back/.test(r)) return err("garbled", { reply: r });
  return err(r ? "refused" : "noreply", { reply: r, what });
};

export async function listPlugs(io) {
  return io.run(async () => parsePlugs(await io.askLines("plugs", (l) => { const m = /^plugs n=(\d+)/.exec(l); return m ? +m[1] : 0; }, 2500)));
}

// a .kpl into the FM-1. progress(0..1). -> { base, ram, live, reply }. Errors: playing, noroom, noram, full, garbled, refused, noreply (+ parseKpl's)
export async function install(io, data, progress = () => {}) {
  const k = parseKpl(data);
  return io.run(async () => {
    progress(0);
    let r = await io.ask(`plugput ${k.size} ${k.ramNeed}`, 8000 + 500 * k.sectors);   // (erases its sectors: up to ~0.4 s each)
    const m = /^ok base=0x([0-9A-Fa-f]{8}) ram=0x([0-9A-Fa-f]{8})/.exec(r);
    if (!m) throw refusal(r, "plugput");
    const base = parseInt(m[1], 16), ram = parseInt(m[2], 16), img = linkKpl(data, base, ram);
    progress(0.05);
    for (let i = 0; i < img.length; i += LINE) {
      const part = img.subarray(i, i + LINE), end = Math.min(i + LINE, img.length);
      r = await io.ask("plugdata " + Array.from(part, (x) => x.toString(16).padStart(2, "0")).join(""), 3000);
      if (r !== `ok n=${end}`) throw refusal(r, "plugdata");
      progress(0.05 + 0.9 * end / img.length);
    }
    r = await io.ask(`plugend 0x${hex8(crc32(img))}`, 6000);
    if (!r.startsWith("ok")) throw refusal(r, "plugend");
    progress(1);
    return { base, ram, live: !/live=0/.test(r), reply: r };
  });
}

// plugon N / plugoff N (from the next start; on also takes it now when it can), plugerase N (not one live). Errors: playing, live, noswitch, refused
export async function plugCmd(io, verb, n) {
  return io.run(async () => {
    const r = await io.ask(`plug${verb} ${n}`, 6000);
    if (!r.startsWith("ok")) throw refusal(r, "plug" + verb);
    return r;
  });
}

// whether the FM-1 plays (stat's playing=): the writes are refused then
export async function isPlaying(io) {
  return io.run(async () => { const r = await io.ask("stat", 2000); const m = /\bplaying=(\d)/.exec(r); return m ? m[1] === "1" : null; });
}

// a port of our own (not linked): transfer.js's Console with replies of several lines
class PlugConsole extends Console {
  askLines(cmd, more, timeout = 2000) {
    const run = async () => {
      this.buf = "";
      await this.writer.write(new TextEncoder().encode(cmd + "\r"));
      const until = Date.now() + timeout, lines = [];
      let want = 1;
      while (Date.now() < until && !this.closed && lines.length < want) {
        const nl = this.buf.indexOf("\n");
        if (nl < 0) { await new Promise((r) => setTimeout(r, 5)); continue; }
        const line = this.buf.slice(0, nl).trim();
        this.buf = this.buf.slice(nl + 1);
        if (!line) continue;
        lines.push(line);
        if (lines.length === 1) want = 1 + more(line);
      }
      if (lines.length < want) throw err(this.closed ? "lost" : "noreply", { cmd });
      return lines;
    };
    const p = this.queue.then(run, run);
    this.queue = p.catch(() => {});
    return p;
  }
}
export async function consoleIo(port) {
  const con = new PlugConsole(port);
  await con.open();
  return { ask: (c, t) => con.ask(c, t), askLines: (c, m, t) => con.askLines(c, m, t), run: (fn) => fn(), close: () => con.close(), own: true };
}
