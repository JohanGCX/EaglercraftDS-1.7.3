#ifndef WORLDSELECTMENU_H
#define WORLDSELECTMENU_H

#include <nds.h>

// 1.1: port of GuiSelectWorld + GuiWorldSlot/GuiSlot (scrolling list), GuiYesNo (delete) and GuiRenameWorld on the bottom screen (BetaGui).
// Stylus: touch a world to select it, touch it again within 250 ms to play, drag the list or its scroll bar.
// Pad: up/down walk the list and the buttons, A plays the selected world / presses the button, B goes back.
// The list (up to 100 worlds, ~4 KB) only exists while this screen is open: it is freed when update returns BACK, CREATE or PLAY.
namespace WorldSelectMenu {
    enum Action { NONE, BACK, CREATE, PLAY };
    void init(bool host = false);                  // reads the world list and draws the screen. 1.2: host = Local Multiplayer
                                                   // (the Play button reads "Host Selected World")
    Action update(u32 keysDown, u32 keysHeld);     // once per frame
    int playWorldNum();                            // the worldN to start after update returned PLAY
}

#endif
