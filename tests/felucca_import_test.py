#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""Synthetic FUN10 projects through tools/felucca_import.py."""
import base64
import importlib.util
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
SPEC = importlib.util.spec_from_file_location("felucca_import", ROOT / "tools" / "felucca_import.py")
FI = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(FI)


def fnv1a(data):
    h = 2166136261
    for b in data:
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return h


def blank_project(np=114):
    buf = bytearray(3840)
    buf[0:4] = b"FUNA"
    struct.pack_into("<I", buf, 4, 3840)
    struct.pack_into("<h", buf, 8, 120)  # bpm
    buf[66] = np
    stride = np + 2 + 576
    for t in range(4):
        base = 68 + t * stride
        for i in range(np):
            buf[base + i] = 64
        buf[base + 0] = 64 + 127  # level
        buf[base + np] = 0  # Analog
    return buf, stride


def seal(buf):
    struct.pack_into("<I", buf, 3836, fnv1a(buf[:-4]))
    return bytes(buf)


def chunks(data):
    assert data[:4] == b"KRSG"
    body = data[8:8 + struct.unpack_from("<H", data, 6)[0]]
    out = []
    i = 0
    while i + 6 <= len(body):
        tag = body[i:i + 4]
        n = struct.unpack_from("<H", body, i + 4)[0]
        out.append((tag, body[i + 6:i + 6 + n]))
        i += 6 + n
    return out


class FeluccaImportTest(unittest.TestCase):
    def test_analog_note(self):
        buf, stride = blank_project()
        base = 68
        st = base + 114 + 2
        buf[st] = 1
        buf[st + 1] = 60
        buf[st + 5] = 100
        buf[3824:3828] = b"TEST"
        song = FI.read_project(seal(buf))
        self.assertEqual(song.bpm, 120)
        self.assertEqual(song.name, "TEST")
        self.assertEqual(song.tracks[0]["uid"], b"KANL")
        self.assertEqual(song.tracks[0]["notes"][0][2], 60)
        out = FI.write_song(song)
        self.assertEqual(out[:4], b"KRSG")
        self.assertIn(b"TRAK", out)

    def test_voice_maps_to_formant(self):
        buf, stride = blank_project()
        base = 68
        np = 114
        buf[base + np] = 5  # Voice
        e0 = base + np - 8
        buf[e0 + 0] = 64 + 32   # VOWL ~ E
        buf[e0 + 1] = 64 + 96   # VOWL2 ~ O
        buf[e0 + 2] = 64 + 40   # TALK → MOVE
        buf[e0 + 3] = 64 + 2    # SHIFT
        buf[e0 + 5] = 64 + 20   # BRTH
        song = FI.read_project(seal(buf))
        self.assertEqual(song.tracks[0]["uid"], b"KFMT")
        self.assertEqual(song.tracks[0]["params"]["VOWL"], 32)
        self.assertEqual(song.tracks[0]["params"]["VOW2"], 96)
        self.assertEqual(song.tracks[0]["params"]["MOVE"], 40)
        self.assertEqual(song.tracks[0]["params"]["SHFT"], 2)
        self.assertEqual(song.tracks[0]["params"]["BRTH"], 20)
        traks = [p for tag, p in chunks(FI.write_song(song)) if tag == b"TRAK"]
        self.assertEqual(traks[0][1:5], b"TMFK")  # little-endian K_UID for KFMT

    def test_sample_warns_retro(self):
        buf, stride = blank_project()
        buf[68 + 114] = 4
        song = FI.read_project(seal(buf))
        self.assertEqual(song.tracks[0]["uid"], b"KANL")
        self.assertTrue(any("Sample" in w for w in song.warn))

    def test_level_lock_and_motion(self):
        buf, stride = blank_project()
        np = 114
        chain_off = 68 + 4 * stride
        motion_off = chain_off + 84
        buf[motion_off] = 2
        buf[motion_off + 1] = 0x0F
        # lock on track 0 step 0 level 100
        buf[motion_off + 4] = 0 << 6 | 0
        buf[motion_off + 5] = FI.P_LEVEL | FI.MOTION_LOCK
        buf[motion_off + 6] = 100
        # automation on track 0 step 8 pan 64
        buf[motion_off + 7] = 0 << 6 | 8
        buf[motion_off + 8] = FI.P_PAN
        buf[motion_off + 9] = 64
        song = FI.read_project(seal(buf))
        self.assertEqual(len(song.locks), 1)
        self.assertEqual(song.locks[0][0], 0)
        self.assertEqual(song.locks[0][3], FI.LOCK_FILE_LEVEL)
        self.assertEqual(song.locks[0][4], 100 * 88 // 127)
        self.assertEqual(len(song.motion), 1)
        self.assertEqual(song.motion[0][0], 8)
        self.assertEqual(song.motion[0][3], FI.LOCK_FILE_PAN)
        tags = dict(chunks(FI.write_song(song)))
        self.assertIn(b"LOCK", tags)
        self.assertIn(b"MOTN", tags)
        self.assertEqual(tags[b"LOCK"][2], FI.LOCK_FILE_LEVEL)
        self.assertEqual(tags[b"MOTN"][0], 0x0F)

    def test_chain_warns(self):
        buf, stride = blank_project()
        chain_off = 68 + 4 * stride
        buf[chain_off] = 1  # one section
        song = FI.read_project(seal(buf))
        self.assertTrue(any("song chain" in w for w in song.warn))

    def test_backup_json(self):
        buf, _ = blank_project()
        raw = seal(buf)
        doc = {
            "format": "felucca-backup",
            "version": 1,
            "objects": [{
                "id": 0,
                "size": len(raw),
                "crc": zlib.crc32(raw) & 0xFFFFFFFF,
                "data": base64.b64encode(raw).decode("ascii"),
            }],
        }
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / "b.json"
            out = Path(td) / "out"
            src.write_text(__import__("json").dumps(doc))
            self.assertEqual(FI.main(["felucca_import.py", str(src), str(out)]), 0)
            files = list(out.glob("*.fune"))
            self.assertEqual(len(files), 1)
            self.assertEqual(files[0].read_bytes()[:4], b"KRSG")


if __name__ == "__main__":
    unittest.main()
