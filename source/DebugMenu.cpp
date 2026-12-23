#include "DebugMenu.h"
#include "BetaGui.h"
#include "ScreenImage.h"
#include "Options.h"
#include "Sound.h"
#include <stdio.h>
#include <string.h>

namespace {
    using namespace BetaGui;

    enum { B_RAIN, B_TIME, B_NODAMAGE, B_CREATIVE, B_INFO, B_CONSOLE, B_FPS60, B_KEEPINV, B_DONE, B_PLAYER, B_OP, B_COUNT };   // B_PLAYER, B_OP: only for a host
    char s_lbl[B_COUNT][32];
    Button s_btn[B_COUNT] = {
        {B_RAIN,     W / 2 - 126, 32,     124, 20, s_lbl[B_RAIN], true, 0},
        {B_TIME,     W / 2 + 2,   32,     124, 20, s_lbl[B_TIME], true, 0},
        {B_NODAMAGE, W / 2 - 126, 56,     124, 20, s_lbl[B_NODAMAGE], true, 0},
        {B_CREATIVE, W / 2 + 2,   56,     124, 20, s_lbl[B_CREATIVE], true, 0},
        {B_INFO,     W / 2 - 126, 80,     124, 20, s_lbl[B_INFO], true, 0},
        {B_CONSOLE,  W / 2 + 2,   80,     124, 20, s_lbl[B_CONSOLE], true, 0},
        {B_FPS60,    W / 2 - 126, 104,    124, 20, s_lbl[B_FPS60], true, 0},
        {B_KEEPINV,  W / 2 + 2,   104,    124, 20, s_lbl[B_KEEPINV], true, 0},
        {B_DONE,     W / 2 - 100, H - 28, 200, 20, s_lbl[B_DONE], true, 0},
        {B_PLAYER,   W / 2 - 100, 132,    132, 20, s_lbl[B_PLAYER], true, 0},   // 1.3: which guest
        {B_OP,       W / 2 + 36,  132,    64,  20, s_lbl[B_OP], true, 0},       // its OP
    };
    int s_opTarget = 0;   // the guest "Player:" shows

    // the selected guest, or the next one that is in the game (from 'from' on, wrapping); -1 if nobody
    int nextGuest(const DebugMenu::State& st, int from) {
        const int n = st.guests < 1 ? 1 : (st.guests > 3 ? 3 : st.guests);
        for (int i = 0; i < n; i++) { const int k = (from + i) % n; if (st.guestIn[k]) return k; }
        return -1;
    }
    Screen s_screen = {s_btn, B_COUNT, -1, BG_DIRT, nullptr, true};
    DebugMenu::State s_drawn;
    bool s_drawnLocked = false;

    const char* onOff(bool b) { return b ? "ON" : "OFF"; }

    void redraw(const DebugMenu::State& st) {
        const Options::Data& o = Options::get();
        snprintf(s_lbl[B_RAIN], 32, "Rain: %s", st.overworld ? onOff(st.raining) : "OFF");
        const bool locked = Options::guestLocked();   // 1.2: a guest without OP
        s_btn[B_RAIN].enabled = st.overworld && !locked;   // no weather in the Nether
        snprintf(s_lbl[B_TIME], 32, "Time: %s", st.night ? "Night" : "Day");
        s_btn[B_TIME].enabled = st.overworld && !locked;
        snprintf(s_lbl[B_NODAMAGE], 32, "No Damage: %s", onOff(o.noDamage || o.pseudoCreative));
        s_btn[B_NODAMAGE].enabled = !o.pseudoCreative && !locked;   // pseudo-creative has no damage: shown on and locked
        snprintf(s_lbl[B_CREATIVE], 32, "Pseudo-Creative: %s", onOff(o.pseudoCreative));
        s_btn[B_CREATIVE].enabled = !locked;
        s_btn[B_KEEPINV].enabled = !Options::guestActive();   // the host's world rule
        {   // 1.3: "Player: <name>" | "OP: ON"
            const int sel = nextGuest(st, s_opTarget);
            if (sel >= 0) s_opTarget = sel;
            if (sel >= 0 && st.names[sel] && st.names[sel][0]) snprintf(s_lbl[B_PLAYER], 32, "Player: %.12s", st.names[sel]);
            else snprintf(s_lbl[B_PLAYER], 32, "Player: -");
            snprintf(s_lbl[B_OP], 32, "OP: %s", sel >= 0 ? onOff(st.guestOp[sel]) : "-");
            s_btn[B_PLAYER].enabled = sel >= 0;
            s_btn[B_OP].enabled = sel >= 0;
            s_screen.count = st.host ? B_COUNT : B_PLAYER;
        }
        snprintf(s_lbl[B_INFO], 32, "FPS & Coords: %s", onOff(o.fpsCoords));
        snprintf(s_lbl[B_CONSOLE], 32, "Show Console");
        snprintf(s_lbl[B_FPS60], 32, "60 FPS: %s", onOff(o.fps60));   // the experimental 60 FPS of Debug Options
        snprintf(s_lbl[B_KEEPINV], 32, "Keep Inventory: %s", onOff(o.keepInventory));   // 1.1.1, the same option as Debug Options
        snprintf(s_lbl[B_DONE], 32, "Done");
        u16* fb = ScreenImage::backBuffer();
        fillBackground(fb, BG_DIRT);
        drawCenteredString(fb, "Debug", W / 2, 12, 0xFFFFFF);
        drawButtons(fb, s_screen);
        present();
        s_drawn = st;
        s_drawnLocked = Options::guestLocked();
    }
}

void DebugMenu::open(const State& st) {
    s_screen.sel = -1;
    redraw(st);
}

DebugMenu::Action DebugMenu::update(u32 keysDown, const State& st) {
    const int id = BetaGui::update(s_screen, keysDown & KEY_TOUCH);   // stylus only: the D-pad and A keep playing
    Options::Data& o = Options::get();
    Action a = NONE;
    switch (id) {
        case B_RAIN: a = TOGGLE_RAIN; break;
        case B_TIME: a = TOGGLE_TIME; break;
        case B_NODAMAGE: o.noDamage = !o.noDamage; Options::save(); break;
        case B_CREATIVE: o.pseudoCreative = !o.pseudoCreative; Options::save(); break;
        case B_INFO: o.fpsCoords = !o.fpsCoords; Options::save(); break;
        case B_FPS60: o.fps60 = !o.fps60; Options::save(); break;
        case B_KEEPINV: o.keepInventory = !o.keepInventory; Options::save(); break;
        case B_PLAYER: { const int nx = nextGuest(st, s_opTarget + 1); if (nx >= 0) s_opTarget = nx; break; }   // the next player (redrawn below)
        case B_OP: a = TOGGLE_OP; break;
        case B_CONSOLE: return SHOW_CONSOLE;
        case B_DONE: return CLOSE;
        default: break;
    }
    if (id >= 0 && a == NONE) redraw(st);
    else if (a == NONE && (st.overworld != s_drawn.overworld || st.raining != s_drawn.raining || st.night != s_drawn.night ||
                            st.host != s_drawn.host || st.guests != s_drawn.guests || memcmp(st.guestIn, s_drawn.guestIn, 3) != 0 ||
                            memcmp(st.guestOp, s_drawn.guestOp, 3) != 0 || Options::guestLocked() != s_drawnLocked)) redraw(st);
    return a;
}

int DebugMenu::opTarget() { return s_opTarget; }
