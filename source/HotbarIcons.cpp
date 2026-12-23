#include "BetaGui.h"
#include "HotbarIcons.h"
#include "Minimap.h"
#include "Profiler.h"
#include "GameplayHotbar.h"
#include "BlockType.h"
#include "InventoryScreen.h"
#include "terrain.h"
#include "items.h"
#include "AnimItems.h"
#include <nds.h>
#include "IconDraw.h"
#include "ScreenImage.h"
#include "SlotSelector.h"

static u16* s_fb = nullptr;   // where the slot drawing goes: the RAM back buffer (full redraw) or the VRAM (partial update)

extern bool inventoryOpen;





static void drawSlotIcon(int slotIndex, BlockType type) { IconDraw::draw(s_fb, 4 + slotIndex * 28, 4, 24, type); }

// 1.1.1: the Beta selection box (SlotSelector.h) around the selected slot's 24 x 24 icon
static void drawSelectionBox(int slotIndex) { SlotSelector::draw(s_fb, 4 + slotIndex * 28, 4); }



static void drawSlotCount(int slotIndex, int count) {   // 1.2: the Beta font (BetaGui::drawItemCount)
    BetaGui::drawItemCount(s_fb, 4 + slotIndex * 28, 4, 24, count);
}

static void drawDurabilityBar(int slotX, int slotY, int size, int durability, int maxDurability) {
    if (durability >= maxDurability) return; // llena = sin barra, como el original

    u16* fb = s_fb;

    float fraction = (float)durability / (float)maxDurability;
    if (fraction < 0.0f) fraction = 0.0f;
    if (fraction > 1.0f) fraction = 1.0f;

    int barWidth = size - 2;
    int filledWidth = (int)(fraction * barWidth);

    int barX = slotX + 1;
    int barY = slotY + size - 3;

    u16 darkBg = RGB15(3, 3, 3) | BIT(15);

    // Fila de fondo (oscura, ancho completo)
    for (int x = 0; x < barWidth; x++) {
        fb[barY * 256 + (barX + x)] = darkBg;
    }

    // Fila de color (verde -> rojo según cuánto queda)
    u8 r = (u8)(31 * (1.0f - fraction));
    u8 g = (u8)(31 * fraction);
    u16 fillColor = RGB15(r, g, 0) | BIT(15);

    for (int x = 0; x < filledWidth; x++) {
        fb[(barY + 1) * 256 + (barX + x)] = fillColor;
    }
}

// --- 1.1: partial updates ---------------------------------------------------------------------------------------------------------
// The full redraw (LZ77 decompress of the 96 KB background + alpha bits + 9 icons) took ~50 ms and wrote straight to the visible buffer,
// so every slot change froze the game and flickered. Now the full redraw only happens when the hotbar is not what the bottom screen
// shows (after the console, the inventory, a menu...). Otherwise only the slots whose content changed (and the old/new selected slot)
// are restored from a clean copy of the slot strip and redrawn.
//
// The clean copy lives in the hidden rows 192..227 of the 256x256 16-bit bitmap (bank C rows 192..255 are never displayed).
// "Still on screen" is checked without touching other modules: sub video mode, BG3 control and 16 sample pixels (positions where
// ingamesubscreen.png differs from the inventory, crafting, chest and dispenser images) must all match what the full redraw left.
namespace {
    const int STRIP_ROWS = 36;    // slots (rows 4..27) plus the selection box (rows up to 33)
    const int CLEAN_ROW = 192;    // first hidden row of the bitmap
    struct SlotState { u8 type; u8 count; u16 dur; };
    SlotState s_drawn[Inventory::HOTBAR_SIZE];
    int s_drawnSel = -1;
    bool s_valid = false;
    u16 s_bg3cnt = 0;
    const int SIG_COUNT = 16;
    // 1.1: none inside the touch zone (x 4..187, y 36..157), where the minimap draws
    const u8 SIG_X[SIG_COUNT] = { 0, 190, 200, 253,  0, 195, 205, 208,   1, 191, 240, 252,  51, 114, 176, 242 };
    const u8 SIG_Y[SIG_COUNT] = { 59, 59,  80,  58, 97, 110, 120,  97, 134, 140, 150, 134, 159, 159, 159, 157 };
    u16 s_sig[SIG_COUNT];
}

static SlotState slotStateOf(const Inventory& inventory, int i) {
    SlotState st = { 0, 0, 0 };
    if (!inventory.isSlotEmpty(i)) {
        const BlockType t = inventory.getSlotType(i);
        st.type = (u8)t;
        st.count = (u8)inventory.getSlotCount(i);
        st.dur = hasDurability(t) ? (u16)inventory.getSlotDurability(i) : 0;
    }
    return st;
}

static bool sameState(const SlotState& a, const SlotState& b) { return a.type == b.type && a.count == b.count && a.dur == b.dur; }

static void drawSlot(const Inventory& inventory, int i) {
    if (inventory.isSlotEmpty(i)) return;
    const BlockType t = inventory.getSlotType(i);
    drawSlotIcon(i, t);
    drawSlotCount(i, inventory.getSlotCount(i));
    if (hasDurability(t)) drawDurabilityBar(4 + i * 28, 4, 24, inventory.getSlotDurability(i), getToolMaxDurability(t));
}

