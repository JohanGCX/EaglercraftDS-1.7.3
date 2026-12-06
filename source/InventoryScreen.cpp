#include "SlotSelector.h"
#include "InventoryScreen.h"
#include "Profiler.h"
#include "GameplayHotbar.h"
#include "BlockType.h"
#include "terrain.h"
#include "ScreenImage.h"
#include "SlotPartial.h"
#include "items.h"
#include "AnimItems.h"
#include "CraftingScreen.h"

#include <nds.h>
#include "IconDraw.h"

int InventoryScreen::bgId = -1;
static u16* s_fb = nullptr;   // 1.1: drawing target (the RAM back buffer while the screen is composed)

// Reutilizamos la misma imagen base de la hotbar como fondo (ya tiene
// el marco de los 9 slots superiores dibujado) — el resto de la
// grilla se dibuja encima directamente en VRAM




static void drawIconAt(int slotX, int slotY, BlockType type) { IconDraw::draw(s_fb, slotX, slotY, 24, type); }

// Misma fuente numérica ya usada en HotbarIcons
static const unsigned char digitFont[10][6] = {
    {0b0110, 0b1001, 0b1001, 0b1001, 0b1001, 0b0110},
    {0b0010, 0b0110, 0b0010, 0b0010, 0b0010, 0b0111},
    {0b0110, 0b1001, 0b0001, 0b0010, 0b0100, 0b1111},
    {0b1111, 0b0001, 0b0110, 0b0001, 0b1001, 0b0110},
    {0b0001, 0b0011, 0b0101, 0b1001, 0b1111, 0b0001},
    {0b1111, 0b1000, 0b1110, 0b0001, 0b1001, 0b0110},
    {0b0011, 0b0100, 0b1000, 0b1110, 0b1001, 0b0110},
    {0b1111, 0b0001, 0b0010, 0b0100, 0b0100, 0b0100},
    {0b0110, 0b1001, 0b0110, 0b1001, 0b1001, 0b0110},
    {0b0110, 0b1001, 0b0111, 0b0001, 0b0010, 0b1100},
};

static void drawDigit(u16* fb, int digit, int px, int py, u16 color) {
    if (digit < 0 || digit > 9) return;
    for (int row = 0; row < 6; row++) {
        unsigned char bits = digitFont[digit][row];
        for (int col = 0; col < 4; col++) {
            if (bits & (1 << (3 - col))) {
                int x = px + col;
                int y = py + row;
                if (x >= 0 && x < 256 && y >= 0 && y < 192) {
                    fb[y * 256 + x] = color;
                }
            }
        }
    }
}

static void drawCountAt(int slotX, int slotY, int count) {
    if (count <= 1) return;

    u16* fb = s_fb;
    u16 white = RGB15(31, 31, 31) | BIT(15);
    u16 black = RGB15(0, 0, 0) | BIT(15);

    int digits[3];
    int numDigits = 0;
    int temp = count;
    do {
        digits[numDigits++] = temp % 10;
        temp /= 10;
    } while (temp > 0 && numDigits < 3);

    const int DIGIT_WIDTH = 5;
    int textWidth = numDigits * DIGIT_WIDTH - 1;

    int startX = (slotX + 24) - textWidth;
    int startY = (slotY + 24) - 6;

    for (int i = numDigits - 1; i >= 0; i--) {
        int dx = startX + (numDigits - 1 - i) * DIGIT_WIDTH;
        drawDigit(fb, digits[i], dx + 1, startY + 1, black);
    }
    for (int i = numDigits - 1; i >= 0; i--) {
        int dx = startX + (numDigits - 1 - i) * DIGIT_WIDTH;
        drawDigit(fb, digits[i], dx, startY, white);
    }
}

