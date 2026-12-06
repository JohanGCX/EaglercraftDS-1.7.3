#ifndef SLOTSELECTOR_H
#define SLOTSELECTOR_H

#include <nds.h>
#include "SlotSelectorData.h"

// 1.1.1: the Beta selection box (gui.png, GuiIngame's selected hotbar slot) instead of the flat grey square. It is 36 x 36 around a
// 24 x 24 slot icon: the same area the old box took (6 pixels around the icon), so the partial redraws of the hotbar, the inventory and
// the crafting list restore exactly what it covers. Drawn into a 256-wide 16-bit buffer (RAM or VRAM), clipped to the screen.
namespace SlotSelector {
    const int SIZE = 36, MARGIN = 6;

    inline void draw(u16* fb, int slotX, int slotY) {
        for (int r = 0; r < SIZE; r++) {
            const int y = slotY - MARGIN + r;
            if ((unsigned)y >= 192u) continue;
            const u16* src = SLOT_SELECTOR + r * SIZE;
            u16* dst = fb + y * 256;
            for (int c = 0; c < SIZE; c++) {
                const int x = slotX - MARGIN + c;
                if (src[c] && (unsigned)x < 256u) dst[x] = src[c];
            }
        }
    }
}

#endif
