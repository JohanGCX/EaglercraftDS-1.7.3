#include "SlotSelector.h"
#include "CraftingScreen.h"
#include "FurnaceAnimData.h"
#include "Profiler.h"
#include "Furnace.h"
#include "Recipes.h"
#include "ItemOrder.h"
#include "BlockType.h"
#include "terrain.h"
#include "items.h"
#include "AnimItems.h"
#include "GameplayHotbar.h"
#include "InventoryScreen.h"
#include "ChestStore.h"
#include <nds.h>
#include "IconDraw.h"
#include "SlotPartial.h"
#include "ScreenImage.h"   // 1.1: subcrafting, topcrafting1/2, topfurnace1/2, normalchest, largechest and dispensergui come from NitroFS

int CraftingScreen::bgId = -1;
static u16* s_fb = nullptr;   // 1.1: drawing target (the RAM back buffer while a screen is composed)
static bool s_furnaceLitShown = false;   // the TOP slot holds topfurnace1 (lit) and the furnace screen is on top
static u32 s_furGen = 0;                 // ScreenImage generation of the furnace screen (partial updates and the animation)





static void drawIconAt(int slotX, int slotY, int size, BlockType type) { IconDraw::draw(s_fb, slotX, slotY, size, type); }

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
    for (int row = 0; row < 6; row++) {
        unsigned char bits = digitFont[digit][row];
        for (int col = 0; col < 4; col++) {
            if (bits & (1 << (3 - col))) {
                int x = px + col;
                int y = py + row;
                if (x >= 0 && x < 256 && y >= 0 && y < 192) fb[y * 256 + x] = color;
            }
        }
    }
}

// "pagina - total" entre los botones next y craft (solo si hay mas de una pagina)
static void drawPageIndicator(int page, int pages) {
    u16* fb = s_fb;
    const u16 white = RGB15(31, 31, 31) | BIT(15);
    const u16 black = RGB15(0, 0, 0) | BIT(15);
    int x = 138;
    const int y = 10;
    int vals[2] = { page, pages };
    for (int n = 0; n < 2; n++) {
        int digits[3], nd = 0, t = vals[n];
        do { digits[nd++] = t % 10; t /= 10; } while (t > 0 && nd < 3);
        for (int i = nd - 1; i >= 0; i--) { drawDigit(fb, digits[i], x + 1, y + 1, black); drawDigit(fb, digits[i], x, y, white); x += 5; }
        if (n == 0) { for (int k = 0; k < 4; k++) { fb[(y + 3) * 256 + x + 1 + k] = white; } x += 8; }
    }
}

static void drawCountAt(int slotX, int slotY, int size, int count) {
    if (count <= 1) return;

    u16* fb = s_fb;
    u16 white = RGB15(31, 31, 31) | BIT(15);
    u16 black = RGB15(0, 0, 0) | BIT(15);

    int digits[3];
    int numDigits = 0;
    int temp = count;
    do { digits[numDigits++] = temp % 10; temp /= 10; } while (temp > 0 && numDigits < 3);

    const int DIGIT_WIDTH = 5;
    int textWidth = numDigits * DIGIT_WIDTH - 1;
    int startX = (slotX + size) - textWidth;
    int startY = (slotY + size) - 6;

    for (int i = numDigits - 1; i >= 0; i--) {
        int dx = startX + (numDigits - 1 - i) * DIGIT_WIDTH;
        drawDigit(fb, digits[i], dx + 1, startY + 1, black);
    }
    for (int i = numDigits - 1; i >= 0; i--) {
        int dx = startX + (numDigits - 1 - i) * DIGIT_WIDTH;
        drawDigit(fb, digits[i], dx, startY, white);
    }
}

static void drawSelectionBoxAt(int slotX, int slotY, int size, u16 color) {
    u16* fb = s_fb;
    const int PADDING = 2;
    const int THICKNESS = 5;

    int boxX = slotX - PADDING;
    int boxY = slotY - PADDING;
    int boxSize = size + PADDING * 2;

    for (int t = 0; t < THICKNESS; t++) {
        int x1 = boxX - t, y1 = boxY - t;
        int s = boxSize + t * 2;
        for (int x = 0; x < s; x++) {
            fb[y1 * 256 + (x1 + x)] = color;
            fb[(y1 + s - 1) * 256 + (x1 + x)] = color;
        }
        for (int y = 0; y < s; y++) {
            fb[(y1 + y) * 256 + x1] = color;
            fb[(y1 + y) * 256 + (x1 + s - 1)] = color;
        }
    }
}

