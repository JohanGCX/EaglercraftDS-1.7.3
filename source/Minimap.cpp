#include "Minimap.h"
#include "Maps.h"
#include "Options.h"
#include "ChunkManager.h"
#include "Chunk.h"
#include "BlockType.h"
#include <new>
#include <stdio.h>
#include <string.h>
#include <math.h>

namespace {
    // The touch zone of ingamesubscreen.png (GameplayHotbar::isTouchZone): x 4..187, y 36..157 = 92 x 61 cells of 2 x 2 pixels
    const int ZX = 4, ZY = 36, CELLS_X = 92, CELLS_Z = 61, CELL = 2;
    const int MIDX = 46, MIDZ = 30;           // the player's cell
    const int RX = 128, RZ = 64;              // the ring (powers of two: grid & 127, grid & 63)
    const int REACH_X = 47, REACH_Z = 31;     // explored around the player: the visible cells plus one
    const int ARROW = 11;                     // the box redrawn around the arrow: ARROW / 2 + 1 cells each side (the arrow reaches ~11 pixels)

    u8* s_ring = nullptr;                     // value = colour * 4 + shade, as Maps; 0 = unexplored (drawn in the zone's grey)
    u16 s_lut[256];
    bool s_lutReady = false;
    int s_ox = 0, s_oz = 0;                   // grid cell of ring index (0, 0) of the current window: [s_ox, s_ox + RX) x [s_oz, s_oz + RZ)
    bool s_haveWindow = false;
    int s_pgx = 0x7FFFFFFF, s_pgz = 0;        // player cell last drawn
    int s_rot = -1;                           // arrow rotation last drawn
    int s_counter = 0;
    // 1.2: the other players' arrows (Maps::others) as last drawn: centre cell, rotation, colour (on = inside the zone)
    struct OtherArrow { int i, j, rot; u16 col; bool on; };
    OtherArrow s_other[Maps::MAX_OTHERS];
    int s_otherN = 0;

    bool ensure() {
        if (!s_ring) {
            s_ring = new (std::nothrow) u8[RX * RZ];
            if (!s_ring) return false;
            memset(s_ring, 0, RX * RZ);
        }
        if (!s_lutReady) {   // Maps::colorOf; unexplored = the grey of the touch zone in ingamesubscreen.png (93, 93, 93)
            for (int v = 0; v < 256; v++) {
                int r = 93, g = 93, b = 93;
                Maps::colorOf((u8)v, r, g, b);
                s_lut[v] = (u16)(0x8000 | (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10));
            }
            s_lutReady = true;
        }
        return true;
    }

    inline u8& cellAt(int gx, int gz) { return s_ring[(gx & (RX - 1)) + (gz & (RZ - 1)) * RX]; }

    // The window follows the player: the columns and rows that enter it are cleared (they held cells of the other side)
    void recentre(int pgx, int pgz) {
        const int nox = pgx - RX / 2, noz = pgz - RZ / 2;
        if (!s_haveWindow || nox - s_ox >= RX || s_ox - nox >= RX || noz - s_oz >= RZ || s_oz - noz >= RZ) {
            if (s_haveWindow) memset(s_ring, 0, RX * RZ);
        } else {
            for (int gx = nox; gx < nox + RX; gx++)
                if (gx < s_ox || gx >= s_ox + RX) for (int z = 0; z < RZ; z++) s_ring[(gx & (RX - 1)) + z * RX] = 0;
            for (int gz = noz; gz < noz + RZ; gz++)
                if (gz < s_oz || gz >= s_oz + RZ) memset(s_ring + (gz & (RZ - 1)) * RX, 0, RX);
        }
        s_ox = nox; s_oz = noz;
        s_haveWindow = true;
    }

    inline void putCell(u16* fb, int i, int j, u16 c) {   // cell (i, j) of the zone, 2 x 2 pixels as two 32-bit writes (x is even)
        const u32 w = (u32)c | ((u32)c << 16);
        u32* p = (u32*)(fb + (ZY + j * CELL) * 256 + ZX + i * CELL);
        p[0] = w;
        p[128] = w;
    }

