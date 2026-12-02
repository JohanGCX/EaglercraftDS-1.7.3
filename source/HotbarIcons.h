#ifndef HOTBARICONS_H
#define HOTBARICONS_H

#include "Inventory.h"

class HotbarIcons {
public:
    // Brings the bottom screen up to date with the hotbar: a full redraw if the hotbar is not on screen, otherwise only the slots that
    // changed since the last call (and the old/new selected slot). animFrame = true also redraws compass/clock slots (new animation frame).
    static void render(const Inventory& inventory, int selectedSlot, bool animFrame = false);
    static void invalidate();   // forces the next render to be a full redraw
    static u16* screenIfShown();
    static void setSuppressed(bool on);   // 1.1: the debug menu is on the bottom screen: render does nothing (and redraws everything after)   // 1.1: the bottom screen's bitmap while the hotbar is on it (for the minimap), else nullptr
};

#endif