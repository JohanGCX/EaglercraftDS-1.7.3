#ifndef INVENTORYTOP_H
#define INVENTORYTOP_H

#include "BlockType.h"

// 1.2: the top screen while the inventory is open (MCPE 0.6.1 ArmorScreen): the dirt background on BG3 (16-bit bitmap) with the
// item tooltip at the bottom, and the 3D layer (BG0) in front of it, where main.cpp draws only the player (SteveModel::drawGui)
// with a transparent clear colour instead of the world.
namespace InventoryTop {
    const int LABEL_Y = 170;          // text row of the tooltip (also the crafting top screen): its 14-row box is centred in the dirt
                                      // strip under the crafting / furnace panel (rows 156..191)
    const float MODEL_FEET_Y = 148;   // where the player's feet are (screen pixels from the top)
    const float MODEL_SCALE = 64;     // pixels per block (the player is about 1.8 blocks high)

    void show(BlockType label);       // presents the screen (dirt + label) and turns the 3D layer on in front of it
    void setLabel(BlockType label);   // redraws only the tooltip, if it changed and the screen is still shown
    bool shown();                     // the screen is still the one on top (nothing else was presented since, hide not called)
    void frameQueued();               // main.cpp: the first player frame was sent (glFlush); the 3D layer is turned on in the next vblank
    bool revealPending();             // a frame is queued and the layer still off: main.cpp must not skip that vblank wait
    void onVBlank();                  // main.cpp, right after swiWaitForVBlank: turns the 3D layer on (its new frame is the one shown now)
    void hide();                      // the inventory closed (main.cpp, every frame it is not open): shown() is false until show()
}

#endif
