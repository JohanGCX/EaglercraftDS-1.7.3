#include "BetaGui.h"
#include "BetaGuiData.h"
#include "ScreenImage.h"
#include "Sound.h"
#include <string.h>

namespace {

u8 s_charWidth[256];
bool s_padMode = false;   // the last menu input was the D-pad / A (then a screen opens with its first button selected), false after a touch
u16 s_dirtDark[16 * 16];   // x 0x404040
u16 s_dirtDarker[16 * 16]; // x 0x202020 (GuiSlot list)
bool s_ready = false;

inline bool fontBit(int x, int y) { const int i = y * 128 + x; return (BETAGUI_FONT_BITS[i >> 3] >> (i & 7)) & 1; }

inline u16 rgb15(u32 rgb) { return (u16)(0x8000 | ((rgb >> 19) & 31) | (((rgb >> 11) & 31) << 5) | (((rgb >> 3) & 31) << 10)); }

void init() {
    if (s_ready) return;
    // FontRenderer.readFontTexture: the width is the last non-empty column + 2 (the space is 4: renderCharAtPos)
    for (int c = 0; c < 256; c++) {
        const int cx = (c % 16) * 8, cy = (c / 16) * 8;
        int col = 7;
        for (; col >= 0; col--) {
            bool empty = true;
            for (int r = 0; r < 8 && empty; r++) if (fontBit(cx + col, cy + r)) empty = false;
            if (!empty) break;
        }
        if (c == 32) col = 2;
        s_charWidth[c] = (u8)(col + 2);
    }
    // GuiScreen.drawBackground: the dirt tinted with 0x404040 (each channel * 64 / 255)
    for (int i = 0; i < 256; i++) {
        const u16 c = BETAGUI_DIRT[i];
        const int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
        s_dirtDark[i] = (u16)(0x8000 | ((r * 64 + 127) / 255) | (((g * 64 + 127) / 255) << 5) | (((b * 64 + 127) / 255) << 10));
        s_dirtDarker[i] = (u16)(0x8000 | ((r * 32 + 127) / 255) | (((g * 32 + 127) / 255) << 5) | (((b * 32 + 127) / 255) << 10));
    }
    s_ready = true;
}

inline void plot(u16* fb, int x, int y, u16 c) { if ((unsigned)x < (unsigned)BetaGui::W && (unsigned)y < (unsigned)BetaGui::H) fb[y * 256 + x] = c; }

void renderString(u16* fb, const char* s, int x, int y, u32 rgb, int scale) {
    const u16 c = rgb15(rgb);
    for (; *s; s++) {
        const unsigned ch = (unsigned char)*s;
        if (ch == ' ') { x += 4 * scale; continue; }
        if (ch < 32 || ch > 126) continue;   // font.txt: ASCII 32..126 are glyphs 32..126
        const int w = s_charWidth[ch], gx = (ch % 16) * 8, gy = (ch / 16) * 8;
        for (int r = 0; r < 8; r++)
            for (int col = 0; col < w && col < 8; col++)
                if (fontBit(gx + col, gy + r))
                    for (int sy = 0; sy < scale; sy++)
                        for (int sx = 0; sx < scale; sx++) plot(fb, x + col * scale + sx, y + r * scale + sy, c);
        x += w * scale;
    }
}

// GuiGameOver.drawScreen: drawGradientRect(0, 0, w, h, 0x60500000, 0xA0803030), blended over the dirt
void gameOverGradient(u16* fb) {
    for (int y = 0; y < BetaGui::H; y++) {
        const int t = y * 256 / (BetaGui::H - 1);   // 0..256
        const int a = 0x60 + ((0xA0 - 0x60) * t >> 8);
        const int cr = 0x50 + ((0x80 - 0x50) * t >> 8), cg = (0x30 * t) >> 8, cb = (0x30 * t) >> 8;
        u16* row = fb + y * 256;
        for (int x = 0; x < BetaGui::W; x++) {
            const u16 p = row[x];
            const int r = (p & 31) << 3, g = ((p >> 5) & 31) << 3, b = ((p >> 10) & 31) << 3;
            const int nr = (r * (255 - a) + cr * a) / 255, ng = (g * (255 - a) + cg * a) / 255, nb = (b * (255 - a) + cb * a) / 255;
            row[x] = (u16)(0x8000 | (nr >> 3) | ((ng >> 3) << 5) | ((nb >> 3) << 10));
        }
    }
}

}  // namespace

