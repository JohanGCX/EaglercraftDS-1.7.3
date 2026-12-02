#include "GameOverScreen.h"
#include "BetaGui.h"

// GuiGameOver.initGui: Respawn at height / 4 + 72, Title menu at + 96; "Game over!" at twice the size at y 30 * 2. The red gradient of
// the original is blended over the menu dirt (there is no world behind the bottom screen). The score line is not shown (no score here).
static BetaGui::Button s_buttons[2] = {
    { GameOverScreen::RESPAWN, 28, 120, 200, 20, "Respawn", true },
    { GameOverScreen::TITLE,   28, 144, 200, 20, "Title menu", true },
};

static void decorate(u16* fb) { BetaGui::drawCenteredString(fb, "Game over!", BetaGui::W / 2, 60, 0xFFFFFF, 2); }

static BetaGui::Screen s_screen = { s_buttons, 2, -1, BetaGui::BG_GAME_OVER, decorate };

void GameOverScreen::show() {
    BetaGui::open(s_screen);
}

GameOverScreen::Action GameOverScreen::update(u32 keysDown) {
    const int id = BetaGui::update(s_screen, keysDown);
    return id < 0 ? NONE : (Action)id;
}