static void getRecipeSlotPosition(int slotIndex, int& outX, int& outY) {
    int row = slotIndex / 9;
    int col = slotIndex % 9;
    outX = 4 + col * 28;
    outY = 41 + row * 28;
}

// Mismas coordenadas que la mesa de crafteo: medio-arriba, medio-abajo y resultado
static void getFurnaceSlotPosition(int slot, int& outX, int& outY) {
    if (slot == 0)      { outX = 57;  outY = 56;  }
    else if (slot == 1) { outX = 57;  outY = 112; }
    else                { outX = 189; outY = 84;  }
}

static void drawDurabilityBarAt(int slotX, int slotY, int size, int durability, int maxDurability) {
    if (maxDurability <= 0 || durability >= maxDurability) return;

    u16* fb = s_fb;

    float fraction = (float)durability / (float)maxDurability;
    if (fraction < 0.0f) fraction = 0.0f;
    if (fraction > 1.0f) fraction = 1.0f;

    int barWidth = size - 2;
    int filledWidth = (int)(fraction * barWidth);
    int barX = slotX + 1;
    int barY = slotY + size - 3;

    u16 darkBg = RGB15(3, 3, 3) | BIT(15);
    for (int x = 0; x < barWidth; x++) fb[barY * 256 + (barX + x)] = darkBg;

    u8 r = (u8)(31 * (1.0f - fraction));
    u8 g = (u8)(31 * fraction);
    u16 fillColor = RGB15(r, g, 0) | BIT(15);
    for (int x = 0; x < filledWidth; x++) fb[(barY + 1) * 256 + (barX + x)] = fillColor;
}

int CraftingScreen::visibleRecipeIndices[36];
static const int PAGE_SIZE = 36;
static int s_page = 0;
static int s_pages = 1;
int CraftingScreen::visibleCount = 0;

// 1.1: what the recipe list shows, for partial updates (a selection move only redraws the old and new recipe)
static int s_listShown[PAGE_SIZE];
static int s_listCount = -1, s_listSel = -1, s_listPage = -1, s_listPages = -1;
static u32 s_listGen = 0;

static void drawRecipeAt(int visibleSlot, int recipe) {
    int sx, sy;
    getRecipeSlotPosition(visibleSlot, sx, sy);
    drawIconAt(sx, sy, 24, RECIPES[recipe].result);
    drawCountAt(sx, sy, 24, RECIPES[recipe].resultCount);
}

static void drawRecipeBox(int visibleSlot) {
    if (visibleSlot < 0) return;
    int sx, sy;
    getRecipeSlotPosition(visibleSlot, sx, sy);
    SlotSelector::draw(s_fb, sx, sy);   // 1.1.1: the Beta selection box (before a grey square)
}

