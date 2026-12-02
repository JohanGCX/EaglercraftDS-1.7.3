#ifndef DEBUGMENU_H
#define DEBUGMENU_H

#include <nds.h>

// 1.1: the in-game debug menu (the hotbar's debug mini-button), a BetaGui screen on the bottom screen that does NOT pause the game: it is used
// with the stylus only, the buttons keep moving the player. Rain and time are the world's (main.cpp applies them); No Damage, Pseudo-Creative
// (No Damage forced on and locked while it is on) and FPS & Coords are options saved in options.dat. Show Console opens the old debug console.
namespace DebugMenu {
    struct State { bool overworld; bool raining; bool night; };
    enum Action { NONE, CLOSE, SHOW_CONSOLE, TOGGLE_RAIN, TOGGLE_TIME };
    void open(const State& st);
    Action update(u32 keysDown, const State& st);   // also redraws when the world changed what a button shows (it started raining...)
}

#endif
