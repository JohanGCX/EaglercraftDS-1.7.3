#ifndef TEXTUREPACKMENU_H
#define TEXTUREPACKMENU_H

#include <nds.h>

// 1.1 (BetaGui) on the bottom screen:
//  - Mods and Texture Packs: port of GuiTexturePacks + GuiTexturePackSlot (thumbnail, file name, the two lines of pack.txt), Done centred.
//  - Skins (no Beta screen): the skin's front view on the left, the list of /mcdsefiles/skins on the right, Done below.
// Touching an entry uses it at once (as the Beta); with the pad, up/down move a white frame and A uses it. B or Done go back.
// The lists and thumbnails (~55 KB) only exist while the screen is open.
namespace TexturePackMenu {
    void open(bool skins = false);
    bool update(u32 keysDown, u32 keysHeld);   // true = back to the main menu
}

#endif
