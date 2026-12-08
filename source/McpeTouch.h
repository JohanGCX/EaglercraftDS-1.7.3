#ifndef MCPETOUCH_H
#define MCPETOUCH_H

#include <nds.h>

// 1.1.1: Controls -> "MCPE Touch" (1.1.2: both control modes; in xyba the touch zone then looks instead of jumping, and Jump gets SELECT
// if it had no button): the touch zone works as in Minecraft Pocket Edition. Port of UnifiedTurnBuild
// (Pocket Edition 0.6.1, client/player/input/touchscreen/TouchInputHolder.h), with the crosshair as the target (the DS draws the world on
// the other screen, so the stylus cannot point at a block):
//  - dragging turns the camera (Player::handleTouch, unchanged);
//  - a touch that moved little and was held 400 ms starts breaking (State_Destroy, the first frame is a click), and keeps breaking until
//    the stylus is lifted. If it moved more, or the player was moving when it was decided, it only turns (State_Turn);
//  - a touch that moved little and was lifted within 0,25 s is a tap: it places / uses the held item, or hits the mob in the crosshair
//    (BAI_BUILD | BAI_ATTACK).
// main.cpp feeds update() once per main-loop iteration and turns the results into the break / place key presses.
namespace McpeTouch {
    struct State {
        int phase = 0;              // 0 none, 1 deciding, 2 turn, 3 destroy
        bool wasActive = false;
        int lastX = 0, lastY = 0;
        int totalMove = 0;          // touch-screen pixels, |dx| + |dy| summed (Pocket Edition's _totalMoveDelta)
        u32 downTicks = 0;          // bus timer at the touch
        bool breakDown = false;     // this iteration: the first frame of breaking (a click)
        bool breakHeld = false;     // this iteration: breaking goes on
        bool tap = false;           // this iteration: a tap was just released
    };
    inline State& s() { static State st; return st; }

    // MaxBuildMovement (20 in Pocket Edition's half-pixel, sensitivity-scaled units): in DS touch pixels
    const int MAX_BUILD_MOVEMENT = 12;
    const u32 TICKS_PER_MS = 33514;
    const u32 REMOVAL_TICKS = 400 * TICKS_PER_MS;   // RemovalMilliseconds
    const u32 TAP_TICKS = 250 * TICKS_PER_MS;       // "pressed and released in haste"

    inline void reset() { State& st = s(); st = State(); }

    // active: the stylus is down in the touch zone (the camera area); playerMoving: Pocket Edition's getSpeedSquared(player) > 0.01
    inline void update(bool active, int px, int py, bool playerMoving) {
        State& st = s();
        st.breakDown = false; st.tap = false;
        const u32 now = cpuGetTiming();
        if (active && !st.wasActive) {                        // touch down: deciding
            st.phase = 1; st.totalMove = 0; st.downTicks = now; st.lastX = px; st.lastY = py;
        } else if (active) {
            const int dx = px - st.lastX, dy = py - st.lastY;
            st.totalMove += (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
            st.lastX = px; st.lastY = py;
            if (st.phase == 1 && st.totalMove >= MAX_BUILD_MOVEMENT) st.phase = 2;   // moved: only turning
            if (st.phase == 1 && now - st.downTicks >= REMOVAL_TICKS) {
                if (playerMoving) st.phase = 2;
                else { st.phase = 3; st.breakDown = true; }   // BAI_FIRSTREMOVE
            }
        } else if (st.wasActive) {                            // touch up: a quick, still touch is a tap
            if (st.phase <= 1 && st.totalMove <= MAX_BUILD_MOVEMENT && now - st.downTicks < TAP_TICKS) st.tap = true;
            st.phase = 0;
        }
        st.breakHeld = active && st.phase == 3;
        st.wasActive = active;
    }
}

#endif