void CraftingScreen::show(const Inventory& inventory, int selectedRecipe, bool usingTable) {
    // Paginas de 36 recetas (4 filas de 9): primero se cuentan las que se pueden hacer para saber cuantas paginas hay
    // Las recetas se recorren en el orden del original (por id del resultado), no en el del arreglo
    static int s_order[RECIPE_COUNT];
    static bool s_orderReady = false;
    if (!s_orderReady) {
        for (int i = 0; i < RECIPE_COUNT; i++) s_order[i] = i;
        ItemOrder::sortStable(s_order, RECIPE_COUNT, [](int r) { return ItemOrder::key(RECIPES[r].result); });
        s_orderReady = true;
    }
    int total = 0;
    for (int k = 0; k < RECIPE_COUNT; k++) {
        const int i = s_order[k];
        if (RECIPES[i].requiresTable && !usingTable) continue;
        if (canCraft(inventory, RECIPES[i])) total++;
    }
    s_pages = (total + PAGE_SIZE - 1) / PAGE_SIZE;
    if (s_pages < 1) s_pages = 1;
    if (s_page >= s_pages) s_page = s_pages - 1;
    if (s_page < 0) s_page = 0;

    // the recipes of this page (same filter and order as always)
    int list[PAGE_SIZE];
    int count = 0, selectedVisibleSlot = -1, seen = 0;
    for (int k = 0; k < RECIPE_COUNT; k++) {
        const int i = s_order[k];
        if (RECIPES[i].requiresTable && !usingTable) continue; // solo se filtran si NO estamos en mesa
        if (!canCraft(inventory, RECIPES[i])) continue;
        if (seen++ < s_page * PAGE_SIZE) continue;      // paginas anteriores
        if (count >= PAGE_SIZE) break;                   // pagina llena
        if (selectedRecipe == i) selectedVisibleSlot = count;
        list[count++] = i;
    }

    // Partial update: same page with the same recipes, only the selection moved
    bool sameList = count == s_listCount && s_page == s_listPage && s_pages == s_listPages;
    for (int v = 0; sameList && v < count; v++) if (list[v] != s_listShown[v]) sameList = false;
    if (sameList && bgId >= 0 && ScreenImage::stillShown(ScreenImage::SUB, s_listGen)) {
        if (selectedVisibleSlot == s_listSel) return;
        PROFSTEP("crafting update");
        s_fb = (u16*)bgGetGfxPtr(bgId);
        SlotPartial::Rect dirty[2];
        int nd = 0;
        const int moved[2] = { s_listSel, selectedVisibleSlot };
        for (int k = 0; k < 2; k++) {
            if (moved[k] < 0) continue;
            int sx, sy;
            getRecipeSlotPosition(moved[k], sx, sy);
            dirty[nd] = SlotPartial::around(sx, sy);
            ScreenImage::restore16(ScreenImage::SUB, s_fb, dirty[nd].x0, dirty[nd].y0, dirty[nd].x1, dirty[nd].y1);
            nd++;
        }
        for (int v = 0; v < count; v++) {
            int sx, sy;
            getRecipeSlotPosition(v, sx, sy);
            if (SlotPartial::touchesAny(SlotPartial::around(sx, sy), dirty, nd)) drawRecipeAt(v, list[v]);
        }
        drawRecipeBox(selectedVisibleSlot);
        s_listSel = selectedVisibleSlot;
        return;
    }

    PROFSTEP("crafting redraw");   // spikes.txt names the sub-screen redraw (1.1 phase 0)
    GameplayHotbar::invalidate();
    InventoryScreen::invalidate();
    ScreenImage::load(ScreenImage::SUB, "subcrafting");
    s_fb = ScreenImage::compose16(ScreenImage::SUB);   // composed in RAM, copied whole at the end (no flicker)

    visibleCount = count;
    for (int v = 0; v < count; v++) {
        visibleRecipeIndices[v] = list[v];
        drawRecipeAt(v, list[v]);
        s_listShown[v] = list[v];
    }
    // El recuadro se dibuja AL FINAL, después de todos los íconos, para que quede siempre por encima
    drawRecipeBox(selectedVisibleSlot);
    if (s_pages > 1) drawPageIndicator(s_page + 1, s_pages);

    bgId = ScreenImage::presentSub16();
    s_listGen = ScreenImage::generation(ScreenImage::SUB);
    s_listCount = count; s_listSel = selectedVisibleSlot; s_listPage = s_page; s_listPages = s_pages;
}

void CraftingScreen::resetPage() { s_page = 0; }

bool CraftingScreen::changePage(int delta) {
    const int np = s_page + delta;
    if (np < 0 || np >= s_pages) return false;
    s_page = np;
    return true;
}

// 1.1: the top crafting screen: a new selection only restores the pattern cells and the result (same layout image)
static u32 s_topGen = 0;
static int s_topBgId = -1;
static bool s_topTable = false;
static const int CELL3_X[3] = { 29, 57, 85 }, CELL3_Y[3] = { 56, 84, 112 };
static const int CELL2_X[4] = { 43, 71, 43, 71 }, CELL2_Y[4] = { 70, 70, 98, 98 };
static const int RESULT_X = 189, RESULT_Y = 84;

