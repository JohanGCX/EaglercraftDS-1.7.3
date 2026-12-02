#include "TexturePackMenu.h"
#include "TexturePack.h"
#include "Skins.h"
#include "BetaGui.h"
#include "ScreenImage.h"
#include "Sound.h"
#include "char.h"
#include <new>
#include <stdio.h>
#include <string.h>

namespace {

using namespace BetaGui;

const int MAX_ENTRIES = 24;
const int ICON_PX = 32 * 32;

// A scrolling list (GuiSlot): rows from y top + pad - scroll, slotH apart; the box x0..x1, the scroll bar barX0..barX1
struct Geom { short top, bottom, slotH, pad, x0, x1, barX0, barX1; };
// GuiTexturePackSlot = GuiSlot(top 32, bottom height - 55 + 4, slot height 36); the bar at width/2 + 116 (Beta: + 124, off a 256 screen)
const Geom PACK_G = {32, H - 51, 36, 4, W / 2 - 110, W / 2 + 110, W / 2 + 116, W / 2 + 122};
// Skins: a 64 x 128 figure (front view x 4) and a black box of 12-pixel rows, the pair centred (20 + 64 + 16 + 136 + 20)
const int FIG_X = 20, FIG_Y = 28, FIG_SCALE = 4;
const Geom SKIN_G = {28, 156, 12, 2, 100, 236, 230, 236};

TexturePack::Entry* s_list = nullptr;   // row 0 = Default, row r = s_list[r - 1]
u16* s_icons = nullptr;                 // packs: one 32 x 32 thumbnail per row
int s_count = 0;
bool s_skins = false;
int s_scrollQ8 = 0, s_dragY = -1, s_dragMulQ8 = 256;
int s_cursor = -1;          // pad cursor row (white frame)
bool s_listFocus = false;
bool s_loading = false;
char s_err[64] = "";

Button s_done[1] = {{0, W / 2 - 100, H - 48, 200, 20, "Done", true, 0}};
Screen s_screen = {s_done, 1, -1, BG_DIRT, nullptr, true};

const Geom& g() { return s_skins ? SKIN_G : PACK_G; }
int rows() { return s_count + 1; }
int listH() { return g().bottom - g().top; }
int maxScroll() {   // GuiSlot: contentHeight - (bottom - top - 4)
    const int m = s_skins ? rows() * g().slotH + 2 * g().pad - listH() : rows() * g().slotH - (listH() - 4);
    return m > 0 ? m : 0;
}
int thumbHeight() {
    const int content = maxScroll() + listH();
    int t = listH() * listH() / (content > 0 ? content : 1);
    const int lo = s_skins ? 16 : 32;
    if (t < lo) t = lo;
    if (t > listH() - 8) t = listH() - 8;
    return t;
}
void clampScroll() {
    if (s_scrollQ8 > maxScroll() << 8) s_scrollQ8 = maxScroll() << 8;
    if (s_scrollQ8 < 0) s_scrollQ8 = 0;
}
int rowY(int r) { return g().top + g().pad - (s_scrollQ8 >> 8) + r * g().slotH; }
void ensureVisible(int r) {
    const int y = g().pad + r * g().slotH, scroll = s_scrollQ8 >> 8;
    if (y - g().pad < scroll) s_scrollQ8 = (y - g().pad) << 8;
    else if (y + g().slotH > scroll + listH()) s_scrollQ8 = (y + g().slotH - listH()) << 8;
    clampScroll();
}

const char* activeName() { return s_skins ? Skins::activeName() : TexturePack::activeName(); }
bool isActive(int r) { return r == 0 ? activeName()[0] == 0 : strcmp(activeName(), s_list[r - 1].name) == 0; }
int activeRow() { for (int r = 0; r < rows(); r++) if (isActive(r)) return r; return 0; }

// The longest start of s that fits in maxW pixels
void fit(const char* s, char* out, int cap, int maxW) {
    int n = 0;
    out[0] = 0;
    for (; s[n] && n < cap - 1; n++) {
        out[n] = s[n];
        out[n + 1] = 0;
        if (stringWidth(out) > maxW) { out[n] = 0; break; }
    }
}

void frame(u16* fb, int x0, int y0, int x1, int y1, u32 rgb) {   // GuiSlot's selection box: a 1-pixel outline over black
    fillRect(fb, x0, y0, x1, y1, rgb);
    fillRect(fb, x0 + 1, y0 + 1, x1 - 1, y1 - 1, 0x000000);
}

// GuiTexturePackSlot.drawSlot: the 32 x 32 thumbnail, the file name, and the two lines of pack.txt in grey
void drawPackRow(u16* fb, int r, int y) {
    const int x = W / 2 - 92 - 16;
    const u16* icon = s_icons + r * ICON_PX;
    for (int j = 0; j < 32; j++) {
        if (y + j < 0 || y + j >= H) continue;
        u16* row = fb + (y + j) * 256 + x;
        for (int i = 0; i < 32; i++) if (icon[j * 32 + i] & 0x8000) row[i] = icon[j * 32 + i];
    }
    const int tx = x + 32 + 2, maxW = g().x1 - tx - 2;
    char line[48];
    fit(r == 0 ? "Default" : s_list[r - 1].name, line, sizeof(line), maxW);
    drawString(fb, line, tx, y + 1, 0xFFFFFF);
    fit(r == 0 ? "The default look of Minecraft" : s_list[r - 1].title, line, sizeof(line), maxW);   // TexturePackDefault
    drawString(fb, line, tx, y + 12, 0x808080);
    if (r > 0) { fit(s_list[r - 1].desc, line, sizeof(line), maxW); drawString(fb, line, tx, y + 22, 0x808080); }
}

void drawSkinRow(u16* fb, int r, int y, int right) {
    char line[48];
    fit(r == 0 ? "Default" : s_list[r - 1].title, line, sizeof(line), right - g().x0 - 6);
    drawString(fb, line, g().x0 + 3, y + 2, 0xFFFFFF);
}

// The skin in use (charBitmap / charPal, 64 wide), front view: head, body, arms and legs of the classic layout; the left arm and leg mirror
// the right ones as ModelBiped does. No hat layer (the model in the game draws none either).
void drawFigure(u16* fb) {
    struct Part { short u, v, w, h, sx, sy; bool mirror; };
    static const Part PARTS[] = {
        {8, 8, 8, 8, 4, 0, false},      // head front
        {20, 20, 8, 12, 4, 8, false},   // body front
        {44, 20, 4, 12, 0, 8, false},   // right arm (the viewer's left)
        {44, 20, 4, 12, 12, 8, true},   // left arm
        {4, 20, 4, 12, 4, 20, false},   // right leg
        {4, 20, 4, 12, 8, 20, true},    // left leg
    };
    const u8* bmp = (const u8*)(const void*)charBitmap;
    const u16* pal = (const u16*)(const void*)charPal;
    const bool custom = Skins::activeName()[0] != 0;   // a converted skin keeps index 0 for transparent texels
    for (const Part& p : PARTS) {
        for (int j = 0; j < p.h; j++)
            for (int i = 0; i < p.w; i++) {
                const int u = p.u + (p.mirror ? p.w - 1 - i : i);
                const u8 idx = bmp[(p.v + j) * 64 + u];
                if (custom && idx == 0) continue;
                const u16 c = (u16)(pal[idx] | 0x8000);
                const int px = FIG_X + (p.sx + i) * FIG_SCALE, py = FIG_Y + (p.sy + j) * FIG_SCALE;
                for (int yy = 0; yy < FIG_SCALE; yy++) for (int xx = 0; xx < FIG_SCALE; xx++) fb[(py + yy) * 256 + px + xx] = c;
            }
    }
}

void redraw() {
    u16* fb = ScreenImage::backBuffer();
    const Geom& G = g();
    const int scroll = s_scrollQ8 >> 8;
    const bool bar = maxScroll() > 0;
    if (s_skins) {
        fillBackground(fb, BG_DIRT);
        fillRect(fb, G.x0 - 1, G.top - 1, G.x1 + 1, G.bottom + 1, 0xA0A0A0);   // the box, like GuiTextField
        fillRect(fb, G.x0, G.top, G.x1, G.bottom, 0x000000);
    } else {
        fillDirt(fb, G.top, G.bottom, 0x20, scroll);
    }
    const int right = bar ? G.barX0 - 1 : G.x1;
    for (int r = 0; r < rows(); r++) {
        const int y = rowY(r), h = G.slotH - (s_skins ? 0 : 4);
        if (y > G.bottom || y + h < G.top) continue;
        const bool cur = s_listFocus && r == s_cursor;
        if (s_skins) {
            if (isActive(r) || cur) frame(fb, G.x0 + 1, y, right - 1, y + h, cur ? 0xFFFFFF : 0x808080);
            drawSkinRow(fb, r, y, right);
        } else {
            if (isActive(r) || cur) frame(fb, G.x0, y - 2, G.x1, y + h + 2, cur ? 0xFFFFFF : 0x808080);
            drawPackRow(fb, r, y);
        }
    }
    if (s_skins) {   // what scrolled out of the box goes under the dirt again, then the box's top and bottom edges
        fillDirt(fb, 0, G.top - 1, 0x40, 0);
        fillDirt(fb, G.bottom + 1, H, 0x40, 0);
        fillRect(fb, G.x0 - 1, G.top - 1, G.x1 + 1, G.top, 0xA0A0A0);
        fillRect(fb, G.x0 - 1, G.bottom, G.x1 + 1, G.bottom + 1, 0xA0A0A0);
        if (s_count == 0) {
            drawString(fb, "Put skins (.png) in", G.x0 + 3, G.top + 2 + 2 * G.slotH, 0x808080);
            drawString(fb, "/mcdsefiles/skins/", G.x0 + 3, G.top + 2 + 3 * G.slotH, 0x808080);
        }
        drawFigure(fb);
    } else {   // GuiSlot.overlayBackground and the 4-pixel shadows
        fillDirt(fb, 0, G.top, 0x40, 0);
        fillDirt(fb, G.bottom, H, 0x40, 0);
        shade(fb, G.top, G.top + 4, 255, 0);
        shade(fb, G.bottom - 4, G.bottom, 0, 255);
        drawCenteredString(fb, "/mcdsefiles/texturepacks/", W / 2, H - 20, 0x808080);   // texturePack.folderInfo, without the folder button
    }
    if (bar) {
        const int th = thumbHeight();
        int ty = scroll * (listH() - th) / maxScroll() + G.top;
        if (ty < G.top) ty = G.top;
        fillRect(fb, G.barX0, G.top, G.barX1, G.bottom, 0x000000);
        fillRect(fb, G.barX0, ty, G.barX1, ty + th, 0x808080);
        fillRect(fb, G.barX0, ty, G.barX1 - 1, ty + th - 1, 0xC0C0C0);
    }
    const int titleY = s_skins ? 14 : 16;
    if (s_loading) drawCenteredString(fb, "Loading...", W / 2, titleY, 0xFFFFFF);
    else if (s_err[0]) drawCenteredString(fb, s_err, W / 2, titleY, 0xFF5555);
    else drawCenteredString(fb, s_skins ? "Select Skin" : "Select Texture Pack", W / 2, titleY, 0xFFFFFF);   // texturePack.title
    drawButtons(fb, s_screen);
    present();
}

bool readIcon(const char* path, u16* out) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    const bool ok = fread(out, 2, ICON_PX, f) == (size_t)ICON_PX;
    fclose(f);
    return ok;
}

