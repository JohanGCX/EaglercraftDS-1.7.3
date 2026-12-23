#ifndef CHATLOG_H
#define CHATLOG_H

#include <nds.h>

// 1.2: the chat lines of local multiplayer (GuiIngame.chatMessageList), without a chat box: only messages the game itself writes
// ("<name> joined the game." in yellow, "You can only sleep at night" in white). The newest line is at NEWEST_Y, the older ones go up
// 9 pixels each, up to the FPS & Coords lines: MAX_LINES are kept, an older one is dropped (no history). A line goes after 10 s
// (GuiIngame: 200 ticks). The text is drawn by InfoOverlay on its BG3 layer; the half-transparent black strip behind each line is
// drawn in 3D (drawBackgrounds), because the 2D layer has no per-pixel transparency.
namespace ChatLog {
    const int MAX_LINES = 8;
    const int LINE_H = 9;                                    // GuiIngame: -i * 9
    const int NEWEST_Y = 12 + LINE_H * MAX_LINES;            // 8 lines under the coordinates line (y 12): 84
    const int TOP_Y = NEWEST_Y - LINE_H * (MAX_LINES - 1) - 1;   // first row of the oldest strip (20)
    const int BOTTOM_Y = NEWEST_Y + 9;                       // last row + 1 of the newest line's text with its shadow (descenders reach y + 8)

    void add(const char* text, u32 rgb);
    void clear();
    void expire();             // drops the lines older than 10 s (InfoOverlay, every iteration)
    int count();
    const char* text(int i);   // i = 0 newest
    u32 color(int i);
    u32 version();             // changes whenever the lines change (InfoOverlay redraws the text then)
    void drawBackgrounds();    // main.cpp, inside the 3D frame (own projection)
}

#endif
