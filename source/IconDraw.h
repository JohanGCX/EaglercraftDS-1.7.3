#ifndef ICONDRAW_H
#define ICONDRAW_H

#include <nds.h>
#include "BlockType.h"

// 1.1: one icon drawer for the hotbar, the inventory and the crafting/chest/furnace screens (before, each had its own copy).
// Draws the side texture of a block/item, scaled to size x size, into a 256-wide 16-bit buffer (VRAM or the RAM back buffer).
// Same pixels as before, without the per-pixel divisions: the source columns are computed once per icon and the leaf tint
// uses a 32-entry table per channel. A full chest (54 icons) went from ~3 ms per icon to a fraction of that.
namespace IconDraw {
    void draw(u16* fb, int slotX, int slotY, int size, BlockType type);
}

#endif