void loadIcons() {
    s_icons = new (std::nothrow) u16[(MAX_ENTRIES + 1) * ICON_PX];
    if (!s_icons) return;
    for (int r = 0; r < rows(); r++) {
        u16* icon = s_icons + r * ICON_PX;
        bool ok = r == 0 ? readIcon("nitro:/gui/pack_default.bin", icon) : TexturePack::loadIcon(s_list[r - 1].name, icon);
        if (!ok) ok = readIcon("nitro:/gui/pack_unknown.bin", icon);
        if (!ok) for (int i = 0; i < ICON_PX; i++) icon[i] = 0x8000 | (12 << 10) | (12 << 5) | 12;
    }
}

void closeMenu() {
    delete[] s_list;
    delete[] s_icons;
    s_list = nullptr;
    s_icons = nullptr;
    s_count = 0;
}

void use(int r) {   // GuiTexturePackSlot.elementClicked: the pack (or skin) changes at once
    if (r < 0 || r >= rows() || isActive(r)) return;
    s_err[0] = 0;
    s_loading = true;
    redraw();   // the first time a pack or skin is converted for the DS, which takes a few seconds
    s_loading = false;
    const char* name = r == 0 ? "" : s_list[r - 1].name;
    if (!(s_skins ? Skins::apply(name) : TexturePack::apply(name)))
        snprintf(s_err, sizeof(s_err), "Could not load it: %s", s_skins ? Skins::lastError() : TexturePack::lastError());
    redraw();
}