    int rotationOf(float yawDS) { return (int)((180.0f - yawDS) * 16.0f / 360.0f + 0.5f) & 15; }   // as the held map's marker

    inline u16 slotColor15(int slot) {
        int r, g, b;
        Maps::slotColor(slot, r, g, b);
        return (u16)(0x8000 | (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10));
    }

    // The terrain cells of an arrow's box (centre cell ci, cj), clipped to the zone
    void restoreBox(u16* fb, int ci, int cj) {
        for (int j = cj - ARROW / 2 - 1; j <= cj + ARROW / 2 + 1; j++) {
            if (j < 0 || j >= CELLS_Z) continue;
            for (int i = ci - ARROW / 2 - 1; i <= ci + ARROW / 2 + 1; i++)
                if (i >= 0 && i < CELLS_X) putCell(fb, i, j, s_lut[cellAt(s_pgx - MIDX + i, s_pgz - MIDZ + j)]);
        }
    }

    // A player's arrow (MapItemRenderer, mapicons 0), black outline then its colour, centred on cell (ci, cj). Integer edge tests in 1/16 pixel.
    void paintArrow(u16* fb, int rot, int ci, int cj, u16 fill) {
        const int cx = ZX + ci * CELL + 1, cy = ZY + cj * CELL + 1;
        const float yq = (180.0f - (float)rot * 22.5f) * (3.14159265f / 180.0f);
        const float dx = -sinf(yq), dy = -cosf(yq), qx = -dy, qy = dx;   // forward (map x east, y south) and sideways
        for (int pass = 0; pass < 2; pass++) {
            const float k = (pass == 0 ? 1.45f : 1.0f) * 16.0f;
            const int ax = (int)(dx * 7.0f * k), ay = (int)(dy * 7.0f * k);
            const int bx = (int)((-dx * 5.0f + qx * 5.0f) * k), by = (int)((-dy * 5.0f + qy * 5.0f) * k);
            const int ex = (int)((-dx * 5.0f - qx * 5.0f) * k), ey = (int)((-dy * 5.0f - qy * 5.0f) * k);
            const u16 col = pass == 0 ? (u16)0x8000 : fill;
            const int r = ARROW + 1;
            for (int y = -r; y <= r; y++)
                for (int x = -r; x <= r; x++) {
                    const int px = x * 16 + 8, py = y * 16 + 8;
                    const int e0 = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
                    const int e1 = (ex - bx) * (py - by) - (ey - by) * (px - bx);
                    const int e2 = (ax - ex) * (py - ey) - (ay - ey) * (px - ex);
                    if (!((e0 >= 0 && e1 >= 0 && e2 >= 0) || (e0 <= 0 && e1 <= 0 && e2 <= 0))) continue;
                    const int sx = cx + x, sy = cy + y;
                    if (sx >= ZX && sx < ZX + CELLS_X * CELL && sy >= ZY && sy < ZY + CELLS_Z * CELL) fb[sy * 256 + sx] = col;
                }
        }
    }

    // 1.2: where the other players' arrows go now (cells relative to this player, as the terrain); false if nothing changed
    bool updateOthers(OtherArrow* out, int& n) {
        const Maps::OtherPlayer* o = nullptr;
        n = Maps::others(o);
        bool changed = n != s_otherN;
        for (int k = 0; k < n; k++) {
            OtherArrow& a = out[k];
            a.i = (int)floorf(o[k].x) + 4 - s_pgx + MIDX;
            a.j = (int)floorf(o[k].z) + 4 - s_pgz + MIDZ;
            a.rot = rotationOf(o[k].yawDS);
            a.col = slotColor15(o[k].slot);
            a.on = a.i >= 0 && a.i < CELLS_X && a.j >= 0 && a.j < CELLS_Z;
            if (!changed && k < s_otherN) {
                const OtherArrow& b = s_other[k];
                if (a.on != b.on || (a.on && (a.i != b.i || a.j != b.j || a.rot != b.rot || a.col != b.col))) changed = true;
            }
        }
        return changed;
    }

