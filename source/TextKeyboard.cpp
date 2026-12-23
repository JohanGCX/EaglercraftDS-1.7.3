#include "TextKeyboard.h"
#include "Music.h"
#include "TopScreenMenu.h"
#include "BetaGui.h"
#include "ScreenImage.h"
#include "Sound.h"
#include <nds.h>
#include <stdio.h>
#include <string.h>

// 1.1.1: the keyboard is a Beta GUI screen (BetaGui: the dirt background, the Beta buttons and font) instead of text on the console.
// The title at the top (GuiCreateWorld's grey label: "World Name", "Sign - line 1 of 4"...), the text in a GuiTextField-style box that
// changes as you type, then the keys as buttons. Touch a key, or move with the D-pad and press A (like every menu). START = OK,
// B = Cancel, Y = delete the last character. Every character of the keyboard is a glyph of the Beta font (default.png, ASCII 32..126).
namespace {
    using namespace BetaGui;

    enum Kind { K_CHAR = 0, K_SHIFT, K_BACK, K_SPACE, K_OK, K_CANCEL, K_CLEAR };
    struct Key { char ch; u8 kind; };

    const int MAX_KEYS = 48;
    Key s_keys[MAX_KEYS];
    Button s_btn[MAX_KEYS];
    char s_lbl[MAX_KEYS][8];
    Screen s_screen = {s_btn, 0, -1, BG_DIRT, nullptr, false};
    bool s_shift = false;
    const char* s_title = "";
    char s_text[32];
    Button s_field = {-1, 8, 18, 240, 20, s_text, true, 1, 0, 0};   // GuiTextField: the text being typed

    void addKey(int x, int y, int w, char ch, int kind) {
        const int i = s_screen.count++;
        s_keys[i].ch = ch; s_keys[i].kind = (u8)kind;
        Button& b = s_btn[i];
        b.id = i; b.x = (short)x; b.y = (short)y; b.w = (short)w; b.h = 20;
        b.label = s_lbl[i]; b.enabled = true; b.kind = 0; b.value = 0; b.steps = 0;
    }

