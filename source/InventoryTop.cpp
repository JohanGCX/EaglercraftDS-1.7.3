#include "InventoryTop.h"
#include "BetaGui.h"
#include "ScreenImage.h"
#include "ItemNames.h"
#include <nds.h>

namespace {
    int s_bg = -1;
    u32 s_gen = 0;
    BlockType s_label = BlockType::AIR;
    int s_reveal = 0;   // 0 = the 3D layer is still off (it holds the last world frame), 1 = the player's frame is queued, 2 = on

    void drawLabel(u16* fb, BlockType t) { BetaGui::drawTooltip(fb, itemName(t), BetaGui::W / 2, InventoryTop::LABEL_Y); }
}

void InventoryTop::show(BlockType label) {
    u16* fb = ScreenImage::backBuffer();
    BetaGui::fillBackground(fb, BetaGui::BG_DIRT);
    drawLabel(fb, label);
    s_bg = ScreenImage::presentMain16();
    s_gen = ScreenImage::generation(ScreenImage::TOP);
    s_label = label;
    s_reveal = 0;   // the dirt alone until the player's first frame replaces the world in the 3D buffer (else one world frame flashes)
}

void InventoryTop::frameQueued() { if (s_reveal == 0) s_reveal = 1; }

bool InventoryTop::revealPending() { return s_reveal == 1 && shown(); }

void InventoryTop::onVBlank() {
    // in the vblank right after the glFlush the 3D buffers swap: switching the mode here, the first 3D frame shown is the player's
    if (s_reveal != 1 || !shown()) return;
    // the 3D layer (BG0) in front of the bitmap: where nothing is drawn its clear colour has alpha 0 and the dirt shows through
    videoSetMode(MODE_5_3D | DISPLAY_BG3_ACTIVE);
    bgSetPriority(s_bg, 1);
    REG_BG0CNT = (REG_BG0CNT & ~3) | BG_PRIORITY_0;
    s_reveal = 2;
}

bool InventoryTop::shown() {
    // presentMain16 left MODE_5_2D; update() switches to MODE_5_3D, so stillShown (which also checks the mode) cannot be used as is
    return s_bg >= 0 && (REG_DISPCNT & 7) == 5 && (REG_DISPCNT & DISPLAY_BG3_ACTIVE) && ScreenImage::generation(ScreenImage::TOP) == s_gen;
}

void InventoryTop::hide() { s_bg = -1; }

void InventoryTop::setLabel(BlockType label) {
    if (label == s_label || !shown()) return;
    u16* fb = (u16*)bgGetGfxPtr(s_bg);
    // the old box: rows [LABEL_Y - 3, LABEL_Y + 11) across the whole width; the dirt is redrawn there straight in VRAM
    u16* back = ScreenImage::backBuffer();
    BetaGui::fillBackground(back, BetaGui::BG_DIRT);
    const int y0 = LABEL_Y - 3, y1 = LABEL_Y + 11;
    drawLabel(back, label);
    DC_FlushRange(back + y0 * 256, (y1 - y0) * 256 * 2);
    dmaCopy(back + y0 * 256, fb + y0 * 256, (y1 - y0) * 256 * 2);
    s_label = label;
}