static void drawSelectionBoxAt(int slotX, int slotY, u16 color) {
    u16* fb = s_fb;
    const int PADDING = 2;
    const int THICKNESS = 5;

    int boxX = slotX - PADDING;
    int boxY = slotY - PADDING;
    int boxSize = 24 + PADDING * 2;

    for (int t = 0; t < THICKNESS; t++) {
        int x1 = boxX - t;
        int y1 = boxY - t;
        int size = boxSize + t * 2;

        for (int x = 0; x < size; x++) {
            fb[y1 * 256 + (x1 + x)] = color;
            fb[(y1 + size - 1) * 256 + (x1 + x)] = color;
        }
        for (int y = 0; y < size; y++) {
            fb[(y1 + y) * 256 + x1] = color;
            fb[(y1 + y) * 256 + (x1 + size - 1)] = color;
        }
    }
}

// Coordenadas base de cada slot (0-8 hotbar, 9-35 inventario extendido)
static void getSlotPosition(int slotIndex, int& outX, int& outY) {
    if (slotIndex >= Inventory::ARMOR_BASE) {   // fila de armadura (casco, peto, pantalones, botas), abajo a la izquierda
        outX = 4 + (slotIndex - Inventory::ARMOR_BASE) * 28;
        outY = 133;
    } else if (slotIndex < 9) {
        outX = 4 + slotIndex * 28;
        outY = 4;
    } else {
        int extIndex = slotIndex - 9;
        int row = extIndex / 9;
        int col = extIndex % 9;
        outX = 4 + col * 28;
        outY = 41 + row * 28; // 12px de separación tras la hotbar, luego 28px por fila
    }
}

static void drawDurabilityBar(int slotX, int slotY, int size, int durability, int maxDurability) {
    if (durability >= maxDurability) return;

    u16* fb = s_fb;

    float fraction = (float)durability / (float)maxDurability;
    if (fraction < 0.0f) fraction = 0.0f;
    if (fraction > 1.0f) fraction = 1.0f;

    int barWidth = size - 2;
    int filledWidth = (int)(fraction * barWidth);

    int barX = slotX + 1;
    int barY = slotY + size - 3;

    u16 darkBg = RGB15(3, 3, 3) | BIT(15);
    for (int x = 0; x < barWidth; x++) {
        fb[barY * 256 + (barX + x)] = darkBg;
    }

    u8 r = (u8)(31 * (1.0f - fraction));
    u8 g = (u8)(31 * fraction);
    u16 fillColor = RGB15(r, g, 0) | BIT(15);
    for (int x = 0; x < filledWidth; x++) {
        fb[(barY + 1) * 256 + (barX + x)] = fillColor;
    }
}

// --- 1.1: what is on screen, for partial updates -----------------------------------------------------------------------------------
namespace {
    SlotPartial::State s_drawn[Inventory::SLOT_COUNT];
    int s_drawnHeld = -1, s_drawnSwap = -1;
    u32 s_gen = 0;
    bool s_valid = false;

    SlotPartial::State invStateOf(const Inventory& inventory, int i) {
        SlotPartial::State st = { 0, 0, 0 };
        if (!inventory.isSlotEmpty(i)) {
            const BlockType t = inventory.getSlotType(i);
            st.type = (unsigned char)t;
            st.count = (unsigned char)inventory.getSlotCount(i);
            st.dur = hasDurability(t) ? (unsigned short)inventory.getSlotDurability(i) : 0;
        }
        return st;
    }
}

static void drawInvSlot(const Inventory& inventory, int i) {
    if (inventory.isSlotEmpty(i)) return;
    int sx, sy;
    getSlotPosition(i, sx, sy);
    drawIconAt(sx, sy, inventory.getSlotType(i));
    drawCountAt(sx, sy, inventory.getSlotCount(i));
    if (hasDurability(inventory.getSlotType(i))) {
        drawDurabilityBar(sx, sy, 24, inventory.getSlotDurability(i), getToolMaxDurability(inventory.getSlotType(i)));
    }
}

static void drawInvBoxes(int heldSlot, int swapSelectedSlot) {
    int hx, hy;
    getSlotPosition(heldSlot, hx, hy);
    SlotSelector::draw(s_fb, hx, hy);   // 1.1.1: el slot de la mano, con el recuadro de la Beta (antes un cuadro gris)
    if (swapSelectedSlot != -1) {
        int sx, sy;
        getSlotPosition(swapSelectedSlot, sx, sy);
        drawSelectionBoxAt(sx, sy, RGB15(31, 31, 31) | BIT(15));   // blanco: el elegido para intercambiar
    }
}