bool touchList(u32 keysDown, u32 keysHeld) {   // true = the touch belongs to the list
    const Geom& G = g();
    touchPosition t;
    touchRead(&t);
    if (keysDown & KEY_TOUCH) {
        if (t.py < G.top || t.py > G.bottom || t.px < G.x0 || t.px > G.barX1) return false;
        setPadMode(false);
        s_listFocus = false;
        s_cursor = -1;
        s_screen.sel = -1;
        const bool onBar = maxScroll() > 0 && t.px >= G.barX0;
        const int rel = t.py - G.top + (s_scrollQ8 >> 8) - G.pad, r = rel / G.slotH;
        if (!onBar && rel >= 0 && r < rows()) use(r);
        if (onBar) {   // dragging the bar moves the list by the bar's ratio (GuiSlot.scrollMultiplier)
            int span = listH() - thumbHeight();
            if (span < 1) span = 1;
            s_dragMulQ8 = -(maxScroll() << 8) / span;
        } else {
            s_dragMulQ8 = 256;
        }
        s_dragY = t.py;
        redraw();
        return true;
    }
    (void)keysHeld;
    if (s_dragY >= 0 && t.py != s_dragY) {
        const int before = s_scrollQ8 >> 8;
        s_scrollQ8 -= (t.py - s_dragY) * s_dragMulQ8;
        s_dragY = t.py;
        clampScroll();
        if ((s_scrollQ8 >> 8) != before) redraw();
    }
    return true;
}

}  // namespace

