#include "WorldSelectMenu.h"
#include "WorldSave.h"
#include "BetaGui.h"
#include "ScreenImage.h"
#include "TextKeyboard.h"
#include "Sound.h"
#include <new>
#include <stdio.h>
#include <string.h>
#include <time.h>

namespace {

using namespace BetaGui;

// GuiSlot(mc, width, height, top 32, bottom height - 64, slotHeight 36); the slot box is width/2 -+ 110
const int TOP = 32, BOTTOM = H - 64, SLOT_H = 36, LIST_H = BOTTOM - TOP;
const int BOX_X0 = W / 2 - 110, BOX_X1 = W / 2 + 110, TEXT_X = W / 2 - 108 + 2;
const int BAR_X0 = W / 2 + 116, BAR_X1 = W / 2 + 122;   // Beta: width/2 + 124..130 (off a 256 screen)
const int MAX_WORLDS = 100;
const int NAME_MAX = 32;   // GuiRenameWorld: setMaxStringLength(32)

struct Entry {
    unsigned int lastPlayed;   // seconds, 0 = unknown (worlds saved before 1.1)
    unsigned char num;         // worldN
    char name[NAME_MAX + 1];   // name.dat, empty = none
};

Entry* s_list = nullptr;
int s_count = 0;
int s_selected = -1;     // GuiSelectWorld.selectedWorld
int s_scrollQ8 = 0;      // GuiSlot.amountScrolled, 24.8 fixed point (the scroll bar drag moves it by fractions)
int s_dragY = -1;        // GuiSlot.initialClickY: -1 not touching, -2 touch that does not scroll, else the last y
int s_dragMulQ8 = 256;   // GuiSlot.scrollMultiplier
int s_lastClickFrame = -1000;
int s_frame = 0;
bool s_listFocus = false;   // pad focus on the list (the buttons then have none)
int s_playNum = -1;

enum Mode { MODE_LIST, MODE_DELETE, MODE_RENAME };
Mode s_mode = MODE_LIST;

enum { BTN_PLAY, BTN_RENAME, BTN_DELETE, BTN_CREATE, BTN_CANCEL };
// GuiSelectWorld.initButtons scaled to 256: the 150 / 70 wide buttons become 124 / 59, same rows (height - 52, height - 28)
Button s_buttons[5] = {
    {BTN_PLAY,   2,          H - 52, 124, 20, "Play Selected World", false, 0},
    {BTN_RENAME, 2,          H - 28, 59,  20, "Rename",              false, 0},
    {BTN_DELETE, 68,         H - 28, 59,  20, "Delete",              false, 0},   // 1.1.1: 1 px right (centred under Play)
    {BTN_CREATE, W / 2 + 2,  H - 52, 124, 20, "Create New World",    true,  0},   // 1.1.1: 2 px left (both columns centred)
    {BTN_CANCEL, W / 2 + 2,  H - 28, 124, 20, "Cancel",              true,  0},
};
Screen s_screen = {s_buttons, 5, -1, BG_DIRT, nullptr, true};

// GuiYesNo: GuiSmallButtons (150 wide at width/2 - 155 and + 5, y height/6 + 96), 120 wide here
enum { YES, NO };
Button s_yesNoButtons[2] = {
    {YES, W / 2 - 124, H / 6 + 96, 120, 20, "Delete", true, 0},
    {NO,  W / 2 + 4,   H / 6 + 96, 120, 20, "Cancel", true, 0},
};
char s_deleteLine[80];

// GuiRenameWorld: Rename at height/4 + 108 and Cancel at + 132 would fall off a 192 screen: they go to the list's button rows
enum { REN_FIELD, REN_OK, REN_CANCEL };
char s_renameBuf[NAME_MAX + 1];
Button s_renameButtons[3] = {
    {REN_FIELD,  W / 2 - 100, 60,     200, 20, s_renameBuf, true, 1},
    {REN_OK,     W / 2 - 100, H - 52, 200, 20, "Rename",    true, 0},
    {REN_CANCEL, W / 2 - 100, H - 28, 200, 20, "Cancel",    true, 0},
};

void decorateYesNo(u16* fb) {
    drawCenteredString(fb, "Are you sure you want to delete this world?", W / 2, 70, 0xFFFFFF);
    drawCenteredString(fb, s_deleteLine, W / 2, 90, 0xFFFFFF);
}
Screen s_yesNo = {s_yesNoButtons, 2, -1, BG_DIRT, decorateYesNo, false};

void decorateRename(u16* fb) {
    drawCenteredString(fb, "Rename World", W / 2, H / 4 - 60 + 20, 0xFFFFFF);
    drawString(fb, "World Name", W / 2 - 100, 47, 0xA0A0A0);
}
Screen s_rename = {s_renameButtons, 3, -1, BG_DIRT, decorateRename, false};

int contentHeight() { return s_count * SLOT_H; }
int maxScroll() { const int m = contentHeight() - (LIST_H - 4); return m > 0 ? m : 0; }
int thumbHeight() {
    int t = LIST_H * LIST_H / (contentHeight() > 0 ? contentHeight() : 1);
    if (t < 32) t = 32;
    if (t > LIST_H - 8) t = LIST_H - 8;
    return t;
}
void clampScroll() {   // GuiSlot.bindAmountScrolled
    const int m = maxScroll() << 8;
    if (s_scrollQ8 > m) s_scrollQ8 = m;
    if (s_scrollQ8 < 0) s_scrollQ8 = 0;
}
void ensureVisible(int i) {   // pad: scroll so the selected slot box is inside the list
    const int scroll = s_scrollQ8 >> 8, y = 4 + i * SLOT_H;
    if (y - 4 < scroll) s_scrollQ8 = (y - 4) << 8;
    else if (y + SLOT_H > scroll + LIST_H) s_scrollQ8 = (y + SLOT_H - LIST_H) << 8;
    clampScroll();
}

void displayName(const Entry& e, char* out, int cap) {
    if (e.name[0]) snprintf(out, cap, "%s", e.name);
    else snprintf(out, cap, "World %d", (int)e.num);   // selectWorld.world + " " + n
}

// GuiWorldSlot.drawSlot: the name, then "folder (date)" in grey. new SimpleDateFormat() in en_US is "M/d/yy h:mm a".
// Beta adds ", X MB" after the date; adding up the size of every chunk file would take seconds on the SD card, so it is left out.
void drawSlot(u16* fb, const Entry& e, int x, int y) {
    char line[64];
    displayName(e, line, sizeof(line));
    drawString(fb, line, x + 2, y + 1, 0xFFFFFF);
    if (e.lastPlayed) {
        const time_t t = (time_t)e.lastPlayed;
        struct tm tmv;
        gmtime_r(&t, &tmv);   // the DS clock is local time
        const int h12 = tmv.tm_hour % 12 == 0 ? 12 : tmv.tm_hour % 12;
        snprintf(line, sizeof(line), "world%d (%d/%d/%02d %d:%02d %s)", (int)e.num, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_year % 100,
                 h12, tmv.tm_min, tmv.tm_hour < 12 ? "AM" : "PM");
    } else {
        snprintf(line, sizeof(line), "world%d", (int)e.num);
    }
    drawString(fb, line, x + 2, y + 12, 0x808080);
}

// GuiSelectWorld.drawScreen -> GuiSlot.drawScreen
void drawList(u16* fb) {
    const int scroll = s_scrollQ8 >> 8;
    fillDirt(fb, TOP, BOTTOM, 0x20, scroll);   // the list background scrolls with the list
    for (int i = 0; i < s_count; i++) {
        const int y = TOP + 4 - scroll + i * SLOT_H, h = SLOT_H - 4;
        if (y > BOTTOM || y + h < TOP) continue;
        if (i == s_selected) {
            fillRect(fb, BOX_X0, y - 2, BOX_X1, y + h + 2, 0x808080);
            fillRect(fb, BOX_X0 + 1, y - 1, BOX_X1 - 1, y + h + 1, 0x000000);
        }
        drawSlot(fb, s_list[i], TEXT_X - 2, y);
    }
    fillDirt(fb, 0, TOP, 0x40, 0);   // overlayBackground over what scrolled out of the list
    fillDirt(fb, BOTTOM, H, 0x40, 0);
    shade(fb, TOP, TOP + 4, 255, 0);
    shade(fb, BOTTOM - 4, BOTTOM, 0, 255);
    if (maxScroll() > 0) {
        const int th = thumbHeight();
        int ty = scroll * (LIST_H - th) / maxScroll() + TOP;
        if (ty < TOP) ty = TOP;
        fillRect(fb, BAR_X0, TOP, BAR_X1, BOTTOM, 0x000000);
        fillRect(fb, BAR_X0, ty, BAR_X1, ty + th, 0x808080);
        fillRect(fb, BAR_X0, ty, BAR_X1 - 1, ty + th - 1, 0xC0C0C0);
    }
    drawCenteredString(fb, "Select World", W / 2, 20, 0xFFFFFF);
    const bool any = s_selected >= 0;
    s_buttons[BTN_PLAY].enabled = s_buttons[BTN_RENAME].enabled = s_buttons[BTN_DELETE].enabled = any;
    drawButtons(fb, s_screen);
}

void redrawList() {
    drawList(ScreenImage::backBuffer());
    present();
}

void freeList() {
    delete[] s_list;
    s_list = nullptr;
    s_count = 0;
}

void loadList() {   // GuiSelectWorld.loadSaves: newest first (SaveFormatComparator), then by folder
    if (!s_list) s_list = new (std::nothrow) Entry[MAX_WORLDS];
    s_count = 0;
    if (!s_list) return;
    bool present[MAX_WORLDS + 1];
    WorldSave::listWorldSlots(present, MAX_WORLDS);   // 1.2: one directory read (was 100 opendir calls)
    for (int n = 1; n <= MAX_WORLDS; n++) {
        if (!present[n]) continue;
        Entry& e = s_list[s_count++];
        e.num = (unsigned char)n;
        e.lastPlayed = WorldSave::readLastPlayed(n);
        if (!WorldSave::readWorldName(n, e.name, sizeof(e.name))) e.name[0] = 0;
    }
    for (int i = 1; i < s_count; i++) {   // insertion sort, stable on the folder order
        const Entry t = s_list[i];
        int j = i - 1;
        while (j >= 0 && s_list[j].lastPlayed < t.lastPlayed) { s_list[j + 1] = s_list[j]; j--; }
        s_list[j + 1] = t;
    }
}

void openList() {   // GuiSelectWorld.initGui: nothing selected (with the pad, the first world)
    s_mode = MODE_LIST;
    loadList();
    s_selected = -1;
    s_scrollQ8 = 0;
    s_dragY = -1;
    s_lastClickFrame = s_frame - 1000;   // a touch right after opening is not a double click
    s_screen.sel = -1;
    s_listFocus = false;
    if (padMode()) {
        if (s_count > 0) { s_selected = 0; s_listFocus = true; }
        else s_screen.sel = BTN_CREATE;
    }
    redrawList();
}

WorldSelectMenu::Action leave(WorldSelectMenu::Action a) {
    freeList();
    s_selected = -1;
    return a;
}

bool renameTextOk() {
    for (const char* p = s_renameBuf; *p; p++) if (*p != ' ') return true;
    return false;
}

void editRenameField() {
    TextKeyboard::edit("World Name", s_renameBuf, NAME_MAX, false);
    s_renameButtons[REN_OK].enabled = renameTextOk();   // GuiRenameWorld.keyTyped
    BetaGui::show(s_rename);
}

WorldSelectMenu::Action updateRename(u32 keysDown) {
    if (keysDown & KEY_B) { Sound::uiClick(); openList(); return WorldSelectMenu::NONE; }
    int id = (keysDown & KEY_START) ? REN_OK : BetaGui::update(s_rename, keysDown);
    if (id == REN_FIELD) { editRenameField(); return WorldSelectMenu::NONE; }
    if (id == REN_OK && renameTextOk()) {   // GuiRenameWorld.actionPerformed: renameWorld(folder, text.trim())
        if (keysDown & KEY_START) Sound::uiClick();
        const char* s = s_renameBuf;
        while (*s == ' ') s++;
        char name[NAME_MAX + 1];
        snprintf(name, sizeof(name), "%s", s);
        for (int n = (int)strlen(name); n > 0 && name[n - 1] == ' '; n--) name[n - 1] = 0;
        WorldSave::writeWorldName(s_list[s_selected].num, name);
        openList();
    } else if (id == REN_CANCEL) {
        openList();
    }
    return WorldSelectMenu::NONE;
}

WorldSelectMenu::Action updateDelete(u32 keysDown) {
    if (keysDown & KEY_B) { Sound::uiClick(); openList(); return WorldSelectMenu::NONE; }
    const int id = BetaGui::update(s_yesNo, keysDown);
    if (id == YES) {   // GuiSelectWorld.deleteWorld
        char path[64];
        WorldSave::getWorldFolderPath(s_list[s_selected].num, path);
        WorldSave::deleteWorld(path);
        openList();
    } else if (id == NO) {
        openList();
    }
    return WorldSelectMenu::NONE;
}

WorldSelectMenu::Action pressed(int id) {
    if (id == BTN_PLAY && s_selected >= 0) { s_playNum = s_list[s_selected].num; return leave(WorldSelectMenu::PLAY); }
    if (id == BTN_CREATE) return leave(WorldSelectMenu::CREATE);
    if (id == BTN_CANCEL) return leave(WorldSelectMenu::BACK);
    if (id == BTN_RENAME && s_selected >= 0) {   // GuiRenameWorld.initGui: the field starts with the current name
        s_mode = MODE_RENAME;
        snprintf(s_renameBuf, sizeof(s_renameBuf), "%s", s_list[s_selected].name);
        if (!s_renameBuf[0]) displayName(s_list[s_selected], s_renameBuf, sizeof(s_renameBuf));
        s_renameButtons[REN_OK].enabled = renameTextOk();
        BetaGui::open(s_rename);
    } else if (id == BTN_DELETE && s_selected >= 0) {
        s_mode = MODE_DELETE;
        char name[NAME_MAX + 1];
        displayName(s_list[s_selected], name, sizeof(name));
        snprintf(s_deleteLine, sizeof(s_deleteLine), "'%s' will be lost forever! (A long time!)", name);
        BetaGui::open(s_yesNo);
    }
    return WorldSelectMenu::NONE;
}

// GuiSlot.drawScreen's mouse handling, with the stylus
WorldSelectMenu::Action touchList(u32 keysDown, u32 keysHeld) {
    if (!(keysHeld & KEY_TOUCH)) { s_dragY = -1; return WorldSelectMenu::NONE; }
    touchPosition t;
    touchRead(&t);
    if (keysDown & KEY_TOUCH) {
        if (t.py < TOP || t.py > BOTTOM) { s_dragY = -2; return WorldSelectMenu::NONE; }
        bool changed = false;
        if (padMode() || s_screen.sel >= 0 || s_listFocus) { setPadMode(false); s_screen.sel = -1; s_listFocus = false; changed = true; }
        const int rel = t.py - TOP + (s_scrollQ8 >> 8) - 4, slot = rel / SLOT_H;
        if (t.px >= BOX_X0 && t.px <= BOX_X1 && rel >= 0 && slot < s_count) {   // GuiWorldSlot.elementClicked
            const bool dbl = slot == s_selected && s_frame - s_lastClickFrame < 15;   // 250 ms
            s_selected = slot;
            s_lastClickFrame = s_frame;
            changed = true;
            if (dbl) { Sound::uiClick(); s_playNum = s_list[slot].num; return leave(WorldSelectMenu::PLAY); }
        }
        if (t.px >= BAR_X0 && t.px <= BAR_X1) {   // dragging the bar moves the list by the bar's ratio, the other way
            int span = LIST_H - thumbHeight();
            if (span < 1) span = 1;
            const int diff = maxScroll() > 0 ? maxScroll() : 1;
            s_dragMulQ8 = -(diff << 8) / span;
        } else {
            s_dragMulQ8 = 256;
        }
        s_dragY = t.py;
        if (changed) redrawList();
        return WorldSelectMenu::NONE;
    }
    if (s_dragY >= 0 && t.py != s_dragY) {
        const int before = s_scrollQ8 >> 8;
        s_scrollQ8 -= (t.py - s_dragY) * s_dragMulQ8;
        s_dragY = t.py;
        clampScroll();
        if ((s_scrollQ8 >> 8) != before) redrawList();
    }
    return WorldSelectMenu::NONE;
}

WorldSelectMenu::Action updateList(u32 keysDown, u32 keysHeld) {
    s_frame++;
    if (keysDown & KEY_B) { Sound::uiClick(); return leave(WorldSelectMenu::BACK); }
    if (keysHeld & KEY_TOUCH) {
        if ((keysDown & KEY_TOUCH)) {
            touchPosition t;
            touchRead(&t);
            if (t.py < TOP || t.py > BOTTOM) {   // the buttons
                s_listFocus = false;
                const int id = BetaGui::update(s_screen, keysDown, redrawList);
                s_dragY = -2;
                return id >= 0 ? pressed(id) : WorldSelectMenu::NONE;
            }
        }
        return touchList(keysDown, keysHeld);
    }
    s_dragY = -1;
    if (s_listFocus) {
        if (keysDown & KEY_A) {   // like a double click on the selected world
            if (s_selected < 0) return WorldSelectMenu::NONE;
            Sound::uiClick();
            s_playNum = s_list[s_selected].num;
            return leave(WorldSelectMenu::PLAY);
        }
        if (keysDown & KEY_UP) {
            if (s_selected > 0) { s_selected--; ensureVisible(s_selected); redrawList(); }
        } else if (keysDown & KEY_DOWN) {
            if (s_selected < s_count - 1) { s_selected++; ensureVisible(s_selected); }
            else { s_listFocus = false; s_screen.sel = BTN_PLAY; }   // below the last world: the buttons
            redrawList();
        }
        return WorldSelectMenu::NONE;
    }
    const int id = BetaGui::update(s_screen, keysDown, redrawList);
    if (id == EDGE_UP && s_count > 0) {   // above the top buttons: the list
        s_listFocus = true;
        s_screen.sel = -1;
        if (s_selected < 0) s_selected = 0;
        ensureVisible(s_selected);
        redrawList();
        return WorldSelectMenu::NONE;
    }
    return id >= 0 ? pressed(id) : WorldSelectMenu::NONE;
}

}  // namespace

void WorldSelectMenu::init(bool host) {
    s_buttons[BTN_PLAY].label = host ? "Host Selected World" : "Play Selected World";
    openList();
}

WorldSelectMenu::Action WorldSelectMenu::update(u32 keysDown, u32 keysHeld) {
    if (s_mode == MODE_DELETE) return updateDelete(keysDown);
    if (s_mode == MODE_RENAME) return updateRename(keysDown);
    return updateList(keysDown, keysHeld);
}

int WorldSelectMenu::playWorldNum() { return s_playNum; }
