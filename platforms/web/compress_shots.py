#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# The web screenshots (e2e_test.mjs --shots) as 256-colour optimised PNGs, in place. Needs Pillow.   python3 platforms/web/compress_shots.py docs/screens/web
import glob, os, sys
from PIL import Image
for f in sorted(glob.glob(os.path.join(sys.argv[1] if len(sys.argv) > 1 else '.', '*.png'))):
    Image.open(f).convert('RGB').quantize(colors=256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE).save(f, optimize=True)