static void drawRecipePattern(int selectedRecipe, bool table) {
    if (selectedRecipe < 0 || selectedRecipe >= RECIPE_COUNT) return;
    const Recipe& r = RECIPES[selectedRecipe];
    const int cells = table ? 9 : 4;
    for (int c = 0; c < cells; c++) {
        if (r.pattern[c] == RecipeCell::EMPTY) continue;
        BlockType iconType = (r.pattern[c] == RecipeCell::INGREDIENT_A) ? r.altA[0] : (r.pattern[c] == RecipeCell::INGREDIENT_B) ? r.altB[0] : (r.pattern[c] == RecipeCell::INGREDIENT_C) ? r.altC[0] : r.altD[0];
        if (table) drawIconAt(CELL3_X[c % 3], CELL3_Y[c / 3], 24, iconType);
        else drawIconAt(CELL2_X[c], CELL2_Y[c], 24, iconType);
    }
    drawIconAt(RESULT_X, RESULT_Y, 24, r.result);
    drawCountAt(RESULT_X, RESULT_Y, 24, r.resultCount);
}

void CraftingScreen::showTop(int selectedRecipe, bool usingTable) {
    // Si hay una receta seleccionada, la plantilla depende de LO QUE
    // ESA RECETA necesita (requiresTable), no de si estamos en una
    // mesa físicamente — solo cuando no hay nada seleccionado usamos
    // el contexto (usingTable) como respaldo para la pantalla en blanco
    bool showTableLayout = usingTable;
    if (selectedRecipe >= 0 && selectedRecipe < RECIPE_COUNT) {
        showTableLayout = RECIPES[selectedRecipe].requiresTable;
    }

    if (showTableLayout == s_topTable && s_topBgId >= 0 && ScreenImage::stillShown(ScreenImage::TOP, s_topGen)) {
        PROFSTEP("crafting top update");
        s_fb = (u16*)bgGetGfxPtr(s_topBgId);
        const int cells = showTableLayout ? 9 : 4;
        for (int c = 0; c < cells; c++) {
            const int x = showTableLayout ? CELL3_X[c % 3] : CELL2_X[c], y = showTableLayout ? CELL3_Y[c / 3] : CELL2_Y[c];
            ScreenImage::restore16(ScreenImage::TOP, s_fb, x, y, x + 24, y + 24);
        }
        ScreenImage::restore16(ScreenImage::TOP, s_fb, RESULT_X, RESULT_Y, RESULT_X + 26, RESULT_Y + 26);   // + the 1 px shadow of the count
        drawRecipePattern(selectedRecipe, showTableLayout);
        return;
    }

    PROFSTEP("crafting top redraw");   // spikes.txt names the sub-screen redraw (1.1 phase 0)
    s_furnaceLitShown = false;
    ScreenImage::load(ScreenImage::TOP, showTableLayout ? "topcrafting2" : "topcrafting1");
    s_fb = ScreenImage::compose16(ScreenImage::TOP);   // composed in RAM, copied whole at the end (no flicker)
    drawRecipePattern(selectedRecipe, showTableLayout);
    s_topBgId = ScreenImage::presentMain16();
    s_topGen = ScreenImage::generation(ScreenImage::TOP);
    s_topTable = showTableLayout;
}

// Animacion del horno: topfurnace1 trae el fueguito y la flecha en magenta (255,0,255). Esas zonas se rellenan con el gris de las casillas
// y encima se pintan, como cuadros planos, la llama (baja un pixel al gastarse el combustible) y la flecha (avanza hacia el resultado).
static const int FLAME_X0 = 55,  FLAME_X1 = 80,  FLAME_Y0 = 82, FLAME_Y1 = 107;   // 26 filas
static const int ARROW_X0 = 127, ARROW_X1 = 158, ARROW_Y0 = 81, ARROW_Y1 = 108;   // 32 columnas (1.1: the arrow now starts at row 81)
// 1.1: the flame is the Beta sprite (14 x 14 at furnace.png (176, 0)) at exactly 2x from (55, 82): its columns and rows 0..12 match the
// magenta placeholder pixel for pixel. The arrow stays the image's own: its magenta pixels fill with white from the left as it cooks, the
// lowest 2 of each column with the dark grey of the Beta arrow's shading (104, 104, 104); the highest 2 show the background (#C7C7C7) until the arrow reaches them.
static int s_flameRows = -1, s_arrowCols = -1;                                      // lo que quedo dibujado
static int s_furnaceSel = -1;                                                       // casilla con el recuadro de seleccion
static int s_furnaceBg = -1;                                                        // fondo de arriba mientras el horno esta abierto

