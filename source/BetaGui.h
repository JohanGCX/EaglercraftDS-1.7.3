#ifndef BETAGUI_H
#define BETAGUI_H

#include <nds.h>

// 1.1: the Beta 1.7.3 menus on the bottom screen, 1 GUI unit = 1 pixel (GuiScreen at 256 x 192). Ported from Gui, GuiScreen, GuiButton and
// FontRenderer: the same font (default.png, widths read from the image), buttons (gui.png, drawn in two halves so any width up to 200
// works) and dark dirt background (background.png, 2 x 2 pixels per texel, colour 0x404040). Everything is drawn by the CPU into the
// ScreenImage back buffer and shown whole after a vblank (ScreenImage::presentSub16). The data comes from BetaGuiData.h
// (tools/mkbetagui.py, ~15 KB).
namespace BetaGui {
    const int W = 256, H = 192;

    struct Button {
        int id;
        short x, y, w, h;
        const char* label;
        bool enabled;
        unsigned char kind;   // 0 = GuiButton, 1 = GuiTextField (label = its text; touching it or A on it activates it, to open the keyboard),
                              // 2 = GuiSlider (value of 0 .. steps - 1; the screen moves it, update only reports the touch like a button)
        short value, steps;
    };

    enum Background { BG_DIRT = 0, BG_GAME_OVER = 1 };   // BG_GAME_OVER: the dirt under GuiGameOver's red gradient

    // A screen: buttons plus optional extra drawing (titles, texts). sel = button chosen with the D-pad (drawn hovered), -1 = none
    struct Screen {
        Button* buttons;
        int count;
        int sel;
        Background background;
        void (*decorate)(u16* fb);
        bool noWrap;   // the D-pad does not wrap: update returns EDGE_UP / EDGE_DOWN instead (the screen owns something else there)
    };
    enum { NONE = -1, EDGE_UP = -2, EDGE_DOWN = -3 };

    // drawing primitives (fb = 256-wide 16-bit buffer, clipped to 256 x 192)
    void fillBackground(u16* fb, Background bg);
    void drawButton(u16* fb, const Button& b, bool hovered);
    int stringWidth(const char* s);
    void drawString(u16* fb, const char* s, int x, int y, u32 rgb, int scale = 1);            // with shadow (Gui.drawString)
    void drawCenteredString(u16* fb, const char* s, int cx, int y, u32 rgb, int scale = 1);   // Gui.drawCenteredString
    // 1.2: RenderItem.renderItemOverlayIntoGUI's stack size: white with shadow, bottom-right of the slot, nothing for 1 (inventory,
    // hotbar, crafting, furnace, chests)
    void drawItemCount(u16* fb, int slotX, int slotY, int size, int count);
    void drawStringNoShadow(u16* fb, const char* s, int x, int y, u32 rgb, int scale = 1);
    // 1.2: GuiContainer's item tooltip, centred on cx with its text at row y: a 0xC0000000 box 3 px beyond the text on every side
    // (x - 3 .. x + w + 3, y - 3 .. y + 11), then the white text with shadow. Nothing for "". The box rows are [y - 3, y + 11).
    void drawTooltip(u16* fb, const char* s, int cx, int y);
    void drawTextField(u16* fb, const Button& b, bool focused);
    void drawSlider(u16* fb, const Button& b, bool hovered);    // GuiSlider: the dark button, the 8-pixel knob, the label
    int sliderValueAt(const Button& b, int touchX);              // GuiSlider.mousePressed: (x - (xPos + 4)) / (width - 8), as a step   // GuiTextField.drawTextBox ("_" after the text when focused)
    // Gui.drawRect (opaque); the dirt of GuiScreen / GuiSlot in rows [y0, y1) with a tint (0x40 = 0x404040, 0x20 = 0x202020) and the
    // texture scrolled by vScroll pixels; a black gradient from alpha a0 at y0 to a1 at y1 (GuiSlot's 4-pixel shadows)
    void fillRect(u16* fb, int x0, int y0, int x1, int y1, u32 rgb);
    void fillDirt(u16* fb, int y0, int y1, int tint, int vScroll);
    void shade(u16* fb, int y0, int y1, int a0, int a1);
    void drawButtons(u16* fb, const Screen& s);   // the buttons (and text fields) of a screen, the selected one hovered
    void present();                               // ScreenImage::presentSub16
    bool padMode();                               // the last menu input was the D-pad / A
    void setPadMode(bool on);

    void show(Screen& s);                       // draws the whole screen and presents it
    // Opens a screen: no selection, or its first button selected when the last menu input was the D-pad (so the blue "hover" shows at
    // once after choosing a button with A); the stylus clears it.
    void open(Screen& s);
    // Touch (pressing a button activates it, as GuiScreen.mouseClicked) and D-pad (moves the hovered button; A activates it).
    // Returns the id of the activated button (after its click sound) or NONE (or EDGE_* with noWrap). Redraws the screen when the hovered
    // button changes (show, or the redraw callback when the screen has more than buttons).
    int update(Screen& s, u32 keysDown, void (*redraw)() = nullptr);
}

#endif
