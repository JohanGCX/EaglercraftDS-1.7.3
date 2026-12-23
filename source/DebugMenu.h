#ifndef DEBUGMENU_H
#define DEBUGMENU_H

#include <nds.h>

// 1.1: the in-game debug menu (the hotbar's debug mini-button), a BetaGui screen on the bottom screen that does NOT pause the game: it is used
// with the stylus only, the buttons keep moving the player. Rain and time are the world's (main.cpp applies them); No Damage, Pseudo-Creative
// (No Damage forced on and locked while it is on) and FPS & Coords are options saved in options.dat. Show Console opens the old debug console.
namespace DebugMenu {
    // 1.2: host = a local multiplayer host (a "Player 2: OP" button appears; guestIn = a guest is linked, guestOp = it has OP)
    // 1.3: host row: "Player: <name>" picks one of the guests (each touch, the next one that is in the game), "OP: ON" gives or takes
    // its OP. guests = how many guests the game takes (1 = the 2-player mode).
    struct State { bool overworld; bool raining; bool night; bool host; int guests; bool guestIn[3]; bool guestOp[3]; const char* names[3]; };
    enum Action { NONE, CLOSE, SHOW_CONSOLE, TOGGLE_RAIN, TOGGLE_TIME, TOGGLE_OP };
    int opTarget();   // after TOGGLE_OP: which guest (0..2), the one "Player:" shows
    void open(const State& st);
    Action update(u32 keysDown, const State& st);   // also redraws when the world changed what a button shows (it started raining...)
}

#endif