void InventoryScreen::show(const Inventory& inventory, int heldSlot, int swapSelectedSlot) {
    // Partial update: the inventory is still on screen, so only the slots that changed (and the old/new boxes) are restored and redrawn
    // straight in VRAM. A cursor move costs two slots instead of the whole screen.
    if (s_valid && bgId >= 0 && ScreenImage::stillShown(ScreenImage::SUB, s_gen)) {
        PROFSTEP("inventory update");
        s_fb = (u16*)bgGetGfxPtr(bgId);
        SlotPartial::Rect dirty[Inventory::SLOT_COUNT + 4];
        int nd = 0;
        bool mark[Inventory::SLOT_COUNT] = {};
        for (int i = 0; i < Inventory::SLOT_COUNT; i++)
            if (!SlotPartial::same(invStateOf(inventory, i), s_drawn[i])) mark[i] = true;
        const int boxSlots[4] = { s_drawnHeld, heldSlot, s_drawnSwap, swapSelectedSlot };
        if (heldSlot != s_drawnHeld || swapSelectedSlot != s_drawnSwap)
            for (int k = 0; k < 4; k++) if (boxSlots[k] >= 0 && boxSlots[k] < Inventory::SLOT_COUNT) mark[boxSlots[k]] = true;
        for (int i = 0; i < Inventory::SLOT_COUNT; i++) {
            if (!mark[i]) continue;
            int sx, sy;
            getSlotPosition(i, sx, sy);
            dirty[nd] = SlotPartial::around(sx, sy);
            ScreenImage::restore16(ScreenImage::SUB, s_fb, dirty[nd].x0, dirty[nd].y0, dirty[nd].x1, dirty[nd].y1);
            nd++;
        }
        if (nd == 0) return;
        for (int i = 0; i < Inventory::SLOT_COUNT; i++) {
            int sx, sy;
            getSlotPosition(i, sx, sy);
            if (SlotPartial::touchesAny(SlotPartial::around(sx, sy), dirty, nd)) drawInvSlot(inventory, i);
            s_drawn[i] = invStateOf(inventory, i);
        }
        drawInvBoxes(heldSlot, swapSelectedSlot);
        s_drawnHeld = heldSlot;
        s_drawnSwap = swapSelectedSlot;
        return;
    }

    PROFSTEP("inventory redraw");
    // 1.1: inventoryMenu.png comes from NitroFS; the screen is composed in RAM and copied whole after a vblank (no flicker)
    GameplayHotbar::invalidate();
    CraftingScreen::invalidate();
    ScreenImage::load(ScreenImage::SUB, "inventoryMenu");
    s_fb = ScreenImage::compose16(ScreenImage::SUB);

    for (int i = 0; i < Inventory::SLOT_COUNT; i++) {
        drawInvSlot(inventory, i);
        s_drawn[i] = invStateOf(inventory, i);
    }
    drawInvBoxes(heldSlot, swapSelectedSlot);
    s_drawnHeld = heldSlot;
    s_drawnSwap = swapSelectedSlot;

    bgId = ScreenImage::presentSub16();
    s_gen = ScreenImage::generation(ScreenImage::SUB);
    s_valid = true;
}

int InventoryScreen::getTouchedSlot(int touchX, int touchY) {
    // Hotbar (fila superior)
    if (touchY >= 4 && touchY <= 27) {
        int col = (touchX - 4) / 28;
        if (col >= 0 && col < 9) return col;
    }

    // Inventario extendido (3 filas de 9)
    if (touchY >= 41 && touchY <= 41 + 28 * 3) {
        int row = (touchY - 41) / 28;
        int col = (touchX - 4) / 28;
        if (row >= 0 && row < 3 && col >= 0 && col < 9) {
            return 9 + row * 9 + col;
        }
    }

    // Fila de armadura: 4 slots
    if (touchY >= 133 && touchY <= 133 + 24) {
        int col = (touchX - 4) / 28;
        if (touchX >= 4 && col >= 0 && col < Inventory::ARMOR_SLOTS) return Inventory::ARMOR_BASE + col;
    }

    return -1;
}