    // Every arrow: the old boxes back to terrain, then the others at their new places and this player's arrow on top
    void drawArrows(u16* fb, int rot, bool restore) {
        OtherArrow now[Maps::MAX_OTHERS];
        int n = 0;
        updateOthers(now, n);
        if (restore) {
            for (int k = 0; k < s_otherN; k++) if (s_other[k].on) restoreBox(fb, s_other[k].i, s_other[k].j);
            restoreBox(fb, MIDX, MIDZ);
        }
        for (int k = 0; k < n; k++) { s_other[k] = now[k]; if (now[k].on) paintArrow(fb, now[k].rot, now[k].i, now[k].j, now[k].col); }
        s_otherN = n;
        paintArrow(fb, rot, MIDX, MIDZ, slotColor15(Maps::selfSlot()));
    }

    inline bool inBox(int i, int j, int ci, int cj) { return i >= ci - ARROW / 2 - 1 && i <= ci + ARROW / 2 + 1 && j >= cj - ARROW / 2 - 1 && j <= cj + ARROW / 2 + 1; }
    inline bool inArrowBox(int i, int j) {
        if (inBox(i, j, MIDX, MIDZ)) return true;
        for (int k = 0; k < s_otherN; k++) if (s_other[k].on && inBox(i, j, s_other[k].i, s_other[k].j)) return true;
        return false;
    }
}

bool Minimap::enabled() { return Options::get().minimap; }

void Minimap::reset() {
    if (s_ring) memset(s_ring, 0, RX * RZ);
    s_haveWindow = false;
    s_pgx = 0x7FFFFFFF;
    s_rot = -1;
    s_otherN = 0;
}

void Minimap::load(const char* path) {
    if (!enabled() || !ensure()) return;
    FILE* f = fopen(path, "rb");
    if (!f) return;
    char magic[4];
    int o[2];
    if (fread(magic, 1, 4, f) == 4 && memcmp(magic, "MMP1", 4) == 0 && fread(o, sizeof(int), 2, f) == 2 && fread(s_ring, 1, RX * RZ, f) == (size_t)(RX * RZ)) {
        s_ox = o[0]; s_oz = o[1];
        s_haveWindow = true;
    } else {
        memset(s_ring, 0, RX * RZ);
    }
    fclose(f);
}

void Minimap::save(const char* path) {
    if (!s_ring || !s_haveWindow) return;
    FILE* f = fopen(path, "wb");
    if (!f) return;
    const int o[2] = { s_ox, s_oz };
    fwrite("MMP1", 1, 4, f);
    fwrite(o, sizeof(int), 2, f);
    fwrite(s_ring, 1, RX * RZ, f);
    fclose(f);
}

void Minimap::drawAll(u16* fb) {
    if (!enabled() || !ensure() || s_pgx == 0x7FFFFFFF) return;
    for (int j = 0; j < CELLS_Z; j++)
        for (int i = 0; i < CELLS_X; i++) putCell(fb, i, j, s_lut[cellAt(s_pgx - MIDX + i, s_pgz - MIDZ + j)]);
    drawArrows(fb, s_rot < 0 ? 0 : s_rot, false);
}

