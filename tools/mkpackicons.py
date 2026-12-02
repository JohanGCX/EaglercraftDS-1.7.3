#!/usr/bin/env python3
"""Writes nitrofiles/gui/pack_default.bin and pack_unknown.bin (the texture pack thumbnails of the Beta 1.7.3: pack.png for Default and
gui/unknown_pack.png for a pack without pack.png) from graphics/betagui/. Each is 32x32 RGB15 little endian, bit 15 = opaque, averaged down
like PackImage::decodePng (alpha < 128 = transparent). Run: python3 tools/mkpackicons.py  (needs Pillow)."""
import os, struct
from PIL import Image

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
src = os.path.join(root, 'graphics', 'betagui')
dst = os.path.join(root, 'nitrofiles', 'gui')
os.makedirs(dst, exist_ok=True)

for name, out in (('pack.png', 'pack_default.bin'), ('unknown_pack.png', 'pack_unknown.bin')):
    im = Image.open(os.path.join(src, name)).convert('RGBA')
    f = im.size[0] // 32
    data = bytearray()
    for y in range(32):
        for x in range(32):
            px = [im.getpixel((x * f + i, y * f + j)) for j in range(f) for i in range(f)]
            r, g, b, a = (sum(p[k] for p in px) // len(px) for k in range(4))
            v = (0x8000 if a >= 128 else 0) | (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10)
            data += struct.pack('<H', v)
    open(os.path.join(dst, out), 'wb').write(data)
    print(out, len(data))
