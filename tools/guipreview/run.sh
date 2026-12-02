#!/bin/bash
# Draws the BetaGui menus on the PC (host g++) and writes preview.png (2x): main menu, main menu with a D-pad selection, pause, game over.
# Needs g++ and Pillow. Add new screens to preview.cpp.
cd "$(dirname "$0")"; S=../../source; mkdir -p work
g++ -O1 -Istub -I$S -o work/preview preview.cpp $S/BetaGui.cpp $S/SubScreenMenu.cpp $S/PauseScreen.cpp $S/GameOverScreen.cpp $S/WorldSelectMenu.cpp $S/NewWorldMenu.cpp $S/TexturePackMenu.cpp $S/SettingsMenu.cpp $S/DebugMenu.cpp || exit 1
python3 - <<'PY2'
from PIL import Image
im = Image.open('../../graphics/char.png').convert('RGBA')
pal, idx = [], bytearray()
for y in range(64):
    for x in range(64):
        r, g, b, a = im.getpixel((x, y)) if y < im.size[1] else (0, 0, 0, 0)
        c = (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10)
        if c not in pal: pal.append(c)
        idx.append(pal.index(c))
import struct
open('work/char.bin', 'wb').write(bytes(idx) + b''.join(struct.pack('<H', c) for c in (pal + [0] * 256)[:256]))
PY2
ln -sfn ../../../nitrofiles "work/nitro:"
(cd work && ./preview) && python3 - <<'PY'
from PIL import Image
import glob
names = ['mainmenu', 'mainmenu_sel', 'pause', 'gameover', 'worlds', 'worlds_scroll', 'delete', 'rename', 'worlds2', 'newworld', 'newworld_sel', 'options', 'options_sel', 'video', 'video_hint', 'controls', 'game', 'debug', 'debugmenu', 'packs', 'skins', 'skins_pad']
ims = [Image.open('work/%s.ppm' % n) for n in names]
sheet = Image.new('RGB', (256 * 2 + 8, 192 * ((len(ims) + 1) // 2) + 8 * ((len(ims) - 1) // 2)), (255, 0, 255))
for i, im in enumerate(ims): sheet.paste(im, ((i % 2) * 264, (i // 2) * 200))
sheet.resize((sheet.width * 2, sheet.height * 2), Image.NEAREST).save('work/preview.png')
print('work/preview.png')
PY
