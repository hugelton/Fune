#!/usr/bin/env python3
"""Lay mockup pieces side by side (rows of images, 2x, nearest).
usage: mockup_sheet.py out.png "a.png b.png c.png" "d.png e.png" ...   (one quoted list a row)"""
import sys
from PIL import Image

def main(argv):
    if len(argv) < 3:
        raise SystemExit(__doc__)
    rows = [[Image.open(p).convert("RGB") for p in r.split()] for r in argv[2:]]
    gap = 8
    w = max(sum(i.width for i in r) + gap * (len(r) - 1) for r in rows)
    h = sum(max(i.height for i in r) for r in rows) + gap * (len(rows) - 1)
    out = Image.new("RGB", (w, h), (40, 40, 40))
    y = 0
    for r in rows:
        x = 0
        for i in r:
            out.paste(i, (x, y))
            x += i.width + gap
        y += max(i.height for i in r) + gap
    out.resize((w * 2, h * 2), Image.NEAREST).save(argv[1])
    return 0

if __name__ == "__main__":
    sys.exit(main(sys.argv))
