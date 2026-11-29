#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""A demo timeline (fm1_demo.py's, docs/DEMO_VIDEO.md) played on the fm1-emu emulator instead of an FM-1: the screen as PNG
frames, the sound as a WAV, and an MP4 of both (the 240 x 240 screen scaled up nearest-neighbour on a dark frame, then an end
card over the sound's tail).

  python3 platforms/fm1hw/fm1_emu_demo.py TIMELINE.txt --fwsc build/fm1/kreisel.fwsc --song SONG.krs --bpm 98 \\
      --plug acid.kpl --plug ensemble.kpl --out DIR [--from-bar 2 --until 3] [--card "Fune" "A small music studio ..."]

The emulator: fm1-live from fm1-emu 0.5.1 or later (https://github.com/joakimeriksson/fm1-emu, MIT; --emu PATH or $FM1_LIVE),
run headless (--shot --record --lcd-only: the LCD every 16 ms, 62.5 fps, and the sound from power-on, ~2x real time).
Use a package built for it: KREISEL_FM1_BOOTCHECK=0 (docs/AUDIO.md).

The emulator has no USB console (and Fune does not hear its MIDI IN jack there), so nothing goes over either:
  - the plugins and the song are baked into a copy of the package (DIR/demo.fwsc), into its flash image where an FM-1 keeps
    them: each .kpl linked and laid in the plugins' region from 0x97000 as `fm1_plugin.py install` lays it on an FM-1 with
    none, the song saved as song 1 (0xF8000, with SAVE's commit record), which Fune opens at power-on.
  - the timeline's commands are played on the panel (FM1_BENCH_KEYS): btn NAME a button pressed and let go, knob K D the
    encoder turned D detents (spread as Fune accelerates one console command of D;
    sweep [STEP] as fm1_demo.py), track N HOME held with SELECT
    turned. These have the same effect as the console's commands, so the timeline also runs unchanged on an FM-1 with
    fm1_demo.py. page and note are refused here (MIDI IN is the only other way in, and it does not reach Fune in fm1-emu).
The start, as fm1_demo.py's: the SONG page (GLO; fm1_demo.py says page song), then PLAY: bar 1 beat 1. The end: PLAY again.
Needs ffmpeg, and Pillow for the end card."""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent.parent / "tools"))
from fm1_demo import parse_timeline  # noqa: E402
from fm1_plugin import link, load  # noqa: E402

PL_LO, PL_HI, PL_RAM_AT, PL_RAM = 0x97000, 0xE0000, 0x01C08000, 2048   # fm1_plugins.c
SECTOR = 4096
SONG1_AT = 0xF8000                                                    # fm1_store.c: object 0 (song 1), copy A
KS_MAGIC, KS_PAYLOAD = 0x5653524B, 0x100
XIP = 0x02000000 - 0x4000                                             # flash offset -> XIP address (FM1_XIP)
BTN = {"octdn": "OCTDN", "octup": "OCTUP", "fx": "FX", "sel": "SCL", "env": "ENV", "lfo": "LFO", "edit": "EDIT", "glo": "GLO",
       "home": "HOME", "save": "SAVE", "arp": "ARP", "seq": "SEQ", "play": "PLAY", "rec": "REC"}   # the console's -> fm1-emu's
ENC = {"sel": 0, "algo": 1, "k1": 2, "k2": 3, "k3": 4, "k4": 5, "presets": 6}                       # fm1-emu's encoder numbers
FRAME_MS = 16                                                         # fm1-live --record
AUDIO_HZ = 44118                                                      # fm1-live --record's audio.raw


# ---- the package: plugins and a song in its flash image ----------------------------------------------------------------------
def _unmask(b, key=0xFFFF):
    b = bytearray(b)
    for i in range(len(b)):
        b[i] ^= key & 0xFF
        key = ((key << 1) & 0xFFFF) ^ (0x1021 if key & 0x8000 else 0)
    return bytes(b)


def _package(data):
    """an FM-1 .fwsc (20 header blocks of 0x30, the last byte of each a marker): its stream (the blocks without their markers,
    then the rest: the entries' offsets count in it) and its entries (unmasked)"""
    hdr = b"".join(data[i * 0x30:i * 0x30 + 0x2F] for i in range(20))
    n = struct.unpack_from("<H", _unmask(hdr[:0x40]), 8)[0]
    entries = [bytearray(_unmask(hdr[0x40 + k * 0x50:0x90 + k * 0x50])) for k in range(n)]
    return hdr + data[20 * 0x30:], entries


def _repackage(data, stream, entries):
    hdr = bytearray(stream[:20 * 0x2F])
    for k, e in enumerate(entries):
        hdr[0x40 + k * 0x50:0x90 + k * 0x50] = _unmask(bytes(e))
    out = bytearray()
    for i in range(20):   # (each block's marker kept)
        out += hdr[i * 0x2F:(i + 1) * 0x2F] + data[i * 0x30 + 0x2F:i * 0x30 + 0x30]
    return bytes(out) + stream[20 * 0x2F:]


def bake(fwsc, plugs, song):
    """the package with its flash image grown to hold the plugins (linked as an install on an FM-1 with none lays them: the
    first free sectors, the first free RAM) and the song as song 1; returns (package, [(file, flash offset)]). For the emulator
    only: an FM-1's updater writes the app's area and no more."""
    data = Path(fwsc).read_bytes()
    stream, entries = _package(data)
    i0 = next(k for k, e in enumerate(entries) if struct.unpack_from("<H", e, 0)[0] == 0)   # the flash image
    off0, len0 = struct.unpack_from("<II", entries[i0], 8)
    flash = bytearray(stream[off0:off0 + len0])
    if len(flash) > PL_LO:
        sys.exit("the package's flash image already reaches the plugins' region")
    flash += b"\xFF" * (SONG1_AT + SECTOR - len(flash))
    at, ram, placed = 0, PL_RAM_AT, []
    for p in plugs:
        img_file, h = load(p)
        need = (h["data_size"] + h["bss_size"] + 3) & ~3
        size = (h["size"] + SECTOR - 1) // SECTOR * SECTOR
        if PL_LO + at + size > PL_HI or ram + need > PL_RAM_AT + PL_RAM:
            sys.exit(f"{p}: no room left in the plugins' region or their RAM")
        img = link(img_file, h, XIP + PL_LO + at, ram if need else 0)
        flash[PL_LO + at:PL_LO + at + len(img)] = img
        placed.append((Path(p).name, PL_LO + at))
        at += size
        ram += need
    if song:
        payload = Path(song).read_bytes()
        rec = struct.pack("<IHHIIIII", KS_MAGIC, 1, 0, 1, len(payload), zlib.crc32(payload), 0, 0)
        rec += struct.pack("<I", zlib.crc32(rec))
        flash[SONG1_AT:SONG1_AT + 32] = rec
        flash[SONG1_AT + KS_PAYLOAD:SONG1_AT + KS_PAYLOAD + len(payload)] = payload
    grow = len(flash) - len0
    new_stream = stream[:off0] + bytes(flash) + stream[off0 + len0:]
    struct.pack_into("<I", entries[i0], 12, len(flash))
    for k, e in enumerate(entries):   # (what came after the image moves along)
        o = struct.unpack_from("<I", e, 8)[0]
        if k != i0 and o >= off0 + len0:
            struct.pack_into("<I", e, 8, o + grow)
    return _repackage(data, new_stream, entries), placed


# ---- the timeline as panel input -------------------------------------------------------------------------------------------
def press(t, name, ms=100):
    return [(t, f"{name}"), (t + ms, f"{name}^")]


def keys_of(cues, t_play, spb, detent_ms, track=1):
    """(ms, FM1_BENCH_KEYS item) for the cues (fm1_demo.parse_timeline's), bar 1 beat 1 at t_play"""
    out, last = [], {}
    for beat, cmd, n in cues:
        w, t = cmd.split(), int(round(t_play + beat * spb * 1000))
        if w[0] == "btn" and len(w) == 2 and w[1] in BTN:
            out += press(t, BTN[w[1]])
        elif w[0] == "knob" and len(w) == 3 and w[1] in ENC:
            # the console's knob K D is one event: Fune's acceleration (k_knob_accel) takes the time since that knob's last
            # turn over D detents. fm1-emu turns a knob a detent at a time (several at once come in fast: accelerated), so the D
            # detents are spread that far apart, 60 ms (none lost) to 120 ms (one step each, with room for jitter). A first turn
            # or one the other way is one step a detent on Fune: 120 ms. (SELECT, ALGORITHM, PRESETS: a detent a step anyway,
            # and ALGORITHM's engine is taken once it rests: --detent-ms)
            d, (prev, pdir) = int(w[2]), last.get(w[1], (None, 0))
            if not w[1].startswith("k"):
                gap = detent_ms
            elif prev is None or pdir != (d > 0):
                gap = 120.0
            else:
                gap = min(120.0, max(60.0, (t - prev) / abs(d)))
            out += [(int(t + i * gap), f"e{ENC[w[1]]}:{1 if d > 0 else -1}") for i in range(abs(d))]
            last[w[1]] = (t, d > 0)
        elif w[0] == "track" and len(w) == 2 and 1 <= int(w[1]) <= 4:
            d, track = int(w[1]) - track, int(w[1])
            if d:   # (HOME held a short while: no HOME press, no strip of keycaps)
                out += [(t + 40 + i * detent_ms, f"e0:{1 if d > 0 else -1}") for i in range(abs(d))]
                out += [(t, "HOME"), (t + 40 + abs(d) * detent_ms + 60, "HOME^")]
        else:
            sys.exit(f"timeline line {n}: {cmd!r}: not on the panel here (btn, knob, sweep, track, stop)")
    return out


def end_card(path, size, title, line):
    from PIL import Image, ImageDraw, ImageFont
    w, h = size
    im = Image.new("RGB", (w, h), (0, 0, 0))
    d = ImageDraw.Draw(im)

    def font(px):
        for f in ("/System/Library/Fonts/HelveticaNeue.ttc", "/System/Library/Fonts/Helvetica.ttc",
                  "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"):
            if os.path.exists(f):
                return ImageFont.truetype(f, px)
        return ImageFont.load_default()
    f1, f2 = font(h // 8), font(h // 32)
    b1, b2 = d.textbbox((0, 0), title, font=f1), d.textbbox((0, 0), line, font=f2)
    h1, gap = b1[3] - b1[1], h // 28
    y = (h - (h1 + gap + b2[3] - b2[1])) // 2
    d.text(((w - (b1[2] - b1[0])) // 2 - b1[0], y - b1[1]), title, font=f1, fill=(255, 255, 255))
    d.text(((w - (b2[2] - b2[0])) // 2 - b2[0], y + h1 + gap - b2[1]), line, font=f2, fill=(255, 255, 255))
    im.save(path)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("timeline")
    ap.add_argument("--fwsc", required=True, help="the FM-1 package (built with KREISEL_FM1_BOOTCHECK=0)")
    ap.add_argument("--song", help="the .krs, opened at power-on as song 1")
    ap.add_argument("--plug", action="append", default=[], help="a .kpl to install (in this order; repeat)")
    ap.add_argument("--bpm", type=float, required=True, help="the song's tempo")
    ap.add_argument("--out", required=True, help="a folder: demo.fwsc, frames/, demo.wav, demo.mp4")
    ap.add_argument("--emu", default=os.environ.get("FM1_LIVE", "fm1-live"), help="fm1-live (fm1-emu 0.5.1 or later)")
    ap.add_argument("--boot-ms", type=int, default=3000, help="power-on to the SONG page")
    ap.add_argument("--fps", type=float, default=30)
    ap.add_argument("--detent-ms", type=int, default=60, help="between the detents of one knob command")
    ap.add_argument("--from-bar", type=float, default=1, help="the video from this bar (a part: a proof)")
    ap.add_argument("--until", type=float, default=0, help="the video to the end of this bar (else to the stop and its tail)")
    ap.add_argument("--tail", type=float, default=3.5, help="seconds of the end card (and of sound after the stop)")
    ap.add_argument("--card", nargs=2, metavar=("TITLE", "LINE"), help="the end card, white on black, over the tail")
    ap.add_argument("--card-bar", type=float, default=0,
                    help="the end card from this bar on, the song playing on under it and fading out over --tail (Fune's stop "
                         "cuts the effects' tails: no delay rings after it); else from the stop")
    ap.add_argument("--canvas", default="1080x1080", help="the video's frame, WxH (the screen at the largest whole scale)")
    ap.add_argument("--bg", default="0x101012")
    a = ap.parse_args()

    out = Path(a.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    pkg, placed = bake(a.fwsc, a.plug, a.song)
    (out / "demo.fwsc").write_bytes(pkg)
    for name, off in placed:
        print(f"  {name} at flash {off:#x}")

    cues = parse_timeline(a.timeline)
    spb = 60.0 / a.bpm
    end_beat = next((c[0] for c in cues if c[1] == "stop"), None)
    if end_beat is None:
        end_beat = (int(max(c[0] for c in cues) // 4) + 1) * 4 if cues else 4
    cues = [c for c in cues if c[0] < end_beat and c[1] != "stop"]
    t_play = a.boot_ms + 500
    t_stop = t_play + end_beat * spb * 1000
    keys = press(a.boot_ms, "GLO") + press(t_play, "PLAY") + keys_of(cues, t_play, spb, a.detent_ms)
    keys += press(int(round(t_stop)), "PLAY")
    keys.sort(key=lambda k: k[0])
    v0 = t_play + (a.from_bar - 1) * 4 * spb * 1000
    whole = not a.until or a.until * 4 >= end_beat
    fade = bool(whole and a.card and a.card_bar)
    v_screen = t_play + ((a.card_bar - 1) * 4 if fade else end_beat if whole else a.until * 4) * spb * 1000
    v1 = v_screen + (a.tail * 1000 if whole else 0)
    run_ms = int(max(v1, t_stop)) + 100
    (out / "keys.txt").write_text(",".join(f"{t}:{k}" for t, k in keys))   # (the script, as fm1-live reads it)

    rec = out / "rec"
    if rec.exists():
        shutil.rmtree(rec)
    env = dict(os.environ, FM1_BENCH_KEYS="@" + str(out / "keys.txt"))
    print(f"fm1-live: {run_ms / 1000:.1f} s from power-on; PLAY at {t_play} ms, the stop at {t_stop / 1000:.2f} s; "
          f"{len(keys)} inputs")
    r = subprocess.run([a.emu, "--fwsc", str(out / "demo.fwsc"), "--midi", "none", "--shot", str(run_ms), "--record", str(rec),
                        "--lcd-only"], cwd=out, env=env, capture_output=True, text=True)
    (out / "emu.log").write_text(r.stdout + r.stderr)
    if r.returncode or not (rec / "audio.raw").exists():
        sys.exit(f"fm1-live failed ({r.returncode}): see {out / 'emu.log'}")

    # the frames: the LCD every 16 ms, taken at --fps (the latest frame at each time)
    fr = out / "frames"
    if fr.exists():
        shutil.rmtree(fr)
    fr.mkdir()
    n_screen = int((v_screen - v0) / 1000 * a.fps)
    n_all = int((v1 - v0) / 1000 * a.fps)
    for i in range(n_screen):
        src = rec / f"{int((v0 + i * 1000 / a.fps) // FRAME_MS):06d}.ppm"
        if not src.exists():
            sys.exit(f"no frame {src.name}: see {out / 'emu.log'}")
        os.link(src, fr / f"f{i:05d}.ppm")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-start_number", "0", "-i", str(fr / "f%05d.ppm"), "-start_number", "0",
                    str(fr / "f%05d.png")],
                   check=True)
    for p in fr.glob("*.ppm"):
        p.unlink()

    # the sound: from the first frame to the last, at 44.1 kHz
    wav = out / "demo.wav"
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "s16le", "-ar", str(AUDIO_HZ), "-ac", "2", "-ss", f"{v0 / 1000:.4f}",
                    "-t", f"{n_all / a.fps:.4f}", "-i", str(rec / "audio.raw"), "-af", "aresample=44100" + (   # (times from 0: the cut)
                        f",afade=t=out:st={n_screen / a.fps:.4f}:d={(n_all - n_screen) / a.fps:.4f}:curve=qsin" if fade else ""),
                    "-ar", "44100", str(wav)], check=True)
    shutil.rmtree(rec)

    # the video
    W, H = map(int, a.canvas.split("x"))
    scale = min(W, H) // 240
    screen = (f"scale={240 * scale}:{240 * scale}:flags=neighbor,pad={W}:{H}:(ow-iw)/2:(oh-ih)/2:color={a.bg},"
              f"setsar=1,format=yuv420p")
    mp4 = out / "demo.mp4"
    cmd = ["ffmpeg", "-v", "error", "-y", "-framerate", str(a.fps), "-i", str(fr / "f%05d.png")]
    if a.card and whole and n_all > n_screen:
        card = out / "card.png"
        end_card(card, (W, H), *a.card)
        cmd += ["-loop", "1", "-framerate", str(a.fps), "-t", f"{(n_all - n_screen) / a.fps:.4f}", "-i", str(card), "-i", str(wav),
                "-filter_complex", f"[0:v]{screen}[s];[1:v]format=yuv420p,setsar=1[c];[s][c]concat=n=2:v=1:a=0[v]",
                "-map", "[v]", "-map", "2:a"]
    else:
        cmd += ["-i", str(wav), "-vf", screen, "-map", "0:v", "-map", "1:a"]
    cmd += ["-c:v", "libx264", "-crf", "14", "-preset", "slow", "-tune", "animation", "-pix_fmt", "yuv420p",
            "-c:a", "aac", "-b:a", "256k", "-movflags", "+faststart", str(mp4)]
    subprocess.run(cmd, check=True)
    print(f"{mp4}: {n_all / a.fps:.1f} s ({n_screen} frames of the screen in {fr.name}/, {wav.name})")


if __name__ == "__main__":
    main()
