#!/usr/bin/env python3
"""Build a portable KRSG song file from an editable score (a .json): COLDWIRE (examples/coldwire.json) is the example, and the
tests' song (tests/fixtures/coldwire.krs) is a copy of it. No song is built into Fune: it starts with an empty song (2026-11-22).

  python3 tools/make_song.py examples/coldwire.json examples/coldwire.krs [--check]

Keep this independent of the synthesizer UI. It uses the version-1 KRSG
chunk layout in src/kreisel_song.c; --check detects stale generated files.

The score's "scenes" are its bars, each what the four tracks play (0..3 a pattern, 4 silent). A song keeps at most 16 scenes and a
chain of 64 entries of up to 16 bars, so the bars become scenes and a chain here: the 16
combinations heard most often (the first heard first among equals) are the scenes, the bars of any other combination are left out
of the chain (said on the output), and the bars left make the chain, a run of one scene an entry. A score may give its own
"chain" instead: [[scene's first bar (1..), bars], ...]. "loop": true, the chain's end loops.
"""
import argparse
import binascii
import json
import struct
from pathlib import Path

PIECES = {name: i for i, name in enumerate((   # DRUM's pieces, in src/engines_data.c's order (KN_DRUM_N_PIECE)
    "T8 BD", "T9 BD", "K5 BD", "T8 SD", "T9 SD", "K7 SD", "T8 TOM", "T9 TOM", "K7 TOM", "T8 CNG", "T8 RS", "T9 RS", "K5 RS",
    "T8 CL", "K5 CL", "T8 CP", "K7 CP", "T8 CB", "K5 CB", "T8 MA", "V1 SHA", "T8 CH", "T8 OH", "K5 CH", "K5 OH", "K7 CH",
    "K7 OH", "K5 CY", "K7 CY", "V1 PO", "V1 PI", "SP BD", "SP CH", "SP OH", "TP ZP"))}


def param_id(name):
    h = 2166136261
    for byte in name.encode("ascii"):
        h = ((h ^ byte) * 16777619) & 0xFFFFFFFF
    return ((h >> 16) ^ (h & 0xFFFF)) or 1


def chunk(tag, data):
    assert len(tag) == 4 and len(data) <= 0xFFFF
    return tag.encode("ascii") + struct.pack("<H", len(data)) + bytes(data)


SCENES, CHAIN, CHAIN_BARS = 16, 64, 16


def scenes_and_chain(score):
    """the score's bars as at most 16 scenes and a chain of (scene, bars): see the module's note. Also the bars left out"""
    bars = [tuple(b) for b in score["scenes"]]
    if "chain" in score:   # the score's own: [first bar of the scene (1..), bars]
        order = []
        for first, _ in score["chain"]:
            if bars[first - 1] not in order:
                order.append(bars[first - 1])
        assert len(order) <= SCENES
        chain = [(order.index(bars[first - 1]), n) for first, n in score["chain"]]
        dropped = []
    else:
        count = {}
        for b in bars:
            count[b] = count.get(b, 0) + 1
        kept = sorted(count, key=lambda b: (-count[b], bars.index(b)))[:SCENES]
        order = sorted(kept, key=bars.index)   # (numbered as first heard)
        chain, dropped = [], []
        for i, b in enumerate(bars):
            if b not in order:
                dropped.append(i + 1)
                continue
            s = order.index(b)
            if chain and chain[-1][0] == s and chain[-1][1] < CHAIN_BARS:
                chain[-1] = (s, chain[-1][1] + 1)
            else:
                chain.append((s, 1))
    assert 1 <= len(chain) <= CHAIN and all(1 <= n <= CHAIN_BARS for _, n in chain)
    return order, chain, dropped