void BetaGui::fillDirt(u16* fb, int y0, int y1, int tint, int vScroll) {
    init();
    if (y0 < 0) y0 = 0;
    if (y1 > H) y1 = H;
    const u16* t = tint <= 0x20 ? s_dirtDarker : s_dirtDark;
    for (int y = y0; y < y1; y++) {
        const u16* tex = t + (((y + vScroll) >> 1) & 15) * 16;
        u16* row = fb + y * 256;
        for (int x = 0; x < W; x++) row[x] = tex[(x >> 1) & 15];
    }
}

void BetaGui::fillRect(u16* fb, int x0, int y0, int x1, int y1, u32 rgb) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W) x1 = W;
    if (y1 > H) y1 = H;
    const u16 c = rgb15(rgb);
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) fb[y * 256 + x] = c;
}

void BetaGui::shade(u16* fb, int y0, int y1, int a0, int a1) {
    const int n = y1 - y0;
    for (int y = y0; y < y1; y++) {
        if (y < 0 || y >= H) continue;
        const int a = a0 + (a1 - a0) * (2 * (y - y0) + 1) / (2 * n);   // the vertex gradient sampled at the row centre: 0..255 black
        u8 lut[32];
        for (int c = 0; c < 32; c++) lut[c] = (u8)((c * (255 - a) + 127) / 255);
        u16* row = fb + y * 256;
        for (int x = 0; x < W; x++) {
            const u16 p = row[x];
            row[x] = (u16)(0x8000 | lut[p & 31] | (lut[(p >> 5) & 31] << 5) | (lut[(p >> 10) & 31] << 10));
        }
    }
}

void BetaGui::drawTextField(u16* fb, const Button& b, bool focused) {
    fillRect(fb, b.x - 1, b.y - 1, b.x + b.w + 1, b.y + b.h + 1, 0xA0A0A0);
    fillRect(fb, b.x, b.y, b.x + b.w, b.y + b.h, 0x000000);
    char buf[48];
    int n = 0;
    for (const char* t = b.label ? b.label : ""; *t && n < 44; t++) buf[n++] = *t;
    if (focused && b.enabled) buf[n++] = '_';
    buf[n] = 0;
    drawString(fb, buf, b.x + 4, b.y + (b.h - 8) / 2, b.enabled ? 0xE0E0E0 : 0x707070);
}

void BetaGui::drawButtons(u16* fb, const Screen& s) {
    for (int i = 0; i < s.count; i++) {
        if (s.buttons[i].kind == 1) drawTextField(fb, s.buttons[i], i == s.sel);
        else if (s.buttons[i].kind == 2) drawSlider(fb, s.buttons[i], i == s.sel);
        else drawButton(fb, s.buttons[i], i == s.sel);
    }
}

void BetaGui::present() { ScreenImage::presentSub16(); }
bool BetaGui::padMode() { return s_padMode; }
void BetaGui::setPadMode(bool on) { s_padMode = on; }

void BetaGui::fillBackground(u16* fb, Background bg) {
    init();
    for (int y = 0; y < H; y++) {
        const u16* tex = s_dirtDark + ((y >> 1) & 15) * 16;
        u16* row = fb + y * 256;
        for (int x = 0; x < W; x++) row[x] = tex[(x >> 1) & 15];
    }
    if (bg == BG_GAME_OVER) gameOverGradient(fb);
}

void BetaGui::drawButton(u16* fb, const Button& b, bool hovered) {
    init();
    const int state = !b.enabled ? 0 : (hovered ? 2 : 1);   // GuiButton.getHoverState
    const int half = b.w / 2, h = b.h < 20 ? b.h : 20;
    for (int r = 0; r < h; r++) {
        const int tr = r < h / 2 ? r : 20 - (h - r);   // 1.1: a button lower than 20 takes the texture's top and bottom rows (its edges stay)
        const u8* src = BETAGUI_BUTTON_IDX + (state * 20 + tr) * 200;
        for (int c = 0; c < half; c++) {
            plot(fb, b.x + c, b.y + r, BETAGUI_BUTTON_PAL[src[c]]);                       // left half: texture x 0 .. w/2
            plot(fb, b.x + half + c, b.y + r, BETAGUI_BUTTON_PAL[src[200 - half + c]]);   // right half: texture x 200 - w/2 .. 200
        }
    }
    const u32 col = !b.enabled ? 0xA0A0A0 : (hovered ? 0xFFFFA0 : 0xE0E0E0);
    drawCenteredString(fb, b.label, b.x + b.w / 2, b.y + (h - 8) / 2, col);
}

