#ifndef SUBSCREENMENU_H
#define SUBSCREENMENU_H

#include <nds.h>

// Main menu, bottom screen (1.1: GuiMainMenu of the Beta drawn with BetaGui; the logo and the panorama stay on the top screen).
// Multiplayer is the Skins button; Mods and Texture Packs opens the texture pack list, as in the original.
class SubScreenMenu {
public:
    enum Action { NONE = 0, SINGLEPLAYER, SKINS, TEXTURE_PACKS, OPTIONS, LOCAL_MULTIPLAYER };   // 1.2: Local Multiplayer
    static void init(bool hasSave);          // draws the menu (hasSave is not used)
    static Action update(u32 keysDown);      // touch or D-pad + A; the click sound is played here
};

#endif
