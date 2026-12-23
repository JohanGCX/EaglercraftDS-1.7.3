#include "ChatLog.h"
#include "BetaGui.h"
#include "Profiler.h"
#include <stdio.h>
#include <string.h>

namespace {
    struct Line { char text[48]; u32 rgb; u32 born; };
    Line s_line[ChatLog::MAX_LINES];   // s_line[0] = newest
    int s_count = 0;
    u32 s_version = 1;
    const u32 LIFE_TICKS = 33514u * 10000u;   // 10 s on the profiler timer (33514 ticks per ms)
}

void ChatLog::add(const char* text, u32 rgb) {
    if (!text || !text[0]) return;
    for (int i = MAX_LINES - 1; i > 0; i--) s_line[i] = s_line[i - 1];   // the oldest falls off the top
    Line& l = s_line[0];
    snprintf(l.text, sizeof(l.text), "%s", text);
    while (l.text[0] && BetaGui::stringWidth(l.text) > 250) l.text[strlen(l.text) - 1] = 0;   // one line, as wide as the screen
    l.rgb = rgb;
    l.born = Prof::now();
    if (s_count < MAX_LINES) s_count++;
    s_version++;
}

void ChatLog::clear() {
    if (s_count) s_version++;
    s_count = 0;
}

void ChatLog::expire() {
    const u32 now = Prof::now();
    while (s_count > 0 && now - s_line[s_count - 1].born >= LIFE_TICKS) { s_count--; s_version++; }
}

int ChatLog::count() { return s_count; }
const char* ChatLog::text(int i) { return (i >= 0 && i < s_count) ? s_line[i].text : ""; }
u32 ChatLog::color(int i) { return (i >= 0 && i < s_count) ? s_line[i].rgb : 0xFFFFFF; }
u32 ChatLog::version() { return s_version; }

void ChatLog::drawBackgrounds() {
    if (s_count == 0) return;
    // GuiIngame: drawRect(2, y - 1, 2 + 320, y + 8, alpha / 2 << 24): black at half opacity, here to the right edge of the screen.
    // Screen pixels with y up; vertices are v16 (below 8), so the model matrix scales by 64.
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0.0f, 256.0f, 0.0f, 192.0f, 0.1f, 16.0f);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glScalef(64.0f, 64.0f, 1.0f);
    glPolyFmt(POLY_ALPHA(15) | POLY_CULL_NONE | POLY_ID(52));
    glBindTexture(0, 0);
    glColor3b(0, 0, 0);
    const v16 x0 = floattov16(2.0f / 64.0f), x1 = floattov16(255.9f / 64.0f), z = floattov16(-0.5f);
    glBegin(GL_QUADS);
    for (int i = 0; i < s_count; i++) {
        const int top = NEWEST_Y - LINE_H * i - 1, bottom = top + LINE_H;   // screen rows [top, bottom)
        const v16 y0 = floattov16((192.0f - (float)bottom) / 64.0f), y1 = floattov16((192.0f - (float)top) / 64.0f);
        glVertex3v16(x0, y0, z);
        glVertex3v16(x1, y0, z);
        glVertex3v16(x1, y1, z);
        glVertex3v16(x0, y1, z);
    }
    glEnd();
    glPopMatrix(1);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix(1);
    glMatrixMode(GL_MODELVIEW);
}
