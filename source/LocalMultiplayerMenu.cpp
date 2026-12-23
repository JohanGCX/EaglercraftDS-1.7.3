#include "LocalMultiplayerMenu.h"
#include "BetaGui.h"
#include "TextKeyboard.h"
#include "Sound.h"
#include <stdio.h>
#include <string.h>

namespace {

using BetaGui::W;
using BetaGui::H;

const int NAME_MAX = 16;   // GuiMultiplayer: username.setMaxStringLength(16)
const char* USERNAME_FILE = "/mcdsefiles/username.txt";

char s_name[NAME_MAX + 1];
bool s_loaded = false;

bool validChar(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

// keeps only the allowed characters (spaces and symbols typed on the keyboard are dropped)
void sanitize(char* s) {
    int w = 0;
    for (int r = 0; s[r] && w < NAME_MAX; r++) if (validChar(s[r])) s[w++] = s[r];
    s[w] = 0;
}

void load() {
    if (s_loaded) return;
    s_loaded = true;
    s_name[0] = 0;
    if (FILE* f = fopen(USERNAME_FILE, "rb")) {
        const size_t n = fread(s_name, 1, NAME_MAX, f);
        s_name[n] = 0;
        fclose(f);
    }
    sanitize(s_name);
    if (!LocalMultiplayerMenu::validUsername(s_name)) {   // first time: the console's user name, if it fits the rules
        int n = 0;
        for (int i = 0; i < PersonalData->nameLen && i < 10 && n < NAME_MAX; i++) {
            const u16 c = PersonalData->name[i];
            if (c < 128 && validChar((char)c)) s_name[n++] = (char)c;
        }
        s_name[n] = 0;
        if (!LocalMultiplayerMenu::validUsername(s_name)) snprintf(s_name, sizeof(s_name), "Steve");
    }
}

void save() {
    if (FILE* f = fopen(USERNAME_FILE, "wb")) {
        fwrite(s_name, 1, strlen(s_name), f);
        fclose(f);
    }
}

enum { FIELD_NAME, BTN_HOST, BTN_JOIN, BTN_CANCEL, BTN_PLAYERS };
// 1.3: on a DSi, Host Game is narrower and "Players: N" (2..4) sits next to it (the last button, so a DS simply leaves it out)
int s_players = 2;
char s_playersLabel[24] = "Players: 2";
BetaGui::Button s_buttons[5] = {
    {FIELD_NAME,  W / 2 - 100, 68,  200, 20, s_name,         true, 1},
    {BTN_HOST,    W / 2 - 100, 104, 200, 20, "Host Game",    true, 0},
    {BTN_JOIN,    W / 2 - 100, 128, 200, 20, "Join Game",    true, 0},
    {BTN_CANCEL,  W / 2 - 100, 162, 200, 20, "Cancel",       true, 0},
    {BTN_PLAYERS, W / 2 + 36,  104, 64,  20, s_playersLabel, true, 0},
};

void decorate(u16* fb) {   // GuiMultiplayer.drawScreen: title, two info lines, "Username:"
    BetaGui::drawCenteredString(fb, "Local Multiplayer", W / 2, 8, 0xFFFFFF);
    BetaGui::drawString(fb, isDSiMode() ? "Play with friends nearby (2-4 players)." : "Play with a friend nearby (2 players).", W / 2 - 124, 24, 0xA0A0A0);
    BetaGui::drawString(fb, "Both need this same version of the game.", W / 2 - 124, 33, 0xA0A0A0);
    BetaGui::drawString(fb, "Username:", W / 2 - 100, 57, 0xA0A0A0);
    if (!LocalMultiplayerMenu::validUsername(s_name))
        BetaGui::drawString(fb, "3-16 letters, numbers or _", W / 2 - 100, 91, 0xFF5555);
}

BetaGui::Screen s_screen = {s_buttons, 4, -1, BetaGui::BG_DIRT, decorate, false};

void layoutPlayers() {   // 1.3: a DSi shows the Players button (Host Game makes room for it)
    const bool dsi = isDSiMode();
    s_screen.count = dsi ? 5 : 4;
    s_buttons[BTN_HOST].w = dsi ? 132 : 200;
    snprintf(s_playersLabel, sizeof(s_playersLabel), "Players: %d", s_players);
}

void refresh() {
    const bool ok = LocalMultiplayerMenu::validUsername(s_name);
    s_buttons[BTN_HOST].enabled = s_buttons[BTN_JOIN].enabled = ok;
    BetaGui::show(s_screen);
}

}  // namespace

bool LocalMultiplayerMenu::validUsername(const char* s) {
    const int n = (int)strlen(s);
    if (n < 3 || n > NAME_MAX) return false;
    for (int i = 0; i < n; i++) if (!validChar(s[i])) return false;
    return true;
}

const char* LocalMultiplayerMenu::username() {
    load();
    return s_name;
}

int LocalMultiplayerMenu::maxGuests() { return isDSiMode() ? s_players - 1 : 1; }

void LocalMultiplayerMenu::open() {
    load();
    layoutPlayers();
    const bool ok = validUsername(s_name);
    s_buttons[BTN_HOST].enabled = s_buttons[BTN_JOIN].enabled = ok;
    BetaGui::open(s_screen);
}

LocalMultiplayerMenu::Action LocalMultiplayerMenu::update(u32 keysDown) {
    if (keysDown & KEY_B) { Sound::uiClick(); return BACK; }
    const int id = BetaGui::update(s_screen, keysDown);
    if (id == FIELD_NAME) {
        TextKeyboard::edit("Username", s_name, NAME_MAX, false);
        sanitize(s_name);
        if (validUsername(s_name)) save();
        refresh();
    } else if (id == BTN_HOST && validUsername(s_name)) {
        return HOST;
    } else if (id == BTN_JOIN && validUsername(s_name)) {
        return JOIN;
    } else if (id == BTN_CANCEL) {
        return BACK;
    } else if (id == BTN_PLAYERS && isDSiMode()) {   // 2 -> 3 -> 4 -> 2
        s_players = s_players >= 4 ? 2 : s_players + 1;
        layoutPlayers();
        refresh();
    }
    return NONE;
}
