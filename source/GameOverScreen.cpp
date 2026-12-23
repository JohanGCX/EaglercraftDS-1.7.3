#include "GameOverScreen.h"
#include "BetaGui.h"

// GuiGameOver.initGui: Respawn at height / 4 + 72, Title menu at + 96; "Game over!" at twice the size at y 30 * 2. The red gradient of
// the original is blended over the menu dirt (there is no world behind the bottom screen). The score line is not shown (no score here).
static BetaGui::Button s_buttons[2] = {
    { GameOverScreen::RESPAWN, 28, 120, 200, 20, "Respawn", true },
    { GameOverScreen::TITLE,   28, 144, 200, 20, "Title menu", true },
};

static bool s_waiting = false;

static void decorate(u16* fb) {
    BetaGui::drawCenteredString(fb, "Game over!", BetaGui::W / 2, 60, 0xFFFFFF, 2);
    if (s_waiting) {
        BetaGui::drawCenteredString(fb, "Waiting for the other player", BetaGui::W / 2, 90, 0xFFFFA0);
        BetaGui::drawCenteredString(fb, "to return to the Overworld", BetaGui::W / 2, 102, 0xFFFFA0);
    }
}

static BetaGui::Screen s_screen = { s_buttons, 2, -1, BetaGui::BG_GAME_OVER, decorate };

void GameOverScreen::show() {
    s_waiting = false;
    s_buttons[0].enabled = true;
    BetaGui::open(s_screen);
}

void GameOverScreen::setWaiting(bool waiting) {
    if (waiting == s_waiting) return;
    s_waiting = waiting;
    s_buttons[0].enabled = !waiting;
    BetaGui::open(s_screen);
}

GameOverScreen::Action GameOverScreen::update(u32 keysDown) {
    const int id = BetaGui::update(s_screen, keysDown);
    return id < 0 ? NONE : (Action)id;
}