void BetaGui::drawSlider(u16* fb, const Button& b, bool hovered) {
    init();
    Button back = b;   // GuiSlider.getHoverState is 0: the dark (disabled) button texture
    back.enabled = false;
    back.label = "";
    drawButton(fb, back, false);
    const int steps = b.steps > 1 ? b.steps : 2;
    const int kx = b.x + b.value * (b.w - 8) / (steps - 1);
    for (int r = 0; r < 20 && r < b.h; r++) {   // mouseDragged: texture (0, 66) and (196, 66), 4 x 20 each: the ends of a normal button
        const u8* src = BETAGUI_BUTTON_IDX + (20 + r) * 200;
        for (int c = 0; c < 4; c++) {
            plot(fb, kx + c, b.y + r, BETAGUI_BUTTON_PAL[src[c]]);
            plot(fb, kx + 4 + c, b.y + r, BETAGUI_BUTTON_PAL[src[196 + c]]);
        }
    }
    drawCenteredString(fb, b.label, b.x + b.w / 2, b.y + (b.h - 8) / 2, !b.enabled ? 0xA0A0A0 : (hovered ? 0xFFFFA0 : 0xE0E0E0));
}

int BetaGui::sliderValueAt(const Button& b, int touchX) {
    const int steps = b.steps > 1 ? b.steps : 2;
    int num = (touchX - (b.x + 4)) * (steps - 1), den = b.w - 8;
    if (num < 0) num = 0;
    int v = (num + den / 2) / den;
    if (v > steps - 1) v = steps - 1;
    return v;
}

int BetaGui::stringWidth(const char* s) {
    init();
    int w = 0;
    for (; *s; s++) {
        const unsigned ch = (unsigned char)*s;
        if (ch >= 32 && ch <= 126) w += s_charWidth[ch];
    }
    return w;
}

void BetaGui::drawTooltip(u16* fb, const char* s, int cx, int y) {
    if (!s || !s[0]) return;
    const int w = stringWidth(s);
    const int x = cx - w / 2;
    int x0 = x - 3, x1 = x + w + 3, y0 = y - 3, y1 = y + 11;
    if (x0 < 0) x0 = 0;
    if (x1 > W) x1 = W;
    if (y0 < 0) y0 = 0;
    if (y1 > H) y1 = H;
    for (int py = y0; py < y1; py++) {   // black at alpha 0xC0 over the picture: each channel keeps a quarter
        u16* row = fb + py * 256;
        for (int px = x0; px < x1; px++) {
            const u16 c = row[px];
            row[px] = (u16)(0x8000 | ((((c >> 10) & 31) >> 2) << 10) | ((((c >> 5) & 31) >> 2) << 5) | ((c & 31) >> 2));
        }
    }
    drawString(fb, s, x, y, 0xFFFFFF);
}

void BetaGui::drawStringNoShadow(u16* fb, const char* s, int x, int y, u32 rgb, int scale) {
    init();
    renderString(fb, s, x, y, rgb, scale);
}

void BetaGui::drawString(u16* fb, const char* s, int x, int y, u32 rgb, int scale) {
    init();
    renderString(fb, s, x + scale, y + scale, (rgb & 0xFCFCFC) >> 2, scale);   // FontRenderer.drawStringWithShadow: a quarter as bright, 1 unit down-right
    renderString(fb, s, x, y, rgb, scale);
}

void BetaGui::drawItemCount(u16* fb, int slotX, int slotY, int size, int count) {
    if (count <= 1) return;
    char b[4];
    int n = 0;
    if (count >= 100) b[n++] = (char)('0' + count / 100 % 10);
    if (count >= 10) b[n++] = (char)('0' + count / 10 % 10);
    b[n++] = (char)('0' + count % 10);
    b[n] = 0;
    // the original: x + 19 - 2 - width, y + 6 + 3 on a 16-pixel slot (the last column and the shadow touch its edge)
    drawString(fb, b, slotX + size + 1 - stringWidth(b), slotY + size - 8, 0xFFFFFF);
}

