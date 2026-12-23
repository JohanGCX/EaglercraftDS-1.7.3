#include "NewWorldMenu.h"
#include "BetaGui.h"
#include "TextKeyboard.h"
#include "WorldSave.h"
#include "Sound.h"
#include "Options.h"
#include <nds.h>
#include <stdio.h>
#include <string.h>

namespace {

using BetaGui::W;
using BetaGui::H;

char s_name[NewWorldMenu::MAX_NAME_LEN + 1];
char s_seed[NewWorldMenu::MAX_SEED_LEN + 1];
char s_folderLine[48];

char s_typeLabel[32];

enum { FIELD_NAME, FIELD_SEED, BTN_TYPE, BTN_CREATE, BTN_CANCEL };
// GuiCreateWorld.initGui: fields at y 60 and 116 (200 wide); here both move up (y 35 and 83) to make room for the 1.2 World Type button
// under the seed. Its buttons (height/4 + 108 and + 132) would fall off a 192 screen, so they share one row at the bottom.
BetaGui::Button s_buttons[5] = {
    {FIELD_NAME, W / 2 - 100, 35,  200, 20, s_name,             true, 1},
    {FIELD_SEED, W / 2 - 100, 83,  200, 20, s_seed,             true, 1},
    {BTN_TYPE,   W / 2 - 100, 121, 200, 20, s_typeLabel,        true, 0},
    {BTN_CREATE, W / 2 - 100, 162, 98,  20, "Create New World", true, 0},
    {BTN_CANCEL, W / 2 + 2,   162, 98,  20, "Cancel",           true, 0},
};

void decorate(u16* fb) {   // GuiCreateWorld.drawScreen
    BetaGui::drawCenteredString(fb, "Create New World", W / 2, 8, 0xFFFFFF);
    BetaGui::drawString(fb, "World Name", W / 2 - 100, 24, 0xA0A0A0);
    BetaGui::drawString(fb, s_folderLine, W / 2 - 100, 59, 0xA0A0A0);
    BetaGui::drawString(fb, "Seed for the World Generator", W / 2 - 100, 72, 0xA0A0A0);
    BetaGui::drawString(fb, "Leave blank for a random seed", W / 2 - 100, 107, 0xA0A0A0);
}

BetaGui::Screen s_screen = {s_buttons, 5, -1, BetaGui::BG_DIRT, decorate, false};

// 1.2: World Type = Options::terrainChoice (options.dat byte 24: 0 Standard, 1 Retro, 2 Instant, 3 Superflat), remembered for the next world
void typeLabel() {
    const int c = Options::get().terrainChoice;
    snprintf(s_typeLabel, sizeof(s_typeLabel), "World Type: %s", c == 1 ? "Retro" : c == 2 ? "Instant" : c == 3 ? "Superflat" : "Standard");
}
void nextType() {   // Standard -> Instant -> Superflat -> Retro
    static const unsigned char NEXT[4] = { 2, 0, 3, 1 };
    unsigned char& c = Options::get().terrainChoice;
    c = NEXT[c & 3];
    typeLabel();
}

void refresh() {   // keyTyped: Create is enabled while the name is not empty
    s_buttons[BTN_CREATE].enabled = s_name[0] != 0;
    BetaGui::show(s_screen);
}

}  // namespace

void NewWorldMenu::open() {
    snprintf(s_name, sizeof(s_name), "New World");   // selectWorld.newWorld
    s_seed[0] = 0;
    // "Will be saved in:" + the folder: here the world goes to the first free worldN slot (WorldSave::beginSessionNew)
    snprintf(s_folderLine, sizeof(s_folderLine), "Will be saved in: world%d", WorldSave::findFreeWorldSlot());
    s_buttons[BTN_CREATE].enabled = true;
    if (Options::get().terrainChoice > 3) Options::get().terrainChoice = 0;
    typeLabel();
    BetaGui::open(s_screen);
}

NewWorldMenu::Result NewWorldMenu::update(unsigned int keysDown) {
    if (keysDown & KEY_B) { Sound::uiClick(); return RES_CANCEL; }
    if ((keysDown & KEY_START) && s_name[0]) { Sound::uiClick(); Options::save(); return RES_CREATE; }   // Enter = the Create button
    const int id = BetaGui::update(s_screen, keysDown);
    if (id == FIELD_NAME) {
        TextKeyboard::edit("World Name", s_name, MAX_NAME_LEN, false);
        refresh();
    } else if (id == FIELD_SEED) {
        TextKeyboard::edit("Seed for the World Generator", s_seed, MAX_SEED_LEN, false);
        refresh();
    } else if (id == BTN_TYPE) {
        nextType();
        refresh();
    } else if (id == BTN_CREATE) {
        Options::save();   // keeps the World Type for the next world
        return RES_CREATE;
    } else if (id == BTN_CANCEL) {
        return RES_CANCEL;
    }
    return RES_NONE;
}

const char* NewWorldMenu::getName() { return s_name; }

bool NewWorldMenu::getSeed(unsigned int& outSeed) {
    if (!s_seed[0]) return false;
    // Long.parseLong: an optional sign then only digits (and it must fit in 64 bits); anything else is String.hashCode()
    const char* p = s_seed;
    const bool neg = *p == '-';
    if (*p == '-' || *p == '+') p++;
    bool number = *p != 0;
    unsigned long long v = 0;
    for (const char* q = p; *q && number; q++) {
        if (*q < '0' || *q > '9') { number = false; break; }
        const unsigned long long next = v * 10u + (unsigned)(*q - '0');
        if (next / 10u != v) { number = false; break; }   // overflow
        v = next;
    }
    if (number && v > (neg ? 0x8000000000000000ull : 0x7FFFFFFFFFFFFFFFull)) number = false;
    u32 seed;
    if (number) {
        seed = (u32)(neg ? (0ull - v) : v);
    } else {
        seed = 0;
        for (const char* q = s_seed; *q; q++) seed = seed * 31u + (unsigned char)*q;
    }
    if (number && v == 0) return false;   // Beta: a seed of 0 keeps the random one
    outSeed = seed;
    return true;
}
