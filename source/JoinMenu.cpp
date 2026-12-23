#include "JoinMenu.h"
#include "Net.h"
#include "LocalMultiplayerMenu.h"
#include "BetaGui.h"
#include "Sound.h"
#include <stdio.h>
#include <string.h>

namespace {

using BetaGui::W;
using BetaGui::H;

// The world list's look (GuiSlot): a darker dirt band from TOP to BOTTOM with shaded edges, 36-pixel slots, the title above it
const int TOP = 32, BOTTOM = H - 40, SLOT_H = 36, MAX_HOSTS = 3;
const int BOX_X0 = W / 2 - 110, BOX_X1 = W / 2 + 110;

Net::HostInfo s_hosts[MAX_HOSTS];
int s_count = 0, s_selected = -1, s_frame = 0;
bool s_wifiOk = true;

enum Mode { MODE_LIST, MODE_CONNECTING, MODE_CONNECTED, MODE_FAILED };
Mode s_mode = MODE_LIST;
char s_status[64];
char s_hostName[17] = "";

enum { BTN_JOIN, BTN_CANCEL };
BetaGui::Button s_buttons[2] = {
    {BTN_JOIN,   2,          H - 30, 124, 20, "Join",   false, 0},   // the world list's button columns
    {BTN_CANCEL, W / 2 + 2,  H - 30, 124, 20, "Cancel", true,  0},
};

bool joinable(int i) { return i >= 0 && i < s_count && s_hosts[i].versionOk && s_hosts[i].open; }

void decorate(u16* fb) {
    BetaGui::fillDirt(fb, TOP, BOTTOM, 0x20, 0);
    BetaGui::shade(fb, TOP, TOP + 4, 255, 0);
    BetaGui::shade(fb, BOTTOM - 4, BOTTOM, 0, 255);
    BetaGui::drawCenteredString(fb, "Join Game", W / 2, 20, 0xFFFFFF);
    if (s_mode != MODE_LIST) {
        BetaGui::drawCenteredString(fb, s_status, W / 2, 70, s_mode == MODE_FAILED ? 0xFF5555 : 0xFFFFFF);
        if (s_mode == MODE_CONNECTED) BetaGui::drawCenteredString(fb, "Waiting for the world...", W / 2, 92, 0xA0A0A0);
        return;
    }
    if (!s_wifiOk) {
        BetaGui::drawCenteredString(fb, "The wireless could not be started.", W / 2, 70, 0xFF5555);
        return;
    }
    if (s_count == 0) {
        BetaGui::drawCenteredString(fb, "Searching for games...", W / 2, 70, 0xA0A0A0);
        BetaGui::drawCenteredString(fb, "(the other player chooses Host Game)", W / 2, 82, 0x808080);
        return;
    }
    for (int i = 0; i < s_count; i++) {   // GuiWorldSlot style: a black box with a grey border around the selected one
        const Net::HostInfo& h = s_hosts[i];
        const int y = TOP + 4 + i * SLOT_H, hgt = SLOT_H - 4;
        if (i == s_selected) {
            BetaGui::fillRect(fb, BOX_X0, y - 2, BOX_X1, y + hgt + 2, 0x808080);
            BetaGui::fillRect(fb, BOX_X0 + 1, y - 1, BOX_X1 - 1, y + hgt + 1, 0x000000);
        }
        char line[64];
        snprintf(line, sizeof(line), "%s", h.world);
        BetaGui::drawString(fb, line, BOX_X0 + 2, y + 1, 0xFFFFFF);
        if (!h.versionOk) snprintf(line, sizeof(line), "%s - different version", h.name);
        else if (!h.open) snprintf(line, sizeof(line), "%s - full (%d/%d)", h.name, h.players, h.maxPlayers);
        else snprintf(line, sizeof(line), "%s - %d/%d players", h.name, h.players, h.maxPlayers);
        BetaGui::drawString(fb, line, BOX_X0 + 2, y + 12, joinable(i) ? 0x808080 : 0xA04040);
    }
}

BetaGui::Screen s_screen = {s_buttons, 2, -1, BetaGui::BG_DIRT, decorate, false};

void redraw() {
    if (s_mode == MODE_LIST) {
        s_buttons[BTN_JOIN].enabled = joinable(s_selected);
        s_buttons[BTN_JOIN].label = "Join";
        s_buttons[BTN_CANCEL].label = "Cancel";
    } else {
        s_buttons[BTN_JOIN].enabled = false;
        s_buttons[BTN_CANCEL].label = s_mode == MODE_CONNECTED ? "Disconnect" : (s_mode == MODE_FAILED ? "Back" : "Cancel");
    }
    BetaGui::show(s_screen);
}

void refreshList() {
    const int before = s_count;
    char oldName[17];
    snprintf(oldName, sizeof(oldName), "%s", s_selected >= 0 && s_selected < s_count ? s_hosts[s_selected].name : "");
    s_count = Net::scanList(s_hosts, MAX_HOSTS);
    s_selected = -1;   // keep the same host selected if it is still listed
    for (int i = 0; i < s_count; i++) if (oldName[0] && strcmp(s_hosts[i].name, oldName) == 0) s_selected = i;
    if (s_selected < 0 && s_count > 0 && (before == 0 || oldName[0])) s_selected = 0;
}

void backToList() {
    Net::scanBegin();
    s_mode = MODE_LIST;
    s_count = 0;
    s_selected = -1;
    redraw();
}

JoinMenu::Action startJoin() {
    if (!joinable(s_selected)) return JoinMenu::NONE;
    snprintf(s_status, sizeof(s_status), "Connecting to %s...", s_hosts[s_selected].name);
    snprintf(s_hostName, sizeof(s_hostName), "%s", s_hosts[s_selected].name);
    s_mode = Net::joinBegin(s_selected, LocalMultiplayerMenu::username()) ? MODE_CONNECTING : MODE_FAILED;
    if (s_mode == MODE_FAILED) snprintf(s_status, sizeof(s_status), "Could not connect");
    redraw();
    return JoinMenu::NONE;
}

}  // namespace