void BetaGui::drawCenteredString(u16* fb, const char* s, int cx, int y, u32 rgb, int scale) {
    drawString(fb, s, cx - stringWidth(s) * scale / 2, y, rgb, scale);
}

void BetaGui::open(Screen& s) {
    s.sel = -1;
    if (s_padMode)
        for (int i = 0; i < s.count; i++) if (s.buttons[i].enabled) { s.sel = i; break; }
    show(s);
}

void BetaGui::show(Screen& s) {
    u16* fb = ScreenImage::backBuffer();
    fillBackground(fb, s.background);
    if (s.decorate) s.decorate(fb);
    drawButtons(fb, s);
    ScreenImage::presentSub16();
}

int BetaGui::update(Screen& s, u32 keysDown, void (*redraw)()) {
    if (keysDown & KEY_TOUCH) {
        if (s_padMode || s.sel >= 0) {   // back to the stylus: no button looks hovered (there is no cursor)
            s_padMode = false;
            if (s.sel >= 0) { s.sel = -1; if (redraw) redraw(); else show(s); }
        }
        touchPosition t;
        touchRead(&t);
        for (int i = 0; i < s.count; i++) {
            const Button& b = s.buttons[i];
            if (b.enabled && t.px >= b.x && t.py >= b.y && t.px < b.x + b.w && t.py < b.y + b.h) {   // GuiButton.mousePressed
                Sound::uiClick();
                return b.id;
            }
        }
        return -1;
    }
    if ((keysDown & KEY_A) && s.sel >= 0 && s.sel < s.count && s.buttons[s.sel].enabled) {
        s_padMode = true;
        Sound::uiClick();
        return s.buttons[s.sel].id;
    }
    int dir = (keysDown & KEY_UP) ? 0 : (keysDown & KEY_DOWN) ? 1 : (keysDown & KEY_LEFT) ? 2 : (keysDown & KEY_RIGHT) ? 3 : -1;
    if (dir < 0 && (keysDown & KEY_A) && s.sel < 0) dir = 1;   // A with nothing selected selects the first button
    if (dir < 0 || s.count == 0) return -1;
    s_padMode = true;
    int next = -1;
    if (s.sel < 0) {   // the first press only shows where the selection is
        for (int i = 0; i < s.count && next < 0; i++) if (s.buttons[i].enabled) next = i;
    } else {
        // the nearest enabled button in that direction (rows for up / down, the same row for left / right)
        const Button& c = s.buttons[s.sel];
        const int cx = c.x + c.w / 2, cy = c.y + c.h / 2;
        int best = 0x7FFFFFFF;
        for (int i = 0; i < s.count; i++) {
            if (i == s.sel || !s.buttons[i].enabled) continue;
            const Button& b = s.buttons[i];
            const int bx = b.x + b.w / 2, by = b.y + b.h / 2, dx = bx - cx, dy = by - cy;
            bool ok;
            int cost;
            if (dir == 0) { ok = dy < 0; cost = -dy * 4 + (dx < 0 ? -dx : dx); }
            else if (dir == 1) { ok = dy > 0; cost = dy * 4 + (dx < 0 ? -dx : dx); }
            else if (dir == 2) { ok = dx < 0 && (dy < 0 ? -dy : dy) < 10; cost = -dx; }
            else { ok = dx > 0 && (dy < 0 ? -dy : dy) < 10; cost = dx; }
            if (ok && cost < best) { best = cost; next = i; }
        }
        if (next < 0 && (dir == 0 || dir == 1) && s.noWrap) return dir == 0 ? EDGE_UP : EDGE_DOWN;
        if (next < 0 && (dir == 0 || dir == 1)) {   // wrap around the column
            for (int i = 0; i < s.count; i++) {
                if (!s.buttons[i].enabled) continue;
                const int by = s.buttons[i].y;
                if (next < 0 || (dir == 0 ? by > s.buttons[next].y : by < s.buttons[next].y)) next = i;
            }
        }
    }
    if (next >= 0 && next != s.sel) { s.sel = next; if (redraw) redraw(); else show(s); }
    return NONE;
}