static void paintFurnaceAnim(const u8* src, const u16* pal, u16* px, int flameRows, int arrowCols);

static void furnaceAnimValues(const FurnaceData* d, int& flameRows, int& arrowCols) {
    flameRows = 0; arrowCols = 0;
    if (!d) return;
    const int rowsMax = FLAME_Y1 - FLAME_Y0 + 1, colsMax = ARROW_X1 - ARROW_X0 + 1;
    if (d->burnTime > 0 && d->burnTimeMax > 0) {
        flameRows = (d->burnTime * rowsMax + d->burnTimeMax - 1) / d->burnTimeMax;   // hacia arriba: encendido siempre muestra al menos 1
        if (flameRows > rowsMax) flameRows = rowsMax;
    }
    if (d->cookTime > 0) {
        arrowCols = d->cookTime * colsMax / Furnace::COOK_TIME;
        if (arrowCols > colsMax) arrowCols = colsMax;
    }
}

// Solo repinta los dos rectangulos de la animacion (unos 1500 pixeles), sin tocar el resto: no parpadea
void CraftingScreen::updateFurnaceAnim(const FurnaceData* data) {
    if (s_furnaceBg < 0 || !s_furnaceLitShown || !data || data->burnTime <= 0) return;   // en reposo no hay animacion (topfurnace2)
    if (!ScreenImage::stillShown(ScreenImage::TOP, s_furGen)) return;   // 1.1: the furnace screen is no longer the one on top
    int f, a;
    furnaceAnimValues(data, f, a);
    paintFurnaceAnim(ScreenImage::pixels(ScreenImage::TOP), ScreenImage::palette(ScreenImage::TOP), (u16*)bgGetGfxPtr(s_furnaceBg), f, a);
    s_flameRows = f; s_arrowCols = a;
}

bool CraftingScreen::furnaceAnimStale(const FurnaceData* data) {
    int f, a;
    furnaceAnimValues(data, f, a);
    return f != s_flameRows || a != s_arrowCols;
}

// Pinta solo la llama y la flecha en dst. La mascara sale de src (la imagen original), asi que sirve tanto en la pantalla completa como
// para actualizar solo esos dos rectangulos sin redibujar todo (que parpadea).
static void paintFurnaceAnim(const u8* src, const u16* pal, u16* px, int flameRows, int arrowCols) {
    const u16 gray   = pal[src[70 * 256 + 60]] | BIT(15);   // interior de una casilla: el mismo gris
    // El recuadro de seleccion (5 px de grosor, 2 de margen) invade la zona de la llama: ahi no se pinta
    int bx0 = 0, by0 = 0, bx1 = -1, by1 = -1;
    if (s_furnaceSel >= 0 && s_furnaceSel <= 2) {
        int sx, sy;
        getFurnaceSlotPosition(s_furnaceSel, sx, sy);
        bx0 = sx - 6; by0 = sy - 6; bx1 = sx + 30; by1 = sy + 30;
    }
    // 1.1: GuiFurnace's own flame (furnace.png at (176, 0), FurnaceAnimData.h) at 2x, shown where it has pixels and is revealed from the bottom
    // by the fuel left; the arrow's magenta fills with white from the left by the cooking. Everywhere else the image itself, with its magenta
    // (or pure black, from the old 16-bit grit output) placeholders as grey.
    for (int y = FLAME_Y0; y <= FLAME_Y1; y++) {
        const int sy = (y - FLAME_Y0) >> 1;
        for (int x = FLAME_X0; x <= FLAME_X1; x++) {
            if (x >= bx0 && x < bx1 && y >= by0 && y < by1) continue;
            const int sx = (x - FLAME_X0) >> 1;
            const u16 f = FURNACE_FLAME[sy * FURNACE_FLAME_W + sx];
            const u16 p = pal[src[y * 256 + x]] & 0x7FFF;
            if (f && y > FLAME_Y1 - flameRows) px[y * 256 + x] = f;
            else px[y * 256 + x] = (p == 0x7C1F || p == 0) ? gray : (u16)(p | BIT(15));
        }
    }
    for (int y = ARROW_Y0; y <= ARROW_Y1; y++) {
        for (int x = ARROW_X0; x <= ARROW_X1; x++) {
            if (x >= bx0 && x < bx1 && y >= by0 && y < by1) continue;
            const u16 p = pal[src[y * 256 + x]] & 0x7FFF;
            const bool hole = p == 0x7C1F || p == 0;   // the arrow's magenta (or black) pixels
            auto holeAt = [&](int yy) { const u16 q = pal[src[yy * 256 + x]] & 0x7FFF; return q == 0x7C1F || q == 0; };
            if (hole && x >= ARROW_X0 + arrowCols && !(holeAt(y - 1) && holeAt(y - 2))) {   // 1.1: the 2 highest magenta pixels of the column,
                px[y * 256 + x] = RGB15(24, 24, 24) | BIT(15);   // not reached yet: the GUI's background (#C7C7C7); reached, white like the rest
            } else if (hole && x < ARROW_X0 + arrowCols) {
                const bool shade = !(holeAt(y + 1) && holeAt(y + 2));   // one of the 2 lowest magenta pixels of this column
                px[y * 256 + x] = shade ? (u16)(RGB15(13, 13, 13) | BIT(15)) : 0xFFFF;   // white, as the Beta's arrow, with its shading
            }
            else px[y * 256 + x] = hole ? gray : (u16)(p | BIT(15));
        }
    }
}

