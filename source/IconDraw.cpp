#include "IconDraw.h"
#include "terrain.h"
#include "items.h"
#include "AnimItems.h"

void IconDraw::draw(u16* fb, int slotX, int slotY, int size, BlockType type) {
    if (!fb || size <= 0 || size > 64) return;
    TextureCell top, side, bottom;
    getBlockTextures(type, top, side, bottom);
    if (type == BlockType::JUKEBOX || isPistonBase(type)) side = top;   // el icono muestra la cara de arriba: la ranura del disco y el frente del piston (normal o pegajoso)

    const bool fromItems = usesItemAtlas(type);
    const bool isLeaves = isLeavesBlock(type);

    // hojas: tinte de bioma (textura gris); el resto se dibuja tal cual
    u8 tintR = 255, tintG = 255, tintB = 255;
    if (isLeaves) getGrassTint(type, false, tintR, tintG, tintB);
    u8 lutR[32], lutG[32], lutB[32];
    if (isLeaves) {
        for (int c = 0; c < 32; c++) {
            lutR[c] = (u8)((c * tintR) / 255);
            lutG[c] = (u8)((c * tintG) / 255);
            lutB[c] = (u8)((c * tintB) / 255);
        }
    }

    // Boton y placas de presion: la textura se encoge para imitar en 2D la forma del bloque colocado
    int x0 = 0, x1 = size, y0 = 0, y1 = size;
    if (type == BlockType::BUTTON)            { x0 = size * 6 / 24; x1 = size * 18 / 24; y0 = size * 8 / 24;  y1 = size * 16 / 24; }
    else if (isPlateBlock(type))              { x0 = size * 2 / 24; x1 = size * 22 / 24; y0 = size * 11 / 24; y1 = size * 11 / 24 + (size >= 24 ? 3 : 2); }
    const int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return;

    int srcXs[64];
    for (int dx = x0; dx < x1; dx++) srcXs[dx] = side.col * 16 + ((dx - x0) * 16) / w;

    const u8* atlas = fromItems ? (const u8*)itemsBitmap : (const u8*)terrainBitmap;
    const u16* pal = fromItems ? (const u16*)itemsPal : (const u16*)terrainPal;

    // only slabs, stairs and the fence have their own silhouette, and only the compass and the clock have animated pixels:
    // the per-pixel checks are skipped for everything else
    const bool shaped = isSlabBlock(type) || isStairsBlock(type) || type == BlockType::FENCE;
    const bool animated = type == BlockType::COMPASS || type == BlockType::CLOCK;

    for (int dy = y0; dy < y1; dy++) {
        const int srcY = side.row * 16 + ((dy - y0) * 16) / h;
        const u8* srcRow = atlas + srcY * 256;
        u16* dst = fb + (slotY + dy) * 256 + slotX;
        for (int dx = x0; dx < x1; dx++) {
            if (shaped && !iconShapeVisible(type, dx, dy, size)) continue;   // losas, escaleras y valla: silueta propia
            const int srcX = srcXs[dx];
            int index = srcRow[srcX];
            if (animated) {
                const int anim = AnimItems::pixelOverride(srcX, srcY);   // brujula y reloj: el cuadro de ahora
                if (anim >= 0) index = anim;
            }
            if (index == 0) continue;   // transparente: se ve el fondo del slot
            u16 c = pal[index];
            if (isLeaves) c = RGB15(lutR[c & 31], lutG[(c >> 5) & 31], lutB[(c >> 10) & 31]);
            dst[dx] = c | BIT(15);
        }
    }
}
