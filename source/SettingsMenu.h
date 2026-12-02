#ifndef SETTINGSMENU_H
#define SETTINGSMENU_H

#include <nds.h>

// 1.1: the options screens on the bottom screen in the Beta's style (BetaGui): GuiOptions (Options), GuiVideoSettings, GuiControls and two of
// this port (Game Settings, Debug Options), each a two-column grid of 124-wide small buttons and sliders with Done below.
// Touch: a button moves its option forward, a slider follows the stylus. Pad: the D-pad moves, A moves forward (a slider one step, wrapping),
// L / R move the selected option back / forward. B goes back. Used from the main menu and from the pause menu.
namespace SettingsMenu {
    void open();
    bool update(u32 keysDown, u32 keysHeld);   // true when the player leaves the options
}

#endif
