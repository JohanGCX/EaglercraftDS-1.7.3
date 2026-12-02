#ifndef SLOTPARTIAL_H
#define SLOTPARTIAL_H

// 1.1: helpers for "only redraw what changed" on the slot screens (inventory, chests, dispenser, furnace, crafting list).
// A slot is drawn as a 24 x 24 icon at (sx, sy) and its selection box reaches 6 px around it, so the area to restore for a slot is
// [sx-6, sx+30) x [sy-6, sy+30). Restoring that area also erases the edge of the neighbours' icons, so every slot whose area touches a
// restored one is drawn again (drawing a slot twice gives the same pixels) and the selection boxes are drawn last.
namespace SlotPartial {
    struct Rect { int x0, y0, x1, y1; };
    struct State { unsigned char type; unsigned char count; unsigned short dur; };

    inline Rect around(int sx, int sy) { Rect r = { sx - 6, sy - 6, sx + 30, sy + 30 }; return r; }
    inline bool overlap(const Rect& a, const Rect& b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }
    inline bool same(const State& a, const State& b) { return a.type == b.type && a.count == b.count && a.dur == b.dur; }
    inline bool touchesAny(const Rect& r, const Rect* list, int n) {
        for (int i = 0; i < n; i++) if (overlap(r, list[i])) return true;
        return false;
    }
}

#endif