// 1.1: what the furnace screen shows, for partial updates
static SlotPartial::State s_furDrawn[3];
static int s_furDrawnSel = -1;
static bool s_furDrawnIdle = true;

static SlotPartial::State furnaceStateOf(const FurnaceData* data, int s) {
    SlotPartial::State st = { 0, 0, 0 };
    if (data && !data->slot[s].empty && data->slot[s].count > 0) {
        st.type = (unsigned char)data->slot[s].type;
        st.count = (unsigned char)data->slot[s].count;
        st.dur = hasDurability(data->slot[s].type) ? (unsigned short)data->slot[s].durability : 0;
    }
    return st;
}

static void drawFurnaceSlot(const FurnaceData* data, int s) {
    if (!data) return;
    const FurnaceSlot& fs = data->slot[s];
    if (fs.empty || fs.count <= 0) return;
    int sx, sy;
    getFurnaceSlotPosition(s, sx, sy);
    drawIconAt(sx, sy, 24, fs.type);
    drawCountAt(sx, sy, 24, fs.count);
    if (hasDurability(fs.type)) drawDurabilityBarAt(sx, sy, 24, fs.durability, getToolMaxDurability(fs.type));
}

static void drawFurnaceBox(int selectedSlot) {
    if (selectedSlot < 0 || selectedSlot > 2) return;
    int sx, sy;
    getFurnaceSlotPosition(selectedSlot, sx, sy);
    drawSelectionBoxAt(sx, sy, 24, RGB15(31, 31, 31) | BIT(15));   // el cuadrito blanco va al final, por encima de todo
}