def make_song(score):
    tracks = score["tracks"]
    assert len(tracks) == 4 and 1 <= len(score["scenes"]) <= 256
    assert all(len(scene) == 4 and all(0 <= p <= 4 for p in scene) for scene in score["scenes"])
    assert len(score["name"]) <= 10 and score["name"].encode("ascii").decode("ascii") == score["name"]
    scenes, chain, _ = scenes_and_chain(score)

    parts = [
        chunk("GLOB", [score["bpm"], score["swing"], 0, 0, 0, 4]),
        chunk("SCN2", [x for i, sc in enumerate(scenes) for x in (i, 4, sc[0] | sc[1] << 4, sc[2] | sc[3] << 4)]),   # (4 tracks, two cells a byte)
        chunk("CHAN", [len(chain)] + [x for e in chain for x in e] + [1 if score.get("loop") else 0]),
        chunk("NAME", score["name"].encode("ascii")),
    ]

    for t, track in enumerate(tracks):
        uid = int.from_bytes(track["engine"].encode("ascii"), "big")
        params = track.get("params", {})
        trk = bytearray([t])
        trk.extend(struct.pack("<I", uid))
        trk.extend([1, track["color"], 0, len(params)])
        for name, value in params.items():
            assert -128 <= value <= 127
            trk.extend(struct.pack("<HB", param_id(name), value + 128))
        parts.append(chunk("TRAK", trk))

        notes = bytearray()
        for pattern, events in enumerate(track.get("patterns", [])):
            assert pattern < 4
            for step, note, length, velocity in events:
                assert 1 <= step <= 16 and 1 <= length <= 17 - step
                assert 0 <= note <= 127 and 1 <= velocity <= 127
                notes.extend([pattern * 16 + step - 1, length, note, velocity])
        assert len(notes) // 4 <= 64
        parts.append(chunk("ROLL", bytes([t, len(notes) // 4]) + notes))

        if "lanes" in track:
            masks = [0] * 8
            lanes = [[0, 64, 64, 64, 100, 0, 50, 50, 0, 50] for _ in range(8)]
            for entry in track["lanes"]:
                lane = entry["lane"]
                assert 0 <= lane < 8 and masks[lane] == 0
                assert all(1 <= s <= 16 for s in entry["steps"])
                assert entry["piece"] in PIECES
                masks[lane] = sum(1 << (step - 1) for step in set(entry["steps"]))
                values = lanes[lane]
                values[0] = PIECES[entry["piece"]]
                for j, key in enumerate(("tune", "tone", "decay", "level",
                                          "attack", "pdep", "ptim", "click", "pan"), 1):
                    if key in entry:
                        values[j] = entry[key]
                assert all(0 <= v <= 127 for v in values)
            drum = bytearray([t])
            drum.extend(b"".join(struct.pack("<H", mask) for mask in masks))
            drum.extend(v for lane in lanes for v in lane)
            parts.append(chunk("DRUM", drum))

        prms = bytearray([t, 1, 0, track["level"] + 128])
        for j, key in ((1, "pan"), (2, "send1"), (3, "send2")):   # the mixer: pan, the sends to BUS 1 (reverb) and BUS 2 (delay)
            if key in track:
                assert 0 <= track[key] <= 100
                prms.extend([1, j, track[key] + 128])
        if t == 0:   # the buses are the song's, kept with track 1: BUS 1 SIZE DCY TONE RTN, BUS 2 TIME FB TONE RTN
            for page, key in ((6, "bus1"), (7, "bus2")):
                for j, value in enumerate(score.get(key, [])):
                    if value is None:
                        continue
                    assert j < 4 and 0 <= value <= 100
                    prms.extend([page, j, value + 128])
        for page, key in ((3, "env1"), (4, "env2")):
            for j, value in enumerate(track.get(key, [])):
                assert j < 4 and 0 <= value <= 100
                prms.extend([page, j, value + 128])
        # the inserts (FX: [type, three values, type, three values]; types as src/kreisel_fx.c's names, 1-based, 0 none; values
        # 0 .. 100), the LFO (RATE WAVE PHS FADE, then where it goes: PIT FLT SHP AMP, -64 .. 63) and the arp (MODE RATE OCT GATE)
        for page, key, n in ((2, "fx", 8), (8, "lfo", 8), (9, "arp", 4)):
            for j, value in enumerate(track.get(key, [])):
                assert j < n and -128 <= value <= 127
                if value is not None:
                    prms.extend([page, j, value + 128])
        parts.append(chunk("PRMS", prms))

    payload = b"".join(parts)
    assert len(payload) <= 0xFFFF
    header = b"KRSG" + struct.pack("<HH", 1, len(payload))
    data = header + payload
    data += struct.pack("<H", binascii.crc_hqx(data, 0xFFFF))
    assert len(data) <= 3072  # four-track FM-1 K_SAVE_BUF
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("score", type=Path, help="the score (.json)")
    parser.add_argument("output", type=Path, help="the song file (.krs)")
    parser.add_argument("--check", action="store_true", help="verify the committed KRSG against the score")
    args = parser.parse_args()
    score = json.loads(args.score.read_text(encoding="utf-8"))
    data = make_song(score)
    if args.check:
        if not args.output.is_file() or args.output.read_bytes() != data:
            parser.error("song file does not match the score: regenerate it")
    else:
        args.output.write_bytes(data)
    scenes, chain, dropped = scenes_and_chain(score)
    print(f"{args.output}: {len(data)} bytes, {len(scenes)} scenes, a chain of {len(chain)} entries "
          f"({sum(n for _, n in chain)} bars), {'checked' if args.check else 'written'}")
    if dropped:
        print(f"  bars left out (their combination is not one of the {SCENES} scenes): {', '.join(map(str, dropped))}")


if __name__ == "__main__":
    main()