void JoinMenu::open() {
    s_mode = MODE_LIST;
    s_count = 0;
    s_selected = -1;
    s_frame = 0;
    s_wifiOk = Net::start();
    if (s_wifiOk) Net::scanBegin();
    BetaGui::open(s_screen);
    redraw();
}

void JoinMenu::openMessage(const char* msg) {
    open();
    Net::stop();   // the list starts again when the message is closed (backToList)
    s_mode = MODE_FAILED;
    snprintf(s_status, sizeof(s_status), "%s", msg);
    redraw();
}

const char* JoinMenu::hostName() { return s_hostName; }

JoinMenu::Action JoinMenu::update(u32 keysDown, u32 keysHeld) {
    (void)keysHeld;
    s_frame++;
    // the D-pad chooses the host; the buttons are for the stylus (and A / B)
    const int id = BetaGui::update(s_screen, keysDown & ~(KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_A | KEY_B));

    if (s_mode == MODE_CONNECTING) {
        const Net::JoinState st = Net::joinState();
        const char* fail = st == Net::JOIN_FAILED ? "Could not connect" : st == Net::JOIN_REFUSED_NAME ? "That username is already in use"
                         : st == Net::JOIN_REFUSED_FULL ? "That game is full" : st == Net::JOIN_LOST ? "Connection lost" : nullptr;
        if (st == Net::JOIN_ACCEPTED) { s_mode = MODE_CONNECTED; snprintf(s_status, sizeof(s_status), "Connected!"); redraw(); return JOINED; }
        if (fail) { s_mode = MODE_FAILED; snprintf(s_status, sizeof(s_status), "%s", fail); redraw(); }
        if ((keysDown & KEY_B) || id == BTN_CANCEL) { if (keysDown & KEY_B) Sound::uiClick(); backToList(); }
        return NONE;
    }
    if (s_mode == MODE_CONNECTED || s_mode == MODE_FAILED) {
        if (s_mode == MODE_CONNECTED && Net::joinState() != Net::JOIN_ACCEPTED) {   // the host went away (or stopped answering)
            s_mode = MODE_FAILED;
            snprintf(s_status, sizeof(s_status), "Connection lost");
            redraw();
        }
        if ((keysDown & (KEY_B | KEY_A)) || id == BTN_CANCEL) { if (keysDown & (KEY_B | KEY_A)) Sound::uiClick(); backToList(); }
        return NONE;
    }

    // list
    if ((keysDown & KEY_B) || id == BTN_CANCEL) { if (keysDown & KEY_B) Sound::uiClick(); Net::stop(); return BACK; }
    if (!s_wifiOk) return NONE;
    bool changed = false;
    if (s_frame % 30 == 0) {   // the scan results change slowly: twice per second is enough
        const int oldCount = s_count, oldSel = s_selected;
        refreshList();
        changed = s_count != oldCount || s_selected != oldSel || s_count > 0;   // players / names may have changed too
    }
    if ((keysDown & KEY_UP) && s_selected > 0) { s_selected--; changed = true; }
    if ((keysDown & KEY_DOWN) && s_selected < s_count - 1) { s_selected++; changed = true; }
    if (keysDown & KEY_TOUCH) {
        touchPosition t;
        touchRead(&t);
        const int slot = (t.py - TOP - 2) / SLOT_H;
        if (t.py >= TOP + 2 && t.py < BOTTOM && slot >= 0 && slot < s_count && t.px >= BOX_X0 && t.px <= BOX_X1 && slot != s_selected) {
            s_selected = slot;
            changed = true;
        }
    }
    if (changed) redraw();
    if ((keysDown & KEY_A) && joinable(s_selected)) { Sound::uiClick(); return startJoin(); }
    if (id == BTN_JOIN) return startJoin();
    return NONE;
}