void CraftingScreen::showFurnaceTop(bool lit, const FurnaceData* data, int selectedSlot) {
    (void)lit;
    // Con el horno sin encender se usa topfurnace2 (sin animacion); encendido, topfurnace1 con la llama y la flecha animadas
    const bool idle = !data || data->burnTime <= 0;
    int flameRows, arrowCols;
    furnaceAnimValues(data, flameRows, arrowCols);

    // Partial update: same image (lit/idle), only changed slots and the old/new box
    if (idle == s_furDrawnIdle && s_furnaceBg >= 0 && ScreenImage::stillShown(ScreenImage::TOP, s_furGen)) {
        SlotPartial::Rect dirty[3];
        int nd = 0;
        for (int k = 0; k < 3; k++) {
            const bool boxMoved = selectedSlot != s_furDrawnSel && (k == selectedSlot || k == s_furDrawnSel);
            if (!boxMoved && SlotPartial::same(furnaceStateOf(data, k), s_furDrawn[k])) continue;
            int sx, sy;
            getFurnaceSlotPosition(k, sx, sy);
            dirty[nd++] = SlotPartial::around(sx, sy);
        }
        if (nd == 0) return;
        PROFSTEP("furnace top update");
        s_fb = (u16*)bgGetGfxPtr(s_furnaceBg);
        for (int k = 0; k < nd; k++) ScreenImage::restore16(ScreenImage::TOP, s_fb, dirty[k].x0, dirty[k].y0, dirty[k].x1, dirty[k].y1);
        s_furnaceSel = selectedSlot;
        // the restored areas may cover the flame/arrow placeholders (magenta in the image): paint the animation again
        if (!idle) paintFurnaceAnim(ScreenImage::pixels(ScreenImage::TOP), ScreenImage::palette(ScreenImage::TOP), s_fb, flameRows, arrowCols);
        s_flameRows = flameRows; s_arrowCols = arrowCols;
        for (int k = 0; k < 3; k++) {
            int sx, sy;
            getFurnaceSlotPosition(k, sx, sy);
            if (SlotPartial::touchesAny(SlotPartial::around(sx, sy), dirty, nd)) drawFurnaceSlot(data, k);
            s_furDrawn[k] = furnaceStateOf(data, k);
        }
        drawFurnaceBox(selectedSlot);
        s_furDrawnSel = selectedSlot;
        return;
    }

    PROFSTEP("furnace top redraw");
    ScreenImage::load(ScreenImage::TOP, idle ? "topfurnace2" : "topfurnace1");
    s_fb = ScreenImage::compose16(ScreenImage::TOP);   // composed in RAM, copied whole at the end (no flicker)

    s_furnaceSel = selectedSlot;
    if (!idle) paintFurnaceAnim(ScreenImage::pixels(ScreenImage::TOP), ScreenImage::palette(ScreenImage::TOP), s_fb, flameRows, arrowCols);
    s_flameRows = flameRows; s_arrowCols = arrowCols;

    for (int k = 0; k < 3; k++) {
        drawFurnaceSlot(data, k);
        s_furDrawn[k] = furnaceStateOf(data, k);
    }
    drawFurnaceBox(selectedSlot);
    s_furDrawnSel = selectedSlot;
    s_furDrawnIdle = idle;

    s_furnaceBg = ScreenImage::presentMain16();
    s_furGen = ScreenImage::generation(ScreenImage::TOP);
    s_furnaceLitShown = !idle;
}

// Casillas del menú del cofre (los dos PNG tienen la misma separación de 28 px): la cuadrícula de 9 x 3 empieza en y=56 y la de 9 x 6, en y=14
static void getDispenserSlotPosition(int slot, int& outX, int& outY) {
    outX = 88 + (slot % 3) * 28;
    outY = 56 + (slot / 3) * 28;
}

static void getChestSlotPosition(int rows, int slot, int& outX, int& outY) {
    outX = 4 + (slot % 9) * 28;
    outY = (rows == 3 ? 56 : 14) + (slot / 9) * 28;
}

// Menú del cofre en la pantalla de arriba: la cuadrícula (de un cofre o de uno doble) con su contenido y el cuadrito de la casilla elegida
// 1.1: what the chest screen shows, for partial updates (moving through a full debug chest redraws two slots per step)
static SlotPartial::State s_chestDrawn[54];
static int s_chestDrawnSel = -1, s_chestBgId = -1;
static const char* s_chestImage = nullptr;
static u32 s_chestGen = 0;

static void chestSlotPos(const ChestView& view, int i, int& sx, int& sy) {
    if (view.dispenser) getDispenserSlotPosition(i, sx, sy); else getChestSlotPosition(view.rows, i, sx, sy);
}

static SlotPartial::State chestStateOf(const ChestView& view, int i) {
    SlotPartial::State st = { 0, 0, 0 };
    const ChestSlot* cs = view.slotAt(i);
    if (cs && cs->count > 0) {
        st.type = cs->type;
        st.count = cs->count;
        st.dur = hasDurability((BlockType)cs->type) ? cs->durability : 0;
    }
    return st;
}