// ItemMap.func_28011_a at scale 0 (one block per pixel, so one sample per pixel and the shading of S = 1). The column scan starts at the chunk's
// highest drawn block instead of the top of the world.
void Minimap::tick(const ChunkManager& cm, float pxf, float pzf, float yawDS, int dimension, u16* fb) {
    if (!enabled() || !ensure()) return;
    const int pgx = (int)floorf(pxf) + 4, pgz = (int)floorf(pzf) + 4;   // grid cell (Maps: world block + 4)
    const bool moved = pgx != s_pgx || pgz != s_pgz;
    if (moved) { recentre(pgx, pgz); s_pgx = pgx; s_pgz = pgz; }
    const int rot = rotationOf(yawDS);
    bool arrowDirty = rot != s_rot;
    s_rot = rot;
    {   // 1.2: an other player moved or turned
        OtherArrow now[Maps::MAX_OTHERS];
        int n = 0;
        if (updateOthers(now, n)) arrowDirty = true;
    }
    if (moved && fb) { drawAll(fb); arrowDirty = false; }
    const bool drawCells = fb != nullptr;

    ++s_counter;
    const bool nether = dimension < 0;
    for (int gx = pgx - REACH_X; gx <= pgx + REACH_X; gx++) {
        if ((gx & 15) != (s_counter & 15)) continue;
        int prevH = 0;
        bool havePrev = false;
        const Chunk* c = nullptr;
        int ccx = 0x7FFFFFFF, ccz = 0x7FFFFFFF;
        for (int gz = pgz - REACH_Z - 1; gz <= pgz + REACH_Z; gz++) {
            int best = 0, h = 0, waterDepth = 0;
            if (nether) {   // the held map's Nether: hashed netherrack / dirt colours, flat
                const int wx = gx - 4, wz = gz - 4;
                int hsh = wx + wz * 231871;
                hsh = hsh * hsh * 31287121 + hsh * 11;
                best = ((hsh >> 20) & 1) == 0 ? 10 : 11;
                h = 100;
            } else {
                if ((gx >> 3) != ccx || (gz >> 3) != ccz) {
                    ccx = gx >> 3; ccz = gz >> 3;
                    c = cm.getChunkByChunkCoord(ccx, ccz);
                    if (c && !c->isGenerationComplete()) c = nullptr;
                }
                if (!c) continue;
                const int xi = gx & 7, zi = gz & 7;
                int yi = c->columnTop(xi, zi);
                if (yi < 0 || yi > WorldConfig::SIZE_Y - 1) yi = WorldConfig::SIZE_Y - 1;
                BlockType t = BlockType::AIR;
                for (; yi >= 1; yi--) {
                    t = c->getBlockType(xi, yi, zi);
                    best = Maps::colorIndexOf(t);
                    if (best != 0) break;
                }
                if (best == 0) continue;
                if (isLiquidBlock(t))   // the depth of the water darkens it
                    for (int d = yi - 1; d > 0 && d > yi - 24; d--) { if (!isLiquidBlock(c->getBlockType(xi, d, zi))) break; ++waterDepth; }
                h = yi + 1;
            }
            if (!havePrev) { prevH = h; havePrev = true; }
            // Maps: v = (h - prevH) * 4 / (S + 4) + ((x + y) & 1 - 0.5) * 0.4 with S = 1, in tenths
            const int odd = (gx + gz) & 1;
            int v10 = (h - prevH) * 8 + (odd ? 2 : -2);
            int shade = v10 > 6 ? 2 : (v10 < -6 ? 0 : 1);
            if (best == 12) {
                v10 = waterDepth + odd * 2;
                shade = v10 < 5 ? 2 : (v10 > 9 ? 0 : 1);
            }
            prevH = h;
            if (gz < pgz - REACH_Z) continue;   // the first row only gives the shading of the next one
            const u8 nv = (u8)(best * 4 + shade);
            u8& cell = cellAt(gx, gz);
            if (cell == nv) continue;
            cell = nv;
            const int i = gx - pgx + MIDX, j = gz - pgz + MIDZ;
            if (!drawCells || i < 0 || i >= CELLS_X || j < 0 || j >= CELLS_Z) continue;
            if (inArrowBox(i, j)) arrowDirty = true;
            else putCell(fb, i, j, s_lut[nv]);
        }
    }
    if (arrowDirty && fb) drawArrows(fb, rot, true);
}
