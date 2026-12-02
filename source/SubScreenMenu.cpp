#include "SubScreenMenu.h"
#include "BetaGui.h"

// GuiMainMenu.initGui: four 200 x 20 buttons 24 apart, centred. The Beta puts them at height / 4 + 48 under the logo; here the logo is on
// the top screen, so the column starts higher and the credits fit under it.
static BetaGui::Button s_buttons[4] = {
    { SubScreenMenu::SINGLEPLAYER,  28, 44, 200, 20, "Singleplayer", true },
    { SubScreenMenu::SKINS,         28, 68, 200, 20, "Skins", true },
    { SubScreenMenu::TEXTURE_PACKS, 28, 92, 200, 20, "Mods and Texture Packs", true },
    { SubScreenMenu::OPTIONS,       28, 116, 200, 20, "Options...", true },
};

static void decorate(u16* fb) {
    BetaGui::drawString(fb, "Minecraft Beta 1.7.3", 2, 2, 0x505050);   // GuiMainMenu.drawScreen
    BetaGui::drawString(fb, "Developed by @JohanGCX using Claude AI.", 2, BetaGui::H - 20, 0xFFFFFF);
    BetaGui::drawString(fb, "Thanks to PeytonPlayz595 for the Beta-1.7.3 src.", 2, BetaGui::H - 10, 0xFFFFFF);
}

static BetaGui::Screen s_screen = { s_buttons, 4, -1, BetaGui::BG_DIRT, decorate };

void SubScreenMenu::init(bool hasSave) {
    (void)hasSave;
    BetaGui::open(s_screen);
}

SubScreenMenu::Action SubScreenMenu::update(u32 keysDown) {
    const int id = BetaGui::update(s_screen, keysDown);
    return id < 0 ? NONE : (Action)id;
}