static void drawChestSlot(const ChestView& view, int i) {
    const ChestSlot* cs = view.slotAt(i);
    if (!cs || cs->count == 0) return;
    int sx, sy;
    chestSlotPos(view, i, sx, sy);
    BlockType t = (BlockType)cs->type;
    drawIconAt(sx, sy, 24, t);
    drawCountAt(sx, sy, 24, cs->count);
    if (hasDurability(t)) drawDurabilityBarAt(sx, sy, 24, cs->durability, getToolMaxDurability(t));
}

static void drawChestBox(const ChestView& view, int selectedSlot) {
    if (selectedSlot < 0 || selectedSlot >= view.rows * 9) return;
    int sx, sy;
    chestSlotPos(view, selectedSlot, sx, sy);
    drawSelectionBoxAt(sx, sy, 24, RGB15(31, 31, 31) | BIT(15));
}

void CraftingScreen::showChestTop(const ChestView& view, int selectedSlot) {
    const char* image = view.dispenser ? "dispensergui" : ((view.rows == 6) ? "largechest" : "normalchest");
    const int n = view.rows * 9 <= 54 ? view.rows * 9 : 54;

    // Partial update: same chest image still on screen, only changed slots and the old/new box
    if (image == s_chestImage && s_chestBgId >= 0 && ScreenImage::stillShown(ScreenImage::TOP, s_chestGen)) {
        SlotPartial::Rect dirty[56];
        int nd = 0;
        for (int i = 0; i < n; i++) {
            const bool boxMoved = selectedSlot != s_chestDrawnSel && (i == selectedSlot || i == s_chestDrawnSel);
            if (!boxMoved && SlotPartial::same(chestStateOf(view, i), s_chestDrawn[i])) continue;
            int sx, sy;
            chestSlotPos(view, i, sx, sy);
            dirty[nd++] = SlotPartial::around(sx, sy);
        }
        if (nd == 0) return;
        PROFSTEP("chest top update");
        s_fb = (u16*)bgGetGfxPtr(s_chestBgId);
        for (int k = 0; k < nd; k++) ScreenImage::restore16(ScreenImage::TOP, s_fb, dirty[k].x0, dirty[k].y0, dirty[k].x1, dirty[k].y1);
        for (int i = 0; i < n; i++) {
            int sx, sy;
            chestSlotPos(view, i, sx, sy);
            if (SlotPartial::touchesAny(SlotPartial::around(sx, sy), dirty, nd)) drawChestSlot(view, i);
            s_chestDrawn[i] = chestStateOf(view, i);
        }
        drawChestBox(view, selectedSlot);
        s_chestDrawnSel = selectedSlot;
        return;
    }

    PROFSTEP("chest top redraw");
    s_furnaceLitShown = false;
    ScreenImage::load(ScreenImage::TOP, image);
    s_fb = ScreenImage::compose16(ScreenImage::TOP);   // composed in RAM, copied whole at the end (no flicker)
    for (int i = 0; i < n; i++) {
        drawChestSlot(view, i);
        s_chestDrawn[i] = chestStateOf(view, i);
    }
    drawChestBox(view, selectedSlot);
    s_chestDrawnSel = selectedSlot;

    s_chestBgId = ScreenImage::presentMain16();
    s_chestGen = ScreenImage::generation(ScreenImage::TOP);
    s_chestImage = image;
}

bool CraftingScreen::isPreviousTouched(int touchX, int touchY) {
    return touchX >= 2 && touchX <= 61 && touchY >= 2 && touchY <= 28;
}

bool CraftingScreen::isNextTouched(int touchX, int touchY) {
    return touchX >= 66 && touchX <= 125 && touchY >= 2 && touchY <= 28;
}

bool CraftingScreen::isCraftTouched(int touchX, int touchY) {
    return touchX >= 194 && touchX <= 253 && touchY >= 2 && touchY <= 28;
}

int CraftingScreen::getTouchedRecipeSlot(int touchX, int touchY) {
    if (touchY < 41 || touchY > 41 + 28 * 4) return -1;
    int row = (touchY - 41) / 28;
    int col = (touchX - 4) / 28;
    if (row < 0 || row >= 4 || col < 0 || col >= 9) return -1;

    int visibleSlot = row * 9 + col;
    if (visibleSlot >= visibleCount) return -1;

    return visibleRecipeIndices[visibleSlot];
}