    // Rows of 20-pixel Beta buttons, 22 apart; OK and Cancel at the bottom as in GuiCreateWorld / GuiRenameWorld
    void build(bool numeric) {
        s_screen.count = 0;
        const int Y0 = 44, DY = 22;
        if (numeric) {   // a keypad in the middle (the seed)
            const char* d = "123456789";
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++) addKey(W / 2 - 64 + 44 * c, Y0 + DY * r, 40, d[r * 3 + c], K_CHAR);
            addKey(W / 2 - 64, Y0 + DY * 3, 40, 0, K_BACK);
            addKey(W / 2 - 20, Y0 + DY * 3, 40, '0', K_CHAR);
            addKey(W / 2 + 24, Y0 + DY * 3, 40, 0, K_CLEAR);
        } else {
            const char* r0 = "1234567890";
            const char* r1 = "qwertyuiop";
            const char* r2 = "asdfghjkl";
            const char* r3 = "zxcvbnm";
            for (int i = 0; i < 10; i++) addKey(8 + 24 * i, Y0, 22, r0[i], K_CHAR);
            for (int i = 0; i < 10; i++) addKey(8 + 24 * i, Y0 + DY, 22, r1[i], K_CHAR);
            for (int i = 0; i < 9; i++)  addKey(20 + 24 * i, Y0 + DY * 2, 22, r2[i], K_CHAR);
            addKey(8, Y0 + DY * 3, 34, 0, K_SHIFT);
            for (int i = 0; i < 7; i++)  addKey(44 + 24 * i, Y0 + DY * 3, 22, r3[i], K_CHAR);
            addKey(214, Y0 + DY * 3, 34, 0, K_BACK);
            addKey(8, Y0 + DY * 4, 22, '-', K_CHAR);
            addKey(32, Y0 + DY * 4, 22, '_', K_CHAR);
            addKey(56, Y0 + DY * 4, 22, '.', K_CHAR);
            addKey(80, Y0 + DY * 4, 168, ' ', K_SPACE);
        }
        addKey(8, H - 30, 118, 0, K_OK);
        addKey(W / 2 + 2, H - 30, 118, 0, K_CANCEL);
    }

    char keyChar(const Key& k) {
        if (s_shift && k.ch >= 'a' && k.ch <= 'z') return (char)(k.ch - 'a' + 'A');
        return k.ch;
    }

    void labels() {
        for (int i = 0; i < s_screen.count; i++) {
            const Key& k = s_keys[i];
            char* t = s_lbl[i];
            switch (k.kind) {
                case K_SHIFT:  strcpy(t, s_shift ? "SHIFT" : "Shift"); break;
                case K_BACK:   strcpy(t, "Del"); break;
                case K_SPACE:  strcpy(t, "Space"); break;
                case K_OK:     strcpy(t, "OK"); break;
                case K_CANCEL: strcpy(t, "Cancel"); break;
                case K_CLEAR:  strcpy(t, "Clear"); break;
                default:       t[0] = keyChar(k); t[1] = 0; break;
            }
        }
    }

    void redraw() {
        labels();
        u16* fb = ScreenImage::backBuffer();
        fillBackground(fb, BG_DIRT);
        drawString(fb, s_title, 8, 6, 0xA0A0A0);   // GuiCreateWorld: drawString(..., 0xa0a0a0) over the box
        drawTextField(fb, s_field, true);           // focused: the "_" cursor after the text
        drawButtons(fb, s_screen);
        present();
    }

    void finish(char* buf, const char* text, bool numeric) {
        strcpy(buf, text);
        if (!numeric) {   // sin espacios al final
            int n = (int)strlen(buf);
            while (n > 0 && buf[n - 1] == ' ') buf[--n] = 0;
        }
    }
}

bool TextKeyboard::edit(const char* title, char* buf, int maxLen, bool numeric, bool menuTick) {
    if (maxLen > 30) maxLen = 30;
    s_title = title ? title : "";
    strncpy(s_text, buf, maxLen);
    s_text[maxLen] = 0;
    s_shift = false;
    build(numeric);
    s_screen.sel = -1;
    if (padMode()) s_screen.sel = 0;   // opened with A: the first key is selected, as every menu
    redraw();
    swiWaitForVBlank();

    while (pmMainLoop()) {
        if (menuTick) TopScreenMenu::tick();   // el panorama de arriba sigue girando
        Music::update(!menuTick);   // 1.2: the music keeps streaming while the keyboard is open (menuTick = opened from a menu)
        scanKeys();
        const u32 down = keysDown();
        if (down & KEY_B) { Sound::uiClick(); return false; }
        if (down & KEY_START) { Sound::uiClick(); finish(buf, s_text, numeric); return true; }
        int len = (int)strlen(s_text);
        if ((down & KEY_Y) && len > 0) { Sound::uiClick(); s_text[len - 1] = 0; redraw(); }

        const int id = BetaGui::update(s_screen, down, redraw);   // the touch and the D-pad + A, with the click sound
        if (id >= 0 && id < s_screen.count) {
            const Key& k = s_keys[id];
            len = (int)strlen(s_text);
            switch (k.kind) {
                case K_OK:     finish(buf, s_text, numeric); return true;
                case K_CANCEL: return false;
                case K_SHIFT:  s_shift = !s_shift; break;
                case K_BACK:   if (len > 0) s_text[len - 1] = 0; break;
                case K_CLEAR:  s_text[0] = 0; break;
                case K_SPACE:  if (len > 0 && len < maxLen) { s_text[len] = ' '; s_text[len + 1] = 0; } break;
                default:       if (len < maxLen) { s_text[len] = keyChar(k); s_text[len + 1] = 0; } break;
            }
            redraw();
        }
        swiWaitForVBlank();
    }
    return false;
}
