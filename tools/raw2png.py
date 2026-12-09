# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later

"""Writes every SHOT*.RAW the program dumped (a 32-byte palette, 0x0RGB, then
a 4-plane screen: 640x480 from the TT's, 320x200 from the ST's) in a folder
as PNG files in another."""
import glob, os, sys
import numpy as np
from PIL import Image

src, dst = sys.argv[1], sys.argv[2]
for f in sorted(glob.glob(os.path.join(src, '*.RAW'))):
    d = open(f, 'rb').read()
    w, h = (640, 480) if len(d) >= 32 + 153600 else (320, 200)
    pal = np.frombuffer(d[:32], '>u2')
    rgb = np.stack([((pal >> 8) & 15) * 17, ((pal >> 4) & 15) * 17, (pal & 15) * 17], -1).astype(np.uint8)
    words = np.frombuffer(d[32:32 + w * h // 2], '>u2').reshape(h, w // 16, 4)
    bits = (words[..., None] >> (15 - np.arange(16))) & 1          # h, groups, 4, 16
    idx = (bits * (1 << np.arange(4))[None, None, :, None]).sum(2).reshape(h, w)
    Image.fromarray(rgb[idx]).save(os.path.join(dst, os.path.basename(f)[:-4] + '.png'))
    print('wrote', os.path.basename(f)[:-4] + '.png')