void TexturePackMenu::open(bool skins) {
    s_skins = skins;
    s_list = new (std::nothrow) TexturePack::Entry[MAX_ENTRIES];
    s_count = !s_list ? 0 : skins ? Skins::scan(s_list, MAX_ENTRIES) : TexturePack::scan(s_list, MAX_ENTRIES);
    if (!skins) loadIcons();
    s_done[0].y = skins ? H - 28 : H - 48;   // GuiTexturePacks: Done at height - 48 (the folder button is not ported); Skins: under the box
    s_scrollQ8 = 0;
    s_dragY = -1;
    s_err[0] = 0;
    s_screen.sel = -1;
    s_listFocus = false;
    s_cursor = activeRow();
    ensureVisible(s_cursor);
    if (padMode()) s_listFocus = true;
    redraw();
}

bool TexturePackMenu::update(u32 keysDown, u32 keysHeld) {
    if (!s_skins && !s_icons) { closeMenu(); return true; }   // no RAM for the thumbnails
    if (keysDown & KEY_B) { Sound::uiClick(); closeMenu(); return true; }
    if (keysHeld & KEY_TOUCH) {
        if (s_dragY != -2 && touchList(keysDown, keysHeld)) return false;
        if (keysDown & KEY_TOUCH) {   // the Done button
            s_dragY = -2;
            s_listFocus = false;
            if (BetaGui::update(s_screen, keysDown, redraw) == 0) { closeMenu(); return true; }
        }
        return false;
    }
    s_dragY = -1;
    if (s_listFocus) {
        if (keysDown & KEY_A) { Sound::uiClick(); use(s_cursor); return false; }
        if (keysDown & KEY_UP) {
            if (s_cursor > 0) { s_cursor--; ensureVisible(s_cursor); redraw(); }
        } else if (keysDown & KEY_DOWN) {
            if (s_cursor < rows() - 1) { s_cursor++; ensureVisible(s_cursor); }
            else { s_listFocus = false; s_screen.sel = 0; }   // below the last row: Done
            redraw();
        }
        return false;
    }
    const int id = BetaGui::update(s_screen, keysDown, redraw);
    if (id == EDGE_UP) {
        s_listFocus = true;
        s_screen.sel = -1;
        if (s_cursor < 0) s_cursor = activeRow();
        ensureVisible(s_cursor);
        redraw();
    } else if (id == 0) {
        closeMenu();
        return true;
    }
    return false;
}
