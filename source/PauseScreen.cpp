#include "PauseScreen.h"
#include "BetaGui.h"

// GuiIngameMenu.initGui with height 192: height / 4 - 16 = 32, so Back to game at +24, the Achievements / Stats row at +48, Options at +96
// and Save and quit at +120. "Game menu" is drawn at y 40, as in the original.
static BetaGui::Button s_buttons[4] = {
    { PauseScreen::BTN_BACK,    28, 56, 200, 20, "Back to game", true },
    { PauseScreen::BTN_SAVE,    28, 80, 200, 20, "Save game", true },
    { PauseScreen::BTN_OPTIONS, 28, 128, 200, 20, "Options...", true },
    { PauseScreen::BTN_QUIT,    28, 152, 200, 20, "Quit to title", true },
};

static void decorate(u16* fb) { BetaGui::drawCenteredString(fb, "Game menu", BetaGui::W / 2, 40, 0xFFFFFF); }

static BetaGui::Screen s_screen = { s_buttons, 4, -1, BetaGui::BG_DIRT, decorate };

void PauseScreen::show() {
    BetaGui::open(s_screen);
}

PauseScreen::Button PauseScreen::update(u32 keysDown) {
    const int id = BetaGui::update(s_screen, keysDown);
    return id < 0 ? BTN_NONE : (Button)id;
}
