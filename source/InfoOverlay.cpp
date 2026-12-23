#include "InfoOverlay.h"
#include "BetaGui.h"
#include "Profiler.h"
#include "InventoryTop.h"
#include "ChatLog.h"
#include <nds.h>
#include <stdio.h>
#include <string.h>

namespace {
    int s_bg = -1;
    u16 s_cnt = 0;
    char s_line1[48] = "", s_line2[48] = "";
    unsigned s_draws = 0, s_fps = 0;
    u32 s_t0 = 0;
    const int ROWS = 21;   // two lines of the font with their shadow (1.2: 21, the multiplayer chat starts at row 21)
    bool s_fpsShown = false;   // the FPS & Coords lines are on the layer
    u32 s_chatVer = 0;         // ChatLog::version() drawn (0 = none)

    bool configured() {
        return s_bg >= 0 && (REG_DISPCNT & 7) == 5 && (REG_DISPCNT & DISPLAY_BG3_ACTIVE) && REG_BG3CNT == s_cnt;
    }

    void setup() {   // the game left mode 0 (or another screen used bank B): 3D on BG0, the text layer on BG3 in front, all transparent
        videoSetMode(MODE_5_3D | DISPLAY_BG3_ACTIVE);
        vramSetBankB(VRAM_B_MAIN_BG_0x06000000);
        s_bg = bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
        bgSetPriority(s_bg, 0);
        bgSetPriority(0, 1);
        dmaFillWords(0, bgGetGfxPtr(s_bg), 256 * 192 * 2);
        s_cnt = REG_BG3CNT;
        s_line1[0] = s_line2[0] = 0;   // drawn again
        s_fpsShown = false;
        s_chatVer = 0;
    }
}

void InfoOverlay::frame(bool on, bool drewFrame, float x, float y, float z) {
    if (!(REG_DISPCNT & ENABLE_3D)) { s_bg = -1; return; }   // a 2D screen is up top (inventory, chest...): back later
    if (InventoryTop::shown()) { s_bg = -1; return; }   // 1.2: the inventory's top screen also uses 3D + BG3 (its dirt bitmap): leave it alone
    ChatLog::expire();
    const bool chat = ChatLog::count() > 0;   // 1.2: the multiplayer chat lines share the layer
    if (!on && !chat) {
        if (REG_DISPCNT & DISPLAY_BG3_ACTIVE) REG_DISPCNT &= ~DISPLAY_BG3_ACTIVE;
        s_bg = -1;
        return;
    }
    // the frame rate over the last second
    const u32 now = Prof::now();
    if (s_t0 == 0) s_t0 = now;
    if (drewFrame) s_draws++;
    if (now - s_t0 >= 33514u * 1000u) {
        s_fps = (unsigned)((u64)s_draws * 33514000ull / (now - s_t0));
        s_draws = 0;
        s_t0 = now;
    }
    if (!configured()) setup();
    u16* fb = (u16*)bgGetGfxPtr(s_bg);
    if (on) {
        char l1[48], l2[48];
        snprintf(l1, sizeof(l1), "Minecraft Beta 1.7.3 (%u fps)", s_fps);   // GuiIngame: version and Minecraft.debug
        const int xi = (int)(x * 10.0f + (x < 0 ? -0.5f : 0.5f)), yi = (int)(y * 10.0f + (y < 0 ? -0.5f : 0.5f)), zi = (int)(z * 10.0f + (z < 0 ? -0.5f : 0.5f));
        snprintf(l2, sizeof(l2), "x: %s%d.%d  y: %s%d.%d  z: %s%d.%d", xi < 0 ? "-" : "", (xi < 0 ? -xi : xi) / 10, (xi < 0 ? -xi : xi) % 10,
                 yi < 0 ? "-" : "", (yi < 0 ? -yi : yi) / 10, (yi < 0 ? -yi : yi) % 10, zi < 0 ? "-" : "", (zi < 0 ? -zi : zi) / 10, (zi < 0 ? -zi : zi) % 10);
        if (!s_fpsShown || strcmp(l1, s_line1) || strcmp(l2, s_line2)) {
            strcpy(s_line1, l1);
            strcpy(s_line2, l2);
            dmaFillWords(0, fb, 256 * ROWS * 2);
            BetaGui::drawString(fb, l1, 2, 2, 0xFFFFFF);    // GuiIngame (F3): the first line white, the rest 0xE0E0E0
            BetaGui::drawString(fb, l2, 2, 12, 0xE0E0E0);
            s_fpsShown = true;
        }
    } else if (s_fpsShown) {
        dmaFillWords(0, fb, 256 * ROWS * 2);
        s_fpsShown = false;
        s_line1[0] = s_line2[0] = 0;
    }
    if (ChatLog::version() != s_chatVer) {   // the chat text (its black strips are drawn in 3D by ChatLog::drawBackgrounds)
        s_chatVer = ChatLog::version();
        dmaFillWords(0, fb + ChatLog::TOP_Y * 256, 256 * (ChatLog::BOTTOM_Y - ChatLog::TOP_Y) * 2);
        for (int i = 0; i < ChatLog::count(); i++)
            BetaGui::drawString(fb, ChatLog::text(i), 2, ChatLog::NEWEST_Y - ChatLog::LINE_H * i, ChatLog::color(i));
    }
}