static bool hotbarStillShown(u16* fb) {
    if (!s_valid || GameplayHotbar::getBgId() < 0) return false;
    if ((REG_DISPCNT_SUB & 7) != 5 || (REG_DISPCNT_SUB & 0x1F00) != DISPLAY_BG3_ACTIVE) return false;   // mode 5, only BG3
    if (REG_BG3CNT_SUB != s_bg3cnt) return false;
    for (int k = 0; k < SIG_COUNT; k++)
        if (fb[SIG_Y[k] * 256 + SIG_X[k]] != s_sig[k]) return false;
    return true;
}

// Slot i plus the selection box margin around it (x from slotX-6 to slotX+29, rows 0..35), copied back from the clean strip
static void restoreSlotArea(u16* fb, int i) {
    int x0 = 4 + i * 28 - 6, x1 = 4 + i * 28 + 30;   // both even: whole 32-bit words
    if (x0 < 0) x0 = 0;
    if (x1 > 256) x1 = 256;
    for (int y = 0; y < STRIP_ROWS; y++) {
        const u32* src = (const u32*)(fb + (CLEAN_ROW + y) * 256 + x0);
        u32* dst = (u32*)(fb + y * 256 + x0);
        for (int n = (x1 - x0) / 2; n > 0; n--) *dst++ = *src++;
    }
}

static int s_retryWait = 0;
static void fullRedraw(const Inventory& inventory, int selectedSlot) {
    u16* bb = GameplayHotbar::compose();   // clean background in RAM (nothing visible changes yet)

    // clean copy of the slot strip in the hidden rows of bank C (never displayed), before any icon is drawn
    vramSetBankC(VRAM_C_SUB_BG);
    {
        const u32* src = (const u32*)bb;
        u32* dst = (u32*)((u16*)BG_GFX_SUB + CLEAN_ROW * 256);
        for (int n = STRIP_ROWS * 256 / 2; n > 0; n--) *dst++ = *src++;
    }
    for (int k = 0; k < SIG_COUNT; k++) s_sig[k] = bb[SIG_Y[k] * 256 + SIG_X[k]];

    s_fb = bb;
    for (int i = 0; i < Inventory::HOTBAR_SIZE; i++) {
        drawSlot(inventory, i);
        s_drawn[i] = slotStateOf(inventory, i);
    }
    drawSelectionBox(selectedSlot);
    s_drawnSel = selectedSlot;
    Minimap::drawAll(bb);   // 1.1: the map of the surroundings in the touch zone (when on)

    GameplayHotbar::present();   // the whole screen at once, right after a vblank
    s_bg3cnt = REG_BG3CNT_SUB;
    s_valid = GameplayHotbar::lastLoadOk();
    s_retryWait = s_valid ? 0 : 30;   // 1.1: the background could not be read (no memory): drawn again in about half a second
}

void HotbarIcons::invalidate() { s_valid = false; }

u16* HotbarIcons::screenIfShown() {
    u16* fb = GameplayHotbar::getBgId() >= 0 ? (u16*)bgGetGfxPtr(GameplayHotbar::getBgId()) : nullptr;
    return (fb && hotbarStillShown(fb)) ? fb : nullptr;
}

static bool s_suppressed = false;
void HotbarIcons::setSuppressed(bool on) { s_suppressed = on; if (on) s_valid = false; }

void HotbarIcons::render(const Inventory& inventory, int selectedSlot, bool animFrame) {
    if (s_suppressed) return;
    u16* fb = GameplayHotbar::getBgId() >= 0 ? (u16*)bgGetGfxPtr(GameplayHotbar::getBgId()) : nullptr;
    if (!fb || !hotbarStillShown(fb)) {
        if (s_retryWait > 0 && fb && GameplayHotbar::getBgId() >= 0 && (REG_DISPCNT_SUB & 0x1F00) == DISPLAY_BG3_ACTIVE) { --s_retryWait; return; }
        PROFSTEP("hotbar redraw");
        fullRedraw(inventory, selectedSlot);
        return;
    }

    PROFSTEP("hotbar update");
    s_fb = fb;
    u32 dirty = 0;
    for (int i = 0; i < Inventory::HOTBAR_SIZE; i++) {
        const SlotState st = slotStateOf(inventory, i);
        if (!sameState(st, s_drawn[i])) dirty |= 1u << i;
        else if (animFrame && st.count && ((BlockType)st.type == BlockType::COMPASS || (BlockType)st.type == BlockType::CLOCK)) dirty |= 1u << i;   // new compass/clock frame
    }
    if (selectedSlot != s_drawnSel) {
        dirty |= 1u << selectedSlot;
        if (s_drawnSel >= 0) dirty |= 1u << s_drawnSel;
    }
    if (!dirty) return;

    for (int i = 0; i < Inventory::HOTBAR_SIZE; i++)
        if (dirty & (1u << i)) restoreSlotArea(fb, i);

    // a restored area also covers 2 px of each neighbour (icon edge, count digits, durability bar): redraw them too (drawing is idempotent)
    const u32 redraw = (dirty | (dirty << 1) | (dirty >> 1)) & ((1u << Inventory::HOTBAR_SIZE) - 1);
    for (int i = 0; i < Inventory::HOTBAR_SIZE; i++) {
        if (!(redraw & (1u << i))) continue;
        drawSlot(inventory, i);
        s_drawn[i] = slotStateOf(inventory, i);
    }
    drawSelectionBox(selectedSlot);
    s_drawnSel = selectedSlot;
}
