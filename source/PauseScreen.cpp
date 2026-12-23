#include "PauseScreen.h"
#include "BetaGui.h"
#include "Sound.h"

// GuiIngameMenu.initGui with height 192: height / 4 - 16 = 32, so Back to game at +24, the Achievements / Stats row at +48, Options at +96
// and Save and quit at +120. "Game menu" is drawn at y 40, as in the original.
static BetaGui::Button s_buttons[4] = {
    { PauseScreen::BTN_BACK,    28, 56, 200, 20, "Back to game", true },
#ifdef MC_EMULATOR
    { PauseScreen::BTN_SAVE,    28, 80, 200, 20, "Save game", false },   // emulator edition: nothing can be saved
#else
    { PauseScreen::BTN_SAVE,    28, 80, 200, 20, "Save game", true },
#endif
    { PauseScreen::BTN_OPTIONS, 28, 128, 200, 20, "Options...", true },
    { PauseScreen::BTN_QUIT,    28, 152, 200, 20, "Quit to title", true },
};

static const char* s_status = nullptr;
static u32 s_statusRgb = 0xFFFFFF;

static void decorate(u16* fb) {
    BetaGui::drawCenteredString(fb, "Game menu", BetaGui::W / 2, 40, 0xFFFFFF);
    if (s_status) BetaGui::drawString(fb, s_status, 2, 2, s_statusRgb);
}

static BetaGui::Screen s_screen = { s_buttons, 4, -1, BetaGui::BG_DIRT, decorate };

void PauseScreen::show() {
    s_status = nullptr;
    BetaGui::open(s_screen);
}

void PauseScreen::setStatus(const char* text, u32 rgb) {
    s_status = text;
    s_statusRgb = rgb;
    BetaGui::show(s_screen);   // keeps the D-pad selection
}

void PauseScreen::setSaveEnabled(bool on) {
#ifdef MC_EMULATOR
    on = false;   // emulator edition: nothing can be saved
#endif
    s_buttons[1].enabled = on;
    if (!on && s_screen.sel == 1) s_screen.sel = 0;   // the D-pad selection leaves the greyed button
}

// GuiYesNo: two small buttons at height / 6 + 96, the question and the warning above them
static BetaGui::Button s_confirmButtons[2] = {
    { PauseScreen::CONFIRM_QUIT,   128 - 124, 192 / 6 + 96, 120, 20, "Quit", true },
    { PauseScreen::CONFIRM_CANCEL, 128 + 4,   192 / 6 + 96, 120, 20, "Cancel", true },
};

static void decorateConfirm(u16* fb) {
    BetaGui::drawCenteredString(fb, "Quit without saving?", BetaGui::W / 2, 70, 0xFFFFFF);
    BetaGui::drawCenteredString(fb, "Unsaved progress will be lost.", BetaGui::W / 2, 90, 0xA0A0A0);
}

static BetaGui::Screen s_confirm = { s_confirmButtons, 2, -1, BetaGui::BG_DIRT, decorateConfirm };

void PauseScreen::showConfirm() {
    BetaGui::open(s_confirm);
}

PauseScreen::Confirm PauseScreen::updateConfirm(u32 keysDown) {
    if (keysDown & KEY_B) { Sound::uiClick(); return CONFIRM_CANCEL; }
    const int id = BetaGui::update(s_confirm, keysDown);
    return id < 0 ? CONFIRM_NONE : (Confirm)id;
}

PauseScreen::Button PauseScreen::update(u32 keysDown) {
    const int id = BetaGui::update(s_screen, keysDown);
    return id < 0 ? BTN_NONE : (Button)id;
}
