#include "LoadingScreen.h"
#include <nds.h>
#include "ScreenImage.h"
#include "BetaGui.h"

namespace {
    // LoadingScreenRenderer.setLoadingProgress: the bar is 100 x 2 at (width / 2 - 50, height / 2 + 16); the title at height / 2 - 4 - 16 and
    // the second line at height / 2 - 4 + 8
    const int BAR_X = BetaGui::W / 2 - 50, BAR_Y = BetaGui::H / 2 + 16, BAR_W = 100, BAR_H = 2;
    int s_topBg = -1;
    u32 s_topGen = 0;
    int s_last = -1;

    inline u16 rgb15(u32 rgb) { return (u16)(0x8000 | ((rgb >> 19) & 31) | (((rgb >> 11) & 31) << 5) | (((rgb >> 3) & 31) << 10)); }

    void drawBar(u16* fb, int percent) {
        const u16 grey = rgb15(0x808080), green = rgb15(0x80FF80);
        for (int y = BAR_Y; y < BAR_Y + BAR_H; y++)
            for (int x = 0; x < BAR_W; x++) fb[y * 256 + BAR_X + x] = x < percent ? green : grey;
    }
}

void LoadingScreen::show(const char* title) {
    u16* fb = ScreenImage::backBuffer();
    BetaGui::fillBackground(fb, BetaGui::BG_DIRT);
    BetaGui::drawCenteredString(fb, title, BetaGui::W / 2, BetaGui::H / 2 - 4 - 16, 0xFFFFFF);
    BetaGui::drawCenteredString(fb, "Building terrain", BetaGui::W / 2, BetaGui::H / 2 - 4 + 8, 0xFFFFFF);
    drawBar(fb, 0);
    s_last = 0;
    s_topBg = ScreenImage::presentMain16();
    s_topGen = ScreenImage::generation(ScreenImage::TOP);
    BetaGui::fillBackground(fb, BetaGui::BG_DIRT);
    ScreenImage::presentSub16();
}

void LoadingScreen::progress(int percent) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (percent == s_last || s_topBg < 0 || !ScreenImage::stillShown(ScreenImage::TOP, s_topGen)) return;
    s_last = percent;
    drawBar((u16*)bgGetGfxPtr(s_topBg), percent);
}

void LoadingScreen::showTopDirtOnly() {
    BetaGui::fillBackground(ScreenImage::backBuffer(), BetaGui::BG_DIRT);
    ScreenImage::presentMain16();
}
