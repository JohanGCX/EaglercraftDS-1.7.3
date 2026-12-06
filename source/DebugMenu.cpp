#include "DebugMenu.h"
#include "BetaGui.h"
#include "ScreenImage.h"
#include "Options.h"
#include "Sound.h"
#include <stdio.h>

namespace {
    using namespace BetaGui;

    enum { B_RAIN, B_TIME, B_NODAMAGE, B_CREATIVE, B_INFO, B_CONSOLE, B_FPS60, B_KEEPINV, B_DONE, B_COUNT };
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
    };
    Screen s_screen = {s_btn, B_COUNT, -1, BG_DIRT, nullptr, true};
    DebugMenu::State s_drawn;

    const char* onOff(bool b) { return b ? "ON" : "OFF"; }

    void redraw(const DebugMenu::State& st) {
        const Options::Data& o = Options::get();
        snprintf(s_lbl[B_RAIN], 32, "Rain: %s", st.overworld ? onOff(st.raining) : "OFF");
        s_btn[B_RAIN].enabled = st.overworld;   // no weather in the Nether
        snprintf(s_lbl[B_TIME], 32, "Time: %s", st.night ? "Night" : "Day");
        s_btn[B_TIME].enabled = st.overworld;
        snprintf(s_lbl[B_NODAMAGE], 32, "No Damage: %s", onOff(o.noDamage || o.pseudoCreative));
        s_btn[B_NODAMAGE].enabled = !o.pseudoCreative;   // pseudo-creative has no damage: shown on and locked
        snprintf(s_lbl[B_CREATIVE], 32, "Pseudo-Creative: %s", onOff(o.pseudoCreative));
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
        case B_CONSOLE: return SHOW_CONSOLE;
        case B_DONE: return CLOSE;
        default: break;
    }
    if (id >= 0 && a == NONE) redraw(st);
    else if (a == NONE && (st.overworld != s_drawn.overworld || st.raining != s_drawn.raining || st.night != s_drawn.night)) redraw(st);
    return a;
}
