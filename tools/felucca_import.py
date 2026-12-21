#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""Turn a Felucca FUN10 project, or a felucca-backup file, into a Fune .fune song.

The layout is the one published in Felucca's editor protocol (projects FUN10, song
sections, FM6 packed voices, the backup JSON). This writes Fune's own KRSG file.
Engines Fune does not have stay silent notes are kept where the engine maps.

  felucca_import.py IN OUT.fune
  felucca_import.py BACKUP.json OUTDIR
"""
import base64
import json
import struct
import sys
import zlib
from pathlib import Path

# Fune engine uids and the built-in versions a song must not exceed.
# Felucca indices: 0 ANALOG, 1 DIGITAL (retired → FM6), 2 PHASE, 3 LOFI, 4 SAMPLE,
# 5 VOICE, 6 TRIO, 7 WHEEL, 8 GRAIN, 9 PHYS, 10 DRUM, 11 NOISE, 12 FM6, 13 SLICE.
ENG = {
    0: (b"KANL", 2, 20),
    1: (b"KFM6", 1, 8),    # DIGITAL was replaced by FM6 in Felucca 1.0; firmware loads it as FM6
    2: (b"KPHS", 2, 19),
    3: (b"KLOF", 2, 15),
    5: (b"KFMT", 1, 12),   # VOICE → Formant
    6: (b"KTRI", 2, 19),
    7: (b"KOGN", 1, 18),
    10: (b"DRUM", 1, 14),
    11: (b"KLOF", 2, 15),  # NOISE folded into Lofi
    12: (b"KFM6", 1, 8),
}
ENG_NAME = {
    0: "Analog", 1: "Digital", 2: "Phase", 3: "Lofi", 4: "Sample", 5: "Voice",
    6: "Trio", 7: "Wheel", 8: "Grain", 9: "Phys", 10: "Drum", 11: "Noise",
    12: "FM6", 13: "Slice",
}
# Felucca's eight engine values, by the labels Fune still uses. A label Fune does not have is left out.
ELABEL = {
    0: ("WAVE", "DTN", "MIX", "NOIS", "CUT", "RES", "DRV", "KTR"),
    2: ("WAVE", "WAVE2", "DCW", "ENV", "DTN", "LINE", "SUB", "FOLD"),
    3: ("WAVE", "WAVE", "DUTY", "CRSH", "SWP", "VIB", "ARP", "TONE"),
    5: ("VOWL", "VOWL2", "TALK", "SHIFT", "BUZZ", "BRTH", "Q", "RAND"),
    6: ("WAVE", "INT2", "INT3", "DTN", "MODE", "CUT", "RES", "PW"),
    7: ("REG", "SUB", "BODY", "TOP", "PERC", "CLICK", "DRV", "ROTR"),
    10: ("KIT", "TUNE", "TONE", "DECY", "SNAP", "ACC", "KICK", "DRV"),
}
# Labels whose Felucca name is not Fune's.
ALIAS = {
    "WAVE": "WAVE1", "DCW": "DCW1", "DECY": "DCAY",
    "VOWL2": "VOW2", "TALK": "MOVE", "SHIFT": "SHFT", "BUZZ": "TONE", "Q": "RES",
}

FUNE_EDIT = {
    b"KANL": [("PITCH", -24, 24), ("GLIDE", 0, 127), ("DTN", 0, 127), ("SYNC", 0, 1),
              ("WAVE1", 0, 6), ("LVL1", 0, 127), ("WAVE2", 0, 6), ("LVL2", 0, 127),
              ("SUB", 0, 127), ("SUBP", 0, 2), ("NOIS", 0, 127), ("COLOR", 0, 127),
              ("CUT", 0, 127), ("RES", 0, 127), ("DRV", 0, 127), ("KTR", 0, 127),
              ("TYPE", 0, 2), ("ENV", 0, 100), ("LEVEL", 0, 127), ("VEL", 0, 127)],
    b"KPHS": [("PITCH", -24, 24), ("GLIDE", 0, 127), ("DTN", 0, 50), ("LINE", 0, 1),
              ("WAVE1", 0, 7), ("DCO1", -24, 24), ("DCW1", 0, 127), ("DCA1", 0, 127),
              ("WAVE2", 0, 7), ("DCO2", -24, 24), ("DCW2", 0, 127), ("DCA2", 0, 127),
              ("SUB", 0, 127), ("FOLD", 0, 127), ("NOIS", 0, 127), ("DRV", 0, 127),
              ("KTR", 0, 127), ("LEVEL", 0, 127), ("VEL", 0, 127)],
    b"KTRI": [("INT2", -24, 24), ("INT3", -24, 24), ("DTN", 0, 50), ("MOD", 0, 3),
              ("W1", 0, 5), ("W2", 0, 5), ("W3", 0, 5), ("PW", 0, 127),
              ("LVL1", 0, 127), ("LVL2", 0, 127), ("LVL3", 0, 127), ("MODE", 0, 3),
              ("CUT", 0, 127), ("RES", 0, 127), ("KTR", 0, 127), ("DRV", 0, 127),
              ("ENV", 0, 100), ("LEVEL", 0, 127), ("VEL", 0, 127)],
    b"KLOF": [("WAVE", 0, 3), ("DUTY", 0, 3), ("CRSH", 0, 7), ("SRATE", 0, 127),
              ("SWP", -64, 63), ("VIB", 0, 15), ("ARP", 0, 4), ("RATE", 1, 8),
              ("NOISE", 0, 4), ("NLVL", 0, 127), ("COLOR", 0, 127), ("TONE", 0, 127),
              ("STEP", 0, 1), ("LEVEL", 0, 127), ("VEL", 0, 127)],
    b"KOGN": [("ROTR", 0, 2), ("VIB", 0, 6), ("PERC", 0, 2),
              ("16'", 0, 8), ("5.3'", 0, 8), ("8'", 0, 8), ("4'", 0, 8), ("2.7'", 0, 8),
              ("2'", 0, 8), ("1.6'", 0, 8), ("1.3'", 0, 8), ("1'", 0, 8),
              ("PVOL", 0, 1), ("PDCY", 0, 1), ("CLICK", 0, 127), ("DRV", 0, 127),
              ("LEVEL", 0, 127), ("VEL", 0, 127)],
    b"KFM6": [("PITCH", -24, 24), ("ALG", 1, 32), ("FB", 0, 7), ("OP", 1, 6),
              ("RATIO", 0, 16), ("LEVL", 0, 99), ("ATK", 0, 99), ("REL", 0, 99)],
    b"KFMT": [("VOWL", 0, 127), ("SHFT", -12, 12), ("RES", 0, 127), ("BRTH", 0, 127),
              ("TONE", 0, 127), ("VIB", 0, 127), ("VRAT", 0, 127), ("LEVEL", 0, 127),
              ("VOW2", 0, 127), ("MOVE", 0, 127), ("VEL", 0, 127), ("FADE", 0, 127)],
    b"DRUM": [("PIECE", 0, 34), ("LVL", 0, 127), ("PAN", 0, 100), ("TUNE", 0, 127),
              ("TONE", 0, 127), ("DCAY", 0, 127), ("CLIK", 0, 100), ("ATK", 0, 100),
              ("PDEP", 0, 100), ("PTIM", 0, 100), ("KTUN", 0, 127), ("KDCY", 0, 127),
              ("CRSH", 0, 127), ("HUMN", 0, 127)],
}
DRUM_PIECE = (0, 3, 21, 22, 15, 6, 6, 10)
DRUM_TUNE = (64, 64, 64, 64, 64, 40, 90, 64)

# Felucca host parameter indices used for motion (P_COUNT 114 layout; E0..E7 are always last 8).
P_LEVEL, P_PAN = 0, 39
MOTION_LOCK = 0x80
LOCK_FILE_LEVEL, LOCK_FILE_PAN = 250, 251
CHAIN_BYTES, MOTION_BYTES = 84, 388


def param_id(label):
    h = 2166136261
    for ch in label.encode("ascii"):
        h ^= ch
        h = (h * 16777619) & 0xFFFFFFFF
    h = (h >> 16) ^ (h & 0xFFFF)
    return h if h else 1


def crc16(data):
    c = 0xFFFF
    for b in data:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c


def fnv1a(data):
    h = 2166136261
    for b in data:
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return h


def clamp(v, lo, hi):
    return lo if v < lo else hi if v > hi else v


def pct100(v):
    return clamp((v * 100 + 63) // 127, 0, 100)


class Song:
    def __init__(self):
        self.bpm, self.swing, self.clock = 120, 0, 0
        self.mute = 0
        self.name = ""
        self.tracks = []
        self.locks = []       # (at, track, lane, code, value)
        self.motion = []      # same shape; MOTN holds until the next event
        self.motion_on = 0x0F
        self.warn = []


def read_project(buf):
    if len(buf) < 8 or buf[:4] != b"FUNA":
        magic = buf[:4].decode("latin1", "replace") if len(buf) >= 4 else "?"
        raise ValueError("not a FUN10 project (%s); Felucca 1.2 and later save FUN10" % magic)
    size = struct.unpack_from("<I", buf, 4)[0]
    if size != len(buf) or len(buf) != 3840:
        raise ValueError("FUN10 project is 3840 bytes")
    if fnv1a(buf[:-4]) != struct.unpack_from("<I", buf, len(buf) - 4)[0]:
        raise ValueError("project hash does not match")
    np = buf[66]
    if np < 8 or np > 114:
        raise ValueError("parameter count %d is outside 8..114" % np)
    song = Song()
    g = struct.unpack_from("<27h", buf, 8)
    song.bpm = clamp(g[0], 40, 240)
    song.swing = clamp(g[1], 0, 100)
    song.clock = clamp(g[2], 0, 2)
    raw_name = buf[3824:3836].split(b"\0", 1)[0]
    song.name = "".join(chr(c) for c in raw_name if chr(c) in "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -.")[:10]
    stride = np + 2 + 576
    for t in range(4):
        base = 68 + t * stride
        if base + stride > 3312:
            raise ValueError("track data runs into the FM6 patches")
        vals = [b - 64 for b in buf[base:base + np]]
        engine = buf[base + np]
        steps = buf[base + np + 2:base + np + 2 + 576]
        patch = buf[3312 + t * 128:3312 + (t + 1) * 128]
        song.tracks.append(read_track(t, vals, engine, steps, patch, np, song))
        if vals[40] if len(vals) > 40 else 0:
            song.mute |= 1 << t
    chain_off = 68 + 4 * stride
    motion_off = chain_off + CHAIN_BYTES
    if chain_off + CHAIN_BYTES <= 3312 and buf[chain_off]:
        song.warn.append(
            "song chain points at Felucca project slots A-D; import each project on its own "
            "(this file's patterns stay)"
        )
    if motion_off + MOTION_BYTES <= 3312:
        read_motion(song, buf[motion_off:motion_off + MOTION_BYTES], np)
    return song


def host(vals, i, default=0):
    return vals[i] if i < len(vals) - 8 else default


def read_track(t, vals, engine, steps, patch, np, song):
    mapped = ENG.get(engine)
    if mapped is None:
        name = ENG_NAME.get(engine, "engine %d" % engine)
        song.warn.append(
            "track %d: Felucca %s is not in Fune; the notes stay, the sound is Retro" % (t + 1, name)
        )
        mapped = ENG[0]
        engine_for_labels = 0
    else:
        engine_for_labels = engine if engine in ELABEL or engine in (1, 11, 12) else 0
        if engine == 1:
            song.warn.append("track %d: Felucca Digital loads as FM6 (as Felucca 1.0 does)" % (t + 1))
    uid, ver, nparam = mapped
    labels = {name: (lo, hi) for name, lo, hi in FUNE_EDIT[uid]}
    ev = vals[-8:]
    params = []
    if uid == b"KFM6":
        params = fm6_sound(patch, ev)
    elif uid == b"DRUM":
        params = [0] * nparam
    else:
        params = None
        src = ELABEL.get(engine_for_labels, ())
        chosen = {}
        for i, lab in enumerate(src):
            dest = lab if lab in labels else ALIAS.get(lab)
            if dest and dest in labels and i < len(ev):
                lo, hi = labels[dest]
                chosen[dest] = clamp(ev[i], lo, hi)
        if engine == 0 and np > 101:
            chosen["TYPE"] = clamp(host(vals, 101), 0, 2)
        # Fill in Fune's table order from the engine defaults by leaving unspecified values out: the loader uses defaults, then these ids.
        params = chosen
    notes, lanes, chance, locks_note = decode_steps(steps, uid == b"DRUM")
    kit = None
    if uid == b"DRUM":
        kit = []
        for lane in range(8):
            lvl = host(vals, 83 + lane, 127)
            kit.append([DRUM_PIECE[lane], ev[1] if engine == 10 else DRUM_TUNE[lane],
                        ev[2] if engine == 10 else 64, ev[3] if engine == 10 else 64,
                        clamp(lvl * 100 // 127, 0, 127), 0, 50, 50, 0, 50])
    return {
        "uid": uid, "ver": ver, "nparam": nparam, "params": params, "notes": notes,
        "lanes": lanes, "kit": kit, "chance": chance, "vals": vals, "np": np,
        "felucca_engine": engine,
        "fm6": fm6_ops(patch) if uid == b"KFM6" else None,
        "level": clamp(host(vals, 0, 127) * 88 // 127, 0, 100), "pan": clamp(host(vals, 39, 64) * 100 // 127, 0, 100),
    }


def fm6_ops(patch):
    ops = []
    for i in range(6):
        o = patch[i * 17:(i + 1) * 17]
        coarse = (o[15] >> 1) & 31
        level = o[14] & 127
        r1, r4 = o[0] & 127, o[3] & 127
        ratio = 0 if coarse == 0 else clamp(coarse, 1, 16)
        ops.append([ratio, clamp(level * 99 // 99, 0, 99), clamp(r1 * 99 // 99, 0, 99), clamp((99 - r4) if r4 < 99 else 0, 0, 99)])
        ops[-1][1] = clamp(level, 0, 99)
        ops[-1][2] = clamp(r1, 0, 99)
        ops[-1][3] = clamp(99 - min(r4, 99), 0, 99)
    return ops


def fm6_sound(patch, ev):
    alg = (patch[110] & 31) + 1
    fb = patch[111] & 7
    return {"ALG": alg, "FB": fb, "OP": 1, "PITCH": 0}


def decode_steps(steps, drum):
    lanes = [[0] * 8 for _ in range(4)]
    chance = [0, 0, 0, 0]
    for s in range(64):
        st = steps[s * 9:(s + 1) * 9]
        pat, step = s >> 4, s & 15
        time = (st[0] >> 3) & 3
        cond = chance_of(st[8] & 127)
        if cond:
            chance[pat] |= cond << (step * 4)
        if drum and time == 0:
            for lane in range(8):
                if st[6] >> lane & 1:
                    lanes[pat][lane] |= 1 << step
    notes = rebuild_notes(steps, drum)
    return notes, lanes, chance, None


def rebuild_notes(steps, drum):
    if drum:
        return []
    notes = []
    for pat in range(4):
        open_notes = []  # [start, pitch, vel, nudge, ratch]
        for step in range(16):
            st = steps[(pat * 16 + step) * 9:(pat * 16 + step + 1) * 9]
            time = (st[0] >> 3) & 3
            n = st[0] & 7
            nudge = 0
            for j in range(4):
                if st[1 + j] & 0x80:
                    nudge |= 1 << j
            if nudge & 8:
                nudge -= 16
            vel = st[5] & 127
            ratch = 1 + ((st[5] >> 7) & 1) + (((st[8] >> 7) & 1) << 1)
            fxn = clamp(int(round(nudge * 12 / 16.0)), -5, 6)
            if time == 1:
                continue
            for item in open_notes:
                notes.append([pat << 4 | item[0], step - item[0], item[1], item[2], item[3], item[4]])
            open_notes = []
            if time == 2:
                continue
            for j in range(min(n, 4)):
                pitch = st[1 + j] & 127
                if pitch:
                    open_notes.append([step, pitch, vel if vel else 96, fxn, ratch])
        for item in open_notes:
            notes.append([pat << 4 | item[0], 16 - item[0], item[1], item[2], item[3], item[4]])
    return notes[:64]


def chance_of(ch):
    if ch >= 102 and ch <= 112:
        # Felucca condition 1..11 -> Fune K_COND 1:2 .. !FILL, which start at 4
        fel = ch - 101
        table = {1: 4, 2: 5, 3: 0, 4: 0, 5: 0, 6: 6, 7: 7, 8: 8, 9: 9, 10: 12, 11: 13}
        return table.get(fel, 0)
    if ch == 0 or ch == 100:
        return 0
    if ch == 101:
        return 0
    if ch >= 63:
        return 1
    if ch >= 38:
        return 2
    if ch >= 1:
        return 3
    return 0


def read_motion(song, blob, np):
    count = blob[0]
    song.motion_on = blob[1] & 0x0F
    if count > 128:
        song.warn.append("motion count %d is outside 0..128; motion skipped" % count)
        return
    e0 = np - 8
    for i in range(count):
        place, param, value = blob[4 + i * 3], blob[5 + i * 3], struct.unpack_from("<b", blob, 6 + i * 3)[0]
        track, step = place >> 6, place & 63
        if track >= 4:
            continue
        is_lock = bool(param & MOTION_LOCK)
        pid = param & 0x7F
        mapped = map_motion_param(song.tracks[track], pid, e0, value)
        if mapped is None:
            continue
        code, val = mapped
        entry = (step, track, 0, code, val)
        if is_lock:
            song.locks.append(entry)
        else:
            song.motion.append(entry)


def map_motion_param(tr, pid, e0, value):
    if pid == P_LEVEL:
        return LOCK_FILE_LEVEL, clamp(max(value, 0) * 88 // 127, 0, 100)
    if pid == P_PAN:
        return LOCK_FILE_PAN, clamp(max(value, 0) * 100 // 127, 0, 100)
    if e0 <= pid < e0 + 8:
        e_i = pid - e0
        uid = tr["uid"]
        if uid in (b"KFM6", b"DRUM"):
            return None
        fel_engine = tr["felucca_engine"]
        src = ELABEL.get(fel_engine if fel_engine in ELABEL else 0, ())
        if e_i >= len(src):
            return None
        lab = src[e_i]
        labels = FUNE_EDIT[uid]
        dest = lab if any(n == lab for n, _, _ in labels) else ALIAS.get(lab)
        if not dest:
            return None
        for idx, (name, lo, hi) in enumerate(labels):
            if name == dest:
                return idx, clamp(value, lo, hi)
    return None


def w8(out, v):
    out.append(v & 255)


def w16(out, v):
    w8(out, v)
    w8(out, v >> 8)


def w32(out, v):
    w16(out, v)
    w16(out, v >> 16)


def chunk(out, tag, payload):
    out.extend(tag)
    w16(out, len(payload))
    out.extend(payload)


def bias(v):
    return clamp(v, -128, 127) + 128


def write_song(song):
    body = bytearray()
    glob = bytearray()
    w8(glob, song.bpm); w8(glob, song.swing); w8(glob, song.clock); w8(glob, song.mute); w8(glob, 0); w8(glob, 4)
    chunk(body, b"GLOB", glob)
    if song.name:
        chunk(body, b"NAME", song.name.encode("ascii"))
    play = bytearray([4])
    play_any = False
    for t, tr in enumerate(song.tracks):
        trak = bytearray()
        w8(trak, t)
        trak.extend(tr["uid"][::-1])   # K_UID stores the first character in the high byte; the file is little-endian
        w8(trak, tr["ver"])
        w8(trak, 0)
        w8(trak, 0)
        labels = FUNE_EDIT[tr["uid"]]
        w8(trak, len(labels))
        chosen = tr["params"] if isinstance(tr["params"], dict) else {}
        for name, lo, hi in labels:
            w16(trak, param_id(name))
            if tr["uid"] == b"KFM6" and name in chosen:
                w8(trak, bias(chosen[name]))
            elif name in chosen:
                w8(trak, bias(chosen[name]))
            else:
                # default marker: the loader starts from the engine default, so write the default only when we set nothing.
                # Writing every value keeps the import explicit. Defaults are applied by omitting: TRAK values not listed stay default.
                # We listed every label, so an unset one must be the engine default. Use 0 only when that is the default; otherwise the loader clamps a written value.
                w8(trak, bias(default_of(tr["uid"], name)))
        chunk(body, b"TRAK", trak)
        if tr["fm6"]:
            fm = bytearray([t])
            for op in tr["fm6"]:
                for v in op:
                    w8(fm, bias(v))
            chunk(body, b"FM6P", fm)
        if tr["kit"] is not None:
            drm = bytearray([t, 1])
            for pat in range(4):
                for lane in range(8):
                    w16(drm, tr["lanes"][pat][lane])
            for lane in tr["kit"]:
                drm.extend(lane)
            chunk(body, b"DRM2", drm)
        else:
            notes = tr["notes"]
            rol = bytearray([t, len(notes)])
            for at, ln, note, vel, nudge, ratch in notes:
                fx = (nudge & 15) | (((ratch - 1) & 3) << 4)
                w8(rol, at); w8(rol, ln); w8(rol, (note & 127) | (0x80 if fx else 0)); w8(rol, vel & 127)
                if fx:
                    w8(rol, fx & 0x3F)
            chunk(body, b"ROL2", rol)
        pr = prms(t, tr)
        if pr:
            chunk(body, b"PRMS", pr)
        if any(tr["chance"]):
            cond = bytearray([t])
            for pat in range(4):
                w32(cond, tr["chance"][pat] & 0xFFFFFFFF)
                w32(cond, (tr["chance"][pat] >> 32) & 0xFFFFFFFF)
            chunk(body, b"COND", cond)
        play.extend(play_track(tr))
        play_any = True
    if song.locks:
        locks = bytearray()
        for at, track, lane, code, value in song.locks[:64]:
            w8(locks, at); w8(locks, (track << 4) | (lane & 7)); w8(locks, code); w8(locks, bias(value))
        chunk(body, b"LOCK", locks)
    if play_any:
        chunk(body, b"PLAY", play)
    if song.motion or song.motion_on != 0x0F:
        mot = bytearray([song.motion_on & 0x0F])
        for at, track, lane, code, value in song.motion[:64]:
            w8(mot, at); w8(mot, (track << 4) | (lane & 7)); w8(mot, code); w8(mot, bias(value))
        chunk(body, b"MOTN", mot)
    out = bytearray(b"KRSG")
    w16(out, 2)
    w16(out, len(body))
    out.extend(body)
    c = crc16(out)
    w16(out, c)
    return bytes(out)


def default_of(uid, name):
    # Only used when the import did not set the label. These are Fune's engine defaults.
    d = {
        b"KANL": {"GLIDE": 0, "DTN": 8, "LVL1": 110, "LVL2": 90, "SUBP": 1, "CUT": 90, "RES": 30, "KTR": 27, "ENV": 50, "LEVEL": 127, "VEL": 64},
        b"KPHS": {"DTN": 6, "DCW1": 27, "DCA1": 127, "WAVE2": 1, "DCW2": 19, "DCA2": 80, "KTR": 32, "LEVEL": 127, "VEL": 64},
        b"KTRI": {"INT2": 7, "INT3": -12, "DTN": 6, "W1": 1, "W3": 2, "PW": 64, "LVL1": 127, "LVL2": 90, "LVL3": 50, "CUT": 80, "RES": 40, "KTR": 27, "ENV": 50, "LEVEL": 127, "VEL": 64},
        b"KLOF": {"DUTY": 2, "RATE": 2, "NLVL": 80, "COLOR": 80, "TONE": 127, "STEP": 1, "LEVEL": 127, "VEL": 64},
        b"KOGN": {"ROTR": 1, "PERC": 2, "16'": 8, "5.3'": 8, "8'": 8, "CLICK": 10, "LEVEL": 127},
        b"KFM6": {"ALG": 5, "OP": 1, "RATIO": 1, "LEVL": 90, "ATK": 80, "REL": 40},
        b"KFMT": {"RES": 64, "BRTH": 12, "TONE": 80, "VIB": 24, "VRAT": 64, "LEVEL": 110, "VOW2": 64, "VEL": 64, "FADE": 13},
        b"DRUM": {"LVL": 100, "PAN": 50, "TUNE": 64, "TONE": 64, "DCAY": 64, "PDEP": 50, "PTIM": 50, "KTUN": 64, "KDCY": 64},
    }
    return d.get(uid, {}).get(name, 0)


def prms(t, tr):
    v = tr["vals"]
    entries = []
    def add(page, idx, value, default):
        if value != default:
            entries.append((page, idx, value))
    add(1, 0, tr["level"], 88)
    add(1, 1, tr["pan"], 50)
    add(1, 2, pct100(host(v, 35, 0)), 0)
    add(1, 3, pct100(host(v, 37, 0)), 0)
    for i, src in enumerate((1, 2, 3, 4)):
        add(3, i, pct100(host(v, src, 0)), 50)
    add(5, 0, clamp(50 + host(v, 6, 0), 0, 100), 50)
    add(5, 1, clamp(50 + host(v, 5, 0), 0, 100), 50)
    add(5, 2, clamp(50 + host(v, 7, 0), 0, 100), 50)
    add(5, 3, clamp(50 + host(v, 8, 0), 0, 100), 50)
    lfo_def = (60, 0, 0, 0, 0, 0, 0, 0)
    lfo_src = (9, 10, 11, 12, 13, 14, 15, 16)
    for i, src in enumerate(lfo_src):
        add(8, i, host(v, src, lfo_def[i]), lfo_def[i])
    arp_def = (0, 2, 1, 64, 0)
    for i, src in enumerate((17, 18, 19, 20)):
        add(9, i, host(v, src, arp_def[i]), arp_def[i])
    add(9, 4, 1 if host(v, 23, 0) else 0, 0)
    for i, src in enumerate((25, 26, 27, 28)):
        add(10, i, host(v, src, 0), 0)
    if not entries:
        return b""
    out = bytearray([t])
    for page, idx, value in entries:
        w8(out, page); w8(out, idx); w8(out, bias(value))
    return bytes(out)


def play_track(tr):
    v = tr["vals"]
    out = bytearray()
    lfo2 = [60, 0, host(v, 91, 0), 0, 0, 0, 0, 0]
    for x in lfo2:
        w8(out, bias(x))
    # Fune matrix sources: Off LFO LFO2 ENV VEL KEY RAND. Felucca has more; unmapped sources become Off.
    src_map = {0: 0, 1: 1, 2: 3, 3: 4, 4: 5, 5: 6}
    dst_map = {0: 0, 1: 1, 2: 2, 3: 3, 4: 4}
    for slot in range(4):
        src = host(v, 49 + slot * 3, 0)
        dst = host(v, 50 + slot * 3, 0)
        amt = host(v, 51 + slot * 3, 0)
        w8(out, bias(src_map.get(src, 0)))
        w8(out, bias(dst_map.get(dst, 0)))
        w8(out, bias(amt))
    w8(out, clamp(host(v, 37, 0), 0, 3))
    w8(out, clamp(host(v, 38, 0), 0, 127))
    w8(out, clamp(host(v, 81, 0), 0, 9))
    w8(out, clamp(host(v, 82, 0), 0, 4))
    return out


def load_input(path):
    raw = Path(path).read_bytes()
    if raw[:1] == b"{":
        doc = json.loads(raw)
        if doc.get("format") != "felucca-backup" or doc.get("version") != 1:
            raise ValueError("not a felucca-backup file")
        projects = []
        for obj in doc.get("objects", []):
            if obj.get("id") not in (0, 2, 3, 4, 5) or not obj.get("size"):
                continue
            data = base64.b64decode(obj["data"])
            if len(data) != obj["size"] or (zlib.crc32(data) & 0xFFFFFFFF) != obj["crc"]:
                raise ValueError("backup object %s failed its checksum" % obj.get("id"))
            projects.append((obj["id"], data))
        if not projects:
            raise ValueError("backup has no project")
        return projects
    return [(0, raw)]


def main(argv):
    if len(argv) != 3:
        sys.stderr.write("usage: felucca_import.py IN OUT.fune|OUTDIR\n")
        return 2
    projects = load_input(argv[1])
    out = Path(argv[2])
    if len(projects) == 1 and out.suffix == ".fune":
        song = read_project(projects[0][1])
        out.write_bytes(write_song(song))
        for w in song.warn:
            sys.stderr.write(w + "\n")
        print("%s: %d bytes" % (out, out.stat().st_size))
        return 0
    out.mkdir(parents=True, exist_ok=True)
    for ident, data in projects:
        song = read_project(data)
        name = song.name or ("song" if ident == 0 else "slot%d" % (ident - 1))
        path = out / ("%s.fune" % name)
        path.write_bytes(write_song(song))
        for w in song.warn:
            sys.stderr.write("%s: %s\n" % (path.name, w))
        print("%s: %d bytes" % (path, path.stat().st_size))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
