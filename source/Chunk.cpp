#include <malloc.h>
#include "Chunk.h"
#include "FastDiv.h"
#include "Options.h"
#include "SignManager.h"
#include <string.h>
#include "Noise.h"
#include "Texture.h"
#include "PerlinNoise.h"
#include <nds.h>
#include <stdio.h>
#include <math.h>
#include "ChunkManager.h"
#include "Biome.h"
#include "PendingDrops.h"
#include "DisplayListBuilder.h"
#include "WorldSave.h"
#include "Profiler.h"
#include "Torch.h"
#include "Liquid.h"
#include "Lakes.h"
#include "FireModel.h"
#include "NetherGen.h"
#include "Chest.h"
#include "ChestStore.h"
#include "PartialBlocks.h"
#include "Redstone.h"
#include "Pistons.h"
#include "Trees.h"
#include "ColorMaps.h"
#include <stdlib.h>
#include <new>
#define V(v) floattov16(v)

// true mientras corre la fase de estructuras (árboles, minerales, cactus).
// Si esas escrituras caen en un chunk vecino ya completo, no se recalcula
// nada por bloque: el vecino recibe un único refresco completo, incremental.
static bool s_structureGenActive = false;
void (*Chunk::s_editHook)(int, int, int) = nullptr;
bool Chunk::s_quietRemote = false;
bool Chunk::s_naturalEdit = false;

void Chunk::noteEditSlow(int xi, int yi, int zi) {
    if (!generationComplete || loadStaging || s_structureGenActive) return;
    s_editHook(chunkX * WorldConfig::SIZE_X + xi, yi, chunkZ * WorldConfig::SIZE_Z + zi);
}

// Presupuesto de TIEMPO para reconstruir bandas, compartido por todos
// los chunks del frame (siempre se permite al menos una banda).
static u32 s_rebuildFrameStart = 0;
static bool s_rebuildDidOne = false;
// Búfer de trabajo: cada banda se arma UNA vez aquí y se copia al tamaño justo (antes se armaba dos veces: una para contar y otra para escribir).
// Si una banda no cabe (6144 words = 24 KB; una banda densa de hojas ronda 5000), se arma de nuevo directo en su búfer final.
static int s_dlAllocFailFrames = 0;
static bool s_dlRamShort = false;
static bool s_gpuCapHit = false;    // 1.1.2: drawAll cut terrain this frame (the live GPU cap)
static bool s_drawCut = false;      // 1.2: a chunk or band did not fit under the cap this frame: drawAll draws nothing farther (a clean edge)
void Chunk::noteGpuCap() { s_gpuCapHit = true; }   // 1.1.2: a list did not fit in RAM this frame: adaptDetail shrinks the full-detail / draw distance   // tras un fallo de memoria, no se reintenta ninguna banda durante unos cuadros
// 1.1: the display lists used to take the heap down to the last few KB, and then anything else that needed memory failed: the touch screen's
// background (read from NitroFS when a world starts) came out black, the pumpkin blur and file I/O could fail. They now leave DL_HEAP_RESERVE
// free. The free heap is measured (mallinfo) at most once per frame, the first time a list is allocated, and each allocation is subtracted.
static const int DL_HEAP_RESERVE = 48 * 1024;
static int s_heapFrame = -1;   // free heap bytes left for lists this frame (-1 = not measured yet)
// 1.1: diagnostics for the status line of spikes.txt: chunks drawn column by column (no LOD list) per frame, list allocations refused or
// failed, and the time spent in the column-by-column path
static int s_lodFallbackFrame = 0, s_lodFallbackMax = 0, s_dlAllocFails = 0;
static u32 s_lodFallbackTicks = 0;
void Chunk::drawStats(int& fallbackMax, int& allocFails, int& fallbackMs10) {
    fallbackMax = s_lodFallbackMax; allocFails = s_dlAllocFails; fallbackMs10 = (int)(s_lodFallbackTicks * 10u / 33514u);
    s_lodFallbackMax = 0; s_dlAllocFails = 0; s_lodFallbackTicks = 0;
}
static bool dlHeapAllows(u32 bytes) {
    if (s_heapFrame < 0) {
        struct mallinfo mi = mallinfo();
        s_heapFrame = (int)((u32)(getHeapLimit() - getHeapEnd()) + (u32)mi.fordblks);
    }
    if (s_heapFrame - (int)bytes < DL_HEAP_RESERVE) { ++s_dlAllocFails; return false; }
    s_heapFrame -= (int)bytes;
    return true;
}
static const u32 DL_SCRATCH_WORDS = 6144;
static u32 s_dlScratch[DL_SCRATCH_WORDS + 1];

static const u32 REBUILD_BUDGET_TICKS = 33514 * 4; // ~4 ms
static u32 s_rebuildBudget = REBUILD_BUDGET_TICKS;
static u32 s_lastHalfBandTicks = 0;   // 1.1: cost of the last half band built (to not start one that does not fit)   // el presupuesto de este cuadro (Governor lo recorta si el cuadro anterior se pasó)

// glCallList de libnds hace DC_FlushRange en CADA llamada; las listas se vuelcan una sola vez al armarse (flushList) y aqui solo se manda el DMA
static inline void flushList(const u32* list) { DC_FlushRange((const void*)list, (list[0] + 1) * 4); }
static inline void callListFast(const u32* list) {
    const u32 count = *list++;
    while ((DMA_CR(0) | DMA_CR(1) | DMA_CR(2) | DMA_CR(3)) & DMA_BUSY) {}
    DMA_SRC(0) = (uint32)list;
    DMA_DEST(0) = 0x4000400;
    DMA_CR(0) = DMA_FIFO | count;
    while (DMA_CR(0) & DMA_BUSY) {}
}
static int s_lodBuildsThisFrame = 0;

void Chunk::beginRebuildWindow(u32 ticks) {
    s_rebuildFrameStart = Prof::now();
    s_rebuildDidOne = false;
    s_rebuildBudget = ticks;   // the next frame's setBudgetPercent puts the normal budget back
}

bool Chunk::drawCutThisFrame() { return s_drawCut; }

void Chunk::beginRebuildFrame() {
    s_lodBuildsThisFrame = 0;
    s_drawCut = false;
    if (s_lodFallbackFrame > s_lodFallbackMax) s_lodFallbackMax = s_lodFallbackFrame;
    s_lodFallbackFrame = 0;
    if (s_dlAllocFailFrames > 0) s_dlAllocFailFrames--;
    s_heapFrame = -1;
    s_rebuildFrameStart = Prof::now();
    s_rebuildDidOne = false;
}

void Chunk::scheduleFullRefresh() {
    beginFullFaceCacheRecalc();
    initialSkyLightPending = true;
    initialSkyLightXi = 0;
    initialSkyLightZi = 0;
    skyInitPhase = 0; skyInitDir = 0;
    skyBaseReady = false;
}

using namespace WorldConfig;

void Chunk::getSaveFilenameFor(int chunkX, int chunkZ, unsigned int seed, char* outPath) {
    char base[64];
    WorldSave::getActiveWorldPath(base);
    sprintf(outPath, "%s/mc_chunk_%u_%d_%d.dat", base, seed, chunkX, chunkZ);
}

void Chunk::getSaveFilenameFor(int chunkX, int chunkZ, char* outPath) {
    char base[64];
    WorldSave::getActiveWorldPath(base);
    sprintf(outPath, "%s/mc_chunk_%d_%d.dat", base, chunkX, chunkZ);
}

void Chunk::getSaveFilename(char* outPath) const {
    getSaveFilenameFor(chunkX, chunkZ, chunkSeed, outPath);
}

static void resetTerrainCachesIfSeedChanged(unsigned int seed);

// Dimensión de los chunks que se crean y se cargan ahora (0 = superficie, -1 = Nether)
static int s_dimension = 0;
static void glowMemoRelease();
void Chunk::setDimension(int dim) {
    s_dimension = (dim == -1) ? -1 : 0;
    if (s_dimension == 0) glowMemoRelease();   // 1.1: the Nether's glowstone memo (~23 KB) is not kept on the surface
}
int Chunk::getDimension() { return s_dimension; }

Chunk::Chunk(int chunkX_, int chunkZ_, unsigned int seed) {
    chunkX = chunkX_;
    chunkZ = chunkZ_;
    chunkSeed = seed;
    createdTicks = Prof::now();
    resetTerrainCachesIfSeedChanged(seed);
    Climate::initIfSeedChanged(seed);

    Noise::setSeed(seed);
    PerlinNoise::init(seed);

    for (int xi = 0; xi < SIZE_X; xi++) {
        for (int yi = 0; yi < SIZE_Y; yi++) {
            for (int zi = 0; zi < SIZE_Z; zi++) {
                blocks[xi][yi][zi] = BlockType::AIR;
            }
        }
    }

    for (int xi = 0; xi < SIZE_X; xi++) {
        for (int zi = 0; zi < SIZE_Z; zi++) {
            columnMinY[xi][zi] = SIZE_Y;
            columnMaxY[xi][zi] = -1;
        }
    }

    genXi = 0;
    genZi = 0;
    generationComplete = false;

    structureGenPhase = 0;
    structureGenAttempt = 0;
    structureGenXi = 0;
    structureGenZi = 0;
    treesPlacedCount = 0;

    if (s_dimension == -1) { // el Nether no tiene cuevas, lagos, árboles ni menas del terreno de la superficie: va directo a lo suyo
        cavesDone = true;
        structureGenPhase = 10; // piedra luminosa, fuego y manantiales de lava antes de dar el chunk por terminado
    } else if (WorldConfig::fastWorld()) {   // 1.2: Superflat: only the 4 layers (generateColumn), then straight to closing.
        cavesDone = true;                     //       Instant: its columns, then its own features (phase 11: trees, plants), then closing
        climateReady = true;   // no climate: plains everywhere
        structureGenPhase = WorldConfig::superflat() ? 5 : 11;
    }
}

static int s_dlTotalBytes = 0; // memoria total ocupada por display lists de todos los chunks

int Chunk::getDisplayListBytes() { return s_dlTotalBytes; }

void Chunk::freeLodList() {
    if (dlLod) s_dlTotalBytes -= (int)((dlLod[0] + 1) * 4);
    delete[] dlLod;
    dlLod = nullptr;
    dlLodVerts = 0;
    lodDirty = true;
}

static const Chunk* s_lakeOwner = nullptr;   // chunk que tiene en Lakes::res un lago calculado y sin escribir
static bool s_lakeWait = false;              // 1.1.2: the last update only waited for s_lakeOwner
const Chunk* Chunk::lakeOwner() { return s_lakeOwner; }
bool Chunk::takeLakeWait() { const bool w = s_lakeWait; s_lakeWait = false; return w; }

Chunk::~Chunk() {
    if (s_lakeOwner == this) s_lakeOwner = nullptr;
    freeLodList();
    for (int b = 0; b < DL_BAND_COUNT; b++) {
        if (dlBands[b]) s_dlTotalBytes -= (int)((dlBands[b][0] + 1) * 4);
        delete[] dlBands[b];
        if (dlBands2[b]) s_dlTotalBytes -= (int)((dlBands2[b][0] + 1) * 4);
        delete[] dlBands2[b];
    }
}

void Chunk::freeDisplayLists() {
    for (int b = 0; b < DL_BAND_COUNT; b++) {
        if (dlBands[b] && s_heapFrame >= 0) s_heapFrame += (int)((dlBands[b][0] + 1) * 4);   // 1.1: free again for this frame's lists
        if (dlBands2[b] && s_heapFrame >= 0) s_heapFrame += (int)((dlBands2[b][0] + 1) * 4);
        if (dlBands[b]) s_dlTotalBytes -= (int)((dlBands[b][0] + 1) * 4);
        delete[] dlBands[b];
        dlBands[b] = nullptr;
        dlBandVertCount[b] = 0;
        if (dlBands2[b]) s_dlTotalBytes -= (int)((dlBands2[b][0] + 1) * 4);
        delete[] dlBands2[b];
        dlBands2[b] = nullptr;
        dlBandVertCount2[b] = 0;
    }
    displayListEverBuilt = false;
    markDisplayListDirty();
    displayListRebuildBand = 0;
    displayListRebuildHalf = 0;
    displayListDirtyDuringRebuild = false;
}

static u32 s_heavyFrameStart = 0;
static bool s_heavyDidOne = false;
static const u32 HEAVY_BUDGET_TICKS = 33514 * 6; // ~6 ms
static u32 s_heavyBudget = HEAVY_BUDGET_TICKS;

void Chunk::setBudgetPercent(int percent) {
    s_heavyBudget = HEAVY_BUDGET_TICKS / 100 * (u32)percent;
    s_rebuildBudget = REBUILD_BUDGET_TICKS / 100 * (u32)percent;
}

void Chunk::beginHeavyFrame() {
    s_heavyFrameStart = Prof::now();
    s_heavyDidOne = false;
}

// 1.1: true if a piece of work estimated at `estimate` ticks still fits in this frame's heavy budget (the first piece always fits)
static bool heavyFits(u32 estimate) {
    return !s_heavyDidOne || (Prof::now() - s_heavyFrameStart) + estimate < s_heavyBudget * (u32)WorldConfig::budgetMul();
}

// 1.1: a cheap generation step may be followed by the next one in the same frame while less than half of the budget is spent
static bool heavyHalfLeft() {
    return (Prof::now() - s_heavyFrameStart) < s_heavyBudget * (u32)WorldConfig::budgetMul() / 2;
}

bool Chunk::heavyBudgetBoosted() { return s_heavyBudget > HEAVY_BUDGET_TICKS; }

bool Chunk::heavyBudgetLeft() {
    return !s_heavyDidOne || (Prof::now() - s_heavyFrameStart) < s_heavyBudget * (u32)WorldConfig::budgetMul();   // modo dsi: el doble de tiempo por cuadro
}

static const u32 POLYFMT_CULLED    = POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG;
static const u32 POLYFMT_BOTHSIDES = POLY_ALPHA(31) | POLY_CULL_NONE  | POLY_FOG;
static const u32 POLYFMT_WATER     = POLY_ALPHA(22) | POLY_CULL_NONE  | POLY_FOG | POLY_ID(22);   // agua translucida

// 1.1: what a patch grid cell holds is a pure function of the cell (and the seed): it is decoded once and remembered, instead of five
// hashes for each of the 9 cells around every column (576 per chunk). The float values stored are computed by the same expressions.
struct PatchCell { int gx, gz; unsigned seed; u8 cand; float radius, centerX, centerZ; };
static const PatchCell& patchCellAt(int gx, int gz) {
    static PatchCell tab[64];
    static bool init = false;
    if (!init) { for (int i = 0; i < 64; i++) tab[i].gx = 0x7FFFFFFF; init = true; }
    const unsigned seed = Noise::hashInt(0, 0, 0);   // changes with the world seed (Noise::setSeed)
    PatchCell& c = tab[((gx & 7) << 3) | (gz & 7)];
    if (c.gx == gx && c.gz == gz && c.seed == seed) return c;
    c.gx = gx; c.gz = gz; c.seed = seed; c.cand = 0;
    const float GRID_SIZE = 12.0f;
    if (umodc<100>(Noise::hashInt(gx, gz, 210)) >= 15) return c;
    const unsigned int typeRoll = umodc<3>(Noise::hashInt(gx, gz, 211));
    if (typeRoll == 0) return c;   // aquí había charcos de agua: ahora el agua sale de los lagos (WorldGenLakes)
    c.cand = (u8)typeRoll;          // 1 = arena, 2 = grava
    const unsigned int radiusRoll = umodc<5>(Noise::hashInt(gx, gz, 212));
    c.radius = 2.0f + (float)radiusRoll;
    const unsigned int offsetXRoll = umodc<12>(Noise::hashInt(gx, gz, 213));   // GRID_SIZE
    const unsigned int offsetZRoll = umodc<12>(Noise::hashInt(gx, gz, 214));
    c.centerX = gx * GRID_SIZE + offsetXRoll;
    c.centerZ = gz * GRID_SIZE + offsetZRoll;
    return c;
}

static bool getPatchAt(float globalXi, float globalZi, BlockType& outType) {
    const float GRID_SIZE = 12.0f;

    int centerGridX = (int)floorf(globalXi / GRID_SIZE);
    int centerGridZ = (int)floorf(globalZi / GRID_SIZE);

    bool found = false;
    float bestDistSq = 0.0f;
    BlockType bestType = BlockType::AIR;
    bool haveEdge = false;
    float edgeNoise = 0.0f;

    for (int gx = centerGridX - 1; gx <= centerGridX + 1; gx++) {
        for (int gz = centerGridZ - 1; gz <= centerGridZ + 1; gz++) {
            const PatchCell& pc = patchCellAt(gx, gz);
            if (!pc.cand) continue;
            BlockType candidateType = (pc.cand == 1) ? BlockType::SAND : BlockType::GRAVEL;
            const float radius = pc.radius;
            const float centerX = pc.centerX, centerZ = pc.centerZ;

            float dx = globalXi - centerX;
            float dz = globalZi - centerZ;
            float distSq = dx * dx + dz * dz;
            // 1.1: the effective radius is at most 6 * 1.3 = 7.8, so farther than 11 blocks it is "bien afuera" for sure
            if (distSq > 121.0f) continue;
            float dist = sqrtf(distSq);

            if (!haveEdge) { edgeNoise = Noise::valueNoise2D(globalXi * 0.4f, globalZi * 0.4f); haveEdge = true; }   // the same for every cell
            float radiusMultiplier = 0.7f + edgeNoise * 0.6f;
            float effectiveRadius = radius * radiusMultiplier;

            const float TRANSITION_BAND = 3.0f; // ancho de la franja de mezcla

            bool inside;
            if (dist <= effectiveRadius - TRANSITION_BAND) {
                inside = true; // bien adentro, siempre parche
            } else if (dist > effectiveRadius + TRANSITION_BAND) {
                inside = false; // bien afuera, nunca parche
            } else {
                float t = (dist - (effectiveRadius - TRANSITION_BAND)) / (TRANSITION_BAND * 2.0f);
                unsigned int ditherRoll = umodc<100>(Noise::hashInt((int)(globalXi * 4), (int)(globalZi * 4), 220));

                // Suavizamos la curva de probabilidad (t elevado a una
                // potencia menor que 1) para que la mezcla se sienta
                // más pareja en toda la franja, no solo cerca del centro
                float softT = sqrtf(t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t));
                inside = (float)ditherRoll > softT * 100.0f;
            }

            if (inside) {
                if (!found || distSq < bestDistSq) {
                    found = true;
                    bestDistSq = distSq;
                    bestType = candidateType;
                }
            }
        }
    }

    if (found) {
        outType = bestType;
        return true;
    }
    return false;
}

void Chunk::continueDisplayListRebuild(const ChunkManager* manager, int* rebuildBandBudget) {
    if (s_dlAllocFailFrames > 0) return;
    int processed = 0;
    while (displayListRebuildBand < DL_BAND_COUNT && processed < DL_REBUILD_BANDS_PER_CALL &&
           (!rebuildBandBudget || *rebuildBandBudget > 0)) {
        // Presupuesto de TIEMPO compartido por todos los chunks del frame
        if (s_rebuildDidOne && Prof::now() - s_rebuildFrameStart > s_rebuildBudget) break;

        int band = displayListRebuildBand;
        const int half = displayListRebuildHalf;   // 0 = mitad x baja, 1 = mitad x alta (en la proxima vuelta del bucle / del cuadro)
        u32**  dst      = half ? dlBands2 : dlBands;
        int*   dstVerts = half ? dlBandVertCount2 : dlBandVertCount;
        const int xBegin = half ? SIZE_X / 2 : 0;
        const int xEnd   = half ? SIZE_X : SIZE_X / 2;
        if (half == 0 && !bandDirty.v[band]) { displayListRebuildBand++; continue; }   // banda limpia: no se toca

        // Banda vacía (aire puro): se resuelve gratis, sin gastar presupuesto
        int bandStart = band * DL_BAND_HEIGHT;
        int bandEnd = bandStart + DL_BAND_HEIGHT - 1;
        bool hasContent = false;
        for (int xi = xBegin; xi < xEnd && !hasContent; xi++) {
            for (int zi = 0; zi < SIZE_Z; zi++) {
                if (columnMaxY[xi][zi] >= bandStart && columnMinY[xi][zi] <= bandEnd) {
                    hasContent = true;
                    break;
                }
            }
        }
        // 1.1: a half band is built whole; do not start one that will not fit in what is left of the frame budget (estimated from the
        // previous one). Before, the last half band of a frame could take the rebuild from 4 to 10-12 ms.
        if (hasContent && s_rebuildDidOne && Prof::now() - s_rebuildFrameStart + s_lastHalfBandTicks > s_rebuildBudget) break;
        if (half == 0) bandDirty.v[band] = 0;   // se limpia antes de armarla: si algo la ensucia mientras tanto, queda marcada otra vez
        const u32 halfStart = Prof::now();

        // 1.1.2: the old list is freed only once the new one has its memory (or the band is empty): a band that does not fit keeps its
        // old image instead of leaving a hole, and the frame's RAM shortage shrinks the distance (adaptDetail) until it fits
        const int oldBytes = dst[band] ? (int)((dst[band][0] + 1) * 4) : 0;
        auto freeOld = [&](bool credit) {   // credit: give its bytes back to this frame's heap count (not when the new list already counted them)
            if (dst[band]) { s_dlTotalBytes -= oldBytes; if (credit && s_heapFrame >= 0) s_heapFrame += oldBytes; }
            delete[] dst[band];
            dst[band] = nullptr;
            dstVerts[band] = 0;
        };

        if (!hasContent) {
            freeOld(true);
            if (half == 0) { displayListRebuildHalf = 1; } else { displayListRebuildHalf = 0; displayListRebuildBand++; }
            continue;
        }

        // Media banda con contenido: se construye ENTERA en esta llamada (atómica), en una sola pasada sobre el búfer de trabajo
        DisplayListBuilder scratch(s_dlScratch, DL_SCRATCH_WORDS);
        buildBandGeometry(scratch, band, manager, xBegin, xEnd);
        u32 bodyWords = scratch.finish();

        if (bodyWords == 0) freeOld(true);
        if (bodyWords > 0) {
            // the reserve is checked for the growth only (the old list is freed right after), as when it was freed first
            const int growth = (int)((1 + bodyWords) * 4) - oldBytes;
            u32* buf = (growth <= 0 || dlHeapAllows((u32)growth)) ? new (std::nothrow) u32[1 + bodyWords] : nullptr;
            if (!buf) {   // sin memoria: se reintenta la misma banda, pero no en cada cuadro ni desde cada chunk (cada intento arma la banda entera)
                bandDirty.v[band] = 1;
                displayListRebuildHalf = 0;
                s_rebuildDidOne = true;
                s_dlAllocFailFrames = 30;
                s_dlRamShort = true;   // 1.1.2: the old list stays drawn; the distance shrinks so far lists are freed
                break;
            }
            freeOld(false);
            if (!scratch.overflowed()) {
                memcpy(buf, s_dlScratch, (1 + bodyWords) * sizeof(u32)); // la palabra 0 ya trae el tamaño
                flushList(buf);
                dstVerts[band] = (int)scratch.getVertexCount();
            } else {
                DisplayListBuilder writer(buf);   // no cupo: se arma otra vez, directo en el búfer de tamaño justo
                buildBandGeometry(writer, band, manager, xBegin, xEnd);
                writer.finish();
                flushList(buf);
                dstVerts[band] = (int)writer.getVertexCount();
            }
            dst[band] = buf;
            s_dlTotalBytes += (int)((1 + bodyWords) * 4);
        }
        s_lastHalfBandTicks = Prof::now() - halfStart;

        s_rebuildDidOne = true;
        if (half == 0) {
            displayListRebuildHalf = 1;   // la otra mitad en la proxima iteracion (si el presupuesto de tiempo no alcanza, queda para el proximo cuadro)
            continue;
        }
        displayListRebuildHalf = 0;
        displayListRebuildBand++;
        processed++;
        s_rebuildDidOne = true;
        if (rebuildBandBudget) (*rebuildBandBudget)--;
    }

    if (displayListRebuildBand >= DL_BAND_COUNT) {
        bool anyDirty = false;   // ¿algo ensució una banda mientras se recorría? se vuelve a pasar solo por esas
        for (int b = 0; b < DL_BAND_COUNT; b++) if (bandDirty.v[b]) { anyDirty = true; break; }
        displayListDirtyDuringRebuild = false;
        if (anyDirty) {
            displayListRebuildBand = 0;
        } else {
            displayListDirty = false;
            displayListRebuildBand = 0;
            if (!displayListEverBuilt) Prof::chunkVisible(Prof::now() - createdTicks);   // 1.1: generation statistics
            displayListEverBuilt = true;
        }
    }
}

// Altura del terreno base de una columna (sin cuevas, menas ni árboles). Es la misma fórmula para generateColumn y para los
// lagos, con una caché: el ruido es caro y los lagos miran una región de 16x16 que comparten varios chunks.
// ---- LÍMITES DE VEGETACIÓN POR CHUNK DE 8 x 8 (lo que más pesa al dibujar y al generar; subilos o bajalos según la DS) ----
// El original tiene unos 2 árboles, 30 matas de pasto alto en llanura y unas pocas flores por chunk de este tamaño.
static const int MAX_TREES_PER_CHUNK = 3;      // árboles (con sus copas, lo más caro)
static const int MAX_TALLGRASS_PER_CHUNK = 10; // matas de pasto alto
static const int MAX_FLOWERS_PER_CHUNK = 4;    // flores (diente de león y rosa)

static const int TERRAIN_SEA_LEVEL = 38;

// Generator 1 relief: fbmNoise2D is about -1..1, this makes it use the whole +-HEIGHT_RANGE band while only 1-3% of the columns reach the clamp
// (the original octaveNoise2D reached +-35, so 91% of the columns sat exactly on the clamp: flat plateaus at 50 and flat basins at 30).
static const float TERRAIN_GEN1_RELIEF = 3.4f;

static int terrainHeightFrom(int gx, int gz, float biomeValue) {
    const bool gen1 = WorldConfig::terrainGen() >= 1;
    const int BASE_HEIGHT = gen1 ? 42 : 40;
    const int HEIGHT_RANGE = 10;
    const int OCEAN_BASE_HEIGHT = 30;
    const float NOISE_SCALE = 0.2f;
    const float OCEAN_THRESHOLD = 0.25f;
    const float TRANSITION_WIDTH = 0.08f;

    float perlinRaw;
    if (gen1) perlinRaw = PerlinNoise::fbmNoise2D((float)gx * NOISE_SCALE, (float)gz * NOISE_SCALE) * TERRAIN_GEN1_RELIEF;
    else {
        // 1.2: generator 0 sits on the +-1 clamp in ~86 % of the columns (the raw noise reaches +-35). An integer estimate (error < 0.26
        // measured; 0.6 trusted) decides those without the 6 float octaves; only columns near the clamp compute the float value, so the
        // heights are exactly the same as before.
        const int e = (gx > -(1 << 20) && gx < (1 << 20) && gz > -(1 << 20) && gz < (1 << 20)) ? PerlinNoise::retroOctaveQ12(gx, gz) : 0;
        if (e > 6554) perlinRaw = 1.0f;          // > 1.6
        else if (e < -6554) perlinRaw = -1.0f;
        else perlinRaw = PerlinNoise::octaveNoise2D((float)gx * NOISE_SCALE, (float)gz * NOISE_SCALE);
    }
    float noiseValue = perlinRaw;
    if (noiseValue > 1.0f) noiseValue = 1.0f;
    if (noiseValue < -1.0f) noiseValue = -1.0f;

    int base;
    if (biomeValue < OCEAN_THRESHOLD - TRANSITION_WIDTH) {
        base = OCEAN_BASE_HEIGHT;
    } else if (biomeValue > OCEAN_THRESHOLD + TRANSITION_WIDTH) {
        base = BASE_HEIGHT;
    } else {
        float t = (biomeValue - (OCEAN_THRESHOLD - TRANSITION_WIDTH)) / (TRANSITION_WIDTH * 2.0f);
        base = OCEAN_BASE_HEIGHT + (int)(t * (BASE_HEIGHT - OCEAN_BASE_HEIGHT));
    }
    return base + (int)(noiseValue * HEIGHT_RANGE);
}

// 1.1, terrain generator 2: terrainHeightFrom of generator 1 in integers (PerlinNoise::terrainReliefQ12, Noise::biomeNoiseQ12): the same
// ocean basins, transition band, base height 42 and +-10 relief, no software float.
static int terrainHeightV2(int gx, int gz) {
    const int bv = Noise::biomeNoiseQ12(gx, gz);
    int n = PerlinNoise::terrainReliefQ12(gx, gz);
    if (n > 4096) n = 4096;
    if (n < -4096) n = -4096;
    const int LO = 1024 - 328, HI = 1024 + 328;   // OCEAN_THRESHOLD -+ TRANSITION_WIDTH (0.25 -+ 0.08)
    const int base = bv < LO ? 30 : bv > HI ? 42 : 30 + (bv - LO) * 12 / (HI - LO);
    return base + n * 10 / 4096;
}

static struct HeightCache {
    s32 tx[48 * 48];
    s32 tz[48 * 48];
    u8 h[48 * 48];
    HeightCache() { for (int i = 0; i < 48 * 48; i++) { tx[i] = 0x7FFFFFFF; tz[i] = 0; h[i] = 0; } }
} s_heightCache;

// DSi mode (7 x 7 chunks = 56 columns): the 48 x 48 table above was made for the DS windows (up to 5 x 5 = 40 columns), so on the DSi two columns 48 apart
// (the east and west edge of the window) evicted each other, and every lookup did four integer divisions. In DSi mode a 64 x 64 table is used instead:
// a power of two, so the index is a mask (no division) and the whole window fits. It is allocated only there (36 KB), so the DS keeps its RAM.
// 1.1: 128 x 128 (147 KB) and used on any DSi (the dsi window has radius 5 = 88 columns; switching modes keeps the table)
static const int BIG_SIDE = 128, BIG_SHIFT = 7, BIG_MASK = 127;
struct HeightCacheBig {
    s32 tx[BIG_SIDE * BIG_SIDE];
    s32 tz[BIG_SIDE * BIG_SIDE];
    u8 h[BIG_SIDE * BIG_SIDE];
};
static HeightCacheBig* s_heightBig = nullptr;
static bool s_heightBigFailed = false;
static void clearHeightBig() {
    if (!s_heightBig) return;
    for (int i = 0; i < BIG_SIDE * BIG_SIDE; i++) { s_heightBig->tx[i] = 0x7FFFFFFF; s_heightBig->tz[i] = 0; s_heightBig->h[i] = 0; }
}

static int s_heightGen = 0;   // generator version the cached heights belong to
static void clearHeightCache() {
    for (int i = 0; i < 48 * 48; i++) { s_heightCache.tx[i] = 0x7FFFFFFF; s_heightCache.tz[i] = 0; s_heightCache.h[i] = 0; }
    clearHeightBig();
    s_heightGen = WorldConfig::terrainGen();
}

static int terrainHeightCached(int gx, int gz, const float* biomeValue) {
    if (s_heightGen != WorldConfig::terrainGen()) clearHeightCache();   // another world with another generator version: the cached heights are stale
    if (isDSiMode()) {   // DSi: big table (see HeightCacheBig); if the allocation ever fails the small table below keeps working
        if (!s_heightBig && !s_heightBigFailed) {
            s_heightBig = new (std::nothrow) HeightCacheBig;
            if (s_heightBig) clearHeightBig(); else s_heightBigFailed = true;
        }
        if (s_heightBig) {
            const int j = ((gx & BIG_MASK) << BIG_SHIFT) | (gz & BIG_MASK);
            if (s_heightBig->tx[j] == gx && s_heightBig->tz[j] == gz) return s_heightBig->h[j];
            int hj;
            if (s_heightGen >= 2) hj = terrainHeightV2(gx, gz);
            else {
                float bvj = biomeValue ? *biomeValue
                                       : Noise::biomeNoise2D((float)gx * BiomeConfig::BIOME_NOISE_SCALE, (float)gz * BiomeConfig::BIOME_NOISE_SCALE);
                hj = terrainHeightFrom(gx, gz, bvj);
            }
            s_heightBig->tx[j] = gx;
            s_heightBig->tz[j] = gz;
            s_heightBig->h[j] = (u8)(hj < 0 ? 0 : (hj > 255 ? 255 : hj));
            return hj;
        }
    }
    // 1.1: the same slot as ((g % 48) + 48) % 48, as an unsigned modulo by a constant (FastDiv.h, no division call); 48 << 20 keeps
    // every coordinate under 50 million blocks positive and is a multiple of 48, so the result does not change
    int i = (int)umodc<48>((unsigned)(gx + (48 << 20))) * 48 + (int)umodc<48>((unsigned)(gz + (48 << 20)));
    if (s_heightCache.tx[i] == gx && s_heightCache.tz[i] == gz) return s_heightCache.h[i];
    int h;
    if (s_heightGen >= 2) h = terrainHeightV2(gx, gz);
    else {
        float bv = biomeValue ? *biomeValue
                              : Noise::biomeNoise2D((float)gx * BiomeConfig::BIOME_NOISE_SCALE, (float)gz * BiomeConfig::BIOME_NOISE_SCALE);
        h = terrainHeightFrom(gx, gz, bv);
    }
    s_heightCache.tx[i] = gx;
    s_heightCache.tz[i] = gz;
    s_heightCache.h[i] = (u8)(h < 0 ? 0 : (h > 255 ? 255 : h));
    return h;
}

// ---- Nether (terreno reducido: NetherGen.h) ----
static struct NetherColCache {
    s32 tx[40 * 40];
    s32 tz[40 * 40];
    NetherGen::Col c[40 * 40];
    NetherColCache() { reset(); }
    void reset() { for (int i = 0; i < 40 * 40; i++) { tx[i] = 0x7FFFFFFF; tz[i] = 0; c[i].floorTop = 0; c[i].ceilBottom = 0; c[i].pillar = 0; c[i].surface = 0; } }
} s_netherCache;

// Same story as the height cache: 40 x 40 columns (5 x 5 chunks) is the DS window; the DSi window is 56 columns wide. 64 x 64, DSi only (56 KB), mask index.
struct NetherColCacheBig {
    s32 tx[BIG_SIDE * BIG_SIDE];
    s32 tz[BIG_SIDE * BIG_SIDE];
    NetherGen::Col c[BIG_SIDE * BIG_SIDE];
};
static NetherColCacheBig* s_netherBig = nullptr;
static bool s_netherBigFailed = false;
static void clearNetherBig() {
    if (!s_netherBig) return;
    for (int i = 0; i < BIG_SIDE * BIG_SIDE; i++) { s_netherBig->tx[i] = 0x7FFFFFFF; s_netherBig->tz[i] = 0; s_netherBig->c[i].floorTop = 0; s_netherBig->c[i].ceilBottom = 0; s_netherBig->c[i].pillar = 0; s_netherBig->c[i].surface = 0; }
}

static const NetherGen::Col& netherColumnAt(int gx, int gz) {
    if (isDSiMode()) {
        if (!s_netherBig && !s_netherBigFailed) {
            s_netherBig = new (std::nothrow) NetherColCacheBig;
            if (s_netherBig) clearNetherBig(); else s_netherBigFailed = true;
        }
        if (s_netherBig) {
            const int j = ((gx & BIG_MASK) << BIG_SHIFT) | (gz & BIG_MASK);
            if (s_netherBig->tx[j] != gx || s_netherBig->tz[j] != gz) {
                s_netherBig->c[j] = NetherGen::computeColumn(gx, gz);
                s_netherBig->tx[j] = gx;
                s_netherBig->tz[j] = gz;
            }
            return s_netherBig->c[j];
        }
    }
    int i = (int)umodc<40>((unsigned)(gx + (40 << 20))) * 40 + (int)umodc<40>((unsigned)(gz + (40 << 20)));   // 1.1: see terrainHeightCached
    if (s_netherCache.tx[i] != gx || s_netherCache.tz[i] != gz) {
        s_netherCache.c[i] = NetherGen::computeColumn(gx, gz);
        s_netherCache.tx[i] = gx;
        s_netherCache.tz[i] = gz;
    }
    return s_netherCache.c[i];
}

static unsigned int s_cacheSeed = 0;
static bool s_cacheSeedKnown = false;
static void resetTerrainCachesIfSeedChanged(unsigned int seed) {
    if (s_cacheSeedKnown && s_cacheSeed == seed) return;
    s_cacheSeed = seed;
    s_cacheSeedKnown = true;
    s_netherCache.reset();
    clearNetherBig();
    NetherGen::resetLattice();
    clearHeightCache();
}

namespace {
    // Terreno base del Nether como función pura (para mirar a los chunks vecinos sin generarlos)
    struct NetherTerrain {
        BlockType type(int x, int y, int z) const { return NetherGen::baseType(netherColumnAt(x, z), x, y, z); }
        bool isAir(int x, int y, int z) const { return type(x, y, z) == BlockType::AIR; }
    };
}

void Chunk::generateNetherColumn(int xi, int zi) {
    const int gx = chunkX * SIZE_X + xi, gz = chunkZ * SIZE_Z + zi;
    const NetherGen::Col col = netherColumnAt(gx, gz);
    biomeColumn[xi][zi] = BiomeType::GENERIC;
    for (int yi = 0; yi < SIZE_Y; yi++) blocks[xi][yi][zi] = NetherGen::baseType(col, gx, yi, gz);
    highestGeneratedY = SIZE_Y - 1;

    // updateFaceCache fija también los límites de la columna; basta con las celdas que no están enterradas entre sólidos
    for (int yi = 0; yi < SIZE_Y; yi++) {
        BlockType t = blocks[xi][yi][zi];
        if (t == BlockType::AIR) continue;
        bool buried = yi > 0 && yi < SIZE_Y - 1 && isMaterialSolid(blocks[xi][yi - 1][zi]) && isMaterialSolid(blocks[xi][yi + 1][zi]);
        if (!buried) updateFaceCache(xi, yi, zi, nullptr);
    }
}

// Flores y pasto alto en grupos: WorldGenFlowers (64 intentos alrededor de un punto) y WorldGenTallGrass (128 intentos, partiendo de
// la superficie), con las cantidades de ChunkProviderGenerate.populate para un chunk de 16x16 repartidas en chunks de 8x8. Un grupo puede
// alcanzar este chunk desde los 3x3 chunks de alrededor: cada uno se evalúa con su propio azar, sin mirar los chunks vecinos (la altura
// de la superficie sale de la función pura del terreno) y solo se escribe lo que cae aquí, así los grupos no se cortan en la frontera.
// La Beta pone la nieve después de las plantas: en la taiga, una planta reemplaza a la capa de nieve de su celda.
static const int TALLGRASS_CLUSTER_PERCENT = 100; // 100 = todos los grupos del original; los topes de arriba son los que limitan

// Mazmorras (WorldGenDungeons): sala de cobblestone de 5x5 y 4 de alto por dentro con spawner al centro y cofres, solo bajo tierra (cuevas).
// El generador trabaja por chunks de 8x8 sin poder contar con los vecinos, asi que solo se hacen las que caben enteras en este chunk:
// la mas chica del original (radio 2, caja de 7x7) con centro en x, z de 3 o 4. Los cofres llevan el botin de WorldGenDungeons y el
// spawner es decorativo (aun no hay monstruos).
static const int DUNGEON_ATTEMPTS = 6;   // intentos por chunk de 8x8 (el original: 8 por chunk de 16x16 en un rango mucho mas ancho); subir para mas mazmorras
static const int DUNGEON_HEIGHT   = 3;   // var6 del original: el interior va de y a y+3 (4 de alto) y el techo en y+4

// WorldGenDungeons.pickCheckLootItem + el relleno del cofre: 8 intentos, cada uno elige una casilla al azar de las 27 (puede pisar la anterior)
static void fillDungeonChest(Lakes::JRandom& rng, int gx, int gy, int gz) {
    if (ChestStore::find(gx, gy, gz)) return;   // ya existe (mundo regenerado): no se vuelve a llenar
    if (ChestStore::usedCount() >= ChestStore::MAX_CHESTS - 16) return;   // deja sitio a los cofres del jugador (la tabla es de 64)
    ChestData* cd = ChestStore::findOrCreate(gx, gy, gz);
    if (!cd) return;
    for (int n = 0; n < 8; n++) {
        BlockType t = BlockType::AIR; int cnt = 1;
        switch (rng.nextInt(11)) {
            case 0:  t = BlockType::SADDLE; break;
            case 1:  t = BlockType::IRON_INGOT; cnt = rng.nextInt(4) + 1; break;
            case 2:  t = BlockType::BREAD; break;
            case 3:  t = BlockType::WHEAT; cnt = rng.nextInt(4) + 1; break;
            case 4:  t = BlockType::GUNPOWDER; cnt = rng.nextInt(4) + 1; break;
            case 5:  t = BlockType::STRING; cnt = rng.nextInt(4) + 1; break;
            case 6:  t = BlockType::BUCKET; break;
            case 7:  if (rng.nextInt(100) == 0) t = BlockType::GOLDEN_APPLE; break;
            case 8:  if (rng.nextInt(2) == 0) { t = BlockType::REDSTONE; cnt = rng.nextInt(4) + 1; } break;
            case 9:  if (rng.nextInt(10) == 0) t = (rng.nextInt(2) == 0) ? BlockType::RECORD_13 : BlockType::RECORD_CAT; break;
            case 10: t = BlockType::DYE_COCOA; break;
            default: break;
        }
        int slot = rng.nextInt(ChestStore::SLOTS);
        if (t == BlockType::AIR) continue;
        cd->slot[slot].type = (u8)t; cd->slot[slot].count = (u8)cnt; cd->slot[slot].durability = 0;
    }
}

void Chunk::generateDungeons(const ChunkManager* manager) {
    Lakes::JRandom rng(((long long)Noise::hashInt(chunkX, chunkZ, 7300) << 20) ^ (long long)Noise::hashInt(chunkZ + 29, chunkX - 29, 7400));
    const int R = 2;   // radio interior en x y z
    auto solidAt = [&](int xi, int yi, int zi) {
        BlockType t = blocks[xi][yi][zi];
        return t != BlockType::AIR && isLightOpaque(t) && !isLiquidBlock(t);
    };
    for (int attempt = 0; attempt < DUNGEON_ATTEMPTS; attempt++) {
        int cx = 3 + rng.nextInt(2);
        int cz = 3 + rng.nextInt(2);
        int cy = 5 + rng.nextInt(70);
        if (cy + DUNGEON_HEIGHT + 3 >= SIZE_Y) continue;

        // suelo y techo macizos en toda la caja; entre 1 y 5 aberturas al nivel del suelo en el perimetro
        bool ok = true;
        int openings = 0;
        for (int x = cx - R - 1; x <= cx + R + 1 && ok; x++)
            for (int y = cy - 1; y <= cy + DUNGEON_HEIGHT + 1 && ok; y++)
                for (int z = cz - R - 1; z <= cz + R + 1; z++) {
                    if ((y == cy - 1 || y == cy + DUNGEON_HEIGHT + 1) && !solidAt(x, y, z)) { ok = false; break; }
                    bool edge = (x == cx - R - 1 || x == cx + R + 1 || z == cz - R - 1 || z == cz + R + 1);
                    if (edge && y == cy && blocks[x][y][z] == BlockType::AIR && blocks[x][y + 1][z] == BlockType::AIR) openings++;
                }
        if (!ok || openings < 1 || openings > 5) continue;

        // sala: paredes y suelo de cobblestone (el suelo, 3/4 musgoso; el techo se queda con la piedra natural ya comprobada); lo que no es macizo en una pared queda de aire
        for (int x = cx - R - 1; x <= cx + R + 1; x++)
            for (int y = cy + DUNGEON_HEIGHT; y >= cy - 1; y--)
                for (int z = cz - R - 1; z <= cz + R + 1; z++) {
                    bool wall = (x == cx - R - 1 || x == cx + R + 1 || z == cz - R - 1 || z == cz + R + 1 || y == cy - 1);
                    if (!wall) { setBlockDirect(x, y, z, BlockType::AIR, manager); continue; }
                    if (y >= 1 && !solidAt(x, y - 1, z)) { setBlockDirect(x, y, z, BlockType::AIR, manager); continue; }
                    if (solidAt(x, y, z)) {
                        bool mossy = (y == cy - 1) && rng.nextInt(4) != 0;
                        setBlockDirect(x, y, z, mossy ? BlockType::MOSSY_COBBLESTONE : BlockType::COBBLESTONE, manager);
                    }
                }

        // cofres vacios: 2 rondas de 3 intentos, sobre aire con exactamente una pared maciza al lado
        for (int round = 0; round < 2; round++) {
            for (int t = 0; t < 3; t++) {
                int x = cx + rng.nextInt(2 * R + 1) - R;
                int z = cz + rng.nextInt(2 * R + 1) - R;
                if (blocks[x][cy][z] != BlockType::AIR) continue;
                int walls = 0;
                if (blocks[x - 1][cy][z] != BlockType::AIR && solidAt(x - 1, cy, z)) walls++;
                if (blocks[x + 1][cy][z] != BlockType::AIR && solidAt(x + 1, cy, z)) walls++;
                if (blocks[x][cy][z - 1] != BlockType::AIR && solidAt(x, cy, z - 1)) walls++;
                if (blocks[x][cy][z + 1] != BlockType::AIR && solidAt(x, cy, z + 1)) walls++;
                if (walls != 1) continue;
                setBlockDirect(x, cy, z, BlockType::CHEST, manager);
                fillDungeonChest(rng, chunkX * SIZE_X + x, cy, chunkZ * SIZE_Z + z);
                break;
            }
        }

        setBlockDirect(cx, cy, cz, BlockType::MOB_SPAWNER, manager);
        liquidMetaSet(cx, cy, cz, (int)(Noise::hashInt(chunkX * SIZE_X + cx, cy, chunkZ * SIZE_Z + cz) % 4u) == 0 ? 1 : ((int)(Noise::hashInt(chunkX * SIZE_X + cx, cy, chunkZ * SIZE_Z + cz) % 4u) == 3 ? 2 : 0));   // WorldGenDungeons.pickMobSpawner: 1/4 esqueleto (1), 2/4 zombi (0), 1/4 arana (2); va en la metadata (sale de la semilla)
    }
}

bool Chunk::generatePlantClusters(const ChunkManager* manager) {
    const int step = structureGenAttempt;
    if (step >= 9) return true;

    const int srcX = chunkX - 1 + (step % 3), srcZ = chunkZ - 1 + (step / 3);
    const int SEA_LEVEL = TERRAIN_SEA_LEVEL;

    // el bioma del chunk de origen decide las cantidades (en el original, el del centro del chunk)
    float centerT, centerH;
    Climate::rawCached(srcX * SIZE_X + SIZE_X / 2, srcZ * SIZE_Z + SIZE_Z / 2, centerT, centerH);
    BiomeType biome = Climate::biomeFor(centerT, centerH);
    int yellowPer16 = 0, grassPer16 = 0;   // ChunkProviderGenerate.populate, por chunk de 16 x 16
    switch (biome) {
        case BiomeType::FOREST:          yellowPer16 = 2; grassPer16 = 2;  break;
        case BiomeType::SEASONAL_FOREST: yellowPer16 = 4; grassPer16 = 2;  break;
        case BiomeType::RAINFOREST:      yellowPer16 = 0; grassPer16 = 10; break;
        case BiomeType::TAIGA:           yellowPer16 = 2; grassPer16 = 1;  break;
        case BiomeType::PLAINS:          yellowPer16 = 3; grassPer16 = 10; break;
        default: break;                                                      // el resto: nada
    }

    Lakes::JRandom rng(((long long)Noise::hashInt(srcX, srcZ, 7100) << 20) ^ (long long)Noise::hashInt(srcZ + 17, srcX - 17, 7200));
    auto per8 = [&](int n) { return n / 4 + (rng.nextInt(4) < (n % 4) ? 1 : 0); };

    // Un grupo solo puede tocar este chunk si su zona de intentos (x y z de -7 a +7 del origen) lo cruza; si no, se salta su azar de un golpe
    // (JRandom::skip hace lo mismo que gastarlo) y los chunks vecinos, que evalúan el mismo grupo, ven exactamente lo mismo
    auto reachesChunk = [&](int ox, int oz) {
        int x0 = chunkX * SIZE_X, z0 = chunkZ * SIZE_Z;
        return ox + 7 >= x0 && ox - 7 <= x0 + SIZE_X - 1 && oz + 7 >= z0 && oz - 7 <= z0 + SIZE_Z - 1;
    };

    auto place = [&](int gx, int gy, int gz, BlockType plant) {
        int xi = gx - chunkX * SIZE_X, zi = gz - chunkZ * SIZE_Z;
        if (xi < 0 || xi >= SIZE_X || zi < 0 || zi >= SIZE_Z || gy < 1 || gy >= SIZE_Y) return;
        const bool isGrass = (plant == BlockType::TALLGRASS);
        if (isGrass ? (tallGrassPlaced >= MAX_TALLGRASS_PER_CHUNK) : (flowersPlaced >= MAX_FLOWERS_PER_CHUNK)) return; // tope del chunk
        BlockType here = blocks[xi][gy][zi];
        if (here != BlockType::AIR && here != BlockType::SNOW_LAYER) return;
        if (!flowerSupportedAt(xi, gy, zi)) return;
        setBlockDirect(xi, gy, zi, plant, manager);
        if (isGrass) tallGrassPlaced++; else flowersPlaced++;
    };

    // WorldGenFlowers.generate
    auto flowerPatch = [&](int ox, int oy, int oz, BlockType plant) {
        if (!reachesChunk(ox, oz) || flowersPlaced >= MAX_FLOWERS_PER_CHUNK) { rng.skip(64 * 6); return; } // 6 llamadas de azar por intento
        for (int n = 0; n < 64; n++) {
            int a = rng.nextInt(8), b = rng.nextInt(8);
            int x = ox + a - b;
            int c = rng.nextInt(4), d = rng.nextInt(4);
            int y = oy + c - d;
            int e = rng.nextInt(8), f = rng.nextInt(8);
            int z = oz + e - f;
            place(x, y, z, plant);
        }
    };

    int yellow = per8(yellowPer16);
    for (int i = 0; i < yellow; i++) {
        int ox = srcX * SIZE_X + rng.nextInt(SIZE_X);
        int oy = rng.nextInt(128);
        int oz = srcZ * SIZE_Z + rng.nextInt(SIZE_Z);
        flowerPatch(ox, oy, oz, BlockType::DANDELION);
    }
    if (rng.nextInt(8) == 0) { // una de cada dos veces por chunk de 16x16
        int ox = srcX * SIZE_X + rng.nextInt(SIZE_X);
        int oy = rng.nextInt(128);
        int oz = srcZ * SIZE_Z + rng.nextInt(SIZE_Z);
        flowerPatch(ox, oy, oz, BlockType::ROSE);
    }

    // WorldGenTallGrass.generate: parte de un punto al azar y baja por el aire hasta el suelo; de ahí salen 128 intentos
    int grass = per8(grassPer16);
    for (int i = 0; i < grass; i++) {
        int ox = srcX * SIZE_X + rng.nextInt(SIZE_X);
        int oy = rng.nextInt(128);
        int oz = srcZ * SIZE_Z + rng.nextInt(SIZE_Z);
        bool keep = rng.nextInt(100) < TALLGRASS_CLUSTER_PERCENT;
        if (!keep) continue;

        const int h = terrainHeightCached(ox, oz, nullptr);
        if (h < SEA_LEVEL) continue;                  // bajo el agua no hay suelo donde plantar
        int cy = (oy <= h) ? oy : h;                  // dentro de la tierra queda donde está; en el aire baja hasta el suelo
        if (!reachesChunk(ox, oz) || tallGrassPlaced >= MAX_TALLGRASS_PER_CHUNK) { rng.skip(128 * 6); continue; }
        for (int n = 0; n < 128; n++) {
            int a = rng.nextInt(8), b = rng.nextInt(8);
            int x = ox + a - b;
            int c = rng.nextInt(4), d = rng.nextInt(4);
            int y = cy + c - d;
            int e = rng.nextInt(8), f = rng.nextInt(8);
            int z = oz + e - f;
            place(x, y, z, BlockType::TALLGRASS);
        }
    }

    // Hongos (WorldGenFlowers con un hongo): marron en 1 de cada 4 chunks de 16x16 y rojo en 1 de cada 8, a una altura al azar (aqui 0-76,
    // la altura del terreno de este mundo). Solo prenden donde hay aire sobre un bloque opaco y bajo la superficie: en las cuevas.
    auto mushroomPlace = [&](int gx, int gy, int gz, BlockType plant) {
        int xi = gx - chunkX * SIZE_X, zi = gz - chunkZ * SIZE_Z;
        if (xi < 0 || xi >= SIZE_X || zi < 0 || zi >= SIZE_Z || gy < 2 || gy >= SIZE_Y) return;
        if (blocks[xi][gy][zi] != BlockType::AIR || !isNormalCube(blocks[xi][gy - 1][zi])) return;
        if (gy > terrainHeightCached(gx, gz, nullptr) - 2) return;
        setBlockDirect(xi, gy, zi, plant, manager);
    };
    auto mushroomPatch = [&](int ox, int oy, int oz, BlockType plant) {
        if (!reachesChunk(ox, oz)) { rng.skip(64 * 6); return; }
        for (int n = 0; n < 64; n++) {
            int a = rng.nextInt(8), b = rng.nextInt(8);
            int x = ox + a - b;
            int c2 = rng.nextInt(4), d2 = rng.nextInt(4);
            int y = oy + c2 - d2;
            int e = rng.nextInt(8), f = rng.nextInt(8);
            int z = oz + e - f;
            mushroomPlace(x, y, z, plant);
        }
    };
    if (rng.nextInt(16) == 0) {
        int ox = srcX * SIZE_X + rng.nextInt(SIZE_X), oy = rng.nextInt(77), oz = srcZ * SIZE_Z + rng.nextInt(SIZE_Z);
        mushroomPatch(ox, oy, oz, BlockType::MUSHROOM_BROWN);
    }
    if (rng.nextInt(32) == 0) {
        int ox = srcX * SIZE_X + rng.nextInt(SIZE_X), oy = rng.nextInt(77), oz = srcZ * SIZE_Z + rng.nextInt(SIZE_Z);
        mushroomPatch(ox, oy, oz, BlockType::MUSHROOM_RED);
    }

    // Calabazas (WorldGenPumpkin): 1 de cada 32 chunks de 16x16 (1 de cada 128 de 8x8), 64 intentos a +-7 en x y z y +-3 en y del origen. Cada una
    // sale en una celda de aire sobre pasto, con una orientacion al azar. El original elige la altura al azar (casi nunca acierta); aqui el origen
    // se toma sobre el suelo de su columna. La orientacion sale de un hash de la celda para no alterar el flujo de azar de los chunks vecinos.
    const int PUMPKIN_ODDS = 128;
    if (rng.nextInt(PUMPKIN_ODDS) == 0) {
        int ox = srcX * SIZE_X + rng.nextInt(SIZE_X), oz = srcZ * SIZE_Z + rng.nextInt(SIZE_Z);
        const int gh = terrainHeightCached(ox, oz, nullptr);
        const int oy = (gh >= SEA_LEVEL) ? gh + 1 : -100;
        if (!reachesChunk(ox, oz)) {
            rng.skip(64 * 6);
        } else {
            for (int n = 0; n < 64; n++) {
                int a = rng.nextInt(8), b = rng.nextInt(8);
                int x = ox + a - b;
                int c2 = rng.nextInt(4), d2 = rng.nextInt(4);
                int y = oy + c2 - d2;
                int e = rng.nextInt(8), f = rng.nextInt(8);
                int z = oz + e - f;
                int xi = x - chunkX * SIZE_X, zi = z - chunkZ * SIZE_Z;
                if (oy < 0 || xi < 0 || xi >= SIZE_X || zi < 0 || zi >= SIZE_Z || y < 1 || y >= SIZE_Y) continue;
                if (blocks[xi][y][zi] != BlockType::AIR || blocks[xi][y - 1][zi] != BlockType::GRASS) continue;
                setBlockDirect(xi, y, zi, BlockType::PUMPKIN, manager);
                liquidMetaSet(xi, y, zi, (int)(Noise::hashInt(x, y * 7 + 3, z) % 4u));   // la cara tallada va en la metadata
            }
        }
    }

    // Caña de azúcar (WorldGenReed): 20 intentos a +-3 del origen; cada uno que cae sobre pasto, tierra o arena con agua pegada a la base y aire
    // encima levanta 2 a 4 cañas. El original elige la altura al azar (casi nunca acierta); aquí se toma la del suelo de cada columna. El azar sale de
    // un hash de la posicion (no del flujo de arriba) para que los chunks vecinos vean exactamente lo mismo.
    const int CANE_ATTEMPTS = 1;
    for (int at = 0; at < CANE_ATTEMPTS; at++) {
        unsigned int hh = Noise::hashInt(srcX, srcZ, 8800 + at * 37);
        int ox = srcX * SIZE_X + (int)(hh % (unsigned)SIZE_X), oz = srcZ * SIZE_Z + (int)((hh >> 8) % (unsigned)SIZE_Z);
        int x0 = chunkX * SIZE_X, z0 = chunkZ * SIZE_Z;
        if (ox + 3 < x0 || ox - 3 > x0 + SIZE_X - 1 || oz + 3 < z0 || oz - 3 > z0 + SIZE_Z - 1) continue;
        for (int n = 0; n < 20; n++) {
            unsigned int h1 = Noise::hashInt(ox * 31 + n, oz * 17, 8900), h2 = Noise::hashInt(ox + n * 13, oz * 29, 8901), h3 = Noise::hashInt(ox, oz * 7 + n, 8902);
            int gx = ox + (int)(h1 % 4u) - (int)((h1 >> 8) % 4u), gz = oz + (int)(h2 % 4u) - (int)((h2 >> 8) % 4u);
            int xi = gx - x0, zi = gz - z0;
            if (xi < 0 || xi >= SIZE_X || zi < 0 || zi >= SIZE_Z) continue;
            const int gh = terrainHeightCached(gx, gz, nullptr);
            if (gh < 1 || gh + 1 >= SIZE_Y || gh > SEA_LEVEL) continue;           // el agua de al lado tiene que llegar hasta la base
            const BlockType ground = blocks[xi][gh][zi];
            if ((ground != BlockType::GRASS && ground != BlockType::DIRT && ground != BlockType::SAND) || blocks[xi][gh + 1][zi] != BlockType::AIR) continue;
            static const int cdx[4] = { -1, 1, 0, 0 }, cdz[4] = { 0, 0, -1, 1 };
            bool wet = false;
            for (int i = 0; i < 4 && !wet; i++) {
                int nxi = xi + cdx[i], nzi = zi + cdz[i];
                if (nxi >= 0 && nxi < SIZE_X && nzi >= 0 && nzi < SIZE_Z) wet = isWaterBlock(blocks[nxi][gh][nzi]);
                else wet = terrainHeightCached(gx + cdx[i], gz + cdz[i], nullptr) < gh;   // fuera del chunk: el agua llega al nivel del mar
            }
            if (!wet) continue;
            const int tall = 2 + (int)(h3 % ((h3 >> 8) % 3u + 1u));
            for (int k = 0; k < tall; k++) {
                int y = gh + 1 + k;
                if (y >= SIZE_Y || blocks[xi][y][zi] != BlockType::AIR) break;
                setBlockDirect(xi, y, zi, BlockType::SUGAR_CANE, manager);
            }
        }
    }

    structureGenAttempt = step + 1;
    return false;
}

// 1.1: Nether glowstone clusters remembered per source chunk (see generateNetherFeatures). 16 entries, least recently used out, allocated the
// first time the Nether generates (~6 KB). The same seed and source chunk always give the same cluster, so this does not change the world.
namespace {
    struct GlowMemo {
        int sx, sz;
        unsigned seed;
        unsigned stamp;   // 0 = free
        bool valid;       // a cluster was made
        int ox, oy, oz;
        u8 bits[(15 * 12 * 15 + 7) / 8];
    };
    const int GLOW_MEMO = 64;
    GlowMemo* s_glowMemo = nullptr;
    unsigned s_glowStamp = 0;

    GlowMemo* glowMemoFind(int sx, int sz, unsigned seed) {
        if (!s_glowMemo) return nullptr;
        for (int i = 0; i < GLOW_MEMO; i++) {
            GlowMemo& m = s_glowMemo[i];
            if (m.stamp && m.sx == sx && m.sz == sz && m.seed == seed) { m.stamp = ++s_glowStamp; return &m; }
        }
        return nullptr;
    }

    GlowMemo* glowMemoNew(int sx, int sz, unsigned seed) {
        if (!s_glowMemo) {
            s_glowMemo = new (std::nothrow) GlowMemo[GLOW_MEMO];
            if (!s_glowMemo) return nullptr;
            for (int i = 0; i < GLOW_MEMO; i++) s_glowMemo[i].stamp = 0;
        }
        GlowMemo* best = &s_glowMemo[0];
        for (int i = 1; i < GLOW_MEMO; i++) if (s_glowMemo[i].stamp < best->stamp) best = &s_glowMemo[i];
        best->sx = sx; best->sz = sz; best->seed = seed; best->stamp = ++s_glowStamp;
        return best;
    }

    // Only the cells inside this chunk (x0 .. x0 + 7, z0 .. z0 + 7), in the order of the cells of NetherGen::Glow
    template <class Place>
    void glowMemoPlace(const GlowMemo& m, int x0, int z0, Place& place) {
        int i0 = x0 - (m.ox - 7), i1 = i0 + 7, q0 = z0 - (m.oz - 7), q1 = q0 + 7;
        if (i0 < 0) i0 = 0;
        if (i1 > 14) i1 = 14;
        if (q0 < 0) q0 = 0;
        if (q1 > 14) q1 = 14;
        for (int i = i0; i <= i1; i++)
            for (int j = 0; j < 12; j++)
                for (int q = q0; q <= q1; q++) {
                    const int n = (i * 12 + j) * 15 + q;
                    if (m.bits[n >> 3] & (1u << (n & 7))) place(m.ox - 7 + i, m.oy - 11 + j, m.oz - 7 + q, BlockType::GLOWSTONE);
                }
    }
}

static void glowMemoRelease() {
    delete[] s_glowMemo;
    s_glowMemo = nullptr;
}

// Manantiales de lava, fuego y piedra luminosa del Nether (ChunkProviderHell.populate: WorldGenHellLava, WorldGenFire, WorldGenGlowStone).
// Un paso por llamada: el 0 son los manantiales, y del 1 al 9 los grupos que empiezan en cada uno de los 3x3 chunks que pueden alcanzar a
// este (así quedan completos en la frontera). Las cantidades del original (chunk de 16x16) se reparten en chunks de 8x8.
bool Chunk::generateNetherFeatures(const ChunkManager* manager) {
    NetherTerrain T;
    const int step = structureGenAttempt;

    auto placeIfFree = [&](int gx, int gy, int gz, BlockType t) {
        int xi = gx - chunkX * SIZE_X, zi = gz - chunkZ * SIZE_Z;
        if (xi < 0 || xi >= SIZE_X || zi < 0 || zi >= SIZE_Z || gy < 0 || gy >= SIZE_Y) return;
        if (blocks[xi][gy][zi] != BlockType::AIR) return;
        setBlockDirect(xi, gy, zi, t, manager);
    };

    if (step == 0) {
        // WorldGenHellLava: una pared de netherrack con una sola salida de aire (8 intentos por chunk de 16x16: 2 por chunk de 8x8);
        // solo se prueban celdas del interior del chunk, para no depender de los vecinos
        Lakes::JRandom rng(((long long)Noise::hashInt(chunkX, chunkZ, 6300) << 20) ^ (long long)Noise::hashInt(chunkZ, chunkX, 6400));
        for (int n = 0; n < 2; n++) {
            int xi = 1 + rng.nextInt(SIZE_X - 2);
            int zi = 1 + rng.nextInt(SIZE_Z - 2);
            int yi = rng.nextInt(120) + 4;
            if (yi < 1 || yi >= SIZE_Y - 1) continue;
            if (blocks[xi][yi + 1][zi] != BlockType::NETHERRACK) continue;
            BlockType here = blocks[xi][yi][zi];
            if (here != BlockType::AIR && here != BlockType::NETHERRACK) continue;
            const BlockType around[5] = { blocks[xi - 1][yi][zi], blocks[xi + 1][yi][zi], blocks[xi][yi][zi - 1], blocks[xi][yi][zi + 1], blocks[xi][yi - 1][zi] };
            int rock = 0, air = 0;
            for (int j = 0; j < 5; j++) {
                if (around[j] == BlockType::NETHERRACK) rock++;
                if (around[j] == BlockType::AIR) air++;
            }
            if (rock == 4 && air == 1) setBlockDirect(xi, yi, zi, BlockType::LAVA_FLOW, manager);
        }
        structureGenAttempt = 1;
        return false;
    }

    if (step <= 9) {
        const int k = step - 1;
        const int srcX = chunkX - 1 + (k % 3), srcZ = chunkZ - 1 + (k / 3);
        Lakes::JRandom rng(((long long)Noise::hashInt(srcX, srcZ, 6100) << 20) ^ (long long)Noise::hashInt(srcZ + 31, srcX - 31, 6200));

        // WorldGenFire (en el original, unos 3 parches por chunk de 16x16, con el origen al azar). Aquí el suelo tiene una sola altura por
        // columna, así que el origen se toma pegado al suelo y se deja un parche cada 3 o 4 chunks de origen: da unas 2 o 3 llamas por chunk
        if (rng.nextInt(10) < 3) {
            int ox = srcX * SIZE_X + rng.nextInt(SIZE_X);
            int oz = srcZ * SIZE_Z + rng.nextInt(SIZE_Z);
            const NetherGen::Col& col = netherColumnAt(ox, oz);
            if (col.floorTop >= NetherGen::LAVA_LEVEL) {
                int oy = col.floorTop + rng.nextInt(3);
                NetherGen::firePatch(T, rng, ox, oy, oz, [&](int x, int y, int z) { placeIfFree(x, y, z, BlockType::FIRE); });
            }
        }

        // WorldGenGlowStone1 y 2 (el mismo código): un grupo colgado del techo, en 3 de cada 5 chunks de origen. El origen se toma
        // justo bajo el techo de la columna, porque en el original casi todos los orígenes al azar caen fuera del techo
        // 1.1: a cluster only depends on its source chunk and the seed, and up to 9 chunks used to simulate the same one (1500 attempts each,
        // ~27 % of the Nether's generation): the result is remembered per source chunk (GlowMemo) and placed again from there
        GlowMemo* memo = glowMemoFind(srcX, srcZ, chunkSeed);
        if (!memo) {
            memo = glowMemoNew(srcX, srcZ, chunkSeed);
            GlowMemo tmp;
            GlowMemo& m = memo ? *memo : tmp;
            m.valid = false;
            if (rng.nextInt(5) < 3) {
                int ox = srcX * SIZE_X + rng.nextInt(SIZE_X);
                int oz = srcZ * SIZE_Z + rng.nextInt(SIZE_Z);
                const NetherGen::Col& col = netherColumnAt(ox, oz);
                int oy = col.ceilBottom - 1;
                if (!col.pillar && oy > col.floorTop && oy >= NetherGen::LAVA_LEVEL) {
                    static NetherGen::Glow glow;
                    if (NetherGen::glowCluster(T, rng, ox, oy, oz, glow)) {
                        m.valid = true;
                        m.ox = ox; m.oy = oy; m.oz = oz;
                        memset(m.bits, 0, sizeof(m.bits));
                        int n = 0;
                        for (int i = 0; i < 15; i++)
                            for (int j = 0; j < 12; j++)
                                for (int q = 0; q < 15; q++, n++)
                                    if (glow.cell[i][j][q]) m.bits[n >> 3] |= (u8)(1u << (n & 7));
                    }
                }
            }
            if (m.valid) glowMemoPlace(m, chunkX * SIZE_X, chunkZ * SIZE_Z, placeIfFree);
        } else if (memo->valid) {
            glowMemoPlace(*memo, chunkX * SIZE_X, chunkZ * SIZE_Z, placeIfFree);
        }
        structureGenAttempt = step + 1;
        return false;
    }
    return true;
}

void Chunk::ensureClimate() {
    if (climateReady) return;
    lat.fill(chunkX * SIZE_X, chunkZ * SIZE_Z);
    climateReady = true;
}

// Bioma de la Beta (temperatura y humedad -> BiomeGenBase.getBiome) y colores del pasto y de las hojas de la columna
// 1.2: Superflat and Instant are plains everywhere; the grass and leaf colours of a plains climate (Java's plains: temperature 0.8,
// rainfall 0.4)
static const float FLAT_TEMP = 0.8f, FLAT_HUMID = 0.4f;

// ---- 1.2: the Instant generator ----
// The height is 2-octave value noise in integers: random heights on a lattice of 32 blocks (+-5) and of 8 blocks (+-1.5), smoothstep
// interpolation, around sea level + 3. Pure function of the column and the seed (Noise::hashInt), so a chunk is the same whatever order
// the chunks are generated in (needed for local multiplayer). Only a few hundred integer operations per column.
static int instantOctave(int gx, int gz, int shift, int salt) {   // -256 .. 256
    const int mask = (1 << shift) - 1;
    const int cx = gx >> shift, cz = gz >> shift;
    const int tx = ((gx & mask) << 8) >> shift, tz = ((gz & mask) << 8) >> shift;   // 0 .. 255
    const int sx = (tx * tx * (768 - 2 * tx)) >> 16, sz = (tz * tz * (768 - 2 * tz)) >> 16;   // smoothstep, 0 .. 255
    auto lat = [salt](int x, int z) { return (int)(Noise::hashInt(x, z, salt) & 511) - 256; };
    const int a = lat(cx, cz), b = lat(cx + 1, cz), c = lat(cx, cz + 1), d = lat(cx + 1, cz + 1);
    const int top = a + (((b - a) * sx) >> 8), bot = c + (((d - c) * sx) >> 8);
    return top + (((bot - top) * sz) >> 8);
}
static int instantHeight(int gx, int gz) {
    const int n = instantOctave(gx, gz, 5, 301) * 10 + instantOctave(gx, gz, 3, 302) * 3;   // x 512: +-5 and +-1.5 blocks
    return TERRAIN_SEA_LEVEL + 3 + ((n + 256) >> 9);   // rounded, with a shift (no divide)
}
// Instant climate: temperature and humidity 0..256 (= 0..1) from value noise on lattices of 64 and 16 blocks. Centre and spread were
// picked with a simulation of this noise so every Beta biome shows up (about: forest 19 %, taiga 12, rainforest 11, seasonal forest 10,
// tundra 21, savanna 6, shrubland 6, swamp 6, plains 5, desert 5); plains, seasonal forest and rainforest need temperature >= 0.97.
static void instantClimate(int gx, int gz, int& t, int& h) {
    t = 190 + (((instantOctave(gx, gz, 6, 311) * 5 + instantOctave(gx, gz, 4, 312)) * 200) >> 10);
    h = 190 + (((instantOctave(gx, gz, 6, 321) * 5 + instantOctave(gx, gz, 4, 322)) * 200) >> 10);
    if (t < 0) t = 0; else if (t > 256) t = 256;
    if (h < 0) h = 0; else if (h > 256) h = 256;
}
// The Beta's biome for that climate (Climate::biomeFor, BiomeGenBase.getBiome), from a 33 x 33 table filled once (the float is paid once)
static BiomeType instantBiome(int t, int h) {
    static u8 s_tab[33][33];
    static bool s_ready = false;
    if (!s_ready) {
        for (int a = 0; a <= 32; a++)
            for (int b = 0; b <= 32; b++) s_tab[a][b] = (u8)Climate::biomeFor((float)a / 32.0f, (float)b / 32.0f);
        s_ready = true;
    }
    return (BiomeType)s_tab[t >> 3][h >> 3];
}

// The plains colours, looked up once (ColorMaps::both works in float)
static void flatTints(u8* grass, u8* foliage) {
    static u8 s_g[3], s_f[3];
    static bool s_ready = false;
    if (!s_ready) { ColorMaps::both(FLAT_TEMP, FLAT_HUMID, s_g, s_f); s_ready = true; }
    for (int i = 0; i < 3; i++) { grass[i] = s_g[i]; foliage[i] = s_f[i]; }
}

void Chunk::computeColumnBiome(int xi, int zi) {
    if (WorldConfig::instantGen()) {   // 1.2: the Instant climate (also for chunks loaded from a file)
        const int gx = chunkX * SIZE_X + xi, gz = chunkZ * SIZE_Z + zi;
        int t, h;
        instantClimate(gx, gz, t, h);
        biomeColumn[xi][zi] = instantHeight(gx, gz) < TERRAIN_SEA_LEVEL ? BiomeType::OCEAN : instantBiome(t, h);   // OCEAN: under water
        ColorMaps::bothQ8(t, h, grassTint[xi][zi], foliageTint[xi][zi]);
        return;
    }
    if (WorldConfig::superflat()) {
        biomeColumn[xi][zi] = BiomeType::PLAINS;
        flatTints(grassTint[xi][zi], foliageTint[xi][zi]);
        return;
    }
    ensureClimate();
    const int gx = chunkX * SIZE_X + xi, gz = chunkZ * SIZE_Z + zi;
    float t, h;
    lat.at(gx, gz, t, h);
    BiomeType b = Climate::biomeFor(t, h);
    if (terrainHeightCached(gx, gz, nullptr) < TERRAIN_SEA_LEVEL) b = BiomeType::OCEAN; // marca de columna bajo el agua
    biomeColumn[xi][zi] = b;

    // El color sale del mapa en el clima de la propia columna (el clima ya cambia suave de una columna a otra)
    ColorMaps::both(t, h, grassTint[xi][zi], foliageTint[xi][zi]);
}

// Los chunks que se cargan del disco no pasan por generateColumn: el bioma y los colores se vuelven a calcular (son función del clima)
void Chunk::computeBiomeData() {
    for (int xi = 0; xi < SIZE_X; xi++)
        for (int zi = 0; zi < SIZE_Z; zi++) {
            if (s_dimension == 0) computeColumnBiome(xi, zi);
            else biomeColumn[xi][zi] = BiomeType::GENERIC;
        }
}

// Color con el que se pinta un bloque en esta columna: el pasto y el pasto alto, del mapa del pasto; las hojas de roble, del de las
// hojas; las de abedul y abeto tienen un color fijo (BlockLeaves). Lo demás, sin tinte.
void Chunk::columnTint(BlockType type, int xi, int zi, u8& r, u8& g, u8& b) const {
    switch (type) {
        case BlockType::GRASS:
        case BlockType::TALLGRASS:
        case BlockType::SUGAR_CANE:
            r = grassTint[xi][zi][0]; g = grassTint[xi][zi][1]; b = grassTint[xi][zi][2];
            break;
        case BlockType::OAK_LEAVES:
            r = foliageTint[xi][zi][0]; g = foliageTint[xi][zi][1]; b = foliageTint[xi][zi][2];
            break;
        default:
            getGrassTint(type, false, r, g, b); // abedul, abeto y lo que no se tiñe
            break;
    }
}

// 1.1: the beach test of generateColumn samples the biome noise on a grid of 3 around each column (up to 25 samples per column). Most of
// those points are shared with the columns 3 and 6 blocks away, so a chunk needs ~400 distinct points instead of up to 1600. The noise
// is a pure function of the point (and the world seed), so caching it does not change a single block.
// 1.1, generator 2: the same table holds the Q12 integer values (Noise::biomeNoiseQ12); the table remembers which kind it holds, so a world
// of another generator version with the same seed does not read the other kind.
union BiomeCacheValue { float f; int q; };
static BiomeCacheValue biomeCached(int gx, int gz, unsigned int seed, bool q12) {
    struct Entry { int gx, gz; BiomeCacheValue v; };   // 12 KB in all
    static Entry tab[32 * 32];
    static unsigned int tabSeed = 0;
    static bool tabValid = false, tabQ12 = false;
    if (!tabValid || tabSeed != seed || tabQ12 != q12) {   // another world: forget everything
        for (int i = 0; i < 32 * 32; i++) { tab[i].gx = 0x7FFFFFFF; tab[i].gz = 0; }
        tabSeed = seed; tabValid = true; tabQ12 = q12;
    }
    Entry& e = tab[((gx & 31) << 5) | (gz & 31)];
    if (e.gx == gx && e.gz == gz) return e.v;
    if (q12) e.v.q = Noise::biomeNoiseQ12(gx, gz);
    else {
        const float fx = (float)gx, fz = (float)gz;   // the same float values as globalXi + dx in the original loop (exact integers)
        e.v.f = Noise::biomeNoise2D(fx * BiomeConfig::BIOME_NOISE_SCALE, fz * BiomeConfig::BIOME_NOISE_SCALE);
    }
    e.gx = gx; e.gz = gz;
    return e.v;
}
static float biomeNoiseAt(int gx, int gz, unsigned int seed) { return biomeCached(gx, gz, seed, false).f; }
static int biomeQ12At(int gx, int gz, unsigned int seed) { return biomeCached(gx, gz, seed, true).q; }

// 1.2: an Instant column: bedrock at 0, stone with single-block ores, 3 dirt and grass (desert: sand over sandstone; sand at the shore and
// under water), water up to sea level, frozen in the cold biomes, snow on top there, and the closed caves. Ores: one hash per stone cell;
// the shares and heights follow the Beta's (sea level 38 here instead of 64).
void Chunk::generateInstantColumn(int xi, int zi) {
    const int gx = chunkX * SIZE_X + xi, gz = chunkZ * SIZE_Z + zi;
    int h = instantHeight(gx, gz);
    if (h < 4) h = 4;
    if (h > SIZE_Y - 12) h = SIZE_Y - 12;
    int t, hum;
    instantClimate(gx, gz, t, hum);
    const BiomeType biome = instantBiome(t, hum);
    const bool under = h < TERRAIN_SEA_LEVEL;
    biomeColumn[xi][zi] = under ? BiomeType::OCEAN : biome;
    ColorMaps::bothQ8(t, hum, grassTint[xi][zi], foliageTint[xi][zi]);
    const bool desert = biome == BiomeType::DESERT;
    const bool cold = biome == BiomeType::TUNDRA || biome == BiomeType::TAIGA;   // the snow biomes (Weather, BiomeGenBase.enableSnow)
    const bool sandy = desert || h <= TERRAIN_SEA_LEVEL + 1;

    blocks[xi][0][zi] = BlockType::BEDROCK;
    for (int y = 1; y <= h - 4; y++) {
        BlockType b = BlockType::STONE;
        const unsigned r = Noise::hashInt(gx, gz, 1000 + y) & 16383u;   // a mask, not a modulo (no divide instruction on the ARM9)
        if (r < 360) {
            if (r < 147) b = BlockType::COAL_ORE;                                 // ~0.9 %
            else if (r < 245) { if (y <= 38) b = BlockType::IRON_ORE; }           // ~0.6 %, below sea level
            else if (r < 262) { if (y <= 18) b = BlockType::GOLD_ORE; }           // ~0.1 %
            else if (r < 327) { if (y <= 10) b = BlockType::REDSTONE_ORE; }       // ~0.4 %
            else if (r < 339) { if (y <= 10) b = BlockType::DIAMOND_ORE; }        // ~0.07 %
            else if (y <= 18) b = BlockType::LAPIS_ORE;                           // ~0.13 %
        }
        blocks[xi][y][zi] = b;
    }
    if (desert && h - 4 >= 1) blocks[xi][h - 4][zi] = BlockType::SANDSTONE;   // ChunkProviderGenerate: sandstone under the desert sand
    for (int y = h - 3; y < h; y++) blocks[xi][y][zi] = sandy ? BlockType::SAND : BlockType::DIRT;
    blocks[xi][h][zi] = sandy ? BlockType::SAND : BlockType::GRASS;
    int top = h;
    for (int y = h + 1; y <= TERRAIN_SEA_LEVEL; y++) { blocks[xi][y][zi] = BlockType::WATER; top = y; }
    if (under && cold) blocks[xi][TERRAIN_SEA_LEVEL][zi] = BlockType::ICE;   // the water freezes in the snow biomes

    carveInstantCaves(xi, zi, gx, gz, h);

    if (cold && !under && (blocks[xi][h][zi] == BlockType::GRASS || blocks[xi][h][zi] == BlockType::SAND)) {
        blocks[xi][h + 1][zi] = BlockType::SNOW_LAYER;
        if (h + 1 > top) top = h + 1;
    }
    if (top > highestGeneratedY) highestGeneratedY = top;
}

// 1.2: Instant's caves: closed tunnels at least 6 blocks under the surface, and now and then an entrance.
//  - Two tunnel networks: a tunnel runs where a value noise on a 16-block lattice crosses zero (|n| small: winding lines), at a depth
//    from a second, smoother noise (network 0 around y 3-16, network 1 around y 17-30). 2 to 4 blocks high, higher in the middle.
//  - Carved cells at y <= 5 become lava, as the Beta's caves below y 10 (sea level 38 here, 64 there).
//  - Entrances: in 1 of every 16 areas of 32 x 32 blocks, a 3 x 3 shaft from the surface down to a chamber (radius 3) at the depth of
//    network 0, which often meets a tunnel.
// A few dozen integer operations per column, and the tunnels stay closed, so the sky light does not flood them (cheap light).
void Chunk::carveInstantCaves(int xi, int zi, int gx, int gz, int h) {
    const int roof = h - 7;
    for (int net = 0; net < 2; net++) {
        const int n = instantOctave(gx, gz, 4, 340 + net);
        const int a = n < 0 ? -n : n;
        if (a >= 22) continue;
        const int yc = (net ? 24 : 10) + ((instantOctave(gx, gz, 5, 350 + net) * 6) >> 8);
        const int tall = a < 7 ? 4 : (a < 15 ? 3 : 2);
        int y0 = yc - 1, y1 = yc - 2 + tall;
        if (y1 > roof) y1 = roof;
        if (y0 < 1) y0 = 1;
        for (int y = y0; y <= y1; y++) blocks[xi][y][zi] = y <= 5 ? BlockType::LAVA : BlockType::AIR;
    }
    if (h <= TERRAIN_SEA_LEVEL + 1) return;   // no entrances at the shore or under water
    const int cx5 = gx >> 5, cz5 = gz >> 5;
    const unsigned e = Noise::hashInt(cx5, cz5, 360);
    if ((e & 15u) != 0) return;
    const int ex = (cx5 << 5) + 8 + (int)((e >> 4) & 15), ez = (cz5 << 5) + 8 + (int)((e >> 8) & 15);
    const int dx = gx - ex, dz = gz - ez, d2 = dx * dx + dz * dz;
    if (d2 > 9) return;
    const int yc0 = 10 + ((instantOctave(ex, ez, 5, 350) * 6) >> 8);   // network 0's depth at the entrance
    const int y1 = d2 <= 2 ? h : yc0 + 2;                              // the shaft goes up to the surface, the chamber is 4 high
    for (int y = yc0 - 1; y <= y1; y++) if (y >= 1) blocks[xi][y][zi] = BlockType::AIR;
}

// 1.2: Instant's trees and plants, all inside this chunk (so nothing depends on the neighbours: the same chunk whatever the order).
// By the biome of the chunk's middle, as ChunkProviderGenerate.populate: forests, rainforests and taiga 3 tries, seasonal forest 2,
// swamp / shrubland / savanna 1 in 2, plains 1 in 8, desert and tundra none. Oak (WorldGenTrees' shape), birch 1 in 5 in forests,
// spruce in the taiga; then cactus and dead bushes in the desert, and tall grass and flowers elsewhere.
void Chunk::generateInstantFeatures(const ChunkManager* manager) {
    (void)manager;
    const int gx0 = chunkX * SIZE_X, gz0 = chunkZ * SIZE_Z;
    int ct, ch;
    instantClimate(gx0 + 3, gz0 + 3, ct, ch);
    const BiomeType cb = instantBiome(ct, ch);
    const unsigned cs = Noise::hashInt(chunkX, chunkZ, 400);
    int tries = 0;
    switch (cb) {
        case BiomeType::FOREST: case BiomeType::RAINFOREST: case BiomeType::TAIGA: tries = 3; break;
        case BiomeType::SEASONAL_FOREST: tries = 2; break;
        case BiomeType::SWAMPLAND: case BiomeType::SHRUBLAND: case BiomeType::SAVANNA: case BiomeType::GENERIC: tries = (cs & 1u) ? 1 : 0; break;
        case BiomeType::PLAINS: tries = (cs & 7u) == 0 ? 1 : 0; break;
        default: tries = 0; break;   // desert, tundra
    }
    auto topOf = [this](int xi, int zi) { int y = SIZE_Y - 2; while (y > 0 && blocks[xi][y][zi] == BlockType::AIR) y--; return y; };
    for (int t = 0; t < tries; t++) {
        const unsigned r = Noise::hashInt(chunkX, chunkZ, 410 + t);
        const int xi = 2 + (int)(r & 3), zi = 2 + (int)((r >> 2) & 3);
        const int y = topOf(xi, zi);
        if (blocks[xi][y][zi] != BlockType::GRASS) continue;
        const bool spruce = cb == BiomeType::TAIGA;
        const bool birch = !spruce && cb == BiomeType::FOREST && ((r >> 6) % 5u) == 0;
        const int height = spruce ? 6 + (int)((r >> 4) & 3) : (birch ? 5 : 4) + (int)((r >> 4) % 3u);
        if (y + height + 2 >= SIZE_Y) continue;
        bool clear = true;   // WorldGenTrees: the space must be free (another tree of this chunk)
        for (int dy = 1; dy <= height + 1 && clear; dy++)
            for (int dx = -1; dx <= 1 && clear; dx++)
                for (int dz = -1; dz <= 1 && clear; dz++)
                    if (blocks[xi + dx][y + dy][zi + dz] != BlockType::AIR) clear = false;
        if (!clear) continue;
        blocks[xi][y][zi] = BlockType::DIRT;
        const BlockType leaf = spruce ? BlockType::SPRUCE_LEAVES : (birch ? BlockType::BIRCH_LEAVES : BlockType::OAK_LEAVES);
        const BlockType log = spruce ? BlockType::SPRUCE_LOG : (birch ? BlockType::BIRCH_LOG : BlockType::OAK_LOG);
        const int topY = y + height + 1;   // the trunk fills y+1 .. y+height, the leaves reach y+height+1
        auto putLeaf = [&](int lx, int ly, int lz) { BlockType& c = blocks[lx][ly][lz]; if (c == BlockType::AIR || c == BlockType::SNOW_LAYER) c = leaf; };
        if (spruce) {   // WorldGenTaiga2, small: a leaf on top, then rings of radius 1 and 2 alternating down to 3 above the ground
            putLeaf(xi, topY, zi);
            for (int k = 1; topY - k >= y + 3; k++) {
                const int ly = topY - k, rad = (k & 1) ? 1 : 2;
                for (int dx = -rad; dx <= rad; dx++)
                    for (int dz = -rad; dz <= rad; dz++)
                        if (!(rad == 2 && (dx == 2 || dx == -2) && (dz == 2 || dz == -2))) putLeaf(xi + dx, ly, zi + dz);
            }
        } else {        // WorldGenTrees / WorldGenForest: radius 2, 2, 1, 1 from y+height-2 up, random corners
            for (int ly = topY - 3; ly <= topY; ly++) {
                const int k = ly - topY, rad = 1 - k / 2;
                for (int dx = -rad; dx <= rad; dx++)
                    for (int dz = -rad; dz <= rad; dz++) {
                        const bool corner = (dx == rad || dx == -rad) && (dz == rad || dz == -rad);
                        if (corner && (k == 0 || (Noise::hashInt(gx0 + xi + dx, gz0 + zi + dz, 420 + ly) & 1))) continue;
                        putLeaf(xi + dx, ly, zi + dz);
                    }
            }
        }
        for (int dy = 1; dy <= height; dy++) blocks[xi][y + dy][zi] = log;
        if (topY > highestGeneratedY) highestGeneratedY = topY;
    }
    if (cb == BiomeType::DESERT) {   // WorldGenCactus: 1-3 high on sand, with air all around (a cactus breaks next to a block)
        for (int c = 0; c < 2; c++) {
            const unsigned r = Noise::hashInt(chunkX, chunkZ, 440 + c);
            const int xi = 1 + (int)(r % 6u), zi = 1 + (int)((r >> 3) % 6u);
            const int y = topOf(xi, zi);
            if (blocks[xi][y][zi] != BlockType::SAND || blocks[xi][y + 1][zi] != BlockType::AIR) continue;
            const int hgt = 1 + (int)((r >> 6) % 3u);
            if (y + hgt + 1 >= SIZE_Y) continue;
            bool ok = true;
            for (int dy = 1; dy <= hgt && ok; dy++)
                if (blocks[xi - 1][y + dy][zi] != BlockType::AIR || blocks[xi + 1][y + dy][zi] != BlockType::AIR ||
                    blocks[xi][y + dy][zi - 1] != BlockType::AIR || blocks[xi][y + dy][zi + 1] != BlockType::AIR) ok = false;
            if (!ok) continue;
            for (int dy = 1; dy <= hgt; dy++) blocks[xi][y + dy][zi] = BlockType::CACTUS;
            if (y + hgt > highestGeneratedY) highestGeneratedY = y + hgt;
        }
    }
    for (int xi = 0; xi < SIZE_X; xi++)
        for (int zi = 0; zi < SIZE_Z; zi++) {
            const int y = topOf(xi, zi);
            if (blocks[xi][y + 1][zi] != BlockType::AIR) continue;
            const unsigned r = Noise::hashInt(gx0 + xi, gz0 + zi, 430) & 127u;
            const BlockType ground = blocks[xi][y][zi];
            if (ground == BlockType::SAND) {   // desert: dead bushes (WorldGenDeadBush)
                if (biomeColumn[xi][zi] == BiomeType::DESERT && r < 2) blocks[xi][y + 1][zi] = BlockType::DEAD_BUSH;
                continue;
            }
            if (ground != BlockType::GRASS) continue;
            const BiomeType b = biomeColumn[xi][zi];
            const unsigned grassShare = (b == BiomeType::RAINFOREST || b == BiomeType::FOREST || b == BiomeType::SWAMPLAND || b == BiomeType::PLAINS) ? 18u
                                      : (b == BiomeType::TAIGA || b == BiomeType::TUNDRA) ? 4u : 10u;
            if (r < grassShare) blocks[xi][y + 1][zi] = BlockType::TALLGRASS;
            else if (r == grassShare) blocks[xi][y + 1][zi] = BlockType::DANDELION;
            else if (r == grassShare + 1) blocks[xi][y + 1][zi] = BlockType::ROSE;
        }
}

void Chunk::generateColumn(int xi, int zi) {
    if (s_dimension == -1) { generateNetherColumn(xi, zi); return; }
    if (WorldConfig::superflat()) {   // 1.2: the classic flat world: bedrock, 2 dirt, grass (y 0..3)
        computeColumnBiome(xi, zi);
        blocks[xi][0][zi] = BlockType::BEDROCK;
        blocks[xi][1][zi] = BlockType::DIRT;
        blocks[xi][2][zi] = BlockType::DIRT;
        blocks[xi][3][zi] = BlockType::GRASS;
        if (highestGeneratedY < 3) highestGeneratedY = 3;
        return;
    }
    if (WorldConfig::instantGen()) { generateInstantColumn(xi, zi); return; }

    const int SEA_LEVEL = TERRAIN_SEA_LEVEL;
    const int DIRT_LAYER_DEPTH = 3;

    float globalXi = chunkX * SIZE_X + xi;
    float globalZi = chunkZ * SIZE_Z + zi;

    // El ruido de bioma de siempre solo da las cuencas oceánicas del terreno (altura); el bioma sale del clima (temperatura y humedad)
    const bool gen2 = WorldConfig::terrainGen() >= 2;
    float biomeValue = gen2 ? 0.0f : Noise::biomeNoise2D(globalXi * BiomeConfig::BIOME_NOISE_SCALE,
                                                         globalZi * BiomeConfig::BIOME_NOISE_SCALE);
    computeColumnBiome(xi, zi);
    BiomeType biome = biomeColumn[xi][zi];   // OCEAN si la columna queda bajo el agua

    BlockType patchType_ = BlockType::AIR;
    bool isPatch = (biome != BiomeType::DESERT && biome != BiomeType::OCEAN) &&
                   getPatchAt(globalXi, globalZi, patchType_);

    const float OCEAN_THRESHOLD = 0.25f;
    int height = terrainHeightCached((int)globalXi, (int)globalZi, gen2 ? nullptr : &biomeValue);

    if (height > highestGeneratedY) highestGeneratedY = height;

    // --- Fix 2: playas ---
    bool isUnderwater = (height < SEA_LEVEL);

    BlockType surfaceType = BlockType::GRASS;
    if (isUnderwater) {
        surfaceType = BlockType::SAND; // piso de océano/lago
    } else if (biome == BiomeType::DESERT) {
        surfaceType = BlockType::SAND;
    } else {
        const int BEACH_CHECK_RADIUS = 6;
        bool nearOcean = false;

        for (int dx = -BEACH_CHECK_RADIUS; dx <= BEACH_CHECK_RADIUS && !nearOcean; dx += 3) {
            for (int dz = -BEACH_CHECK_RADIUS; dz <= BEACH_CHECK_RADIUS && !nearOcean; dz += 3) {
                const bool ocean = gen2 ? biomeQ12At((int)globalXi + dx, (int)globalZi + dz, chunkSeed) < 1024   // 0.25 in Q12
                                        : biomeNoiseAt((int)globalXi + dx, (int)globalZi + dz, chunkSeed) < OCEAN_THRESHOLD;   // 1.1: cached, same value
                if (ocean) {
                    nearOcean = true;
                }
            }
        }

        if (nearOcean) {
            surfaceType = BlockType::SAND;
        }
    }

    if (isPatch && patchType_ == BlockType::SAND) surfaceType = BlockType::SAND;
    if (isPatch && patchType_ == BlockType::GRAVEL) surfaceType = BlockType::GRAVEL;

    for (int yi = 0; yi <= height && yi < SIZE_Y; yi++) {
        if (yi == height) {
            blocks[xi][yi][zi] = surfaceType;
        } else if (yi >= height - DIRT_LAYER_DEPTH) {
            blocks[xi][yi][zi] = (surfaceType == BlockType::GRASS) ? BlockType::DIRT : surfaceType;
        } else if (biome == BiomeType::DESERT && yi == height - DIRT_LAYER_DEPTH - 1) {
            blocks[xi][yi][zi] = BlockType::SANDSTONE;
        } else {
            blocks[xi][yi][zi] = BlockType::STONE;
        }
    }

    // Capa de bedrock (replaceBlocksForBiome de la Beta): y=0 siempre, y=1..4 con 80/60/40/20%
    for (int yi = 0; yi < 5 && yi < SIZE_Y; yi++) {
        if (yi == 0 || (int)umodc<5>(Noise::hashInt((int)globalXi, (int)globalZi, 900 + yi)) >= yi) {
            blocks[xi][yi][zi] = BlockType::BEDROCK;
        }
    }

    // Relleno de agua: SOLO por altura real de esta columna, ya no
    // por clasificación de bioma — elimina la discontinuidad
    int waterTop = isUnderwater ? SEA_LEVEL : -1;
    if (waterTop >= 0) {
        for (int yi = height + 1; yi <= waterTop && yi < SIZE_Y; yi++) {
            blocks[xi][yi][zi] = BlockType::WATER;
            if (yi > highestGeneratedY) highestGeneratedY = yi;
        }
    }

    // Nieve (ChunkProviderGenerate.populate): donde la temperatura del lugar, bajada por la altura (la Beta usa 64 de nivel del mar y aquí
    // es 38), es menor a 0,5. Sobre cualquier suelo sólido (pasto, arena, grava) y nunca bajo el agua. Las flores y el pasto alto se
    // colocan en grupos más adelante (generatePlantClusters) y reemplazan la nieve de su celda, como en la Beta.
    float colTemp, colHumid;
    climateAt((int)globalXi, (int)globalZi, colTemp, colHumid);
    // Hielo: el agua de la superficie se congela donde la nieve cubriria la tierra (misma temperatura, bajada por la altura)
    if (isUnderwater && waterTop >= 0 && waterTop < SIZE_Y && blocks[xi][waterTop][zi] == BlockType::WATER &&
        (colTemp - (float)(waterTop - SEA_LEVEL) / 64.0f * 0.3f) < 0.5f) {
        blocks[xi][waterTop][zi] = BlockType::ICE;
    }
    bool snowy = !isUnderwater && height + 1 < SIZE_Y && isMaterialSolid(blocks[xi][height][zi]) &&
                 (colTemp - (float)(height - SEA_LEVEL) / 64.0f * 0.3f) < 0.5f;
    if (snowy) {
        blocks[xi][height + 1][zi] = BlockType::SNOW_LAYER;
        if (height + 1 > highestGeneratedY) highestGeneratedY = height + 1;
    } else if (biome == BiomeType::DESERT && blocks[xi][height][zi] == BlockType::SAND &&
               height + 1 < SIZE_Y && blocks[xi][height + 1][zi] == BlockType::AIR) {
        unsigned int bushRoll = umodc<20>(Noise::hashInt((int)globalXi, (int)globalZi, 1));
        if (bushRoll == 0) {
            blocks[xi][height + 1][zi] = BlockType::DEAD_BUSH;
            if (height + 1 > highestGeneratedY) highestGeneratedY = height + 1;
        }
    }

    // 1.1: no face cache here any more. Every cell of the column ran updateFaceCache (6 neighbour tests, ~50+ cells), but nothing reads the
    // face cache or the column range before the chunk is complete, and "closing" recomputes both for all 64 columns (beginFullFaceCacheRecalc
    // -> computeColumnFacesBitwise). The blocks generated are unchanged.
}

// Cuevas de Beta 1.7.3 (ver Caves.h). Devuelve true cuando este chunk ya está excavado.
bool Chunk::generateCaves(const ChunkManager* manager) {
    (void)manager;
    bool worked = false;
    if (!Caves::prepare(chunkX, chunkZ, worked)) {
        if (worked) s_heavyDidOne = true;
        return false; // todavía se están simulando las celdas vecinas
    }
    for (;;) {
        bool finished = Caves::carveStep(blocks, chunkX, chunkZ, caveCursor, 1);
        s_heavyDidOne = true;
        if (finished) return true;
        if (!heavyBudgetLeft()) return false;
    }
}

// Lagos de Beta 1.7.3 (WorldGenLakes). Cada chunk evalúa los lagos que empiezan en los 3x3 chunks que pueden alcanzarlo y
// solo escribe lo que cae dentro de él, así los lagos (de hasta 16 bloques) quedan completos y sin costuras.
namespace {
    // Terreno base por altura, sin cuevas ni árboles (los lagos se hacen antes que los árboles, como en populate)
    struct LakeTerrain {
        bool lava;
        int cell(int gx, int gy, int gz) const { // 0 = aire, 1 = sólido, 2 = agua del mar
            if (gy < 0 || gy >= WorldConfig::SIZE_Y) return 0;
            int h = terrainHeightCached(gx, gz, nullptr);
            if (gy <= h) return 1;
            if (h < TERRAIN_SEA_LEVEL && gy <= TERRAIN_SEA_LEVEL) return 2;
            return 0;
        }
        bool isAir(int x, int y, int z) const { return cell(x, y, z) == 0; }
        bool isSolid(int x, int y, int z) const { return cell(x, y, z) == 1; }
        bool isLiquid(int x, int y, int z) const { return cell(x, y, z) == 2; }
        bool isSameLiquid(int x, int y, int z) const { return !lava && cell(x, y, z) == 2; }
    };
}

bool Chunk::generateLakes(const ChunkManager* manager) {
    const int UNITS = 9 * 2;
    // Probabilidad de intentar un lago por chunk de origen: 1 de cada N. El original (chunk de 16x16) usa 4 para el agua y 8 para la
    // lava; aquí el chunk tiene la cuarta parte del área, así que 16 y 32. Bajalos para tener más lagos.
    const int WATER_LAKE_ODDS = 16;
    const int LAVA_LAKE_ODDS = 32;
    const int COLUMNS_PER_CALL = 8;   // columnas de terreno que se calculan por llamada (el ruido es caro)
    static Lakes::Result res;
    // 1.1: up to 9 chunks evaluate the same lake (each writes its own part). The shape only depends on the seed of the source chunk and
    // on the terrain model, so the last few results are kept (bit-packed, 512 bytes each) and the neighbours reuse them (no warm-up of
    // the 256 terrain columns and no Lakes::build).
    struct LakeMemo { int sx, sz; u32 stamp; u8 lava, used, valid; int x0, y0, z0; u8 lake[256], stone[256]; };
    static LakeMemo memo[4];
    static u32 memoStamp = 0;
    static unsigned memoSeed = 0;
    static int memoGen = -1;
    if (memoSeed != chunkSeed || memoGen != WorldConfig::terrainGen()) {   // another world: forget everything
        for (int i = 0; i < 4; i++) memo[i].used = 0;
        memoSeed = chunkSeed; memoGen = WorldConfig::terrainGen();
    }
    int srcX = 0, srcZ = 0;
    bool lava = false;
    auto findMemo = [&]() -> LakeMemo* {
        for (int i = 0; i < 4; i++)
            if (memo[i].used && memo[i].sx == srcX && memo[i].sz == srcZ && memo[i].lava == (u8)lava) return &memo[i];
        return nullptr;
    };

    while (lakeUnit < UNITS) {
        int src = lakeUnit / 2;
        lava = (lakeUnit & 1) != 0;
        srcX = chunkX - 2 + (src % 3);   // un lago de 16 sale hasta 22 bloques del origen del chunk: alcanza a 3 chunks
        srcZ = chunkZ - 2 + (src / 3);

        long long seed = ((long long)Noise::hashInt(srcX, srcZ, 4100 + (lava ? 1 : 0)) << 20) ^
                         (long long)Noise::hashInt(srcZ + 77, srcX - 77, 4200 + (lava ? 1 : 0));
        Lakes::JRandom rng(seed);

        if (rng.nextInt(lava ? LAVA_LAKE_ODDS : WATER_LAKE_ODDS) != 0) { lakeUnit++; lakeWarm = 0; continue; }
        int ox = srcX * SIZE_X + rng.nextInt(SIZE_X) + 8;
        int oz = srcZ * SIZE_Z + rng.nextInt(SIZE_Z) + 8;
        int oy;
        if (!lava) {
            oy = rng.nextInt(77);                          // rand(128) del original, escalado a este terreno (x0,6)
        } else {
            oy = rng.nextInt(rng.nextInt(72) + 5);         // rand(rand(120) + 8), escalado
            if (!(oy < TERRAIN_SEA_LEVEL || rng.nextInt(10) == 0)) { lakeUnit++; lakeWarm = 0; continue; }
        }

        // Primero se calculan (y quedan en la caché) las 256 columnas de terreno de la región, de a pocas por llamada
        int x0 = ox - 8, z0 = oz - 8;
        if (lakeWarm < 256 && findMemo()) lakeWarm = 256;   // 1.1: already computed by a neighbour
        if (lakeWarm < 256) {
            int n = 0;
            while (lakeWarm < 256 && n < COLUMNS_PER_CALL) {
                terrainHeightCached(x0 + (lakeWarm >> 4), z0 + (lakeWarm & 15), nullptr);
                lakeWarm++; n++;
            }
            s_heavyDidOne = true;
            return false;
        }

        if (!lakeBuilt) {
            if (s_lakeOwner && s_lakeOwner != this) { s_lakeWait = true; return false; }   // otro chunk espera escribir su lago: la tabla de resultado es compartida
            // 1.1: up to 9 chunks evaluate the same lake (each writes its own part). The shape only depends on the seed of the source
            // chunk and on the terrain model, so the last few results are kept (bit-packed, 512 bytes each) and the neighbours reuse them.
            LakeMemo* hit = findMemo();
            bool ok;
            if (hit) {
                hit->stamp = ++memoStamp;
                ok = hit->valid != 0;
                if (ok) {
                    res.valid = true; res.x0 = hit->x0; res.y0 = hit->y0; res.z0 = hit->z0;
                    for (int i = 0; i < 2048; i++) { res.lake[i] = (hit->lake[i >> 3] >> (i & 7)) & 1; res.stone[i] = (hit->stone[i >> 3] >> (i & 7)) & 1; }
                }
            } else {
                LakeTerrain terrain;
                terrain.lava = lava;
                ok = Lakes::build(terrain, rng, lava, ox, oy, oz, res);
                LakeMemo* e = &memo[0];
                for (int i = 1; i < 4; i++) if (!memo[i].used || (e->used && memo[i].stamp < e->stamp)) e = &memo[i];
                e->used = 1; e->sx = srcX; e->sz = srcZ; e->lava = (u8)lava; e->valid = ok ? 1 : 0; e->stamp = ++memoStamp;
                if (ok) {
                    e->x0 = res.x0; e->y0 = res.y0; e->z0 = res.z0;
                    for (int i = 0; i < 256; i++) { e->lake[i] = 0; e->stone[i] = 0; }
                    for (int i = 0; i < 2048; i++) { if (res.lake[i]) e->lake[i >> 3] |= (u8)(1 << (i & 7)); if (res.stone[i]) e->stone[i >> 3] |= (u8)(1 << (i & 7)); }
                }
            }
            s_heavyDidOne = true;
            if (!ok) { lakeUnit++; lakeWarm = 0; return false; }
            lakeBuilt = true; s_lakeOwner = this;   // la escritura va en la siguiente llamada (antes: calculo y escritura juntos, ~12 ms)
            return false;
        }
        lakeBuilt = false; s_lakeOwner = nullptr;
        {
            struct Writer {
                Chunk* c; const ChunkManager* m; BlockType liquid;
                int baseX, baseZ;
                int top(int gx, int gz) { return terrainHeightCached(gx, gz, nullptr); }
                bool inside(int gx, int gy, int gz, int& xi, int& zi) const {
                    xi = gx - baseX; zi = gz - baseZ;
                    return xi >= 0 && xi < SIZE_X && zi >= 0 && zi < SIZE_Z && gy >= 0 && gy < SIZE_Y;
                }
                bool isDirt(int gx, int gy, int gz) {
                    int xi, zi;
                    return inside(gx, gy, gz, xi, zi) && c->blocks[xi][gy][zi] == BlockType::DIRT;
                }
                void put(int gx, int gy, int gz, int kind) {
                    int xi, zi;
                    if (!inside(gx, gy, gz, xi, zi)) return;
                    BlockType t = kind == 0 ? BlockType::AIR : (kind == 1 ? liquid : (kind == 2 ? BlockType::GRASS : BlockType::STONE));
                    if (c->blocks[xi][gy][zi] == t) return;
                    if (kind == 3 && !isMaterialSolid(c->blocks[xi][gy][zi])) return; // la cáscara solo reemplaza lo sólido (no tapa cuevas)
                    c->setBlockDirect(xi, gy, zi, t, m);
                }
            };
            Writer w{ this, manager, lava ? BlockType::LAVA : BlockType::WATER, chunkX * SIZE_X, chunkZ * SIZE_Z };
            Lakes::apply(w, res, lava);
        }
        lakeUnit++;
        lakeWarm = 0;
        s_heavyDidOne = true;
        return false; // un lago por llamada
    }
    return true;
}

// Manantiales de Beta 1.7.3 (WorldGenLiquids): agua y lava metidas en una pared de piedra con una sola salida de aire.
// Solo se prueban celdas del interior del chunk (1 a 6) para no depender de los chunks vecinos. La fuente queda como corriente
// y empieza a fluir sola en cuanto el chunk entra en juego.
void Chunk::generateSprings(const ChunkManager* manager) {
    Lakes::JRandom rng(((long long)Noise::hashInt(chunkX, chunkZ, 5100) << 20) ^ (long long)Noise::hashInt(chunkZ, chunkX, 5200));
    // 50 intentos de agua y 20 de lava por chunk de 16x16: 12,5 y 5 por chunk de 8x8
    const int attempts[2] = { 12 + (rng.nextInt(2) == 0 ? 1 : 0), 5 };

    for (int pass = 0; pass < 2; pass++) {
        const bool lava = (pass == 1);
        for (int k = 0; k < attempts[pass]; k++) {
            int xi = 1 + rng.nextInt(SIZE_X - 2);
            int zi = 1 + rng.nextInt(SIZE_Z - 2);
            // alturas del original, escaladas a este terreno (x0,6)
            int yi = lava ? rng.nextInt(rng.nextInt(rng.nextInt(67) + 5) + 5)
                          : rng.nextInt(rng.nextInt(72) + 5);
            if (yi < 1 || yi >= SIZE_Y - 1) continue;

            if (blocks[xi][yi + 1][zi] != BlockType::STONE) continue;
            if (blocks[xi][yi - 1][zi] != BlockType::STONE) continue;
            BlockType here = blocks[xi][yi][zi];
            if (here != BlockType::AIR && here != BlockType::STONE) continue;

            int stones = 0, airs = 0;
            const BlockType sides[4] = { blocks[xi - 1][yi][zi], blocks[xi + 1][yi][zi], blocks[xi][yi][zi - 1], blocks[xi][yi][zi + 1] };
            for (int j = 0; j < 4; j++) {
                if (sides[j] == BlockType::STONE) stones++;
                if (sides[j] == BlockType::AIR) airs++;
            }
            if (stones == 3 && airs == 1) {
                setBlockDirect(xi, yi, zi, lava ? BlockType::LAVA_FLOW : BlockType::WATER_FLOW, manager);
            }
        }
    }
}

// 1.1: debug screen, the "s" of Prof::printGenLine split: caves, lakes, trees, ores, the rest (ms per visible chunk)
static unsigned long long s_structTicks[5] = {};
void Chunk::resetGenStats() { for (int i = 0; i < 5; i++) s_structTicks[i] = 0; }
void Chunk::structText(char* buf, int size) {
    const unsigned n = Prof::visibleChunks();
    if (n == 0) { snprintf(buf, size, "cav-- lak-- tre-- ore-- oth--"); return; }
    const unsigned long long per = (unsigned long long)n * 33514ULL;
    snprintf(buf, size, "cav%u lak%u tre%u ore%u oth%u", (unsigned)(s_structTicks[0] / per), (unsigned)(s_structTicks[1] / per),
             (unsigned)(s_structTicks[2] / per), (unsigned)(s_structTicks[3] / per), (unsigned)(s_structTicks[4] / per));
}

void Chunk::printStructLine() {
    char b[48];
    structText(b, sizeof(b));
    iprintf("%s\n", b);
}

void Chunk::update(const ChunkManager* manager) {
    if (generationComplete) {
        { PROF(Prof::FACES); continueFaceCacheRecalc(manager); continueSectionVis(); }
        { PROF(Prof::SKY);   continueInitialSkyLight(manager); continueEmitterReseed(manager); }
        return;
    }

    if (genXi < SIZE_X) {
        if (s_dimension == 0 && !climateReady) {   // el clima del chunk se mide en 4 cuadros de ~2,5 ms (antes: 16 puntos de golpe, ~10 ms en la primera columna)
            PROFSTEP("climate");
            lat.fillRow(chunkX * SIZE_X, chunkZ * SIZE_Z, climateRow);
            if (++climateRow >= 4) climateReady = true;
            s_heavyDidOne = true;
            return;
        }
        PROF(Prof::GEN_COL);
        // Hasta 3 columnas por cuadro mientras quede presupuesto de tiempo (antes una sola: el terreno de cada chunk tardaba 64 cuadros).
        // La primera siempre se hace; las demás solo si no se pasó de los ~6 ms.
        int cols = 0;
        u32 lastColCost = 0;
        // 1.1: with a doubled budget (an iteration that neither draws nor ticks) twice the columns
        const int colLimit = WorldConfig::fastWorld() ? SIZE_X * SIZE_Z   // 1.2: Instant / Superflat columns cost almost nothing: all of them
                                                      : WorldConfig::genColsPerFrame() * (s_heavyBudget > HEAVY_BUDGET_TICKS ? 2 : 1);
        do {
            const u32 colStart = Prof::now();
            { PROFSTEP("column"); generateColumn(genXi, genZi); }
            s_heavyDidOne = true;
            if (!cavesDone) { // las cuevas se van simulando mientras se generan las columnas
                bool caveWork;
                PROFSTEP("caves prep");
                Caves::prepare(chunkX, chunkZ, caveWork);
            }
            genZi++;
            if (genZi >= SIZE_Z) {
                genZi = 0;
                genXi++;
            }
            cols++;
            lastColCost = Prof::now() - colStart;
        } while (genXi < SIZE_X && cols < colLimit && heavyBudgetLeft()
                 && (Prof::now() - s_heavyFrameStart) + lastColCost < s_heavyBudget * (u32)WorldConfig::budgetMul());   // no empieza otra columna si no le cabe (antes 2 columnas de 10 ms = 20+)
        return;
    }

    PROF(Prof::GEN_STRUCT);
    if (!cavesDone) {
        // 1.1: several carve steps per frame while less than half of the budget is spent (before: exactly one per frame)
        do {
            PROFSTEP("caves");
            const u32 t0 = Prof::now();
            if (generateCaves(manager)) cavesDone = true;
            s_structTicks[0] += Prof::now() - t0;
            s_heavyDidOne = true;
        } while (!cavesDone && heavyHalfLeft());
        if (!cavesDone || !heavyHalfLeft()) return; // árboles, menas y cactus empiezan cuando terminan las cuevas
    }
    s_structureGenActive = true;
    // Terreno terminado — repartimos las estructuras en varios frames separados, en vez de las 3 juntas de golpe.
    // 1.1: a phase step is followed by the next one in the same frame while less than half of the budget is spent (before: one step per
    // frame, so a chunk spent dozens of frames on steps of a fraction of a millisecond). The order of the phases is unchanged.
    do {
    const int phaseAtStart = structureGenPhase;
    const u32 phaseT0 = Prof::now();
    switch (structureGenPhase) {
        case 0: {
            PROFSTEP("lakes");
            if (generateLakes(manager)) { structureGenPhase = 1; structureGenXi = 0; structureGenZi = 0; }
            break;
        }
        case 1: {
            PROFSTEP("trees");
            bool done;
            generateTrees(manager, structureGenXi, structureGenZi, structureGenXi, structureGenZi, done);
            if (done) { structureGenPhase = 2; structureGenXi = 0; structureGenZi = 0; }
            break;
        }
        case 2: {
            PROFSTEP("ores");
            bool done;
            generateOres(manager, structureGenAttempt, structureGenAttempt, done);
            if (done) { structureGenPhase = 3; structureGenXi = 0; structureGenZi = 0; structureGenAttempt = 0; }
            break;
        }
        case 3: {
            PROFSTEP("cactus");
            bool done;
            generateCactus(manager, structureGenXi, structureGenZi, structureGenXi, structureGenZi, done);
            if (done) { structureGenPhase = 4; }
            break;
        }
        case 4: {
            PROFSTEP("springs");
            generateSprings(manager);
            structureGenPhase = 6;
            structureGenAttempt = 0;
            break;
        }
        case 6: {
            PROFSTEP("plants");
            if (generatePlantClusters(manager)) structureGenPhase = 7;
            break;
        }
        case 7: {
            PROFSTEP("dungeons");
            generateDungeons(manager);
            structureGenPhase = 5;
            break;
        }
        case 11: {   // 1.2: Instant: trees and plants in one step
            PROFSTEP("instant features");
            generateInstantFeatures(manager);
            structureGenPhase = 5;
            break;
        }
        case 10: {
            PROFSTEP("nether");
            if (generateNetherFeatures(manager)) structureGenPhase = 5;
            break;
        }
        case 5: {
            PROFSTEP("closing");
            generationComplete = true;
	    rebuildAllOccupancy();
            beginFullFaceCacheRecalc();
            initialSkyLightPending = true;
            initialSkyLightXi = 0;
            initialSkyLightZi = 0;
	    skyInitPhase = 0; skyInitDir = 0;
   	    skyBaseReady = false;
            break;
        }
    }
    s_structTicks[phaseAtStart == 0 ? 1 : phaseAtStart == 1 ? 2 : phaseAtStart == 2 ? 3 : 4] += Prof::now() - phaseT0;
    s_heavyDidOne = true;
    } while (!generationComplete && heavyHalfLeft());
    s_structureGenActive = false;
}

bool Chunk::isGenerationComplete() const {
    return generationComplete;
}

float Chunk::gridToWorldX(int xi) const {
    return chunkX * SIZE_X + xi - SIZE_X / 2.0f + 0.5f;
}

float Chunk::gridToWorldY(int yi) const {
    return -1.0f + yi * 1.0f;
}

float Chunk::gridToWorldZ(int zi) const {
    return chunkZ * SIZE_Z + zi - SIZE_Z / 2.0f + 0.5f;
}

MC_HOT bool Chunk::worldToGrid(float worldX, float worldY, float worldZ,
                         int& outXi, int& outYi, int& outZi) const {
    int xi = (int)(worldX - chunkX * SIZE_X + SIZE_X / 2.0f);
    int yi = (int)(worldY + 1.0f + 0.5f);
    int zi = (int)(worldZ - chunkZ * SIZE_Z + SIZE_Z / 2.0f);

    if (xi < 0 || xi >= SIZE_X) return false;
    if (yi < 0 || yi >= SIZE_Y) return false;
    if (zi < 0 || zi >= SIZE_Z) return false;

    outXi = xi;
    outYi = yi;
    outZi = zi;
    return true;
}

bool Chunk::isSolidAt(float worldX, float worldY, float worldZ) const {
    int xi, yi, zi;
    if (!worldToGrid(worldX, worldY, worldZ, xi, yi, zi)) return false;
    return isSolidCell(xi, yi, zi, worldX, worldY, worldZ);
}

// 1.1: the position inside the cell (soft float) is only worked out for a fence below or a partial block, the rare cases that need it
bool Chunk::isSolidCell(int xi, int yi, int zi, float worldX, float worldY, float worldZ) const {
    BlockType type = blocks[xi][yi][zi];
    if (yi > 0 && blocks[xi][yi - 1][zi] == BlockType::FENCE) {   // la valla llega a 1,5 de alto: su mitad de arriba esta en la celda de encima
        const float fy = worldY - (gridToWorldY(yi) - 0.5f);
        if (fy < 0.5f) return true;   // 1.1: BlockFence.getCollisionBoundingBoxFromPool is the whole cell (before only the post: walking on a fence fell through it)
    }
    if (isPartialBlock(type)) {   // puertas, trampilla, cama, pastel, losas, escaleras y valla: solo cuenta el punto que cae dentro de su caja (el cartel no estorba)
        if (!Partial::hasCollision(type)) return false;
        const float fx = worldX - (gridToWorldX(xi) - 0.5f), fy = worldY - (gridToWorldY(yi) - 0.5f), fz = worldZ - (gridToWorldZ(zi) - 0.5f);
        float boxes[9][6]; const int nb = Partial::collisionBoxes(type, liquidMetaGet(xi, yi, zi), boxes);
        for (int k = 0; k < nb; k++) {
            const float* bd = boxes[k];
            if (fx >= bd[0] && fx <= bd[3] && fy >= bd[1] && fy < bd[4] && fz >= bd[2] && fz <= bd[5]) return true;   // arriba estricto: parado justo sobre la losa no choca
        }
        return false;
    }
    return type != BlockType::AIR && type != BlockType::TALLGRASS &&
           !isLiquidBlock(type) && !isTorchBlock(type) && type != BlockType::FIRE && type != BlockType::PORTAL &&
           type != BlockType::SNOW_LAYER && type != BlockType::DEAD_BUSH &&
           !isCrossPlant(type);
}

// 1.1: the occupancy predicate (isSolidGrid / rebuildColumnOccupancy) as a 256-bit table, built the first time from the same expression
static const u32* occSolidTable() {
    static u32 tab[8];
    static bool ready = false;
    if (!ready) {
        for (int i = 0; i < 256; i++) {
            const BlockType type = (BlockType)i;
            const bool solid = type != BlockType::AIR && type != BlockType::TALLGRASS && !isLiquidBlock(type) &&
                               !isTorchBlock(type) && type != BlockType::FIRE && type != BlockType::PORTAL && type != BlockType::SNOW_LAYER && type != BlockType::DEAD_BUSH &&
                               !isCrossPlant(type) && !isPartialBlock(type) && type != BlockType::GLASS && type != BlockType::ICE;
            if (solid) tab[i >> 5] |= 1u << (i & 31);
        }
        ready = true;
    }
    return tab;
}

bool Chunk::isSolidGrid(int xi, int yi, int zi) const {
    if (xi < 0 || xi >= SIZE_X) return false;
    if (yi < 0 || yi >= SIZE_Y) return false;
    if (zi < 0 || zi >= SIZE_Z) return false;
    const unsigned t = (unsigned)blocks[xi][yi][zi];
    return (occSolidTable()[t >> 5] >> (t & 31)) & 1u;
}

static void drawCrossQuad(TextureCell cell, u8 tintR, u8 tintG, u8 tintB) {
    int u0 = cell.col * 16, v0 = cell.row * 16;
    int u1 = u0 + 16, v1 = v0 + 16;

    glColor3b(tintR, tintG, tintB);

    glBegin(GL_QUADS);
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1)); glVertex3v16(floattov16(-0.5f), floattov16(-0.5f), floattov16(-0.5f));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1)); glVertex3v16(floattov16( 0.5f), floattov16(-0.5f), floattov16( 0.5f));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0)); glVertex3v16(floattov16( 0.5f), floattov16( 0.5f), floattov16( 0.5f));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0)); glVertex3v16(floattov16(-0.5f), floattov16( 0.5f), floattov16(-0.5f));

        GFX_TEX_COORD = TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1)); glVertex3v16(floattov16(-0.5f), floattov16(-0.5f), floattov16( 0.5f));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1)); glVertex3v16(floattov16( 0.5f), floattov16(-0.5f), floattov16(-0.5f));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0)); glVertex3v16(floattov16( 0.5f), floattov16( 0.5f), floattov16(-0.5f));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0)); glVertex3v16(floattov16(-0.5f), floattov16( 0.5f), floattov16( 0.5f));
    glEnd();
}

static void drawCenteredCrossQuad(TextureCell cell, u8 tintR, u8 tintG, u8 tintB) {
    int u0 = cell.col * 16, v0 = cell.row * 16;
    int u1 = u0 + 16, v1 = v0 + 16;

    glColor3b(tintR, tintG, tintB);

    glBegin(GL_QUADS);
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1)); glVertex3v16(floattov16(-0.5f), floattov16(-0.5f), floattov16(0));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1)); glVertex3v16(floattov16( 0.5f), floattov16(-0.5f), floattov16(0));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0)); glVertex3v16(floattov16( 0.5f), floattov16( 0.5f), floattov16(0));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0)); glVertex3v16(floattov16(-0.5f), floattov16( 0.5f), floattov16(0));

        GFX_TEX_COORD = TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1)); glVertex3v16(floattov16(0), floattov16(-0.5f), floattov16(-0.5f));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1)); glVertex3v16(floattov16(0), floattov16(-0.5f), floattov16( 0.5f));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0)); glVertex3v16(floattov16(0), floattov16( 0.5f), floattov16( 0.5f));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0)); glVertex3v16(floattov16(0), floattov16( 0.5f), floattov16(-0.5f));
    glEnd();
}

// Tipos que el camino LOD no dibuja (hojas, plantas, antorchas...)
static inline bool lodSkipTop(BlockType t) {
    return t == BlockType::TALLGRASS || isTorchBlock(t) || t == BlockType::FIRE || t == BlockType::PORTAL || t == BlockType::CACTUS ||
           t == BlockType::OAK_LEAVES || t == BlockType::BIRCH_LEAVES || t == BlockType::SNOW_LAYER || t == BlockType::SPRUCE_LEAVES ||
           t == BlockType::DEAD_BUSH || isCrossPlant(t) || isPartialBlock(t);
}

static void drawLodTopQuad(TextureCell cell, u8 tintR, u8 tintG, u8 tintB, float s = 1.0f) {
    const float h = 0.5f * s;
    int u0 = cell.col * 16, v0 = cell.row * 16;
    int u1 = u0 + 16, v1 = v0 + 16;

    glBegin(GL_QUADS);
        glColor3b(tintR, tintG, tintB);
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1)); glVertex3v16(floattov16(-h), floattov16(0.5f), floattov16( h));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1)); glVertex3v16(floattov16( h), floattov16(0.5f), floattov16( h));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0)); glVertex3v16(floattov16( h), floattov16(0.5f), floattov16(-h));
        GFX_TEX_COORD = TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0)); glVertex3v16(floattov16(-h), floattov16(0.5f), floattov16(-h));
    glEnd();
}

static u32 packTexCoordCell(TextureCell cell, int corner) {
    int u0 = cell.col * 16, v0 = cell.row * 16;
    int u1 = u0 + 16, v1 = v0 + 16;
    switch (corner) {
        case 0: return TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1));
        case 1: return TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1));
        case 2: return TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0));
        default: return TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0));
    }
}

// Arma la lista del camino LOD. 1.1: "far terrain" instead of loose column tops. The top of each column is its highest full block (plants,
// torches, fences, doors... are looked through, leaves count with their opaque texture), so there are no holes; and each top gets side
// walls ("skirts") down to the lower neighbour top (2 blocks at the chunk edge), shaded like Minecraft faces, so slopes and cliffs look
// solid from far away. coarse = cells of 2 x 2 columns. Positions are relative to the chunk origin in X and Z and absolute in Y.
static void applyLight(u8 raw, u8 baseR, u8 baseG, u8 baseB, u8& outR, u8& outG, u8& outB);
static int s_lodSkySubtract = 0;   // 1.1: far terrain is lit like an open-sky block (set by ChunkManager::setSkylightSubtract)
void Chunk::setLodSkySubtract(int v) { s_lodSkySubtract = v; }

static inline bool lodSeeThrough(BlockType t) {
    return t == BlockType::AIR || t == BlockType::TALLGRASS || isTorchBlock(t) || t == BlockType::FIRE || t == BlockType::PORTAL ||
           t == BlockType::DEAD_BUSH || isCrossPlant(t) || isPartialBlock(t);
}

bool Chunk::buildLodList(bool coarse) {
    // 1.1: built in the scratch buffer; with block walls a mountain chunk can need more, then it is built again straight into a
    // buffer of the exact size (as the bands; before, an overflow left the chunk without LOD)
    int topMin = SIZE_Y, topMax = -1;   // 1.2: the range of the column tops, for the view test of the LOD (Chunk::draw)
    auto emit = [&](DisplayListBuilder& b) {
        // top layer of every column (-1 = none)
        int topY[SIZE_X][SIZE_Z];
        for (int x = 0; x < SIZE_X; x++)
            for (int z = 0; z < SIZE_Z; z++) {
                int y = columnMaxY[x][z];
                if (y < columnMinY[x][z]) { topY[x][z] = -1; continue; }
                if (s_dimension == -1) {
                    // 1.1 Nether: the top of the column is the bedrock ceiling, whose top face is never seen from inside. The far terrain is the
                    // floor instead: down through the ceiling to the first open cell, then down to the first block under it (a pillar: none)
                    y = SIZE_Y - 1;
                    while (y >= 0 && !lodSeeThrough(blocks[x][y][z])) y--;
                }
                while (y >= 0 && lodSeeThrough(blocks[x][y][z])) y--;
                topY[x][z] = y;
                if (y >= 0) { if (y < topMin) topMin = y; if (y > topMax) topMax = y; }
            }
        const int step = coarse ? 2 : 1, cells = SIZE_X / step;
        int cellY[SIZE_X][SIZE_Z], cellX[SIZE_X][SIZE_Z], cellZ[SIZE_X][SIZE_Z];   // per cell: top layer and the column it comes from
        for (int cx = 0; cx < cells; cx++)
            for (int cz = 0; cz < cells; cz++) {
                int best = -1, bx = cx * step, bz = cz * step;
                for (int a = 0; a < step; a++)
                    for (int c = 0; c < step; c++) {
                        const int ty = topY[cx * step + a][cz * step + c];
                        if (ty > best) { best = ty; bx = cx * step + a; bz = cz * step + c; }
                    }
                cellY[cx][cz] = best; cellX[cx][cz] = bx; cellZ[cx][cz] = bz;
            }
        const float qh = coarse ? 1.0f : 0.5f;
        const v16 h = (v16)(qh * 4096.0f), top = 2048;
        static const int NDX[4] = { 0, 0, -1, 1 }, NDZ[4] = { -1, 1, 0, 0 };
        for (int cx = 0; cx < cells; cx++) {
            for (int cz = 0; cz < cells; cz++) {
                const int ty = cellY[cx][cz];
                if (ty < 0) continue;
                const int xi = cellX[cx][cz], zi = cellZ[cx][cz];
                const BlockType topType = blocks[xi][ty][zi];
                TextureCell lodTop, lodSide, lodBottom;
                getBlockTextures(topType, lodTop, lodSide, lodBottom);
                u8 tr, tg, tb;
                columnTint(topType, xi, zi, tr, tg, tb);
                if (s_dimension == -1) {   // 1.1: the Nether has no sky: the light of the open cell above the floor (the lava's glow...)
                    applyLight(ty + 1 < SIZE_Y ? lightData[xi][ty + 1][zi] : 0, tr, tg, tb, tr, tg, tb);
                } else {   // 1.1: the sky light of the time of day (before, far tops stayed bright at night)
                    const int sky = 15 - s_lodSkySubtract;
                    applyLight((u8)((sky < 0 ? 0 : sky) << 4), tr, tg, tb, tr, tg, tb);
                }
                // 1.1: the same translation in integers ((cx * step + 0.5 when coarse) and gridToWorldY(ty) = ty - 1, times 4096)
                b.mtxPush();
                b.mtxTrans(cx * step * 4096 + (coarse ? 2048 : 0), (ty - 1) * 4096, cz * step * 4096 + (coarse ? 2048 : 0));
                b.begin(GL_QUADS);
                {
                    const int u0 = lodTop.col * 16, v0 = lodTop.row * 16, u1 = u0 + 16, v1 = v0 + 16;
                    b.color3b(tr, tg, tb);
                    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1))); b.vertex(-h, top,  h);
                    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1))); b.vertex( h, top,  h);
                    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0))); b.vertex( h, top, -h);
                    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0))); b.vertex(-h, top, -h);
                }
                // skirts: north (-z), south (+z), west (-x), east (+x). Options::lodWalls: 0 = one texture per block, 1 = one stretched texture
                // per wall, 2 = no walls
                const int wallMode = Options::get().lodWalls;
                const bool leaves = isLeavesBlock(topType);
                const int su0 = lodSide.col * 16, sv0 = lodSide.row * 16, su1 = su0 + 16, sv1 = sv0 + 16;
                for (int d = 0; d < 4 && wallMode != 2; d++) {
                    const int nx = cx + NDX[d], nz = cz + NDZ[d];
                    int depth;
                    if (nx < 0 || nx >= cells || nz < 0 || nz >= cells) depth = 2;   // the neighbour chunk is not known here
                    else {
                        const int ny = cellY[nx][nz];
                        depth = ny < 0 ? 2 : ty - ny;
                    }
                    if (depth <= 0) continue;
                    if (depth > 6) depth = 6;
                    if (leaves && depth > 2) depth = 2;   // a tree crown is a thick canopy, not a green pillar down to the ground
                    const int shade = d < 2 ? 204 : 153;   // Minecraft face shading: 0,8 for north / south, 0,6 for east / west
                    u8 wr = 255, wg = 255, wb = 255;   // walls: white (or the leaf tint), lit like the top
                    if (leaves) { wr = tr; wg = tg; wb = tb; }
                    else if (s_dimension == -1) applyLight(ty + 1 < SIZE_Y ? lightData[xi][ty + 1][zi] : 0, 255, 255, 255, wr, wg, wb);   // 1.1: lit like the top
                    else { const int sky = 15 - s_lodSkySubtract; applyLight((u8)((sky < 0 ? 0 : sky) << 4), 255, 255, 255, wr, wg, wb); }
                    b.color3b((u8)((wr * shade) >> 8), (u8)((wg * shade) >> 8), (u8)((wb * shade) >> 8));
                    // the wall runs from corner A to corner B (seen from outside, counter-clockwise like the top)
                    v16 ax, az, bxv, bzv;
                    if (d == 0)      { ax = -h; az = -h; bxv =  h; bzv = -h; }
                    else if (d == 1) { ax =  h; az =  h; bxv = -h; bzv =  h; }
                    else if (d == 2) { ax = -h; az =  h; bxv = -h; bzv = -h; }
                    else             { ax =  h; az = -h; bxv =  h; bzv =  h; }
                    const int rows = wallMode == 0 ? depth : 1;          // blocks: one texture per block of height and per column of width
                    const int segs = wallMode == 0 ? step : 1;
                    const int rowH = wallMode == 0 ? 4096 : depth * 4096;
                    for (int r = 0; r < rows; r++) {
                        const v16 y0 = (v16)(top - r * rowH), y1 = (v16)(top - (r + 1) * rowH);
                        for (int sg = 0; sg < segs; sg++) {
                            // segs is 1 or 2: the / of the original without the library division (truncating toward zero, as /)
                            auto divSegs = [segs](int v) { return segs == 1 ? v : (v + (v < 0 ? 1 : 0)) >> 1; };
                            const v16 pax = (v16)(ax + divSegs((bxv - ax) * sg)), paz = (v16)(az + divSegs((bzv - az) * sg));
                            const v16 pbx = (v16)(ax + divSegs((bxv - ax) * (sg + 1))), pbz = (v16)(az + divSegs((bzv - az) * (sg + 1)));
                            b.texCoordPacked(TEXTURE_PACK(TexUV::lo(su0), TexUV::lo(sv0))); b.vertex(pax, y0, paz);
                            b.texCoordPacked(TEXTURE_PACK(TexUV::hi(su1), TexUV::lo(sv0))); b.vertex(pbx, y0, pbz);
                            b.texCoordPacked(TEXTURE_PACK(TexUV::hi(su1), TexUV::hi(sv1))); b.vertex(pbx, y1, pbz);
                            b.texCoordPacked(TEXTURE_PACK(TexUV::lo(su0), TexUV::hi(sv1))); b.vertex(pax, y1, paz);
                        }
                    }
                }
                b.end();
                b.mtxPop(1);
            }
        }
    };
    DisplayListBuilder b(s_dlScratch, DL_SCRATCH_WORDS);
    emit(b);
    const u32 words = b.finish();
    freeLodList();
    lodWallsBuilt = Options::get().lodWalls;
    lodTopMin = (s16)(topMax >= 0 ? topMin : 0); lodTopMax = (s16)(topMax >= 0 ? topMax : 0);
    if (words == 0) { lodDirty = false; lodCoarse = coarse; return true; }   // vacia: no hay nada que dibujar
    u32* buf = dlHeapAllows((1 + words) * 4) ? new (std::nothrow) u32[1 + words] : nullptr;
    if (!buf) { s_dlRamShort = true; return false; }   // 1.1.2
    int verts;
    if (!b.overflowed()) {
        memcpy(buf, s_dlScratch, (1 + words) * sizeof(u32));
        verts = (int)b.getVertexCount();
    } else {
        DisplayListBuilder w(buf);
        emit(w);
        w.finish();
        verts = (int)w.getVertexCount();
    }
    flushList(buf);
    dlLod = buf;
    dlLodVerts = verts;
    s_dlTotalBytes += (int)((1 + words) * 4);
    lodDirty = false;
    lodCoarse = coarse;
    return true;
}

static u8 packLightWithSubtract(u8 sky, u8 blk, const ChunkManager* manager) {
    if (manager) {
        int adjustedSky = (int)sky - manager->getSkylightSubtract();
        sky = (adjustedSky < 0) ? 0 : (u8)adjustedSky;
    }
    return (sky << 4) | blk;
}

u8 Chunk::getFaceLightRaw(int nxi, int nyi, int nzi, const ChunkManager* manager) const {
    if (nyi < 0 || nyi >= SIZE_Y) return 0x00;

    if (nxi >= 0 && nxi < SIZE_X && nzi >= 0 && nzi < SIZE_Z) {
        return packLightWithSubtract(getSkyLight(nxi, nyi, nzi), getBlockLight(nxi, nyi, nzi), manager);
    }

    if (!manager) return 0xFF;

    Chunk* nc = manager->getChunkByChunkCoord(chunkX + (nxi >> 3), chunkZ + (nzi >> 3));   // 1.1: integer neighbour lookup (see metaNear)
    if (!nc) return 0xFF;
    const int lxi = nxi & 7, lzi = nzi & 7;
    return packLightWithSubtract(nc->getSkyLight(lxi, nyi, lzi), nc->getBlockLight(lxi, nyi, lzi), manager);
}

static void applyLight(u8 raw, u8 baseR, u8 baseG, u8 baseB, u8& outR, u8& outG, u8& outB) {
    u8 sky = (raw >> 4) & 0x0F;
    u8 blk = raw & 0x0F;
    u8 level = sky > blk ? sky : blk;
    bool warm = blk > sky;

    static const u8 LIGHT_CURVE[16] = {
        51, 55, 59, 63, 68, 74, 80, 88,
        96, 107, 119, 134, 153, 177, 210, 255
    };
    u8 factor = LIGHT_CURVE[level];

    // WorldProviderHell.generateLightBrightnessTable: el Nether tiene un mínimo de brillo de 0,1 en vez de 0,05; esta tabla es la
    // diferencia entre las dos curvas de la Beta (0,05 * (1 - g) en una escala de 0 a 255) y se suma a la curva de este juego
    if (s_dimension == -1) {
        static const u8 NETHER_BOOST[16] = { 13, 13, 12, 12, 12, 11, 11, 10, 10, 9, 9, 8, 6, 5, 3, 0 };
        unsigned int boosted = (unsigned int)factor + NETHER_BOOST[level];
        factor = boosted > 255 ? 255 : (u8)boosted;
    }

    // 1.1: x / 255 for x <= 255 * 255 without the library division (exact for every x in that range)
    auto div255 = [](unsigned x) -> u16 { return (u16)((x + (x >> 8) + 1) >> 8); };
    u16 r = div255((unsigned)baseR * factor);
    u16 g = div255((unsigned)baseG * factor);
    u16 bl = div255((unsigned)baseB * factor);

    if (warm) {
        u16 warmBoost = (255 - factor) / 4;
        r  = (r + warmBoost > 255) ? 255 : r + warmBoost;
        g  = (g + warmBoost/2 > 255) ? 255 : g + warmBoost/2;
        bl = (bl > warmBoost/2) ? bl - warmBoost/2 : 0;
    }

    outR = (u8)r; outG = (u8)g; outB = (u8)bl;
}

void Chunk::snowifyTreeTop(const ChunkManager* manager, int xi, int zi, int maxRadius, int baseY, int maxHeight) {
    int scanTopY = baseY + maxHeight;
    if (scanTopY >= SIZE_Y) scanTopY = SIZE_Y - 1;

    for (int dx = -maxRadius; dx <= maxRadius; dx++) {
        for (int dz = -maxRadius; dz <= maxRadius; dz++) {
            int nlXi = xi + dx;
            int nlZi = zi + dz;
            bool inThisChunk = (nlXi >= 0 && nlXi < SIZE_X && nlZi >= 0 && nlZi < SIZE_Z);

            float columnWorldX = gridToWorldX(nlXi);
            float columnWorldZ = gridToWorldZ(nlZi);

            // El bioma que importa es el de ESTA columna puntual, no
            // el del origen del árbol — una copa puede asomarse fuera
            // del límite de la taiga, o meterse adentro desde afuera.
            BiomeType columnBiome;
            if (inThisChunk) {
                columnBiome = biomeColumn[nlXi][nlZi];
            } else if (manager) {
                columnBiome = manager->getBiomeAt(columnWorldX, columnWorldZ);
            } else {
                continue;
            }
            if (columnBiome != BiomeType::TAIGA) continue;

            for (int ly = scanTopY; ly >= baseY; ly--) {
                float worldY = gridToWorldY(ly);
                BlockType foundType = BlockType::AIR;

                if (inThisChunk) {
                    if (ly < 0 || ly >= SIZE_Y) continue;
                    foundType = blocks[nlXi][ly][nlZi];
                } else if (manager) {
                    Chunk* neighbor = manager->getChunkAt(columnWorldX, columnWorldZ);
                    if (!neighbor) continue;
                    int nXi, nYi, nZi;
                    if (!neighbor->worldToGrid(columnWorldX, worldY, columnWorldZ, nXi, nYi, nZi)) continue;
                    foundType = neighbor->getBlockType(nXi, nYi, nZi);
                } else {
                    continue;
                }

                if (foundType == BlockType::AIR) continue;

                bool isTreeTop = (foundType == BlockType::SPRUCE_LEAVES || foundType == BlockType::SPRUCE_LOG ||
                                   foundType == BlockType::OAK_LEAVES   || foundType == BlockType::OAK_LOG ||
                                   foundType == BlockType::BIRCH_LEAVES || foundType == BlockType::BIRCH_LOG);

                if (isTreeTop) {
                    int snowLy = ly + 1;
                    float snowWorldY = gridToWorldY(snowLy);

                    if (inThisChunk) {
                        if (snowLy >= 0 && snowLy < SIZE_Y && blocks[nlXi][snowLy][nlZi] == BlockType::AIR) {
                            setBlockDirect(nlXi, snowLy, nlZi, BlockType::SNOW_LAYER, manager);
                        }
                    } else if (manager) {
                        Chunk* neighbor = manager->getChunkAt(columnWorldX, columnWorldZ);
                        if (neighbor) {
                            int nXi, nYi, nZi;
                            if (neighbor->worldToGrid(columnWorldX, snowWorldY, columnWorldZ, nXi, nYi, nZi)) {
                                if (neighbor->getBlockType(nXi, nYi, nZi) == BlockType::AIR) {
                                    neighbor->setBlockDirect(nXi, nYi, nZi, BlockType::SNOW_LAYER, manager);
                                }
                            }
                        }
                    }
                }
                break;
            }
        }
    }
}


static void emitSnowLayer(DisplayListBuilder& b, float lx, float ly, float lz,
                           TextureCell cell, u8 lightRaw) {
    int u0 = cell.col * 16, v0 = cell.row * 16;
    int u1 = u0 + 16, v1 = v0 + 16;

    u8 r, g, bl; applyLight(lightRaw, 255, 255, 255, r, g, bl);

    // 1.1: the vertices in 4.12 fixed point from the integer cell position (lx, ly, lz are whole numbers): the same values as
    // floattov16 of the float sums, without ~360 software float operations per snow layer
    const v16 X = (v16)((int)lx << 12), Y = (v16)((int)ly << 12), Z = (v16)((int)lz << 12);
    const v16 xm = X - 2048, xp = X + 2048, zm = Z - 2048, zp = Z + 2048, yb = Y - 2048;
    const v16 yt = Y - 1536;   // -0.5 + 2/16: 2/16 de bloque de alto

    b.begin(GL_QUADS);
    b.color3b(r, g, bl);

    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1))); b.vertex(xm, yt, zp);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1))); b.vertex(xp, yt, zp);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0))); b.vertex(xp, yt, zm);
    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0))); b.vertex(xm, yt, zm);

    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1))); b.vertex(xm, yb, zp);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1))); b.vertex(xp, yb, zp);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0))); b.vertex(xp, yt, zp);
    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0))); b.vertex(xm, yt, zp);

    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1))); b.vertex(xp, yb, zm);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1))); b.vertex(xm, yb, zm);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0))); b.vertex(xm, yt, zm);
    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0))); b.vertex(xp, yt, zm);

    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1))); b.vertex(xm, yb, zm);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1))); b.vertex(xm, yb, zp);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0))); b.vertex(xm, yt, zp);
    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0))); b.vertex(xm, yt, zm);

    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1))); b.vertex(xp, yb, zp);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1))); b.vertex(xp, yb, zm);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0))); b.vertex(xp, yt, zm);
    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0))); b.vertex(xp, yt, zp);

    b.end();
}

// Estas tres calcan exactamente el winding/UV de Cube::draw y de
// drawCrossQuad/drawCenteredCrossQuad, pero escriben a un
// DisplayListBuilder en vez de llamar a GL directo, y usan
// coordenadas LOCALES dentro de la banda (lx,ly,lz) en vez de
// coordenadas de mundo — así los vértices siempre caben en v16.
static void emitCube(DisplayListBuilder& b, int lx, int ly, int lz,   // 1.1: integer cell position (was float, converted back here)
                      TextureCell topCell, TextureCell sideCell, TextureCell bottomCell,
                      FaceMask faces, u8 tintR, u8 tintG, u8 tintB, bool tintAllFaces,
                      u8 lightSouth, u8 lightNorth, u8 lightWest, u8 lightEast,
                      u8 lightBottom, u8 lightTop, float topSink = 0.0f,
                      int frontDir = -1, TextureCell frontCell = {0, 0},
                      float sideInset = 0.0f, const TextureCell* sideOverride = nullptr) {
    // Coordenadas en punto fijo 4.12 (4096 = 1 bloque), una sola vez por bloque
    const v16 H = 2048; // medio bloque
    v16 cx = (v16)(lx << 12);
    v16 cy = (v16)(ly << 12);
    v16 cz = (v16)(lz << 12);
    v16 x0 = cx - H, x1 = cx + H;
    v16 y0 = cy - H, y1 = cy + H;
    v16 z0 = cz - H, z1 = cz + H;
    v16 yTop = (topSink != 0.0f) ? (v16)(y1 - (v16)(topSink * 4096.0f)) : y1;

    // Costados metidos hacia adentro (cactus): se trasladan, no se achican
    const v16 inset = (v16)(sideInset * 4096.0f);
    const v16 zS = z1 - inset, zN = z0 + inset, xW = x0 + inset, xE = x1 - inset;

    u8 sideR = tintAllFaces ? tintR : 255;
    u8 sideG = tintAllFaces ? tintG : 255;
    u8 sideB = tintAllFaces ? tintB : 255;

    // sideOverride (cofre): una textura distinta para cada cara lateral, en el orden sur, norte, oeste, este
    const TextureCell cSouth = sideOverride ? sideOverride[0] : ((frontDir == 0) ? frontCell : sideCell);
    const TextureCell cNorth = sideOverride ? sideOverride[1] : ((frontDir == 1) ? frontCell : sideCell);
    const TextureCell cWest  = sideOverride ? sideOverride[2] : ((frontDir == 2) ? frontCell : sideCell);
    const TextureCell cEast  = sideOverride ? sideOverride[3] : ((frontDir == 3) ? frontCell : sideCell);

    b.begin(GL_QUADS);

    if (faces.south) {
        u8 r, g, bl; applyLight(lightSouth, sideR, sideG, sideB, r, g, bl);
        b.color3b(r, g, bl);
        b.texCoordPacked(packTexCoordCell(cSouth, 0)); b.vertex(x0, y0, zS);
        b.texCoordPacked(packTexCoordCell(cSouth, 1)); b.vertex(x1, y0, zS);
        b.texCoordPacked(packTexCoordCell(cSouth, 2)); b.vertex(x1, y1, zS);
        b.texCoordPacked(packTexCoordCell(cSouth, 3)); b.vertex(x0, y1, zS);
    }
    if (faces.north) {
        u8 r, g, bl; applyLight(lightNorth, sideR, sideG, sideB, r, g, bl);
        b.color3b(r, g, bl);
        b.texCoordPacked(packTexCoordCell(cNorth, 0)); b.vertex(x1, y0, zN);
        b.texCoordPacked(packTexCoordCell(cNorth, 1)); b.vertex(x0, y0, zN);
        b.texCoordPacked(packTexCoordCell(cNorth, 2)); b.vertex(x0, y1, zN);
        b.texCoordPacked(packTexCoordCell(cNorth, 3)); b.vertex(x1, y1, zN);
    }
    if (faces.west) {
        u8 r, g, bl; applyLight(lightWest, sideR, sideG, sideB, r, g, bl);
        b.color3b(r, g, bl);
        b.texCoordPacked(packTexCoordCell(cWest, 0)); b.vertex(xW, y0, z0);
        b.texCoordPacked(packTexCoordCell(cWest, 1)); b.vertex(xW, y0, z1);
        b.texCoordPacked(packTexCoordCell(cWest, 2)); b.vertex(xW, y1, z1);
        b.texCoordPacked(packTexCoordCell(cWest, 3)); b.vertex(xW, y1, z0);
    }
    if (faces.east) {
        u8 r, g, bl; applyLight(lightEast, sideR, sideG, sideB, r, g, bl);
        b.color3b(r, g, bl);
        b.texCoordPacked(packTexCoordCell(cEast, 0)); b.vertex(xE, y0, z1);
        b.texCoordPacked(packTexCoordCell(cEast, 1)); b.vertex(xE, y0, z0);
        b.texCoordPacked(packTexCoordCell(cEast, 2)); b.vertex(xE, y1, z0);
        b.texCoordPacked(packTexCoordCell(cEast, 3)); b.vertex(xE, y1, z1);
    }
    if (faces.bottom) {
        u8 r, g, bl; applyLight(lightBottom, sideR, sideG, sideB, r, g, bl);
        b.color3b(r, g, bl);
        b.texCoordPacked(packTexCoordCell(bottomCell, 0)); b.vertex(x0, y0, z0);
        b.texCoordPacked(packTexCoordCell(bottomCell, 1)); b.vertex(x1, y0, z0);
        b.texCoordPacked(packTexCoordCell(bottomCell, 2)); b.vertex(x1, y0, z1);
        b.texCoordPacked(packTexCoordCell(bottomCell, 3)); b.vertex(x0, y0, z1);
    }
    b.end();

    if (faces.top) {
        u8 r, g, bl; applyLight(lightTop, tintR, tintG, tintB, r, g, bl);
        b.begin(GL_QUADS);
        b.color3b(r, g, bl);
        b.texCoordPacked(packTexCoordCell(topCell, 0)); b.vertex(x0, yTop, z1);
        b.texCoordPacked(packTexCoordCell(topCell, 1)); b.vertex(x1, yTop, z1);
        b.texCoordPacked(packTexCoordCell(topCell, 2)); b.vertex(x1, yTop, z0);
        b.texCoordPacked(packTexCoordCell(topCell, 3)); b.vertex(x0, yTop, z0);
        b.end();
    }
}

static void emitCrossQuad(DisplayListBuilder& b, float lx, float ly, float lz,
                           TextureCell cell, u8 tintR, u8 tintG, u8 tintB, u8 lightRaw) {
    int u0 = cell.col * 16, v0 = cell.row * 16;
    int u1 = u0 + 16, v1 = v0 + 16;

    u8 r, g, bl; applyLight(lightRaw, tintR, tintG, tintB, r, g, bl);

    // 1.1: integer cell position -> 4.12 fixed point directly (the same values as floattov16 of the float sums, see emitSnowLayer)
    const v16 X = (v16)((int)lx << 12), Y = (v16)((int)ly << 12), Z = (v16)((int)lz << 12);
    const v16 xm = X - 2048, xp = X + 2048, ym = Y - 2048, yp = Y + 2048, zm = Z - 2048, zp = Z + 2048;

    b.begin(GL_QUADS);
    b.color3b(r, g, bl);

    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1))); b.vertex(xm, ym, zm);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1))); b.vertex(xp, ym, zp);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0))); b.vertex(xp, yp, zp);
    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0))); b.vertex(xm, yp, zm);

    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1))); b.vertex(xm, ym, zp);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1))); b.vertex(xp, ym, zm);
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0))); b.vertex(xp, yp, zm);
    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0))); b.vertex(xm, yp, zp);
    b.end();
}

static void emitCenteredCrossQuad(DisplayListBuilder& b, float lx, float ly, float lz,
                                   TextureCell cell, u8 tintR, u8 tintG, u8 tintB, u8 lightRaw) {
    int u0 = cell.col * 16, v0 = cell.row * 16;
    int u1 = u0 + 16, v1 = v0 + 16;

    u8 r, g, bl; applyLight(lightRaw, tintR, tintG, tintB, r, g, bl);

    b.begin(GL_QUADS);
    b.color3b(r, g, bl);

    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1))); b.vertex(V(lx-0.5f), V(ly-0.5f), V(lz));
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1))); b.vertex(V(lx+0.5f), V(ly-0.5f), V(lz));
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0))); b.vertex(V(lx+0.5f), V(ly+0.5f), V(lz));
    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0))); b.vertex(V(lx-0.5f), V(ly+0.5f), V(lz));

    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1))); b.vertex(V(lx), V(ly-0.5f), V(lz-0.5f));
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1))); b.vertex(V(lx), V(ly-0.5f), V(lz+0.5f));
    b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0))); b.vertex(V(lx), V(ly+0.5f), V(lz+0.5f));
    b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0))); b.vertex(V(lx), V(ly+0.5f), V(lz-0.5f));
    b.end();
}

// Modelo de la antorcha de Beta 1.7.3 (RenderBlocks.renderTorchAtAngle): 5 quads, siempre a brillo completo
// (renderBlockTorch fuerza brillo 1.0 en los bloques que emiten luz).
static void emitTorch(DisplayListBuilder& b, float lx, float ly, float lz, int meta, TextureCell cell = TextureCell{0, 5}, u8 cr = 255, u8 cg = 255, u8 cb = 255) {
    Torch::Vtx v[Torch::MODEL_VERTS];
    Torch::buildModel(meta, v);   // cell: la textura (por defecto la de getBlockTextures(TORCH)); cr, cg, cb: el color

    b.begin(GL_QUADS);
    b.color3b(cr, cg, cb);
    for (int i = 0; i < Torch::MODEL_VERTS; i++) {
        float px = lx + v[i].x, py = ly + v[i].y, pz = lz + v[i].z;
        // VERTEX10 llega hasta +7.98: en la última columna la parte de la antorcha de pared que se mete dentro
        // del bloque de apoyo (oculta) se recorta en vez de dar la vuelta
        if (px > 7.98f) px = 7.98f;
        if (pz > 7.98f) pz = 7.98f;
        b.texCoordPacked(TEXTURE_PACK(TexUV::clampIn((float)(cell.col * 16) + v[i].u, cell.col * 16), TexUV::clampIn((float)(cell.row * 16) + v[i].v, cell.row * 16)));
        b.vertex(V(px), V(py), V(pz));
    }
    b.end();
}

// ---------------------------------------------------------------------------------------------------------
// Líquidos de Beta 1.7.3
// ---------------------------------------------------------------------------------------------------------

// BlockFluid.shouldSideBeRendered: una cara lateral o inferior se dibuja si el vecino no es opaco
static inline bool hidesLiquidFace(BlockType t) { return isLightOpaque(t) && !isLiquidBlock(t); }

static u8 brighterRaw(u8 a, u8 b) {
    int la = ((a >> 4) > (a & 15)) ? (a >> 4) : (a & 15);
    int lb = ((b >> 4) > (b & 15)) ? (b >> 4) : (b & 15);
    return lb > la ? b : a;
}

int Chunk::metaNear(int xi, int yi, int zi, const ChunkManager* manager) const {
    if (yi < 0 || yi >= SIZE_Y) return 0;
    if (xi >= 0 && xi < SIZE_X && zi >= 0 && zi < SIZE_Z) return liquidMetaGet(xi, yi, zi);
    if (!manager) return 0;
    // 1.1: the neighbour chunk and cell in integers (before: grid -> world floats -> chunk and cell again, ~300 instructions of soft float)
    Chunk* n = manager->getChunkByChunkCoord(chunkX + (xi >> 3), chunkZ + (zi >> 3));
    if (!n || !n->isGenerationComplete()) return 0;
    return n->liquidMetaGet(xi & 7, yi, zi & 7);
}

// Escritura de una celda por la simulación de líquidos. Misma masa (quieta <-> corriente, cambio de nivel): solo cambia
// la altura, no hay que recalcular caras ni luz. Cualquier otro cambio pasa por setBlockDirect.
void Chunk::putLiquidCell(int xi, int yi, int zi, BlockType type, int meta, const ChunkManager* manager) {
    if (xi < 0 || xi >= SIZE_X || yi < 0 || yi >= SIZE_Y || zi < 0 || zi >= SIZE_Z) return;
    BlockType oldType = blocks[xi][yi][zi];

    if (oldType == BlockType::FIRE && type == BlockType::FIRE) { // la edad del fuego cambia: ni geometría ni luz
        liquidMetaSet(xi, yi, zi, meta);
        touchModified(true);
        noteEdit(xi, yi, zi);
        return;
    }

    if (isLiquidBlock(oldType) && isLiquidBlock(type) && liquidMaterial(oldType) == liquidMaterial(type)) {
        blocks[xi][yi][zi] = type;
        liquidMetaSet(xi, yi, zi, meta);
        touchModified();
        noteEdit(xi, yi, zi);
    } else {
        setBlockDirect(xi, yi, zi, type, manager);
        liquidMetaSet(xi, yi, zi, meta);
        if (manager && generationComplete && isLightOpaque(oldType) && !isLightOpaque(type)) {
            // la lava (opaca a la luz) se fue: el cielo vuelve a entrar
            float wx = gridToWorldX(xi), wy = gridToWorldY(yi), wz = gridToWorldZ(zi);
            manager->propagateSkyColumn(wx, wz);
            manager->relightNewAirCell(wx, wy, wz);
        }
    }
    markBandRangeDirty(yi - 1, yi + 1);

    // la altura de las esquinas depende de las celdas vecinas, también las del chunk de al lado
    if (manager) {
        float wx = gridToWorldX(xi), wz = gridToWorldZ(zi);
        if (xi == 0)          { Chunk* n = manager->getChunkAt(wx - 1.0f, wz); if (n && n != this) n->markBandRangeDirty(yi - 1, yi + 1); }
        if (xi == SIZE_X - 1) { Chunk* n = manager->getChunkAt(wx + 1.0f, wz); if (n && n != this) n->markBandRangeDirty(yi - 1, yi + 1); }
        if (zi == 0)          { Chunk* n = manager->getChunkAt(wx, wz - 1.0f); if (n && n != this) n->markBandRangeDirty(yi - 1, yi + 1); }
        if (zi == SIZE_Z - 1) { Chunk* n = manager->getChunkAt(wx, wz + 1.0f); if (n && n != this) n->markBandRangeDirty(yi - 1, yi + 1); }
    }
}

void Chunk::notifyLiquidNeighbors(int xi, int yi, int zi, const ChunkManager* manager) {
    if (!manager || !generationComplete) return;
    manager->liquidBlockChanged(chunkX * SIZE_X + xi, yi, chunkZ * SIZE_Z + zi);
}

// RenderBlocks.renderBlockFluids + getFluidHeight. La superficie sigue el nivel de cada esquina. No hay animación
// en esta versión: textura fija, sin girar con la corriente. (lx, ly, lz) es el centro de la celda.
// 1.1: liquid corner heights of the band being built (see emitLiquidCell): a corner is shared by up to four cells
static u32 s_liquidMemoSerial = 256;   // the low 8 bits of a tag are the layer and the liquid kind
static struct { u32 tag; float h; } s_liquidCorner[WorldConfig::SIZE_X + 1][WorldConfig::SIZE_Z + 1];

void Chunk::emitLiquidCell(DisplayListBuilder& b, int xi, int yi, int zi, float lx, float ly, float lz, const ChunkManager* manager) {
    const BlockType self = blocks[xi][yi][zi];
    const int mat = liquidMaterial(self);

    auto typeAt = [&](int x, int y, int z) { return typeNear(x, y, z, manager, BlockType::STONE); };
    auto faceVisible = [&](int x, int y, int z, bool top) {
        BlockType t = typeAt(x, y, z);
        if (liquidMaterial(t) == mat) return false;
        return top ? true : !hidesLiquidFace(t);
    };
    const bool showTop = faceVisible(xi, yi + 1, zi, true);
    const bool showBottom = faceVisible(xi, yi - 1, zi, false);
    const bool showSide[4] = { faceVisible(xi, yi, zi - 1, false), faceVisible(xi, yi, zi + 1, false),
                               faceVisible(xi - 1, yi, zi, false), faceVisible(xi + 1, yi, zi, false) };
    if (!showTop && !showBottom && !showSide[0] && !showSide[1] && !showSide[2] && !showSide[3]) return;

    // altura de la esquina cuyo bloque "propio" es (cx, cz): promedio de las 4 celdas que la tocan
    auto corner = [&](int cx, int cz) -> float {
        int count = 0; float sum = 0.0f;
        for (int k = 0; k < 4; k++) {
            int nx = cx - (k & 1), nz = cz - ((k >> 1) & 1);
            if (liquidMaterial(typeAt(nx, yi + 1, nz)) == mat) return 1.0f;
            BlockType t = typeAt(nx, yi, nz);
            if (liquidMaterial(t) != mat) {
                if (!isMaterialSolid(t)) { sum += 1.0f; count++; }
            } else {
                int m = metaNear(nx, yi, nz, manager);
                if (m >= 8 || m == 0) { sum += Liquid::percentAir(m) * 10.0f; count += 10; }
                sum += Liquid::percentAir(m);
                count++;
            }
        }
        return 1.0f - sum / (float)count;
    };
    // 1.1: the counting pass of the display list only needs the number of words, which does not depend on the heights
    const bool counting = b.isCounting();
    // and each corner is computed once per build and layer and liquid kind (the same cells, read in the same order: the same float)
    auto cornerMemo = [&](int cx, int cz) -> float {
        const u32 tag = s_liquidMemoSerial | (u32)(yi & 127) | (mat == 2 ? 128u : 0u);
        if (cx < 0 || cx > SIZE_X || cz < 0 || cz > SIZE_Z) return corner(cx, cz);
        auto& e = s_liquidCorner[cx][cz];
        if (e.tag != tag) { e.h = corner(cx, cz); e.tag = tag; }
        return e.h;
    };
    const float h00 = counting ? 1.0f : cornerMemo(xi, zi), h01 = counting ? 1.0f : cornerMemo(xi, zi + 1),
                h11 = counting ? 1.0f : cornerMemo(xi + 1, zi + 1), h10 = counting ? 1.0f : cornerMemo(xi + 1, zi);

    TextureCell tTop, tSide, tBottom;
    getBlockTextures(self, tTop, tSide, tBottom);
    const float u0 = (float)(tSide.col * 16), v0 = (float)(tSide.row * 16);
    const float u1 = u0 + 15.99f, vEnd = v0 + 15.99f;

    u8 lTop = 0, lBot = 0, lSide[4] = { 0, 0, 0, 0 };
    if (!b.isCounting()) { // la luz solo cambia el color, no la cantidad de palabras
        const int dx[4] = { 0, 0, -1, 1 }, dz[4] = { -1, 1, 0, 0 };
        lTop = brighterRaw(getFaceLightRaw(xi, yi, zi, manager), getFaceLightRaw(xi, yi + 1, zi, manager));
        lBot = brighterRaw(getFaceLightRaw(xi, yi - 1, zi, manager), getFaceLightRaw(xi, yi, zi, manager));
        for (int s = 0; s < 4; s++)
            lSide[s] = brighterRaw(getFaceLightRaw(xi + dx[s], yi, zi + dz[s], manager), getFaceLightRaw(xi + dx[s], yi + 1, zi + dz[s], manager));
    }

    auto color = [&](u8 raw) { u8 r, g, bl; applyLight(raw, 255, 255, 255, r, g, bl); b.color3b(r, g, bl); };
    auto vtx = [&](float px, float py, float pz, float u, float v) {
        b.texCoordPacked(TEXTURE_PACK(TexUV::clampIn(u, (int)u0), TexUV::clampIn(v, (int)v0)));   // inside the cell (TexUV)
        b.vertex(V(px), V(py), V(pz));
    };

    const float x0 = lx - 0.5f, x1 = lx + 0.5f, z0 = lz - 0.5f, z1 = lz + 0.5f, yb = ly - 0.5f;

    b.polyFormat(isWaterBlock(self) ? POLYFMT_WATER : POLYFMT_BOTHSIDES);
    b.begin(GL_QUADS);

    if (showTop) {
        color(lTop);
        vtx(x0, yb + h00, z0, u0, v0);
        vtx(x0, yb + h01, z1, u0, v0 + 16.0f);
        vtx(x1, yb + h11, z1, u0 + 16.0f, v0 + 16.0f);
        vtx(x1, yb + h10, z0, u0 + 16.0f, v0);
    }
    if (showBottom) {
        color(lBot);
        vtx(x0, yb, z0, u0, v0);
        vtx(x1, yb, z0, u0 + 16.0f, v0);
        vtx(x1, yb, z1, u0 + 16.0f, v0 + 16.0f);
        vtx(x0, yb, z1, u0, v0 + 16.0f);
    }

    // lados: -Z, +Z, -X, +X. Cada cara va de la altura de una esquina a la de la otra; la textura no se estira
    // (el origen de v baja según qué tanto falta para llenar la celda)
    for (int s = 0; s < 4; s++) {
        if (!showSide[s]) continue;
        float ax, az, bx, bz, hA, hB;
        if (s == 0)      { ax = x0; az = z0; bx = x1; bz = z0; hA = h00; hB = h10; }
        else if (s == 1) { ax = x1; az = z1; bx = x0; bz = z1; hA = h11; hB = h01; }
        else if (s == 2) { ax = x0; az = z1; bx = x0; bz = z0; hA = h01; hB = h00; }
        else             { ax = x1; az = z0; bx = x1; bz = z1; hA = h10; hB = h11; }
        color(lSide[s]);
        vtx(ax, yb + hA, az, u0, v0 + (1.0f - hA) * 16.0f);
        vtx(bx, yb + hB, bz, u1, v0 + (1.0f - hB) * 16.0f);
        vtx(bx, yb,      bz, u1, vEnd);
        vtx(ax, yb,      az, u0, vEnd);
    }

    b.end();
    b.polyFormat(POLYFMT_CULLED);
}

// Fuego de Beta 1.7.3 (RenderBlocks.renderBlockFire, ver FireModel.h). Sin animación: la primera capa es la celda (15,1) del
// atlas del terreno y la segunda la (15,2). Siempre a brillo completo (el fuego ilumina con 15).
void Chunk::emitFireCell(DisplayListBuilder& b, int xi, int yi, int zi, float lx, float ly, float lz, const ChunkManager* manager) {
    const int gx = chunkX * SIZE_X + xi, gy = yi, gz = chunkZ * SIZE_Z + zi;
    auto cellAt = [&](int ax, int ay, int az) { return typeNear(xi + (ax - gx), yi + (ay - gy), zi + (az - gz), manager, BlockType::STONE); };
    auto canCatch = [&](int ax, int ay, int az) { return fireEncourage(cellAt(ax, ay, az)) > 0; };
    auto isNormal = [&](int ax, int ay, int az) { return isNormalCube(cellAt(ax, ay, az)); };
    const float ox = lx - 0.5f, oy = ly - 0.5f, oz = lz - 0.5f; // esquina mínima de la celda

    b.polyFormat(POLYFMT_BOTHSIDES);
    b.begin(GL_QUADS);
    b.color3b(255, 255, 255);
    fireModel(gx, gy, gz, 31, canCatch, isNormal, [&](double x, double y, double z, double u, double v) {
        float px = ox + (float)(x - gx), py = oy + (float)(y - gy), pz = oz + (float)(z - gz);
        if (px > 7.98f) px = 7.98f; // VERTEX10 llega hasta +7,98 (igual que la antorcha)
        if (pz > 7.98f) pz = 7.98f;
        b.texCoordPacked(TEXTURE_PACK(floattot16((float)(u * 256.0)), floattot16((float)(v * 256.0))));
        b.vertex(V(px), V(py), V(pz));
    });
    b.end();
    b.polyFormat(POLYFMT_CULLED);
}

// Portal de Beta 1.7.3 (BlockPortal): un plano de 4/16 de grosor que corre a lo largo del marco, con la misma textura en sus dos
// caras (setBlockBoundsBasedOnState y shouldSideBeRendered: solo se dibujan las dos caras grandes). Sin animación: un cuadro.
void Chunk::emitPortalCell(DisplayListBuilder& b, int xi, int yi, int zi, float lx, float ly, float lz, const ChunkManager* manager) {
    // si hay portal en x-1 o x+1 el plano corre a lo largo de X (delgado en Z); si no, a lo largo de Z (delgado en X)
    const bool alongX = typeNear(xi - 1, yi, zi, manager, BlockType::AIR) == BlockType::PORTAL ||
                        typeNear(xi + 1, yi, zi, manager, BlockType::AIR) == BlockType::PORTAL;

    TextureCell tTop, tSide, tBottom;
    getBlockTextures(BlockType::PORTAL, tTop, tSide, tBottom);
    const float u0 = (float)(tSide.col * 16), v0 = (float)(tSide.row * 16), u1 = u0 + 16.0f, v1 = v0 + 16.0f;

    u8 r = 255, g = 255, bl = 255;
    if (!b.isCounting()) applyLight(getFaceLightRaw(xi, yi, zi, manager), 255, 255, 255, r, g, bl);

    auto vtx = [&](float px, float py, float pz, float u, float v) {
        if (px > 7.98f) px = 7.98f; // VERTEX10 llega hasta +7,98
        if (pz > 7.98f) pz = 7.98f;
        b.texCoordPacked(TEXTURE_PACK(TexUV::clampIn(u, (int)u0), TexUV::clampIn(v, (int)v0)));   // inside the cell (TexUV)
        b.vertex(V(px), V(py), V(pz));
    };

    const float t = 2.0f / 16.0f; // 0,5 +- 2/16 a cada lado del centro de la celda
    b.polyFormat(POLYFMT_BOTHSIDES);
    b.begin(GL_QUADS);
    b.color3b(r, g, bl);
    for (int side = -1; side <= 1; side += 2) {
        if (alongX) {
            const float z = lz + t * side;
            vtx(lx - 0.5f, ly - 0.5f, z, u0, v1);
            vtx(lx + 0.5f, ly - 0.5f, z, u1, v1);
            vtx(lx + 0.5f, ly + 0.5f, z, u1, v0);
            vtx(lx - 0.5f, ly + 0.5f, z, u0, v0);
        } else {
            const float x = lx + t * side;
            vtx(x, ly - 0.5f, lz - 0.5f, u0, v1);
            vtx(x, ly - 0.5f, lz + 0.5f, u1, v1);
            vtx(x, ly + 0.5f, lz + 0.5f, u1, v0);
            vtx(x, ly + 0.5f, lz - 0.5f, u0, v0);
        }
    }
    b.end();
    b.polyFormat(POLYFMT_CULLED);
}

// Caja parcial (puerta, trampilla, cama): bd = {minX, minY, minZ, maxX, maxY, maxZ} dentro de la celda (0 a 1). Las coordenadas de textura
// salen de la posicion de cada vertice, asi una hoja delgada usa solo la franja de la textura que le toca (como RenderBlocks).
// skipMask: bit n = no dibujar la cara n (0 abajo, 1 arriba, 2 norte -Z, 3 sur +Z, 4 oeste -X, 5 este +X). topUV: UV propias de la cara de arriba.
static void emitPartialBox(DisplayListBuilder& b, float lx, float ly, float lz, const float bd[6],
                           const TextureCell cells[6], const bool flip[6], int skipMask, u8 lightRaw, const signed char* topUV) {
    u8 r, g, bl; applyLight(lightRaw, 255, 255, 255, r, g, bl);
    const float x0 = lx - 0.5f + bd[0], x1 = lx - 0.5f + bd[3];
    const float y0 = ly - 0.5f + bd[1], y1 = ly - 0.5f + bd[4];
    const float z0 = lz - 0.5f + bd[2], z1 = lz - 0.5f + bd[5];
    auto uv = [&](int f, float uf, float vf) -> u32 {
        if (flip[f]) uf = 1.0f - uf;
        return TEXTURE_PACK(TexUV::clampIn((float)(cells[f].col * 16) + uf * 16.0f, cells[f].col * 16), TexUV::clampIn((float)(cells[f].row * 16) + vf * 16.0f, cells[f].row * 16));
    };
    b.begin(GL_QUADS);
    b.color3b(r, g, bl);
    if (!(skipMask & 1)) {   // abajo
        b.texCoordPacked(uv(0, bd[0], 1.0f - bd[2])); b.vertex(V(x0), V(y0), V(z0));
        b.texCoordPacked(uv(0, bd[3], 1.0f - bd[2])); b.vertex(V(x1), V(y0), V(z0));
        b.texCoordPacked(uv(0, bd[3], 1.0f - bd[5])); b.vertex(V(x1), V(y0), V(z1));
        b.texCoordPacked(uv(0, bd[0], 1.0f - bd[5])); b.vertex(V(x0), V(y0), V(z1));
    }
    if (!(skipMask & 2)) {   // arriba
        if (topUV) {   // esquinas (maxX,maxZ), (maxX,minZ), (minX,minZ), (minX,maxZ)
            b.texCoordPacked(uv(1, (float)topUV[6], (float)topUV[7])); b.vertex(V(x0), V(y1), V(z1));
            b.texCoordPacked(uv(1, (float)topUV[0], (float)topUV[1])); b.vertex(V(x1), V(y1), V(z1));
            b.texCoordPacked(uv(1, (float)topUV[2], (float)topUV[3])); b.vertex(V(x1), V(y1), V(z0));
            b.texCoordPacked(uv(1, (float)topUV[4], (float)topUV[5])); b.vertex(V(x0), V(y1), V(z0));
        } else {
            b.texCoordPacked(uv(1, bd[0], bd[5])); b.vertex(V(x0), V(y1), V(z1));
            b.texCoordPacked(uv(1, bd[3], bd[5])); b.vertex(V(x1), V(y1), V(z1));
            b.texCoordPacked(uv(1, bd[3], bd[2])); b.vertex(V(x1), V(y1), V(z0));
            b.texCoordPacked(uv(1, bd[0], bd[2])); b.vertex(V(x0), V(y1), V(z0));
        }
    }
    if (!(skipMask & 4)) {   // norte (-Z)
        b.texCoordPacked(uv(2, 1.0f - bd[3], 1.0f - bd[1])); b.vertex(V(x1), V(y0), V(z0));
        b.texCoordPacked(uv(2, 1.0f - bd[0], 1.0f - bd[1])); b.vertex(V(x0), V(y0), V(z0));
        b.texCoordPacked(uv(2, 1.0f - bd[0], 1.0f - bd[4])); b.vertex(V(x0), V(y1), V(z0));
        b.texCoordPacked(uv(2, 1.0f - bd[3], 1.0f - bd[4])); b.vertex(V(x1), V(y1), V(z0));
    }
    if (!(skipMask & 8)) {   // sur (+Z)
        b.texCoordPacked(uv(3, bd[0], 1.0f - bd[1])); b.vertex(V(x0), V(y0), V(z1));
        b.texCoordPacked(uv(3, bd[3], 1.0f - bd[1])); b.vertex(V(x1), V(y0), V(z1));
        b.texCoordPacked(uv(3, bd[3], 1.0f - bd[4])); b.vertex(V(x1), V(y1), V(z1));
        b.texCoordPacked(uv(3, bd[0], 1.0f - bd[4])); b.vertex(V(x0), V(y1), V(z1));
    }
    if (!(skipMask & 16)) {   // oeste (-X)
        b.texCoordPacked(uv(4, bd[2], 1.0f - bd[1])); b.vertex(V(x0), V(y0), V(z0));
        b.texCoordPacked(uv(4, bd[5], 1.0f - bd[1])); b.vertex(V(x0), V(y0), V(z1));
        b.texCoordPacked(uv(4, bd[5], 1.0f - bd[4])); b.vertex(V(x0), V(y1), V(z1));
        b.texCoordPacked(uv(4, bd[2], 1.0f - bd[4])); b.vertex(V(x0), V(y1), V(z0));
    }
    if (!(skipMask & 32)) {   // este (+X)
        b.texCoordPacked(uv(5, 1.0f - bd[5], 1.0f - bd[1])); b.vertex(V(x1), V(y0), V(z1));
        b.texCoordPacked(uv(5, 1.0f - bd[2], 1.0f - bd[1])); b.vertex(V(x1), V(y0), V(z0));
        b.texCoordPacked(uv(5, 1.0f - bd[2], 1.0f - bd[4])); b.vertex(V(x1), V(y1), V(z0));
        b.texCoordPacked(uv(5, 1.0f - bd[5], 1.0f - bd[4])); b.vertex(V(x1), V(y1), V(z1));
    }
    b.end();
}

// Caja girada alrededor del eje vertical de la celda (el modelo del cartel: SignModel con la rotacion de TileEntitySignRenderer).
// bx = {minX, minY, minZ, maxX, maxY, maxZ}: X y Z relativos al centro de la celda, Y desde su base; yawDeg gira como glRotatef(yaw, 0, 1, 0).
// Las caras se dibujan con la misma orientacion de vertices que emitPartialBox; la textura de cada cara toma de la celda el trozo de su tamano.
static void emitYawBox(DisplayListBuilder& b, float lx, float ly, float lz, const float bx[6], float yawDeg, TextureCell cell, u8 lightRaw) {
    u8 r, g, bl; applyLight(lightRaw, 255, 255, 255, r, g, bl);
    const float a = yawDeg * (3.14159265f / 180.0f);
    const float sn = sinf(a), cs = cosf(a);
    const float yb = ly - 0.5f;
    auto P = [&](float x, float y, float z, float uf, float vf, float wF, float hF) {
        const float rx = x * cs + z * sn, rz = -x * sn + z * cs;
        b.texCoordPacked(TEXTURE_PACK(TexUV::clampIn((float)(cell.col * 16) + uf * wF * 16.0f, cell.col * 16), TexUV::clampIn((float)(cell.row * 16) + vf * hF * 16.0f, cell.row * 16)));
        b.vertex(V(lx + rx), V(yb + y), V(lz + rz));
    };
    const float x0 = bx[0], y0 = bx[1], z0 = bx[2], x1 = bx[3], y1 = bx[4], z1 = bx[5];
    const float dx = x1 - x0, dy = y1 - y0, dz = z1 - z0;
    b.begin(GL_QUADS);
    b.color3b(r, g, bl);
    // abajo
    P(x0, y0, z0, 0, 1, dx, dz); P(x1, y0, z0, 1, 1, dx, dz); P(x1, y0, z1, 1, 0, dx, dz); P(x0, y0, z1, 0, 0, dx, dz);
    // arriba
    P(x0, y1, z1, 0, 1, dx, dz); P(x1, y1, z1, 1, 1, dx, dz); P(x1, y1, z0, 1, 0, dx, dz); P(x0, y1, z0, 0, 0, dx, dz);
    // norte (-Z)
    P(x1, y0, z0, 0, 1, dx, dy); P(x0, y0, z0, 1, 1, dx, dy); P(x0, y1, z0, 1, 0, dx, dy); P(x1, y1, z0, 0, 0, dx, dy);
    // sur (+Z)
    P(x0, y0, z1, 0, 1, dx, dy); P(x1, y0, z1, 1, 1, dx, dy); P(x1, y1, z1, 1, 0, dx, dy); P(x0, y1, z1, 0, 0, dx, dy);
    // oeste (-X)
    P(x0, y0, z0, 0, 1, dz, dy); P(x0, y0, z1, 1, 1, dz, dy); P(x0, y1, z1, 1, 0, dz, dy); P(x0, y1, z0, 0, 0, dz, dy);
    // este (+X)
    P(x1, y0, z1, 0, 1, dz, dy); P(x1, y0, z0, 1, 1, dz, dy); P(x1, y1, z0, 1, 0, dz, dy); P(x1, y1, z1, 0, 0, dz, dy);
    b.end();
}

// ---------------------------------------------------------------------------------------------------------
// Redstone (RenderBlocks.renderBlockRedstoneWire, renderBlockLever, renderBlockRepeater y la antorcha de redstone)
// ---------------------------------------------------------------------------------------------------------
void Chunk::emitRedstoneCell(DisplayListBuilder& b, int xi, int yi, int zi, float lx, float ly, float lz, const ChunkManager* manager) {
    const BlockType type = blocks[xi][yi][zi];
    const int meta = liquidMetaGet(xi, yi, zi);
    const u8 lightRaw = packLightWithSubtract(getSkyLight(xi, yi, zi), getBlockLight(xi, yi, zi), manager);

    auto vtx = [&](float px, float py, float pz, float u, float v) {
        b.texCoordPacked(TEXTURE_PACK(floattot16(u), floattot16(v)));
        b.vertex(V(px), V(py), V(pz));
    };

    // ---- Antorcha de redstone: el mismo modelo de la antorcha, con su textura; encendida va a brillo completo ----
    if (isRedstoneTorch(type)) {
        const bool on = (type == BlockType::TORCH_REDSTONE_ON);
        const TextureCell cell = on ? TextureCell{3, 6} : TextureCell{3, 7};
        u8 r = 255, g = 255, bl = 255;
        if (!on) applyLight(lightRaw, 255, 255, 255, r, g, bl);
        b.polyFormat(POLYFMT_BOTHSIDES);
        emitTorch(b, lx, ly, lz, (meta >= 1 && meta <= 5) ? meta : 5, cell, r, g, bl);
        b.polyFormat(POLYFMT_CULLED);
        return;
    }

    // ---- Riel (RenderBlocks.renderBlockMinecartTrack): un cuadrado plano a 1/16 de altura; en las pendientes un lado sube 1 ----
    if (isRailBlock(type)) {
        int shape = meta;
        TextureCell cell = TextureCell{0, 8};
        if (type == BlockType::RAIL) { if (meta >= 6) cell = TextureCell{0, 7}; }
        else {
            shape &= 7;
            cell = (type == BlockType::RAIL_DETECTOR) ? TextureCell{3, 12} : ((meta & 8) ? TextureCell{3, 11} : TextureCell{3, 10});
        }
        const float u0 = (float)(cell.col * 16), u1 = u0 + 15.99f, v0 = (float)(cell.row * 16), v1 = v0 + 15.99f;
        const float ox = lx - 0.5f, oy = ly - 0.5f, oz = lz - 0.5f;
        float xa = ox + 1.0f, xb = ox + 1.0f, xc = ox, xd = ox;
        float za = oz, zb = oz + 1.0f, zc = oz + 1.0f, zd = oz;
        const float y0 = oy + 1.0f / 16.0f;
        float ya = y0, yb = y0, yc = y0, yd = y0;
        if (shape != 1 && shape != 2 && shape != 3 && shape != 7) {
            if (shape == 8) {
                xa = xb = ox; xc = xd = ox + 1.0f;
                za = zd = oz + 1.0f; zb = zc = oz;
            } else if (shape == 9) {
                xa = xd = ox; xb = xc = ox + 1.0f;
                za = zb = oz; zc = zd = oz + 1.0f;
            }
        } else {
            xa = xd = ox + 1.0f; xb = xc = ox;
            za = zb = oz + 1.0f; zc = zd = oz;
        }
        if (shape == 2 || shape == 4) { ya += 1.0f; yd += 1.0f; }
        else if (shape == 3 || shape == 5) { yb += 1.0f; yc += 1.0f; }
        u8 r, g, bl; applyLight(lightRaw, 255, 255, 255, r, g, bl);
        b.polyFormat(POLYFMT_BOTHSIDES);
        b.begin(GL_QUADS);
        b.color3b(r, g, bl);
        vtx(xa, ya, za, u1, v0);
        vtx(xb, yb, zb, u1, v1);
        vtx(xc, yc, zc, u0, v1);
        vtx(xd, yd, zd, u0, v0);
        b.end();
        b.polyFormat(POLYFMT_CULLED);
        return;
    }

    // ---- Cable ----
    if (type == BlockType::REDSTONE_WIRE) {
        auto tAt = [&](int dx, int dy, int dz) { return typeNear(xi + dx, yi + dy, zi + dz, manager, BlockType::STONE); };
        auto nrm = [&](int dx, int dy, int dz) { return isNormalCube(tAt(dx, dy, dz)); };
        auto provider = [&](int dx, int dy, int dz, int d) -> bool {   // BlockRedstoneWire.isPowerProviderOrWire
            const BlockType t = tAt(dx, dy, dz);
            if (t == BlockType::REDSTONE_WIRE) return true;
            if (t == BlockType::AIR) return false;
            if (t == BlockType::LEVER || t == BlockType::BUTTON || isPlateBlock(t) || isRedstoneTorch(t) || t == BlockType::RAIL_DETECTOR) return true;
            if (isRepeaterBlock(t)) {
                static const int OPP[4] = { 2, 3, 0, 1 };
                return d == OPP[metaNear(xi + dx, yi + dy, zi + dz, manager) & 3];
            }
            return false;
        };
        bool w = provider(-1, 0, 0, 1) || (!nrm(-1, 0, 0) && provider(-1, -1, 0, -1));
        bool e = provider(1, 0, 0, 3) || (!nrm(1, 0, 0) && provider(1, -1, 0, -1));
        bool n = provider(0, 0, -1, 2) || (!nrm(0, 0, -1) && provider(0, -1, -1, -1));
        bool s = provider(0, 0, 1, 0) || (!nrm(0, 0, 1) && provider(0, -1, 1, -1));
        const bool roofFree = !nrm(0, 1, 0);
        if (roofFree) {
            if (nrm(-1, 0, 0) && provider(-1, 1, 0, -1)) w = true;
            if (nrm(1, 0, 0) && provider(1, 1, 0, -1)) e = true;
            if (nrm(0, 0, -1) && provider(0, 1, -1, -1)) n = true;
            if (nrm(0, 0, 1) && provider(0, 1, 1, -1)) s = true;
        }

        const float f = (float)meta / 15.0f;
        float cr = f * 0.6f + 0.4f;
        if (meta == 0) cr = 0.3f;
        float cg = f * f * 0.7f - 0.5f, cb = f * f * 0.6f - 0.7f;
        if (cg < 0.0f) cg = 0.0f;
        if (cb < 0.0f) cb = 0.0f;
        u8 r1, g1, b1, r2, g2, b2;
        applyLight(lightRaw, (u8)(cr * 255.0f), (u8)(cg * 255.0f), (u8)(cb * 255.0f), r1, g1, b1);
        applyLight(lightRaw, 255, 255, 255, r2, g2, b2);

        const float ox = lx - 0.5f, oy = ly - 0.5f, oz = lz - 0.5f;
        const float U = 4.0f * 16.0f, Vt = 10.0f * 16.0f;   // terrain.png (164): la cruz; (165): la linea; una fila mas abajo, el borde claro
        int shape = 0;
        if ((w || e) && !n && !s) shape = 1;
        if ((n || s) && !e && !w) shape = 2;

        b.polyFormat(POLYFMT_BOTHSIDES);
        b.begin(GL_QUADS);
        {
            float x0 = ox, x1 = ox + 1.0f, z0 = oz, z1 = oz + 1.0f;
            float u0 = U, u1 = U + 16.0f, v0 = Vt, v1 = Vt + 16.0f;
            if (shape != 0) { u0 = U + 16.0f; u1 = U + 32.0f; }
            if (shape == 0 && (w || e || n || s)) {
                if (!w) { x0 += 5.0f / 16.0f; u0 += 5.0f; }
                if (!e) { x1 -= 5.0f / 16.0f; u1 -= 5.0f; }
                if (!n) { z0 += 5.0f / 16.0f; v0 += 5.0f; }
                if (!s) { z1 -= 5.0f / 16.0f; v1 -= 5.0f; }
            }
            const float y = oy + 0.015625f;
            for (int pass = 0; pass < 2; pass++) {
                const float dv = pass ? 16.0f : 0.0f;   // el borde claro va una fila mas abajo
                if (pass == 0) b.color3b(r1, g1, b1); else b.color3b(r2, g2, b2);
                if (shape == 2) {
                    vtx(x1, y, z1, u1, v1 + dv); vtx(x1, y, z0, u0, v1 + dv); vtx(x0, y, z0, u0, v0 + dv); vtx(x0, y, z1, u1, v0 + dv);
                } else {
                    vtx(x1, y, z1, u1, v1 + dv); vtx(x1, y, z0, u1, v0 + dv); vtx(x0, y, z0, u0, v0 + dv); vtx(x0, y, z1, u0, v1 + dv);
                }
            }
        }
        if (roofFree) {   // cables que suben por la pared de un bloque vecino
            const float wu0 = U + 16.0f, wu1 = U + 32.0f, wv0 = Vt, wv1 = Vt + 16.0f;
            const float top = oy + 1.0f, bot = oy;
            for (int pass = 0; pass < 2; pass++) {
                const float dv = pass ? 16.0f : 0.0f;
                if (pass == 0) b.color3b(r1, g1, b1); else b.color3b(r2, g2, b2);
                if (nrm(-1, 0, 0) && tAt(-1, 1, 0) == BlockType::REDSTONE_WIRE) {
                    const float x = ox + 0.015625f;
                    vtx(x, top, oz + 1.0f, wu1, wv0 + dv); vtx(x, bot, oz + 1.0f, wu0, wv0 + dv); vtx(x, bot, oz, wu0, wv1 + dv); vtx(x, top, oz, wu1, wv1 + dv);
                }
                if (nrm(1, 0, 0) && tAt(1, 1, 0) == BlockType::REDSTONE_WIRE) {
                    const float x = ox + 1.0f - 0.015625f;
                    vtx(x, bot, oz + 1.0f, wu0, wv1 + dv); vtx(x, top, oz + 1.0f, wu1, wv1 + dv); vtx(x, top, oz, wu1, wv0 + dv); vtx(x, bot, oz, wu0, wv0 + dv);
                }
                if (nrm(0, 0, -1) && tAt(0, 1, -1) == BlockType::REDSTONE_WIRE) {
                    const float z = oz + 0.015625f;
                    vtx(ox + 1.0f, bot, z, wu0, wv1 + dv); vtx(ox + 1.0f, top, z, wu1, wv1 + dv); vtx(ox, top, z, wu1, wv0 + dv); vtx(ox, bot, z, wu0, wv0 + dv);
                }
                if (nrm(0, 0, 1) && tAt(0, 1, 1) == BlockType::REDSTONE_WIRE) {
                    const float z = oz + 1.0f - 0.015625f;
                    vtx(ox + 1.0f, top, z, wu1, wv0 + dv); vtx(ox + 1.0f, bot, z, wu0, wv0 + dv); vtx(ox, bot, z, wu0, wv1 + dv); vtx(ox, top, z, wu1, wv1 + dv);
                }
            }
        }
        b.end();
        b.polyFormat(POLYFMT_CULLED);
        return;
    }

    // ---- Palanca: base de cobblestone y la manija inclinada ----
    if (type == BlockType::LEVER) {
        const int v = meta & 7;
        const bool on = (meta & 8) != 0;
        const float a = 0.25f, c = 3.0f / 16.0f;
        float bd[6];   // RenderBlocks.renderBlockLever: la caja de la base
        if (v == 5)      { bd[0] = 0.5f - c; bd[1] = 0.0f; bd[2] = 0.5f - a; bd[3] = 0.5f + c; bd[4] = c; bd[5] = 0.5f + a; }
        else if (v == 6) { bd[0] = 0.5f - a; bd[1] = 0.0f; bd[2] = 0.5f - c; bd[3] = 0.5f + a; bd[4] = c; bd[5] = 0.5f + c; }
        else if (v == 4) { bd[0] = 0.5f - c; bd[1] = 0.5f - a; bd[2] = 1.0f - c; bd[3] = 0.5f + c; bd[4] = 0.5f + a; bd[5] = 1.0f; }
        else if (v == 3) { bd[0] = 0.5f - c; bd[1] = 0.5f - a; bd[2] = 0.0f; bd[3] = 0.5f + c; bd[4] = 0.5f + a; bd[5] = c; }
        else if (v == 2) { bd[0] = 1.0f - c; bd[1] = 0.5f - a; bd[2] = 0.5f - c; bd[3] = 1.0f; bd[4] = 0.5f + a; bd[5] = 0.5f + c; }
        else             { bd[0] = 0.0f; bd[1] = 0.5f - a; bd[2] = 0.5f - c; bd[3] = c; bd[4] = 0.5f + a; bd[5] = 0.5f + c; }
        const TextureCell cobble = TextureCell{0, 1};
        TextureCell cells[6] = { cobble, cobble, cobble, cobble, cobble, cobble };
        bool flip[6] = { false, false, false, false, false, false };
        emitPartialBox(b, lx, ly, lz, bd, cells, flip, 0, lightRaw, nullptr);

        // la manija: 8 vertices, 2/16 de ancho y 10/16 de largo, girados como el original
        float px[8], py[8], pz[8];
        const float hw = 1.0f / 16.0f, hl = 10.0f / 16.0f;
        const float cx[8] = { -hw, hw, hw, -hw, -hw, hw, hw, -hw };
        const float cz[8] = { -hw, -hw, hw, hw, -hw, -hw, hw, hw };
        const float PI_F = 3.14159265f;
        auto rotX = [](float& y, float& z, float ang) { const float cs = cosf(ang), sn = sinf(ang); const float ny = y * cs + z * sn, nz = z * cs - y * sn; y = ny; z = nz; };
        auto rotY = [](float& x, float& z, float ang) { const float cs = cosf(ang), sn = sinf(ang); const float nx = x * cs + z * sn, nz = z * cs - x * sn; x = nx; z = nz; };
        for (int i = 0; i < 8; i++) {
            float x = cx[i], y = (i < 4) ? 0.0f : hl, z = cz[i];
            if (on) { z -= 1.0f / 16.0f; rotX(y, z, PI_F * 2.0f / 9.0f); }
            else    { z += 1.0f / 16.0f; rotX(y, z, -(PI_F * 2.0f / 9.0f)); }
            if (v == 6) rotY(x, z, PI_F * 0.5f);
            if (v < 5) {
                y -= 0.375f;
                rotX(y, z, PI_F * 0.5f);
                if (v == 3) rotY(x, z, PI_F);
                if (v == 2) rotY(x, z, PI_F * 0.5f);
                if (v == 1) rotY(x, z, -PI_F * 0.5f);
                y += 0.5f;
            } else {
                y += 2.0f / 16.0f;
            }
            px[i] = lx + x; py[i] = (ly - 0.5f) + y; pz[i] = lz + z;   // el centro de la celda en x y z; y desde la base
        }
        static const int FACE[6][4] = { {0, 1, 2, 3}, {7, 6, 5, 4}, {1, 0, 4, 5}, {2, 1, 5, 6}, {3, 2, 6, 7}, {0, 3, 7, 4} };
        const float U = 0.0f, Vt = 6.0f * 16.0f;   // terrain.png (96)
        u8 r, g, bl; applyLight(lightRaw, 255, 255, 255, r, g, bl);
        b.polyFormat(POLYFMT_BOTHSIDES);
        b.begin(GL_QUADS);
        b.color3b(r, g, bl);
        for (int fc = 0; fc < 6; fc++) {
            const float u0 = U + 7.0f, u1 = U + 9.0f - 0.01f, v0 = Vt + 6.0f, v1 = Vt + (fc < 2 ? 8.0f : 16.0f) - 0.01f;
            vtx(px[FACE[fc][0]], py[FACE[fc][0]], pz[FACE[fc][0]], u0, v1);
            vtx(px[FACE[fc][1]], py[FACE[fc][1]], pz[FACE[fc][1]], u1, v1);
            vtx(px[FACE[fc][2]], py[FACE[fc][2]], pz[FACE[fc][2]], u1, v0);
            vtx(px[FACE[fc][3]], py[FACE[fc][3]], pz[FACE[fc][3]], u0, v0);
        }
        b.end();
        b.polyFormat(POLYFMT_CULLED);
        return;
    }

    // ---- Repetidor: losa con la flecha y dos antorchitas ----
    if (isRepeaterBlock(type)) {
        const bool on = (type == BlockType::REPEATER_ON);
        const int dir = meta & 3, delay = (meta & 12) >> 2;
        float bd[6]; Partial::bounds(type, meta, bd);
        TextureCell cells[6];
        cells[0] = on ? TextureCell{3, 6} : TextureCell{3, 7};   // abajo: 99 / 115
        cells[1] = on ? TextureCell{3, 9} : TextureCell{3, 8};   // arriba: 147 / 131
        for (int i = 2; i < 6; i++) cells[i] = TextureCell{5, 0};
        bool flip[6] = { false, false, false, false, false, false };
        static const signed char TOP_UV[4][8] = {
            { 1, 1, 1, 0, 0, 0, 0, 1 },
            { 1, 0, 0, 0, 0, 1, 1, 1 },
            { 0, 0, 0, 1, 1, 1, 1, 0 },
            { 0, 1, 1, 1, 1, 0, 0, 0 },
        };
        emitPartialBox(b, lx, ly, lz, bd, cells, flip, 0, lightRaw, TOP_UV[dir]);

        static const float STEP[4] = { -0.0625f, 0.0625f, 0.1875f, 0.3125f };   // BlockRedstoneRepeater.field_22024_a
        float ax = 0.0f, az = 0.0f, bx = 0.0f, bz = 0.0f;
        switch (dir) {
            case 0: bz = -0.3125f; az = STEP[delay]; break;
            case 1: bx = 0.3125f;  ax = -STEP[delay]; break;
            case 2: bz = 0.3125f;  az = -STEP[delay]; break;
            default: bx = -0.3125f; ax = STEP[delay]; break;
        }
        const TextureCell tcell = on ? TextureCell{3, 6} : TextureCell{3, 7};
        u8 r = 255, g = 255, bl = 255;
        if (!on) applyLight(lightRaw, 255, 255, 255, r, g, bl);
        b.polyFormat(POLYFMT_BOTHSIDES);
        emitTorch(b, lx + ax, ly - 0.1875f, lz + az, 5, tcell, r, g, bl);
        emitTorch(b, lx + bx, ly - 0.1875f, lz + bz, 5, tcell, r, g, bl);
        b.polyFormat(POLYFMT_CULLED);
        return;
    }

    // ---- Boton y placas: una caja con la textura de piedra o de tablones ----
    float bd[6]; Partial::bounds(type, meta, bd);
    TextureCell c = (type == BlockType::PLATE_WOOD) ? TextureCell{4, 0} : TextureCell{1, 0};
    TextureCell cells[6] = { c, c, c, c, c, c };
    bool flip[6] = { false, false, false, false, false, false };
    emitPartialBox(b, lx, ly, lz, bd, cells, flip, 0, lightRaw, nullptr);
}

void Chunk::emitPartialCell(DisplayListBuilder& b, int xi, int yi, int zi, float lx, float ly, float lz, const ChunkManager* manager) {
    const BlockType type = blocks[xi][yi][zi];
    const int meta = liquidMetaGet(xi, yi, zi);
    if (isRedstoneComponent(type)) { emitRedstoneCell(b, xi, yi, zi, lx, ly, lz, manager); return; }
    if (type == BlockType::CROPS) {   // RenderBlocks.renderBlockCrops: cuatro planos en # (a 0,25 y 0,75), 1/16 mas abajo, visibles por los dos lados; la textura es 88 + etapa
        const int stage = meta < 0 ? 7 : (meta > 7 ? 7 : meta);
        const int u0 = (8 + stage) * 16, v0 = 5 * 16, u1 = u0 + 16, v1 = v0 + 16;
        u8 cr, cg, cb; applyLight(packLightWithSubtract(getSkyLight(xi, yi, zi), getBlockLight(xi, yi, zi), manager), 255, 255, 255, cr, cg, cb);
        const float yb = ly - 0.5f - 1.0f / 16.0f, yt = ly + 0.5f - 1.0f / 16.0f;
        b.polyFormat(POLYFMT_BOTHSIDES);
        b.begin(GL_QUADS);
        b.color3b(cr, cg, cb);
        for (int p = 0; p < 4; p++) {
            const bool alongZ = p < 2;                                   // los dos primeros planos son x = cte; los otros z = cte
            const float off = (p & 1) ? 0.25f : -0.25f;
            const float xa = alongZ ? lx + off : lx - 0.5f, xb = alongZ ? lx + off : lx + 0.5f;
            const float za = alongZ ? lz - 0.5f : lz + off, zb = alongZ ? lz + 0.5f : lz + off;
            b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::hi(v1))); b.vertex(V(xa), V(yb), V(za));
            b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::hi(v1))); b.vertex(V(xb), V(yb), V(zb));
            b.texCoordPacked(TEXTURE_PACK(TexUV::hi(u1), TexUV::lo(v0))); b.vertex(V(xb), V(yt), V(zb));
            b.texCoordPacked(TEXTURE_PACK(TexUV::lo(u0), TexUV::lo(v0))); b.vertex(V(xa), V(yt), V(za));
        }
        b.end();
        b.polyFormat(POLYFMT_CULLED);
        return;
    }
    if (isPistonBlock(type)) {   // piston, cabeza del piston y bloque en movimiento (este se dibuja aparte, cada cuadro: Pistons::draw)
        if (type == BlockType::PISTON_MOVING) return;
        struct Ctx { DisplayListBuilder* b; float x, y, z; } ctx = { &b, lx - 0.5f, ly - 0.5f, lz - 0.5f };
        auto quad = [](void* c, const float p[12], const float uv[8]) {
            Ctx* k = (Ctx*)c;
            for (int i = 0; i < 4; i++) {
                k->b->texCoordPacked(TEXTURE_PACK(floattot16(uv[i * 2]), floattot16(uv[i * 2 + 1])));
                k->b->vertex(V(k->x + p[i * 3]), V(k->y + p[i * 3 + 1]), V(k->z + p[i * 3 + 2]));
            }
        };
        u8 pr, pg, pb; applyLight(packLightWithSubtract(getSkyLight(xi, yi, zi), getBlockLight(xi, yi, zi), manager), 255, 255, 255, pr, pg, pb);
        b.begin(GL_QUADS);
        b.color3b(pr, pg, pb);
        if (type == BlockType::PISTON_HEAD) Pistons::emitHead(quad, &ctx, meta, true, -1, 0.0f, 0.0f, 0.0f);
        else Pistons::emitBase(quad, &ctx, type, meta, false, 0.0f, 0.0f, 0.0f);
        b.end();
        return;
    }
    if (isSignBlock(type)) {   // SignModel:
        if (SignManager::isRegistered(getChunkX() * WorldConfig::SIZE_X + xi, yi, getChunkZ() * WorldConfig::SIZE_Z + zi)) return;   // lo dibuja SignManager con sign.png y texto tablero de 24 x 12 x 2 y poste de 2 x 14 x 2, a escala 2/3 (1 unidad = 1/24 de bloque)
        const u8 light = packLightWithSubtract(getSkyLight(xi, yi, zi), getBlockLight(xi, yi, zi), manager);
        const float k = 1.0f / 24.0f;
        const TextureCell boardCell = TextureCell{4, 0};   // tablones; el original usa /item/sign.png
        const TextureCell stickCell = TextureCell{4, 1};   // tronco
        float board[6], stick[6];
        float yaw;
        if (type == BlockType::SIGN_POST) {
            yaw = -(float)meta * 22.5f;   // glRotatef(-meta * 360 / 16)
            board[0] = -12.0f * k; board[1] = 14.0f * k;        board[2] = -1.0f * k; board[3] = 12.0f * k; board[4] = 26.0f * k; board[5] = 1.0f * k;
            stick[0] = -1.0f * k;  stick[1] = 0.0f;              stick[2] = -1.0f * k; stick[3] = 1.0f * k;  stick[4] = 14.0f * k; stick[5] = 1.0f * k;
            emitYawBox(b, lx, ly, lz, stick, yaw, stickCell, light);
        } else {
            float fy = 0.0f;
            if (meta == 2) fy = 180.0f; else if (meta == 4) fy = 90.0f; else if (meta == 5) fy = -90.0f;
            yaw = -fy;
            // glTranslatef(0, -5/16, -7/16) dentro del giro: el tablero queda pegado a la pared
            const float oy = 12.0f / 16.0f * (2.0f / 3.0f) - 5.0f / 16.0f, oz = -7.0f / 16.0f;
            board[0] = -12.0f * k; board[1] = oy + 2.0f * k;  board[2] = oz - 1.0f * k; board[3] = 12.0f * k; board[4] = oy + 14.0f * k; board[5] = oz + 1.0f * k;
        }
        emitYawBox(b, lx, ly, lz, board, yaw, boardCell, light);
        return;
    }
    if (isStructureBlock(type)) {   // losa, escalera, escalera de mano y valla
        const u8 sLight = packLightWithSubtract(getSkyLight(xi, yi, zi), getBlockLight(xi, yi, zi), manager);
        TextureCell sTop, sSide, sBottom;
        getBlockTextures(type, sTop, sSide, sBottom);
        if (type == BlockType::LADDER) {   // RenderBlocks.renderBlockLadder: un plano a 0,05 de la pared, visible por los dos lados
            u8 lr, lg, lb; applyLight(sLight, 255, 255, 255, lr, lg, lb);
            const float cx = lx, cy = ly, cz = lz, o = 0.05f;
            const float u0 = (float)(sSide.col * 16), v0 = (float)(sSide.row * 16), u1 = u0 + 16.0f, v1 = v0 + 16.0f;
            float p[4][3];   // esquinas: abajo-a, abajo-b, arriba-b, arriba-a
            switch (meta) {
                case 2: { const float z = cz + 0.5f - o; p[0][0] = cx - 0.5f; p[1][0] = cx + 0.5f; p[2][0] = cx + 0.5f; p[3][0] = cx - 0.5f; for (int i = 0; i < 4; i++) p[i][2] = z; break; }
                case 3: { const float z = cz - 0.5f + o; p[0][0] = cx + 0.5f; p[1][0] = cx - 0.5f; p[2][0] = cx - 0.5f; p[3][0] = cx + 0.5f; for (int i = 0; i < 4; i++) p[i][2] = z; break; }
                case 4: { const float x = cx + 0.5f - o; p[0][2] = cz + 0.5f; p[1][2] = cz - 0.5f; p[2][2] = cz - 0.5f; p[3][2] = cz + 0.5f; for (int i = 0; i < 4; i++) p[i][0] = x; break; }
                default: { const float x = cx - 0.5f + o; p[0][2] = cz - 0.5f; p[1][2] = cz + 0.5f; p[2][2] = cz + 0.5f; p[3][2] = cz - 0.5f; for (int i = 0; i < 4; i++) p[i][0] = x; break; }
            }
            p[0][1] = cy - 0.5f; p[1][1] = cy - 0.5f; p[2][1] = cy + 0.5f; p[3][1] = cy + 0.5f;
            b.polyFormat(POLYFMT_BOTHSIDES);
            b.begin(GL_QUADS);
            b.color3b(lr, lg, lb);
            const float uu[4] = { u0, u1, u1, u0 }, vv[4] = { v1, v1, v0, v0 };
            for (int i = 0; i < 4; i++) {
                b.texCoordPacked(TEXTURE_PACK(TexUV::clampIn(uu[i], (int)u0), TexUV::clampIn(vv[i], (int)v0)));
                b.vertex(V(p[i][0]), V(p[i][1]), V(p[i][2]));
            }
            b.end();
            b.polyFormat(POLYFMT_CULLED);
            return;
        }
        float boxes[9][6];
        const int nb = Partial::shapeBoxes(type, meta, boxes);
        const TextureCell sCells[6] = { sBottom, sTop, sSide, sSide, sSide, sSide };
        const bool sFlip[6] = { false, false, false, false, false, false };
        const bool floorSolid = yi > 0 && isNormalCube(blocks[xi][yi - 1][zi]);
        for (int k = 0; k < nb; k++) {
            int sSkip = 0;
            if (boxes[k][1] <= 0.0f && floorSolid) sSkip |= 1;       // la cara de abajo contra el suelo no se ve
            if (isStairsBlock(type) && k == 1) sSkip |= 1;            // el escalon se apoya en la mitad de abajo
            emitPartialBox(b, lx, ly, lz, boxes[k], sCells, sFlip, sSkip, sLight, nullptr);
        }
        return;
    }
    float bd[6]; Partial::bounds(type, meta, bd);
    TextureCell cells[6];
    bool flip[6] = { false, false, false, false, false, false };
    int skip = 0;
    const signed char* topUV = nullptr;
    for (int f = 0; f < 6; f++) {
        if (isDoorBlock(type)) {
            cells[f] = Partial::doorCell(type, meta, f, flip[f]);
        } else if (type == BlockType::BED_BLOCK) {
            bool sk;
            cells[f] = Partial::bedCell(meta, f, flip[f], sk);
            if (sk) skip |= (1 << f);
        } else if (type == BlockType::CAKE_BLOCK) {   // BlockCake.getBlockTextureFromSideAndMetadata
            cells[f] = (f == 1) ? TextureCell{9, 7} : (f == 0) ? TextureCell{12, 7} : (f == 4 && meta > 0) ? TextureCell{11, 7} : TextureCell{10, 7};
        } else if (type == BlockType::FARMLAND) {   // BlockFarmland.getBlockTextureFromSideAndMetadata: arriba seca (87) o mojada (86), el resto tierra
            cells[f] = (f == 1) ? (meta > 0 ? TextureCell{6, 5} : TextureCell{7, 5}) : TextureCell{2, 0};
        } else {
            cells[f] = TextureCell{4, 5};   // trampilla
        }
    }
    if (type == BlockType::BED_BLOCK) topUV = Partial::bedTopUV(meta & 3);
    const u8 lightRaw = packLightWithSubtract(getSkyLight(xi, yi, zi), getBlockLight(xi, yi, zi), manager);
    emitPartialBox(b, lx, ly, lz, bd, cells, flip, skip, lightRaw, topUV);
}

void Chunk::buildBandGeometry(DisplayListBuilder& b, int bandIndex, const ChunkManager* manager, int xBegin, int xEnd) {
    s_liquidMemoSerial += 256;   // a new build: every remembered corner is stale (the low 8 bits hold the layer)
    int bandStart = bandIndex * DL_BAND_HEIGHT;
    int bandEnd = bandStart + DL_BAND_HEIGHT; // exclusivo
    b.polyFormat(POLYFMT_CULLED);
    static u8 s_meshSpecial[256];   // 1.1: the types handled before the face test below
    static bool s_meshSpecialReady = false;
    if (!s_meshSpecialReady) {
        for (int i = 0; i < 256; i++) {
            const BlockType t = (BlockType)i;
            s_meshSpecial[i] = (u8)(t == BlockType::TALLGRASS || t == BlockType::DEAD_BUSH || isCrossPlant(t) || t == BlockType::FIRE ||
                                    t == BlockType::PORTAL || isTorchBlock(t) || isLiquidBlock(t) || isPartialBlock(t) || t == BlockType::SNOW_LAYER);
        }
        s_meshSpecialReady = true;
    }

    for (int xi = xBegin; xi < xEnd; xi++) {
        for (int zi = 0; zi < SIZE_Z; zi++) {
            int colMinY = columnMinY[xi][zi];
            int colMaxY = columnMaxY[xi][zi];
            if (colMaxY < colMinY) continue;

            int yStart = colMinY > bandStart ? colMinY : bandStart;
            int yEnd   = colMaxY < (bandEnd - 1) ? colMaxY : (bandEnd - 1);
            if (yStart > yEnd) continue;


            for (int yi = yStart; yi <= yEnd; yi++) {
                BlockType type = blocks[xi][yi][zi];
                if (type == BlockType::AIR) continue;
                // 1.1: a plain cube with no visible face (most of the column) is skipped before the float positions are computed; the
                // special kinds below keep their own tests in the same order
                if (!s_meshSpecial[(unsigned)type]) {
                    const FaceMask f0 = faceCache[xi][yi][zi];
                    if (!f0.top && !f0.bottom && !f0.north && !f0.south && !f0.east && !f0.west) continue;
                }

                // 1.1: the float position is only used by the special kinds (a plain cube gets the integer one)
                const bool special = s_meshSpecial[(unsigned)type] != 0;
                const float lx = special ? (float)xi : 0.0f;
                const float ly = special ? (float)(yi - bandStart) : 0.0f;
                const float lz = special ? (float)zi : 0.0f;

                if (type == BlockType::TALLGRASS || type == BlockType::DEAD_BUSH ||
                    isCrossPlant(type)) {
                    u8 tintR, tintG, tintB;
                    columnTint(type, xi, zi, tintR, tintG, tintB);
                    TextureCell tgTop, tgSide, tgBottom;
                    getBlockTextures(type, tgTop, tgSide, tgBottom);
                    u8 lightRaw = packLightWithSubtract(getSkyLight(xi, yi, zi), getBlockLight(xi, yi, zi), manager);
                    b.polyFormat(POLYFMT_BOTHSIDES);
                    emitCrossQuad(b, lx, ly, lz, tgSide, tintR, tintG, tintB, lightRaw);
                    b.polyFormat(POLYFMT_CULLED);
                    continue;
                }

                if (type == BlockType::FIRE) {
                    emitFireCell(b, xi, yi, zi, lx, ly, lz, manager);
                    continue;
                }

                if (type == BlockType::PORTAL) {
                    emitPortalCell(b, xi, yi, zi, lx, ly, lz, manager);
                    continue;
                }

                if (isTorchBlock(type)) {
                    b.polyFormat(POLYFMT_BOTHSIDES);
                    emitTorch(b, lx, ly, lz, torchMeta(type));
                    b.polyFormat(POLYFMT_CULLED);
                    continue;
                }

                if (isLiquidBlock(type)) {
                    emitLiquidCell(b, xi, yi, zi, lx, ly, lz, manager);
                    continue;
                }

                if (isPartialBlock(type)) {
                    emitPartialCell(b, xi, yi, zi, lx, ly, lz, manager);
                    continue;
                }

                if (type == BlockType::SNOW_LAYER) {
                    TextureCell snowCell = {2, 4};
                    u8 lightRaw = packLightWithSubtract(getSkyLight(xi, yi, zi), getBlockLight(xi, yi, zi), manager);
                    emitSnowLayer(b, lx, ly, lz, snowCell, lightRaw);
                    continue;
                }

                FaceMask faces = faceCache[xi][yi][zi];
                if (!faces.top && !faces.bottom && !faces.north &&
                    !faces.south && !faces.east && !faces.west) {
                    continue;
                }

                TextureCell top, side, bottom;
                getBlockTextures(type, top, side, bottom);

                u8 tintR, tintG, tintB;
                columnTint(type, xi, zi, tintR, tintG, tintB);

                bool isLeaves = (type == BlockType::OAK_LEAVES || type == BlockType::BIRCH_LEAVES || type == BlockType::SPRUCE_LEAVES);

                float topSink = 0.0f;
                if (type == BlockType::WATER) {
                    bool waterAbove = (yi + 1 < SIZE_Y) && (blocks[xi][yi + 1][zi] == BlockType::WATER);
                    if (!waterAbove) topSink = 0.125f;
                }

                u8 lightSouth = 0, lightNorth = 0, lightWest = 0;
                u8 lightEast = 0, lightBottom = 0, lightTop = 0;
                if (!b.isCounting()) { // la luz solo afecta el color, no la cantidad de palabras
                    lightSouth  = getFaceLightRaw(xi, yi, zi + 1, manager);
                    lightNorth  = getFaceLightRaw(xi, yi, zi - 1, manager);
                    lightWest   = getFaceLightRaw(xi - 1, yi, zi, manager);
                    lightEast   = getFaceLightRaw(xi + 1, yi, zi, manager);
                    lightBottom = getFaceLightRaw(xi, yi - 1, zi, manager);
                    lightTop    = getFaceLightRaw(xi, yi + 1, zi, manager);
                }

                if (type == BlockType::WATER || type == BlockType::GLASS || type == BlockType::ICE) b.polyFormat(POLYFMT_BOTHSIDES);
                int frontDir = -1;
                TextureCell frontCell = {0, 0};
                if (isFurnaceBlock(type)) {
                    top = FURNACE_TOP_CELL;
                    bottom = FURNACE_TOP_CELL;
                    side = FURNACE_SIDE_CELL;
                    frontDir = furnaceFrontDir(type);
                    frontCell = furnaceIsLit(type) ? FURNACE_FRONT_LIT : FURNACE_FRONT_OFF;
                } else if (isDispenserBlock(type)) {
                    top = {14, 3};
                    bottom = {14, 3};
                    side = {13, 2};
                    frontDir = dispenserFrontDir(type);
                    frontCell = DISPENSER_FRONT_CELL;
                } else if (isPumpkinBlock(type)) {
                    top = PUMPKIN_TOP_CELL;
                    bottom = PUMPKIN_TOP_CELL;
                    side = PUMPKIN_SIDE_CELL;
                    frontDir = liquidMetaGet(xi, yi, zi) & 3;
                    frontCell = isJackBlock(type) ? JACK_FRONT_CELL : PUMPKIN_FRONT_CELL;
                }

                // Cofre: el frente y las mitades de un doble se deciden mirando a los vecinos (BlockChest.getBlockTexture)
                TextureCell chestSides[4];
                const TextureCell* sideOverride = nullptr;
                if (type == BlockType::CHEST) {
                    struct Around {
                        const Chunk* c; int xi, yi, zi; const ChunkManager* m;
                        BlockType at(int dx, int dz) const { return c->typeNear(xi + dx, yi, zi + dz, m, BlockType::STONE); }
                    } around = { this, xi, yi, zi, manager };
                    chestSides[0] = Chest::cellOfIndex(Chest::sideIndex(around, 3)); // sur
                    chestSides[1] = Chest::cellOfIndex(Chest::sideIndex(around, 2)); // norte
                    chestSides[2] = Chest::cellOfIndex(Chest::sideIndex(around, 4)); // oeste
                    chestSides[3] = Chest::cellOfIndex(Chest::sideIndex(around, 5)); // este
                    sideOverride = chestSides;
                }

                // Mesa de crafteo (BlockWorkbench.getBlockTextureFromSide): las caras 2 (norte) y 4 (oeste) llevan la textura 60 (col 12, fila 3)
                // y las caras 3 (sur) y 5 (este) la 59 (col 11, fila 3)
                TextureCell tableSides[4];
                if (type == BlockType::CRAFTING_TABLE) {
                    tableSides[0] = {11, 3}; // sur
                    tableSides[1] = {12, 3}; // norte
                    tableSides[2] = {12, 3}; // oeste
                    tableSides[3] = {11, 3}; // este
                    sideOverride = tableSides;
                }

                float sideInset = (type == BlockType::CACTUS) ? (1.0f / 16.0f) : 0.0f;
                emitCube(b, xi, yi - bandStart, zi, top, side, bottom, faces, tintR, tintG, tintB, isLeaves,
                         lightSouth, lightNorth, lightWest, lightEast, lightBottom, lightTop, topSink,
                         frontDir, frontCell, sideInset, sideOverride);
                if (type == BlockType::WATER || type == BlockType::GLASS || type == BlockType::ICE) b.polyFormat(POLYFMT_CULLED);
            }
        }
    }
    b.polyFormat(POLYFMT_BOTHSIDES);
}

// 1.1: draw distance (render option). There is no LOD any more: a chunk is drawn whole, with all its blocks, or not at all. The distance
// starts at the full window and only shrinks when the GPU nearly runs out of polygon / vertex RAM (2048 / 6144 per frame: beyond that the
// hardware silently drops polygons, which shows as holes) or, in intelligent mode, when drawn frames take too long. It grows back slowly
// when there is room again. main.cpp moves the fog with it (Renderer::setFogDistance), so the edge stays hidden.
static float s_detailDist = 1000.0f;
// 1.2: outer edge of the far terrain (LOD) in smart render and in the dsi far ring: it shrinks before the full-detail distance when the GPU
// cap cuts terrain, and the fog follows it (fogDistance), so the cut chunks are inside the fog. Before, the cap skipped far LOD chunks
// here and there and they showed as empty holes in the distance (dsi + max + stretched walls).
static float s_farDist = 1000.0f;

float Chunk::detailDistance() { return s_detailDist; }

static float s_camX = 0.0f, s_camY = 0.0f, s_camZ = 0.0f;
static bool s_camSet = false;
void Chunk::setCullCamera(float x, float y, float z) { s_camX = x; s_camY = y; s_camZ = z; s_camSet = true; }

static bool farRingActive() {   // max with the dsi window and LOD walls on: far terrain beyond the full-detail distance (Chunk::draw)
    return Options::get().renderQuality != 1 && WorldConfig::viewRadius() >= 4 && Options::get().lodWalls != 2;
}

float Chunk::fogDistance() {
    const float rd = WorldConfig::renderDistance();
    float d = (Options::get().renderQuality == 1 || farRingActive()) ? s_farDist : s_detailDist;   // max: nothing beyond the draw distance
    return d < rd ? d : rd;
}

void Chunk::adaptDetail(int gpuPolys, int gpuVerts, u32 frameTicks, bool intelligent) {
    // max: the draw distance, 9 (the fast chunk mode's) .. renderDistance. intelligent: the full-detail distance before LOD, 4,5 .. 8,5
    // (half the render distance at most), as the 1.0.x render levels fast .. high. Switching resets it to the top of the new range.
    float full = WorldConfig::renderDistance();
    // dsi window: full blocks up to 25, far terrain beyond (Chunk::draw); with lod walls = off there is no far terrain, so full blocks
    // may go out to the whole render distance if the GPU allows it
    if (WorldConfig::viewRadius() >= 4 && full > 25.0f && Options::get().lodWalls != 2) full = 25.0f;
    float MIN_DIST = 9.0f;
    if (intelligent) {
        full = WorldConfig::renderDistance() * 0.5f;
        if (full > 8.5f) full = 8.5f;
        MIN_DIST = full < 4.5f ? full : 4.5f;
    }
    static int s_lastMode = -1;
    static float s_ceilingReset = 0.0f;
    const float rd = WorldConfig::renderDistance();
    const bool farActive = intelligent || farRingActive();
    static float s_lastRd = -1.0f;
    if (s_lastRd != rd) { s_lastRd = rd; s_farDist = rd; }
    if (s_lastMode != (int)intelligent) { s_lastMode = (int)intelligent; s_detailDist = full; s_ceilingReset = 1.0f; s_farDist = rd; }
    if (s_detailDist > full) s_detailDist = full;
    const bool gpuFull = gpuPolys > 1900 || gpuVerts > 5700 || s_gpuCapHit;   // 1.1.2: or the live cap of drawAll had to cut terrain
    s_gpuCapHit = false;
    const bool gpuRoom = gpuPolys < 1700 && gpuVerts < 5100;
    // frameTicks: time since the previous drawn image. Slow: below ~16 fps; fast: above ~22 fps (pauses longer than 0,2 s are ignored)
    const bool valid = frameTicks > 0 && frameTicks < 33514u * 200;
    const bool slow = intelligent && valid && frameTicks > 33514u * 60;
    const bool fast = !intelligent || (valid && frameTicks < 33514u * 45);
    // 1.1: hysteresis, so the distance (and the fog with it) does not swing: after the GPU or the frame time ran out, the distance waits
    // ~5 s and then creeps up again at 1 block per ~1,5 s up to where it ran out last (s_ceiling), which itself rises slowly to try
    // farther again. Before it grew 0,25 per frame right back to the limit, and the fog went near and far all the time (dsi mode).
    static float s_ceiling = 1000.0f;
    static int s_hold = 0;
    if (s_ceilingReset > 0.0f) { s_ceiling = full; s_hold = 0; s_ceilingReset = 0.0f; }
    if (s_ceiling > full) s_ceiling = full;
    const bool ramShort = s_dlRamShort;   // 1.1.2: a display list did not fit in RAM (DS Lite in max: edits stayed invisible)
    s_dlRamShort = false;
    float farFloor = s_detailDist + 8.0f;   // 1.2: the far terrain keeps at least one chunk ring beyond the full blocks
    if (farFloor > rd) farFloor = rd;
    if (farActive && gpuFull && !ramShort && s_farDist > farFloor) {   // 1.2: the far edge goes in first (fog over it)
        s_farDist -= 1.0f;
        s_hold = 150;
    } else if (gpuFull || slow || ramShort) {
        s_detailDist -= 1.0f;
        s_ceiling = s_detailDist;
        s_hold = 150;
    } else if (gpuRoom && fast) {
        if (s_hold > 0) s_hold--;
        else if (farActive && s_farDist < rd) s_farDist += 0.02f;   // 1.2: the far edge comes back first
        else {
            s_ceiling += 0.01f;
            s_detailDist += 0.02f;
            if (s_detailDist > s_ceiling) s_detailDist = s_ceiling;
        }
    }
    if (s_detailDist < MIN_DIST) s_detailDist = MIN_DIST;
    if (s_detailDist > full) s_detailDist = full;
    if (s_ceiling < s_detailDist) s_ceiling = s_detailDist;
    if (!farActive || s_farDist > rd) s_farDist = rd;
    farFloor = s_detailDist + 8.0f;
    if (farFloor > rd) farFloor = rd;
    if (s_farDist < farFloor) s_farDist = farFloor;
}

static inline int chunkFloorDiv(int a, int b) {
    int d = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) d--;
    return d;
}

void Chunk::draw(float playerX, float playerY, float playerZ,
                  float lookDirX, float lookDirY, float lookDirZ, const ChunkManager* manager,
                  int* vertBudget, int* rebuildBandBudget) {
    glBindTexture(0, Texture::textureID);
    // 1.1: render option. max: no LOD, a chunk is drawn whole once its display lists exist, or not at all, and not beyond the draw
    // distance (adaptDetail). intelligent: chunks beyond the full-detail distance (adaptDetail, 4,5 to 8,5 blocks) and chunks whose lists
    // are not built yet are drawn as LOD (flat column tops), as in 1.0.x. Read every frame, so changing the option needs no reload.
    const bool lodMode = Options::get().renderQuality == 1;
    const float maxDistSq = WorldConfig::renderDistance() * WorldConfig::renderDistance();
    const float LOD_DIST_SQ = s_detailDist * s_detailDist;

    float chunkMinX = gridToWorldX(0) - 0.5f;
    float chunkMaxX = gridToWorldX(SIZE_X - 1) + 0.5f;
    float chunkMinZ = gridToWorldZ(0) - 0.5f;
    float chunkMaxZ = gridToWorldZ(SIZE_Z - 1) + 0.5f;
    float closestX = playerX < chunkMinX ? chunkMinX : (playerX > chunkMaxX ? chunkMaxX : playerX);
    float closestZ = playerZ < chunkMinZ ? chunkMinZ : (playerZ > chunkMaxZ ? chunkMaxZ : playerZ);
    float cdx = closestX - playerX;
    float cdz = closestZ - playerZ;
    float chunkDistSq = cdx * cdx + cdz * cdz;
    // 1.2: the view tests use the real camera (setCullCamera), distances still the player's
    const float camX = s_camSet ? s_camX : playerX, camY = s_camSet ? s_camY : playerY, camZ = s_camSet ? s_camZ : playerZ;

    // 1.1: smart render: a chunk beyond the full-detail distance (plus 4 blocks, so the edge does not flicker between the two) is drawn
    // as far terrain, so its block lists are neither built nor kept. They took the memory (~15 KB a chunk, ~430 KB in all) that the
    // far-terrain lists (1-3 KB) then could not get, and those chunks were drawn column by column every frame (~15-20 ms per frame).
    // Near again, the lists are built over a few frames while the far terrain is shown, as for a new chunk.
    // 1.1.2: in max too: there the chunks beyond s_detailDist (its draw distance) are not drawn, or drawn as far terrain in the dsi ring,
    // so their block lists only held RAM (with a DS Lite in max an edited band near the player could then not get its new list)
    const float keepDist = s_detailDist + 4.0f;
    const bool farInSmart = chunkDistSq > keepDist * keepDist;
    farInSmartMode = farInSmart;
    if (farInSmart && (displayListEverBuilt || displayListRebuildBand > 0 || displayListRebuildHalf > 0)) freeDisplayLists();
    if (!farInSmart && inWindow && displayListDirty && generationComplete && !cacheRecalcPending && !initialSkyLightPending &&
        (!rebuildBandBudget || *rebuildBandBudget > 0)) {
        { PROF(Prof::DL_REBUILD); PROFSTEP("list"); continueDisplayListRebuild(manager, rebuildBandBudget); }
    }

    // 1.1: dsi chunk mode (radius 5): in max, chunks beyond the full-detail distance (at most 25 blocks, the 1.0.x dsi distance) are
    // drawn as far terrain (LOD with walls) up to the fog, instead of not at all: the GPU cannot take full blocks out to 41.
    // lod walls = off: no far terrain at all in max; chunks beyond the draw distance are simply not drawn (the fog covers the edge)
    const bool farRing = !lodMode && WorldConfig::viewRadius() >= 4 && Options::get().lodWalls != 2;
    if (!lodMode && !farRing) {
        if (!displayListEverBuilt) return;
        if (chunkDistSq > LOD_DIST_SQ) return;   // max: the adaptive draw distance
    } else if (farRing ? (chunkDistSq > LOD_DIST_SQ || !displayListEverBuilt)   // 1.2: a near chunk whose block lists are not built
                                                                               // yet (or were freed) shows its far terrain meanwhile;
                                                                               // before it was not drawn at all: a ring of holes
                       : (chunkDistSq > LOD_DIST_SQ || (displayListDirty && !displayListEverBuilt) ||
                          (initialSkyLightPending && !displayListEverBuilt))) {
        // ----- Camino LOD: todo el chunk a la vez, solo cara superior -----
        if (chunkDistSq > maxDistSq || chunkDistSq > s_farDist * s_farDist) return;   // 1.2: s_farDist, the far edge (fogDistance)

        {   // lista cacheada del chunk entero: una llamada en vez de recorrer las 64 columnas cada cuadro
            ProfScope lodProf(Prof::DL_LOD);
            const bool coarseNow = chunkDistSq > 14.0f * 14.0f;
            const float ccx = (chunkMinX + chunkMaxX) * 0.5f - camX, ccz = (chunkMinZ + chunkMaxZ) * 0.5f - camZ;
            if (dlLod) {
                // 1.2: the view test in 3D, the same 58-degree cone as the bands, on a sphere around the LOD's own height range. The 1.1 test
                // only looked at the horizontal direction: looking down (flying), the top corners of the view reach ~77 degrees to the sides,
                // and chunks there were left out while still in the far-terrain range: a hole between the full chunks and the far ones.
                const float cy = gridToWorldY((lodTopMin + lodTopMax) >> 1) - camY;
                const float halfH = (float)((lodTopMax - lodTopMin) >> 1) + 4.0f;   // + the walls going down to the neighbours
                const float r = 6.0f + halfH;
                const float v2 = ccx * ccx + cy * cy + ccz * ccz;
                if (v2 > r * r) {
                    const float d = ccx * lookDirX + cy * lookDirY + ccz * lookDirZ;
                    const float e2 = v2 - d * d;
                    const float e = e2 > 0.0f ? sqrtf(e2) : 0.0f;
                    if (e * 0.53f - d * 0.85f > r) return;   // outside the cone (cos / sin of 58 degrees)
                }
            } else if (ccx * lookDirX + ccz * lookDirZ < -6.0f) return;   // no list yet: only the whole chunk behind the camera
            const bool canBuild = generationComplete && rebuildBandBudget && *rebuildBandBudget > 0 && s_lodBuildsThisFrame < 4 && s_dlAllocFailFrames == 0;
            const bool wallsChanged = lodWallsBuilt != Options::get().lodWalls;   // 1.1: lod walls option, applied at once
            if ((lodDirty || lodCoarse != coarseNow || wallsChanged) && canBuild) { ++s_lodBuildsThisFrame; buildLodList(coarseNow); }
            if (dlLod || (!lodDirty && lodCoarse == coarseNow)) {   // lista lista (o chunk sin nada que dibujar); si esta desactualizada se usa igual hasta poder rearmarla
                if (dlLod) {
                    if (vertBudget) {
                        if (*vertBudget < dlLodVerts) { s_drawCut = true; return; }
                        *vertBudget -= dlLodVerts;
                    }
                    glPushMatrix();
                    glTranslate3f32(floattof32(gridToWorldX(0)), 0, floattof32(gridToWorldZ(0)));
                    callListFast(dlLod);
                    glPopMatrix(1);
                }
                return;
            }
        }

        const float HALF_ANGLE_COS = 0.1736f;
        const float HALF_ANGLE_COS_SQ = HALF_ANGLE_COS * HALF_ANGLE_COS;
        const float NEAR_RADIUS = 3.0f;

        ++s_lodFallbackFrame;
        struct FallbackTime { u32 t; ~FallbackTime() { s_lodFallbackTicks += Prof::now() - t; } } fallbackTime = { Prof::now() };
        glPushMatrix();
        float curX = 0.0f, curY = 0.0f, curZ = 0.0f;

        // Chunks lejanos (mas de 14 de distancia): un solo quad de 2 x 2 columnas, con la columna mas alta que se pueda dibujar.
        // Son 16 quads en vez de 64 por chunk: lo que suma el modo dsi en distancia casi no cuesta dibujo.
        const bool coarse = chunkDistSq > 14.0f * 14.0f;
        const int lodStep = coarse ? 2 : 1;
        for (int gxi = 0; gxi < SIZE_X; gxi += lodStep) {
            for (int gzi = 0; gzi < SIZE_Z; gzi += lodStep) {
                int xi = gxi, zi = gzi;
                float worldX = gridToWorldX(gxi);
                float worldZ = gridToWorldZ(gzi);
                if (coarse) {
                    int bestY = -1;
                    for (int a = 0; a < 2; a++) {
                        for (int b = 0; b < 2; b++) {
                            const int cy = columnMaxY[gxi + a][gzi + b];
                            if (cy < columnMinY[gxi + a][gzi + b] || cy <= bestY) continue;
                            if (lodSkipTop(blocks[gxi + a][cy][gzi + b])) continue;
                            bestY = cy; xi = gxi + a; zi = gzi + b;
                        }
                    }
                    if (bestY < 0) continue;
                    worldX += 0.5f; worldZ += 0.5f;   // centro del bloque de 2 x 2
                }
                float dx = worldX - playerX;
                float dz = worldZ - playerZ;
                float horizDistSq = dx * dx + dz * dz;
                if (horizDistSq > maxDistSq) continue;

                int colMaxY = columnMaxY[xi][zi];
                if (colMaxY < columnMinY[xi][zi]) continue;

                BlockType topType = blocks[xi][colMaxY][zi];
		if (topType == BlockType::TALLGRASS || isTorchBlock(topType) || topType == BlockType::FIRE || topType == BlockType::PORTAL || topType == BlockType::CACTUS ||
  		topType == BlockType::OAK_LEAVES || topType == BlockType::BIRCH_LEAVES ||
   		topType == BlockType::SNOW_LAYER || topType == BlockType::SPRUCE_LEAVES ||
   		topType == BlockType::DEAD_BUSH || topType == BlockType::ROSE ||
   		isCrossPlant(topType) || isPartialBlock(topType)) continue;

                float worldY = gridToWorldY(colMaxY);
                float dy = worldY - playerY;
                float distSq = horizDistSq + dy * dy;
                if (distSq > maxDistSq) continue;

                if (distSq > NEAR_RADIUS * NEAR_RADIUS) {   // 1.2: from the real camera
                    const float vx = worldX - camX, vy = worldY - camY, vz = worldZ - camZ;
                    const float forwardDot = vx * lookDirX + vy * lookDirY + vz * lookDirZ;
                    if (forwardDot < 0.0f) continue;
                    if (forwardDot * forwardDot < HALF_ANGLE_COS_SQ * (vx * vx + vy * vy + vz * vz)) continue;
                }

                TextureCell lodTop, lodSide, lodBottom;
                getBlockTextures(topType, lodTop, lodSide, lodBottom);

                u8 lodTintR, lodTintG, lodTintB;
                columnTint(topType, xi, zi, lodTintR, lodTintG, lodTintB);

                if (vertBudget) {
                    if (*vertBudget <= 0) continue; // presupuesto agotado: se salta el resto de columnas LOD de este chunk
                    *vertBudget -= 4; // 4 vértices por quad, igual que el camino detallado
                }

                glTranslatef(worldX - curX, worldY - curY, worldZ - curZ);
                curX = worldX; curY = worldY; curZ = worldZ;
                drawLodTopQuad(lodTop, lodTintR, lodTintG, lodTintB, coarse ? 2.0f : 1.0f);
            }
        }
        glPopMatrix(1);
        return;
    }
    if (chunkDistSq > maxDistSq) return;
    if (!displayListEverBuilt) return;   // far ring (max): a near chunk is drawn whole or not at all

    float originX = gridToWorldX(0);
    float originZ = gridToWorldZ(0);

    // ----- Descarte por campo de visión, en enteros (1 unidad = 1/16 de bloque) -----
    // Cono de 58°: diagonal real de la cámara (~49°) + margen para balanceo.
    const int CONE_COS = 136;  // cos(58°) * 256
    const int CONE_SIN = 217;  // sin(58°) * 256
    const int BAND_R = 100;    // radio de una banda 8x2x8 (~5.74 bloques) + margen.
                               // Si cambiás DL_BAND_HEIGHT, este valor hay que recalcularlo.

    int eyeX = (int)(camX * 16.0f);
    int eyeY = (int)(camY * 16.0f);
    int eyeZ = (int)(camZ * 16.0f);
    int dirX = (int)(lookDirX * 256.0f);
    int dirY = (int)(lookDirY * 256.0f);
    int dirZ = (int)(lookDirZ * 256.0f);
    int centerX = (int)((gridToWorldX(0) + gridToWorldX(SIZE_X - 1)) * 8.0f);
    int centerZ = (int)((gridToWorldZ(0) + gridToWorldZ(SIZE_Z - 1)) * 8.0f);
    int baseY16 = (int)(gridToWorldY(0) * 16.0f) + DL_BAND_HEIGHT * 8 - 8; // centro de la banda 0

    const u32 cullStart = Prof::now();
    u32 callTicks = 0;
    const int originX32 = floattof32(originX);
    const int originZ32 = floattof32(originZ);
    const int baseY32 = floattof32(gridToWorldY(0));
    if (!visibleSections) return;   // 1.1: cave culling, no section of this chunk is reachable from the camera
    for (int band = 0; band < DL_BAND_COUNT; band++) {
        if (!dlBands[band] && !dlBands2[band]) continue;
        if (!((visibleSections >> ((band * DL_BAND_HEIGHT) >> 4)) & 1)) continue;   // 1.1: cave culling

        int vx = centerX - eyeX;
        int vy = baseY16 + band * DL_BAND_HEIGHT * 16 - eyeY;
        int vz = centerZ - eyeZ;
        int v2 = vx * vx + vy * vy + vz * vz;
        if (v2 > BAND_R * BAND_R) { // si la cámara está dentro de la banda, siempre se dibuja
            int d = (vx * dirX + vy * dirY + vz * dirZ) >> 8; // distancia a lo largo de la mirada
            int e2 = v2 - d * d;
            if (e2 < 0) e2 = 0;
            int e = sqrt32(e2);                               // distancia perpendicular a la mirada
            if (((e * CONE_COS - d * CONE_SIN) >> 8) > BAND_R) continue; // fuera del cono
        }

        const int bandVerts = dlBandVertCount[band] + dlBandVertCount2[band];
        if (vertBudget && bandVerts > *vertBudget) { s_drawCut = true; continue; }

        const u32 callStart = Prof::now();
        glPushMatrix();
            glTranslate3f32(originX32, baseY32 + band * DL_BAND_HEIGHT * 4096, originZ32);
            if (dlBands[band]) callListFast(dlBands[band]);
            if (dlBands2[band]) callListFast(dlBands2[band]);
        glPopMatrix(1);
        callTicks += Prof::now() - callStart;

        if (vertBudget) *vertBudget -= bandVerts;
    }
    Prof::add(Prof::DL_CALL, callTicks);
    Prof::add(Prof::DL_CULL, (Prof::now() - cullStart) - callTicks);
}

bool Chunk::getSelectionBounds(int xi, int yi, int zi, float bd[6]) const {
    bd[0] = 0.0f; bd[1] = 0.0f; bd[2] = 0.0f; bd[3] = 1.0f; bd[4] = 1.0f; bd[5] = 1.0f;
    if (xi < 0 || xi >= SIZE_X || yi < 0 || yi >= SIZE_Y || zi < 0 || zi >= SIZE_Z) return false;
    const BlockType t = blocks[xi][yi][zi];
    if (isTorchBlock(t)) {   // BlockTorch.collisionRayTrace: caja chica
        Torch::Box bx = Torch::boundsForMeta(torchMeta(t));
        bd[0] = bx.x0; bd[1] = bx.y0; bd[2] = bx.z0; bd[3] = bx.x1; bd[4] = bx.y1; bd[5] = bx.z1;
    } else if (isPartialBlock(t) || t == BlockType::SNOW_LAYER) {
        Partial::bounds(t, liquidMetaGet(xi, yi, zi), bd);
    }
    return true;
}

void Chunk::drawOutlineAt(int xi, int yi, int zi) {
    if (xi < 0 || xi >= SIZE_X) return;
    if (yi < 0 || yi >= SIZE_Y) return;
    if (zi < 0 || zi >= SIZE_Z) return;

    float worldX = gridToWorldX(xi);
    float worldY = gridToWorldY(yi);
    float worldZ = gridToWorldZ(zi);

    glBindTexture(0, 0);

    glPushMatrix();
        glTranslatef(worldX, worldY, worldZ);
        float bd[6]; getSelectionBounds(xi, yi, zi, bd);   // antorcha, puertas, nieve, etc. se seleccionan por su caja, no por la celda entera
        if (bd[0] == 0.0f && bd[1] == 0.0f && bd[2] == 0.0f && bd[3] == 1.0f && bd[4] == 1.0f && bd[5] == 1.0f) cube.drawOutline();
        else cube.drawOutlineBox(bd[0] - 0.5f, bd[1] - 0.5f, bd[2] - 0.5f, bd[3] - 0.5f, bd[4] - 0.5f, bd[5] - 0.5f);
    glPopMatrix(1);
}

void Chunk::breakBlockAt(int xi, int yi, int zi, const ChunkManager* manager) {
    if (xi < 0 || xi >= SIZE_X) return;
    if (yi < 0 || yi >= SIZE_Y) return;
    if (zi < 0 || zi >= SIZE_Z) return;

    BlockType oldType = blocks[xi][yi][zi];
    const int oldMeta = liquidMetaGet(xi, yi, zi);
    blocks[xi][yi][zi] = BlockType::AIR;
    touchModified(oldType == BlockType::FIRE);
    noteEdit(xi, yi, zi);
    rebuildColumnOccupancy(xi, zi);
    if (manager && generationComplete && (isRedstoneComponent(oldType) || oldType == BlockType::PISTON_HEAD)) Redstone::blockRemoved(*manager, chunkX * SIZE_X + xi, yi, chunkZ * SIZE_Z + zi, oldType, oldMeta);   // Block.onBlockRemoval
    if (manager && generationComplete && (isLeavesBlock(oldType) || oldType == BlockType::OAK_LOG || oldType == BlockType::BIRCH_LOG || oldType == BlockType::SPRUCE_LOG))
        Trees::onBlockRemoved(*manager, chunkX * SIZE_X + xi, yi, chunkZ * SIZE_Z + zi, oldType);   // marca las hojas que deben revisarse

    // Si justo encima había pasto alto, se cae también (sin soporte)
    if (yi + 1 < SIZE_Y && blocks[xi][yi + 1][zi] == BlockType::TALLGRASS) {
        breakBlockAt(xi, yi + 1, zi, manager);
    }
    
    if (yi + 1 < SIZE_Y && (blocks[xi][yi + 1][zi] == BlockType::TALLGRASS || blocks[xi][yi + 1][zi] == BlockType::DEAD_BUSH ||
                             isCrossPlant(blocks[xi][yi + 1][zi]))) {
        const BlockType upType = blocks[xi][yi + 1][zi];
        const float upX = gridToWorldX(xi), upY = gridToWorldY(yi + 1), upZ = gridToWorldZ(zi);
        breakBlockAt(xi, yi + 1, zi, manager);
        if (isSapling(upType) || upType == BlockType::SUGAR_CANE || upType == BlockType::MUSHROOM_RED || upType == BlockType::MUSHROOM_BROWN)
            PendingDrops::push(upX, upY, upZ, getDropType(upType));   // la caña y los hongos sin apoyo se sueltan como objeto
    }

    if (yi + 1 < SIZE_Y && blocks[xi][yi + 1][zi] == BlockType::CACTUS) {
        BlockType droppedType = blocks[xi][yi + 1][zi];
        float dropX = gridToWorldX(xi);
        float dropY = gridToWorldY(yi + 1);
        float dropZ = gridToWorldZ(zi);

        breakBlockAt(xi, yi + 1, zi, manager);
        PendingDrops::push(dropX, dropY, dropZ, droppedType);
    }

    if (yi + 1 < SIZE_Y && blocks[xi][yi + 1][zi] == BlockType::SNOW_LAYER) {
        breakBlockAt(xi, yi + 1, zi, manager);
    }

    // onNeighborBlockChange de BlockTorch: los 6 vecinos que sean antorchas revisan si les quedó su apoyo.
    // Ahora también se avisa a las de los chunks vecinos (antes solo a las del mismo chunk).
    const int tdx[6] = {-1, 1, 0, 0, 0, 0};
    const int tdy[6] = {0, 0, -1, 1, 0, 0};
    const int tdz[6] = {0, 0, 0, 0, -1, 1};
    for (int i = 0; i < 6; i++) {
        int nxi = xi + tdx[i], nyi = yi + tdy[i], nzi = zi + tdz[i];
        if (nyi < 0 || nyi >= SIZE_Y) continue;
        if (nxi >= 0 && nxi < SIZE_X && nzi >= 0 && nzi < SIZE_Z) {
            if (isTorchBlock(blocks[nxi][nyi][nzi])) {
                checkTorchSupport(nxi, nyi, nzi, manager);
            }
        } else if (manager) {
            Chunk* nc = manager->getChunkAt(gridToWorldX(nxi), gridToWorldZ(nzi));
            int cxi, cyi, czi;
            if (nc && nc != this && nc->isGenerationComplete() &&
                nc->worldToGrid(gridToWorldX(nxi), gridToWorldY(nyi), gridToWorldZ(nzi), cxi, cyi, czi) &&
                isTorchBlock(nc->blocks[cxi][cyi][czi])) {
                nc->checkTorchSupport(cxi, cyi, czi, manager);
            }
        }
    }

    updateFaceCache(xi, yi, zi, manager);
    updateFaceCache(xi + 1, yi, zi, manager);
    updateFaceCache(xi - 1, yi, zi, manager);
    updateFaceCache(xi, yi + 1, zi, manager);
    updateFaceCache(xi, yi - 1, zi, manager);
    updateFaceCache(xi, yi, zi + 1, manager);
    updateFaceCache(xi, yi, zi - 1, manager);

    if (manager) {
        float worldX = gridToWorldX(xi);
        float worldY = gridToWorldY(yi);
        float worldZ = gridToWorldZ(zi);
        if (xi == 0)          manager->refreshNeighborFace(worldX - 1.0f, worldY, worldZ);
        if (xi == SIZE_X - 1) manager->refreshNeighborFace(worldX + 1.0f, worldY, worldZ);
        if (zi == 0)          manager->refreshNeighborFace(worldX, worldY, worldZ - 1.0f);
        if (zi == SIZE_Z - 1) manager->refreshNeighborFace(worldX, worldY, worldZ + 1.0f);

        if (blockLightEmission(oldType) > 0) {
            manager->removeBlockLight(worldX, worldY, worldZ);
        }
        manager->propagateSkyColumn(worldX, worldZ);
        manager->relightNewAirCell(worldX, worldY, worldZ);
    }

    notifyLiquidNeighbors(xi, yi, zi, manager); // un hueco al lado del agua o la lava la despierta

    // puertas, trampillas y camas de alrededor revisan si les quedo su apoyo (soltando su objeto si no)
    if (manager) Partial::neighborsChanged(*manager, chunkX * SIZE_X + xi, yi, chunkZ * SIZE_Z + zi);
}

void Chunk::setBlockWithMeta(int xi, int yi, int zi, BlockType type, int meta, const ChunkManager* manager) {
    if (xi < 0 || xi >= SIZE_X || yi < 0 || yi >= SIZE_Y || zi < 0 || zi >= SIZE_Z) return;
    setBlockDirect(xi, yi, zi, type, manager);
    liquidMetaSet(xi, yi, zi, meta & 15);   // setBlockDirect la dejo en 0
    if (generationComplete) touchModified();
    markBandRangeDirty(yi - 1, yi + 1);
}

void Chunk::setBlockMeta(int xi, int yi, int zi, int meta, const ChunkManager* manager) {
    (void)manager;
    if (xi < 0 || xi >= SIZE_X || yi < 0 || yi >= SIZE_Y || zi < 0 || zi >= SIZE_Z) return;
    liquidMetaSet(xi, yi, zi, meta & 15);
    if (generationComplete) touchModified();
    noteEdit(xi, yi, zi);
    markBandRangeDirty(yi - 1, yi + 1);
}

void Chunk::setMetaQuiet(int xi, int yi, int zi, int meta) {
    if (xi < 0 || xi >= SIZE_X || yi < 0 || yi >= SIZE_Y || zi < 0 || zi >= SIZE_Z) return;
    liquidMetaSet(xi, yi, zi, meta & 15);
    if (generationComplete) touchModified();
    noteEdit(xi, yi, zi);
}

void Chunk::setBlockDirect(int xi, int yi, int zi, BlockType type, const ChunkManager* manager) {
    if (xi < 0 || xi >= SIZE_X) return;
    if (yi < 0 || yi >= SIZE_Y) return;
    if (zi < 0 || zi >= SIZE_Z) return;

    BlockType oldType = blocks[xi][yi][zi];
    const int oldMeta = liquidMetaGet(xi, yi, zi);
    blocks[xi][yi][zi] = type;
    liquidMetaSet(xi, yi, zi, 0); // setBlock del original: la metadata vuelve a 0
    if (manager && generationComplete && !s_quietRemote && oldType != type && (isRedstoneComponent(oldType) || oldType == BlockType::PISTON_HEAD)) Redstone::blockRemoved(*manager, chunkX * SIZE_X + xi, yi, chunkZ * SIZE_Z + zi, oldType, oldMeta);
    if (manager && generationComplete && !s_structureGenActive && !s_quietRemote && oldType != type && (isLeavesBlock(oldType) || oldType == BlockType::OAK_LOG || oldType == BlockType::BIRCH_LOG || oldType == BlockType::SPRUCE_LOG))
        Trees::onBlockRemoved(*manager, chunkX * SIZE_X + xi, yi, chunkZ * SIZE_Z + zi, oldType);   // Block.onBlockRemoval de troncos y hojas
    if (generationComplete) touchModified(oldType == BlockType::FIRE || type == BlockType::FIRE);   // lo que se escribe mientras el chunk se genera (arboles, menas, lagos) sale de la semilla: no hay que guardarlo
    noteEdit(xi, yi, zi);

    if (yi > highestGeneratedY) highestGeneratedY = yi;
    if (!generationComplete || s_structureGenActive) {
        // Se saltea el recálculo de caras, pero la ocupación por bits SÍ se
        // mantiene al día (es un solo bit): la leen el recálculo de caras
        // posterior y los chunks vecinos.
        unsigned int mask = 1u << (yi % 32);
        if (isSolidGrid(xi, yi, zi)) occupancy[xi][zi][yi / 32] |= mask;
        else                         occupancy[xi][zi][yi / 32] &= ~mask;
        if (generationComplete) scheduleFullRefresh();
        return;
    }

    // Recalculamos la columna que cambió y sus 4 vecinas dentro de
    // este mismo chunk (su visibilidad de cara pudo haber cambiado)
    // (solo ensucian las bandas de las alturas yi - 1 a yi + 1: antes un bloque roto reconstruía las 64 bandas del chunk)
    recomputeColumnRange(xi, zi, yi - 1, yi + 1, manager);
    if (xi + 1 < SIZE_X) recomputeColumnRange(xi + 1, zi, yi - 1, yi + 1, manager);
    if (xi - 1 >= 0)     recomputeColumnRange(xi - 1, zi, yi - 1, yi + 1, manager);
    if (zi + 1 < SIZE_Z) recomputeColumnRange(xi, zi + 1, yi - 1, yi + 1, manager);
    if (zi - 1 >= 0)     recomputeColumnRange(xi, zi - 1, yi - 1, yi + 1, manager);

    if (manager) {
        float worldX = gridToWorldX(xi);
        float worldZ = gridToWorldZ(zi);
        float probeY = gridToWorldY(0);

        if (xi == 0)          manager->refreshNeighborFace(worldX - 1.0f, probeY, worldZ);
        if (xi == SIZE_X - 1) manager->refreshNeighborFace(worldX + 1.0f, probeY, worldZ);
        if (zi == 0)          manager->refreshNeighborFace(worldX, probeY, worldZ - 1.0f);
        if (zi == SIZE_Z - 1) manager->refreshNeighborFace(worldX, probeY, worldZ + 1.0f);

        // Durante la GENERACIÓN inicial (árboles, minerales, cactus)
        // esto se llama decenas de veces por chunk — la luz recién se
        // calcula UNA vez, completa, cuando el chunk termina de
        // generarse. Solo en ediciones de gameplay (chunk ya
        // completo) vale la pena recalcular en el momento.
        if (generationComplete) {
            float worldY = gridToWorldY(yi);

            int oldEmit = blockLightEmission(oldType);
            int newEmit = blockLightEmission(type);
            if (oldEmit > 0 && newEmit == 0) {
                manager->removeBlockLight(worldX, worldY, worldZ);
            }
            if (newEmit > 0) {
                mayHaveEmitters = true;
                manager->propagateBlockLight(worldX, worldY, worldZ, (u8)newEmit);
            }
            if (isTorchBlock(type) && !s_quietRemote) {
                checkTorchSupport(xi, yi, zi, manager);
            }

            if (isLightOpaque(type)) {
                manager->removeSkyLightAt(worldX, worldY, worldZ);
            }
        }
    }
}

bool Chunk::flowerSupportedAt(int xi, int yi, int zi) const {
    if (xi < 0 || xi >= SIZE_X || zi < 0 || zi >= SIZE_Z) return false;
    if (yi < 1 || yi >= SIZE_Y) return false;
    BlockType below = blocks[xi][yi - 1][zi];
    return below == BlockType::GRASS || below == BlockType::DIRT;
}

// Soporte de cada planta (canBlockStay / canPlaceBlockAt de la Beta): flores sobre pasto o tierra; hongos sobre un bloque opaco con luz menor a 13;
// caña sobre otra caña, o sobre pasto, tierra o arena con agua pegada a la base.
bool Chunk::plantSupportedAt(BlockType plant, int xi, int yi, int zi, const ChunkManager* manager) const {
    if (plant == BlockType::WEB) return xi >= 0 && xi < SIZE_X && zi >= 0 && zi < SIZE_Z && yi >= 0 && yi < SIZE_Y;   // BlockWeb se pone en cualquier lado
    if (xi < 0 || xi >= SIZE_X || zi < 0 || zi >= SIZE_Z) return false;
    if (yi < 1 || yi >= SIZE_Y) return false;
    const BlockType below = blocks[xi][yi - 1][zi];
    if (plant == BlockType::MUSHROOM_RED || plant == BlockType::MUSHROOM_BROWN) {
        if (!isNormalCube(below)) return false;
        int sky = (int)getSkyLight(xi, yi, zi) - (manager ? manager->getSkylightSubtract() : 0);
        int lvl = sky > (int)getBlockLight(xi, yi, zi) ? sky : (int)getBlockLight(xi, yi, zi);
        return lvl < 13;
    }
    if (plant == BlockType::SUGAR_CANE) {
        if (below == BlockType::SUGAR_CANE) return true;
        if (below != BlockType::GRASS && below != BlockType::DIRT && below != BlockType::SAND) return false;
        static const int dx[4] = { -1, 1, 0, 0 }, dz[4] = { 0, 0, -1, 1 };
        for (int i = 0; i < 4; i++) {
            const int nx = xi + dx[i], nz = zi + dz[i];
            BlockType t = BlockType::AIR;
            if (nx >= 0 && nx < SIZE_X && nz >= 0 && nz < SIZE_Z) {
                t = blocks[nx][yi - 1][nz];
            } else if (manager) {
                Chunk* nc = manager->getChunkAt(gridToWorldX(nx), gridToWorldZ(nz));
                int cx, cy, cz;
                if (nc && nc->isGenerationComplete() && nc->worldToGrid(gridToWorldX(nx), gridToWorldY(yi - 1), gridToWorldZ(nz), cx, cy, cz))
                    t = nc->getBlockType(cx, cy, cz);
            }
            if (isWaterBlock(t)) return true;
        }
        return false;
    }
    return below == BlockType::GRASS || below == BlockType::DIRT || below == BlockType::FARMLAND;   // BlockFlower.canThisPlantGrowOnThisBlockID
}

static inline bool placementTargetFree(BlockType t) {
    return t == BlockType::AIR || isLiquidBlock(t) || t == BlockType::SNOW_LAYER || t == BlockType::FIRE;
}

int Chunk::s_placeMeta = -1;

bool Chunk::placeBlockAt(int xi, int yi, int zi, BlockFace face, BlockType typeToPlace, const ChunkManager* manager) {
    if (isTorchBlock(typeToPlace)) {
        return placeTorchFromClick(xi, yi, zi, face, manager); // ItemBlock + BlockTorch de la Beta
    }

    // La nieve se reemplaza en el lugar
    if (xi >= 0 && xi < SIZE_X && yi >= 0 && yi < SIZE_Y && zi >= 0 && zi < SIZE_Z &&
        blocks[xi][yi][zi] == BlockType::SNOW_LAYER) {
        if (isCrossPlant(typeToPlace) && !plantSupportedAt(typeToPlace, xi, yi, zi, manager)) return false;
        if (isPumpkinBlock(typeToPlace) && !(yi > 0 && isNormalCube(blocks[xi][yi - 1][zi]))) return false;   // BlockPumpkin.canPlaceBlockAt
        if (typeToPlace == BlockType::CHEST && !chestPlacementOk(xi, yi, zi, manager)) return false;
        setBlockDirect(xi, yi, zi, typeToPlace, manager);
        notifyLiquidNeighbors(xi, yi, zi, manager);
        if (manager) Partial::neighborsChanged(*manager, chunkX * SIZE_X + xi, yi, chunkZ * SIZE_Z + zi);   // las vallas de alrededor se unen
        return true;
    }

    int targetXi = xi;
    int targetYi = yi;
    int targetZi = zi;

    switch (face) {
        case BlockFace::NORTH:  targetZi -= 1; break;
        case BlockFace::SOUTH:  targetZi += 1; break;
        case BlockFace::EAST:   targetXi += 1; break;
        case BlockFace::WEST:   targetXi -= 1; break;
        case BlockFace::TOP:    targetYi += 1; break;
        case BlockFace::BOTTOM: targetYi -= 1; break;
        default: return false;
    }

    if (targetYi < 0 || targetYi >= SIZE_Y) return false;

    if (targetXi >= 0 && targetXi < SIZE_X && targetZi >= 0 && targetZi < SIZE_Z) {
	if (!placementTargetFree(blocks[targetXi][targetYi][targetZi])) return false;
        if (isCrossPlant(typeToPlace) && !plantSupportedAt(typeToPlace, targetXi, targetYi, targetZi, manager)) return false;
        if (isPumpkinBlock(typeToPlace) && !(targetYi > 0 && isNormalCube(blocks[targetXi][targetYi - 1][targetZi]))) return false;
        if (typeToPlace == BlockType::CHEST && !chestPlacementOk(targetXi, targetYi, targetZi, manager)) return false;
        setBlockDirect(targetXi, targetYi, targetZi, typeToPlace, manager);
        if (s_placeMeta >= 0) liquidMetaSet(targetXi, targetYi, targetZi, s_placeMeta);
        notifyLiquidNeighbors(targetXi, targetYi, targetZi, manager);
        if (manager) Partial::neighborsChanged(*manager, chunkX * SIZE_X + targetXi, targetYi, chunkZ * SIZE_Z + targetZi);
        return true;
    }

    if (!manager) return false;

    float worldX = gridToWorldX(targetXi);
    float worldY = gridToWorldY(targetYi);
    float worldZ = gridToWorldZ(targetZi);

    Chunk* neighbor = manager->getChunkAt(worldX, worldZ);
    if (!neighbor) return false;

    int nXi, nYi, nZi;
    if (!neighbor->worldToGrid(worldX, worldY, worldZ, nXi, nYi, nZi)) return false;

    if (!placementTargetFree(neighbor->getBlockType(nXi, nYi, nZi))) return false;
    if (isCrossPlant(typeToPlace) && !neighbor->plantSupportedAt(typeToPlace, nXi, nYi, nZi, manager)) return false;
    if (isPumpkinBlock(typeToPlace) && !(nYi > 0 && isNormalCube(neighbor->getBlockType(nXi, nYi - 1, nZi)))) return false;
    if (typeToPlace == BlockType::CHEST && !neighbor->chestPlacementOk(nXi, nYi, nZi, manager)) return false;

    neighbor->setBlockDirect(nXi, nYi, nZi, typeToPlace, manager);
    if (s_placeMeta >= 0) neighbor->liquidMetaSet(nXi, nYi, nZi, s_placeMeta);
    neighbor->notifyLiquidNeighbors(nXi, nYi, nZi, manager);
    Partial::neighborsChanged(*manager, neighbor->chunkX * SIZE_X + nXi, nYi, neighbor->chunkZ * SIZE_Z + nZi);
    return true;
}

// BlockChest.canPlaceBlockAt: a lo sumo un cofre al lado, que no sea ya parte de un doble
bool Chunk::chestPlacementOk(int xi, int yi, int zi, const ChunkManager* manager) const {
    struct Around {
        const Chunk* c; int xi, yi, zi; const ChunkManager* m;
        BlockType at(int dx, int dz) const { return c->typeNear(xi + dx, yi, zi + dz, m, BlockType::AIR); }
    } around = { this, xi, yi, zi, manager };
    return Chest::canPlaceAt(around);
}

int Chunk::getHighestSolidY(int xi, int zi) const {
    if (xi < 0 || xi >= SIZE_X) return -1;
    if (zi < 0 || zi >= SIZE_Z) return -1;

    for (int yi = SIZE_Y - 1; yi >= 0; yi--) {
        if (blocks[xi][yi][zi] != BlockType::AIR && blocks[xi][yi][zi] != BlockType::SNOW_LAYER) {
            return yi;
        }
    }

    return -1;
}

bool Chunk::saveToFile(const char* path) const {
    if (!generationComplete) return false;   // nunca escribir un chunk incompleto
    // 1.1: an existing file is rewritten in place ("r+b", same size): "wb" truncated it, which frees and then allocates its clusters again
    FILE* file = fopen(path, "r+b");
    if (!file) file = fopen(path, "wb");
    if (!file) return false;

    size_t totalBytes = sizeof(blocks);
    size_t written = fwrite(blocks, 1, totalBytes, file);
    // al final, el nivel de los líquidos (los archivos viejos no lo tienen: se leen como fuentes)
    if (written == totalBytes) fwrite(liquidMeta, 1, sizeof(liquidMeta), file);

    fclose(file);

    return written == totalBytes;
}

bool Chunk::writeSavePiece(void* file, int piece) const {
    static_assert(sizeof(blocks) == 4 * 2048 && sizeof(liquidMeta) == 2 * 2048, "writeSavePiece assumes 8 KB of blocks + 4 KB of metadata");
    const u8* src = piece < 4 ? (const u8*)blocks + piece * 2048 : liquidMeta + (piece - 4) * 2048;
    return fwrite(src, 1, 2048, (FILE*)file) == 2048;
}

bool Chunk::readLoadPiece(void* file, int piece) {
    static_assert(sizeof(blocks) == 2 * 4096 && sizeof(liquidMeta) == 4096, "readLoadPiece assumes 8 KB of blocks + 4 KB of metadata");
    u8* dst = piece < 2 ? (u8*)blocks + piece * 4096 : liquidMeta;
    return fread(dst, 1, 4096, (FILE*)file) == 4096;
}

bool Chunk::finishLoad(const char* path, bool metaOk) {
    if (!metaOk) memset(liquidMeta, 0, sizeof(liquidMeta));
    {   // archivo danado (guardado incompleto de una version anterior): si la capa y=0 es toda aire se descarta y el chunk se regenera de la semilla
        bool any = false;
        for (int x = 0; x < SIZE_X && !any; x++)
            for (int z = 0; z < SIZE_Z; z++)
                if (blocks[x][0][z] != BlockType::AIR) { any = true; break; }
        if (!any) { remove(path); return false; }
    }
    loadStaging = true;
    loadBiomeIdx = 0;
    playerTouched = true;   // 1.2.2: it has a file: keep saving it, natural changes included
    return true;
}

void Chunk::finishLoadFromMemory() {
    loadStaging = true;
    loadBiomeIdx = 0;
    playerTouched = true;
    modified = true;
}

bool Chunk::loadFromFile(const char* path) {
    // (cada parte con su etiqueta, para ver en el registro de picos si lo caro es abrir el archivo, leerlo o recalcular)
    FILE* file;
    { PROFSTEP("load: open"); file = fopen(path, "rb"); }
    if (!file) return false;

    size_t totalBytes = sizeof(blocks);
    size_t bytesRead;
    {
        PROFSTEP("load: read");
        bytesRead = fread(blocks, 1, totalBytes, file);
        if (bytesRead == totalBytes) {
            size_t metaRead = fread(liquidMeta, 1, sizeof(liquidMeta), file);
            if (metaRead != sizeof(liquidMeta)) memset(liquidMeta, 0, sizeof(liquidMeta));
        }
        fclose(file);
    }

    if (bytesRead != totalBytes) return false;

    {   // archivo danado (guardado incompleto de una version anterior): si la capa y=0 es toda aire se descarta y el chunk se regenera de la semilla
        bool any = false;
        for (int x = 0; x < SIZE_X && !any; x++)
            for (int z = 0; z < SIZE_Z; z++)
                if (blocks[x][0][z] != BlockType::AIR) { any = true; break; }
        if (!any) { remove(path); return false; }
    }

    loadStaging = true;      // el bioma y los colores (19 a 46 ms juntos) se calculan despues, repartidos en varios cuadros
    loadBiomeIdx = 0;
    playerTouched = true;   // 1.2.2: it has a file: keep saving it, natural changes included
    return true;
}

int Chunk::progress256() const {
    if (generationComplete) return 256;
    if (loadStaging) return 128 + loadBiomeIdx * 2;   // read from the SD: biome and colours left (64 columns)
    const int cols = genXi < SIZE_X ? genXi * SIZE_Z + genZi : SIZE_X * SIZE_Z;
    if (cols < SIZE_X * SIZE_Z || !cavesDone) return cols * 2;   // terrain columns: the first half
    // structure phases in their order: 0 lakes, 1 trees, 2 ores, 3 cactus, 4 springs, 6 plants, 7 dungeons, 5 closing; 10 Nether features
    static const unsigned char RANK[11] = { 0, 1, 2, 3, 4, 7, 5, 6, 0, 0, 0 };
    const int rank = structureGenPhase >= 0 && structureGenPhase <= 10 ? RANK[structureGenPhase] : 0;
    return 154 + rank * 13;
}

bool Chunk::continueLoad() {
    if (!loadStaging) return generationComplete;
    if (s_dimension == 0) {
        if (!climateReady) {   // la malla de clima en 4 cuadros, igual que al generar
            PROFSTEP("load: climate");
            lat.fillRow(chunkX * SIZE_X, chunkZ * SIZE_Z, climateRow);
            if (++climateRow >= 4) climateReady = true;
            s_heavyDidOne = true;
            return false;
        }
        {
            PROFSTEP("load: biome");
            do {
                computeColumnBiome(loadBiomeIdx / SIZE_Z, loadBiomeIdx % SIZE_Z);
                loadBiomeIdx++;
                s_heavyDidOne = true;
            } while (loadBiomeIdx < SIZE_X * SIZE_Z && heavyBudgetLeft());
        }
        if (loadBiomeIdx < SIZE_X * SIZE_Z) return false;
    } else {
        computeBiomeData();   // fuera del mundo normal no hay clima: bioma generico, barato
    }
    loadStaging = false;
    generationComplete = true;
    { PROFSTEP("load: occupancy"); rebuildAllOccupancy(); }
    initialSkyLightPending = true;
    initialSkyLightXi = 0;
    initialSkyLightZi = 0;
    skyInitPhase = 0; skyInitDir = 0;
    skyBaseReady = false;
    return true;
}

void Chunk::updateFaceCache(int xi, int yi, int zi, const ChunkManager* manager) {
    markDisplayListDirty();
    if (xi < 0 || xi >= SIZE_X || yi < 0 || yi >= SIZE_Y || zi < 0 || zi >= SIZE_Z) return;
    if (isTorchBlock(blocks[xi][yi][zi]) || blocks[xi][yi][zi] == BlockType::FIRE || blocks[xi][yi][zi] == BlockType::PORTAL || isPartialBlock(blocks[xi][yi][zi])) {
        FaceMask tFaces = {};
        tFaces.top = true;
        faceCache[xi][yi][zi] = tFaces;
        if (yi < columnMinY[xi][zi]) columnMinY[xi][zi] = yi;
        if (yi > columnMaxY[xi][zi]) columnMaxY[xi][zi] = yi;
        return;
    }

    if (xi < 0 || xi >= SIZE_X) return;
    if (yi < 0 || yi >= SIZE_Y) return;
    if (zi < 0 || zi >= SIZE_Z) return;

    FaceMask faces;

    faces.top    = !isSolidGrid(xi, yi + 1, zi);
    faces.bottom = !isSolidGrid(xi, yi - 1, zi);
    // 1.1.1: BlockCactus is not an opaque cube and is 14/16 wide: the top of the block under it shows around its base
    if (yi + 1 < SIZE_Y && blocks[xi][yi + 1][zi] == BlockType::CACTUS && blocks[xi][yi][zi] != BlockType::CACTUS) faces.top = true;

    float worldX = gridToWorldX(xi);
    float worldY = gridToWorldY(yi);
    float worldZ = gridToWorldZ(zi);

    if (zi - 1 >= 0) {
        faces.north = !isSolidGrid(xi, yi, zi - 1);
    } else if (manager) {
        faces.north = !manager->isSolidAt(worldX, worldY, worldZ - 1.0f);
    } else {
        faces.north = true;
    }

    if (zi + 1 < SIZE_Z) {
        faces.south = !isSolidGrid(xi, yi, zi + 1);
    } else if (manager) {
        faces.south = !manager->isSolidAt(worldX, worldY, worldZ + 1.0f);
    } else {
        faces.south = true;
    }

    if (xi + 1 < SIZE_X) {
        faces.east = !isSolidGrid(xi + 1, yi, zi);
    } else if (manager) {
        faces.east = !manager->isSolidAt(worldX + 1.0f, worldY, worldZ);
    } else {
        faces.east = true;
    }

    if (xi - 1 >= 0) {
        faces.west = !isSolidGrid(xi - 1, yi, zi);
    } else if (manager) {
        faces.west = !manager->isSolidAt(worldX - 1.0f, worldY, worldZ);
    } else {
        faces.west = true;
    }

    if (yi == 0) {
        faces.bottom = false;
    }

    faceCache[xi][yi][zi] = faces;
    if (faces.top || faces.bottom || faces.north || faces.south || faces.east || faces.west) {
        if (yi < columnMinY[xi][zi]) columnMinY[xi][zi] = yi;
        if (yi > columnMaxY[xi][zi]) columnMaxY[xi][zi] = yi;
    }
}

// Un chunk vecino acaba de terminar de generarse: las caras de la orilla pueden cambiar. Antes cada columna ensuciaba la lista del chunk entero,
// y los 4 vecinos de cada chunk nuevo se reconstruían completos. Ahora se compara y solo se ensucian las bandas donde de verdad cambió una cara.
static bool sameFaces(const FaceMask& a, const FaceMask& b) {
    return a.top == b.top && a.bottom == b.bottom && a.north == b.north && a.south == b.south && a.east == b.east && a.west == b.west;
}

bool Chunk::refreshBorderFaces(const ChunkManager* manager, int maxColumns) {
    auto refresh = [&](int xi, int zi) {
        FaceMask before[SIZE_Y];
        for (int y = 0; y < SIZE_Y; y++) before[y] = faceCache[xi][y][zi];
        rebuildColumnOccupancy(xi, zi);
        computeColumnFacesBitwise(xi, zi, manager);
        int lo = SIZE_Y, hi = -1;
        for (int y = 0; y < SIZE_Y; y++) {
            if (!sameFaces(before[y], faceCache[xi][y][zi])) { if (y < lo) lo = y; if (y > hi) hi = y; }
        }
        if (hi >= 0) markBandRangeDirty(lo, hi);
    };
    // Columnas del borde numeradas: [0,SIZE_X) = z 0, luego z max, luego x 0, luego x max. Se reparte en varios cuadros.
    const int total = 2 * SIZE_X + 2 * SIZE_Z;
    int done = 0;
    while (borderRefreshCursor < total && done < maxColumns) {
        int c = borderRefreshCursor++;
        done++;
        if (c < SIZE_X) refresh(c, 0);
        else if (c < 2 * SIZE_X) refresh(c - SIZE_X, SIZE_Z - 1);
        else if (c < 2 * SIZE_X + SIZE_Z) refresh(0, c - 2 * SIZE_X);
        else refresh(SIZE_X - 1, c - 2 * SIZE_X - SIZE_Z);
    }
    if (borderRefreshCursor >= total) { borderRefreshCursor = 0; return true; }
    return false;
}

void Chunk::recalculateFullFaceCache(const ChunkManager* manager) {
    for (int xi = 0; xi < SIZE_X; xi++) {
        for (int zi = 0; zi < SIZE_Z; zi++) {
            recomputeColumn(xi, zi, manager);
        }
    }
}

// Chunk::getBlockType is now inline in Chunk.h

static u32 hashBytes(u32 h, const u8* p, int n) {   // FNV-1a over 32-bit words (byte by byte if the array is not word aligned)
    if (((uintptr_t)p & 3) == 0) {
        const u32* w = (const u32*)p;
        for (int i = 0; i < n / 4; i++) h = (h ^ w[i]) * 16777619u;
    } else {
        for (int i = 0; i < n; i += 4) h = (h ^ ((u32)p[i] | ((u32)p[i + 1] << 8) | ((u32)p[i + 2] << 16) | ((u32)p[i + 3] << 24))) * 16777619u;
    }
    return h;
}

u32 Chunk::checksum() const {
    return hashBytes(hashBytes(2166136261u, rawBlocks(), RAW_BLOCKS), rawMeta(), RAW_META);
}

void Chunk::remoteDataApplied() {
    // as continueLoad does after a file is read: light from zero, occupancy, faces, initial sky light and the emitters again
    memset(lightData, 0, sizeof(lightData));
    for (int xi = 0; xi < SIZE_X; xi++)
        for (int zi = 0; zi < SIZE_Z; zi++) { columnMinY[xi][zi] = SIZE_Y; columnMaxY[xi][zi] = -1; }
    highestGeneratedY = SIZE_Y - 1;
    rebuildAllOccupancy();
    mayHaveEmitters = true;
    emitterReseedColumn = 0;
    restartLighting();
}

void Chunk::restartLighting() {
    beginFullFaceCacheRecalc();
    initialSkyLightPending = true;
    initialSkyLightXi = 0;
    initialSkyLightZi = 0;
    skyInitPhase = 0; skyInitDir = 0;
    skyBaseReady = false;
    markDisplayListDirty();
}

void Chunk::beginFullFaceCacheRecalc() {
    cacheRecalcPending = true;
    cacheRecalcXi = 0;
    cacheRecalcZi = 0;
}

void Chunk::continueInitialSkyLight(const ChunkManager* manager) {
    if (!initialSkyLightPending || !manager) return;
    PROFSTEP(skyInitPhase == 0 ? "luz cielo A" : "luz cielo B");

    if (skyInitPhase == 0) {
        // Fase A: luz 15 en línea recta hasta el primer opaco, sin inundar
        int processed = 0;
        const int baseBatch = WorldConfig::fastWorld() ? SIZE_X * SIZE_Z : SKY_BASE_BATCH;   // 1.2: the whole chunk in Instant / Superflat
        while (initialSkyLightXi < SIZE_X && processed < baseBatch && heavyBudgetLeft()) {
            s_heavyDidOne = true;
            int xi = initialSkyLightXi, zi = initialSkyLightZi;
            int y = SIZE_Y - 1;
            int skyLevel = 15;
            while (y >= 0 && !isLightOpaque(blocks[xi][y][zi])) {
                skyLevel -= lightDim(blocks[xi][y][zi]);   // agua y hielo oscurecen
                if (skyLevel < 0) skyLevel = 0;
                lightData[xi][y][zi] = (lightData[xi][y][zi] & 0x0F) | (u8)(skyLevel << 4);
                y--;
            }
            skyBottom[xi][zi] = (u8)(y + 1);
            for (int yb = y; yb >= 0; yb--) {
                lightData[xi][yb][zi] &= 0x0F; // apaga el cielo bajo el primer opaco (la fase B lo repone donde corresponda)
            }

            initialSkyLightZi++;
            if (initialSkyLightZi >= SIZE_Z) { initialSkyLightZi = 0; initialSkyLightXi++; }
            processed++;
        }
        if (initialSkyLightXi >= SIZE_X) {
            skyInitPhase = 1;
            skyBaseReady = true;
            initialSkyLightXi = 0;
            initialSkyLightZi = 0;
            markDisplayListDirty(); // una sola vez, no por celda
        }
        return;
    }

    // Fase B: solo se inunda donde hay desnivel de luz con un vecino
    // Una DIRECCIÓN por paso, no una columna entera: cada dirección inunda hasta MAX_FLOOD_STEPS_PER_CALL pasos (~10 ms) y una columna son 4
    // (los 20 a 39 ms de 'luz cielo B' del registro de picos). Si una dirección no tiene nada que inundar sale gratis y sigue con la próxima.
    int processed = 0;
    // 1.2: Instant / Superflat: almost no height steps, so the flood is short: the whole chunk per call
    const int floodBatch = WorldConfig::fastWorld() ? SIZE_X * SIZE_Z * 4 : SKYLIGHT_INIT_BATCH * 4;
    while (initialSkyLightXi < SIZE_X && processed < floodBatch && heavyBudgetLeft()) {
        spreadSkyFromColumn(initialSkyLightXi, initialSkyLightZi, manager, skyInitDir);
        s_heavyDidOne = true;
        processed++;
        if (++skyInitDir >= 4) {
            skyInitDir = 0;
            reseedColumnEmitters(initialSkyLightXi, initialSkyLightZi, manager); // antorchas y hornos encendidos
            initialSkyLightZi++;
            if (initialSkyLightZi >= SIZE_Z) { initialSkyLightZi = 0; initialSkyLightXi++; }
        }
    }
    if (initialSkyLightXi >= SIZE_X) {
        initialSkyLightPending = false;

        // Los emisores de los chunks vecinos ya cargados también tienen que iluminar este
        for (int dx = -1; dx <= 1; dx++) {
            for (int dz = -1; dz <= 1; dz++) {
                if (dx == 0 && dz == 0) continue;
                Chunk* n = manager->getChunkByChunkCoord(chunkX + dx, chunkZ + dz);
                if (n && n->hasEmitters()) n->requestEmitterReseed();   // antes: las 64 columnas del vecino de golpe (100 ms o más con lava)
            }
        }
    }
}

void Chunk::reseedColumnEmitters(int xi, int zi, const ChunkManager* manager) {
    // 1.1: most cells are none of the kinds handled below; one table read per cell skips them (before: three type tests and the light
    // emission lookup per cell, ~60 instructions). The cells that matter are processed in the same order as before.
    static u8 s_reseedKind[256];
    static bool s_reseedReady = false;
    if (!s_reseedReady) {
        for (int i = 0; i < 256; i++) {
            const BlockType t = (BlockType)i;
            s_reseedKind[i] = (u8)((t == BlockType::TORCH || isFlowingLiquid(t) || t == BlockType::FIRE || blockLightEmission(t) > 0) ? 1 : 0);
        }
        s_reseedReady = true;
    }
    for (int yi = 0; yi < SIZE_Y; yi++) {
        if (!s_reseedKind[(unsigned)blocks[xi][yi][zi]]) continue;
        // updateTick de BlockTorch: una antorcha sin orientar (metadata 0, de un mundo viejo) se orienta sola
        if (blocks[xi][yi][zi] == BlockType::TORCH) reorientLegacyTorch(xi, yi, zi, manager);
        if (isFlowingLiquid(blocks[xi][yi][zi]) || blocks[xi][yi][zi] == BlockType::FIRE) { // tickOnLoad: las corrientes y el fuego retoman su cálculo
            Liquid::pushTick(chunkX * SIZE_X + xi, yi, chunkZ * SIZE_Z + zi, blocks[xi][yi][zi], Liquid::tickRateOf(blocks[xi][yi][zi]));
        }
        int level = blockLightEmission(blocks[xi][yi][zi]);
        if (level > 0) {
            mayHaveEmitters = true;
            if (isLavaBlock(blocks[xi][yi][zi])) {
                // un lago de lava tiene cientos de celdas: solo las que tocan algo transparente inundan de luz
                static const int NX[6] = { -1, 1, 0, 0, 0, 0 }, NY[6] = { 0, 0, -1, 1, 0, 0 }, NZ[6] = { 0, 0, 0, 0, -1, 1 };
                bool enclosed = true;
                for (int k = 0; k < 6 && enclosed; k++)
                    if (!isLightOpaque(typeNear(xi + NX[k], yi + NY[k], zi + NZ[k], manager, BlockType::AIR))) enclosed = false;
                if (enclosed) { setBlockLight(xi, yi, zi, (u8)level); continue; }
            }
            manager->propagateBlockLight(gridToWorldX(xi), gridToWorldY(yi), gridToWorldZ(zi), (u8)level);
        }
    }
}

void Chunk::continueEmitterReseed(const ChunkManager* manager) {
    if (emitterReseedColumn < 0 || !manager) return;
    PROFSTEP("emitters");
    int processed = 0;
    // 1.1: more than one column per frame while less than half of the budget is spent (before: one column per frame, 64 frames per chunk)
    while (emitterReseedColumn < SIZE_X * SIZE_Z && heavyBudgetLeft() && (processed == 0 || heavyHalfLeft())) {
        reseedColumnEmitters(emitterReseedColumn / SIZE_Z, emitterReseedColumn % SIZE_Z, manager);
        s_heavyDidOne = true;
        processed++;
        emitterReseedColumn++;
    }
    if (emitterReseedColumn >= SIZE_X * SIZE_Z) emitterReseedColumn = -1;
}

void Chunk::reseedEmitters(const ChunkManager* manager) {
    if (!generationComplete || !manager) return;
    for (int xi = 0; xi < SIZE_X; xi++) {
        for (int zi = 0; zi < SIZE_Z; zi++) {
            reseedColumnEmitters(xi, zi, manager);
        }
    }
}

void Chunk::spreadSkyFromColumn(int xi, int zi, const ChunkManager* manager, int onlyDir) {
    static const int DIRS[4][2] = { {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
    int own = skyBottom[xi][zi];
    int bx = chunkX * SIZE_X + xi;
    int bz = chunkZ * SIZE_Z + zi;

    for (int d = 0; d < 4; d++) {
        if (onlyDir >= 0 && d != onlyDir) continue;
        int nxi = xi + DIRS[d][0];
        int nzi = zi + DIRS[d][1];
        int nb;
        bool otherChunk = false;

        if (nxi >= 0 && nxi < SIZE_X && nzi >= 0 && nzi < SIZE_Z) {
            nb = skyBottom[nxi][nzi];
        } else {
            otherChunk = true;
            int ncx = chunkX + (nxi < 0 ? -1 : (nxi >= SIZE_X ? 1 : 0));
            int ncz = chunkZ + (nzi < 0 ? -1 : (nzi >= SIZE_Z ? 1 : 0));
            Chunk* nc = manager->getChunkByChunkCoord(ncx, ncz);
            if (!nc || !nc->isSkyBaseReady()) continue;
            nb = nc->getSkyBottom((nxi + SIZE_X) % SIZE_X, (nzi + SIZE_Z) % SIZE_Z);
        }

        if (nb > own) {
            // nuestra columna está iluminada donde la vecina está a oscuras
            manager->seedSkyRange(bx, bz, own, nb, DIRS[d][0], DIRS[d][1]);
        } else if (otherChunk && own > nb) {
            // la luz del chunk vecino entra a esta columna
            manager->seedSkyRange(bx + DIRS[d][0], bz + DIRS[d][1], nb, own, -DIRS[d][0], -DIRS[d][1]);
        }
    }
}

void Chunk::continueFaceCacheRecalc(const ChunkManager* manager) {
    if (!cacheRecalcPending) return;
    PROFSTEP("faces");

    // Como cada columna se resuelve con operaciones de bits, un lote
    // por frame mucho más generoso (todas las columnas del chunk de
    // una sola vez, 64 en total) sigue siendo barato
    const int COLUMN_BATCH = WorldConfig::fastWorld() ? SIZE_X * SIZE_Z : 16;   // 1.2: Instant / Superflat: low, simple columns
    int processed = 0;

    while (processed < COLUMN_BATCH) {
        if (cacheRecalcXi >= SIZE_X) {
            cacheRecalcPending = false;
            return;
        }

        if (!heavyBudgetLeft()) return;
        recomputeColumn(cacheRecalcXi, cacheRecalcZi, manager);
        s_heavyDidOne = true;
        processed++;

        cacheRecalcZi++;
        if (cacheRecalcZi >= SIZE_Z) {
            cacheRecalcZi = 0;
            cacheRecalcXi++;
        }
    }
}

bool Chunk::isForestAt(int xi, int zi) const {
    if (xi < 0 || xi >= SIZE_X) return false;
    if (zi < 0 || zi >= SIZE_Z) return false;
    return biomeColumn[xi][zi] == BiomeType::FOREST; // antes: return isForest = (...)
}

BiomeType Chunk::getBiomeAt(int xi, int zi) const {
    if (xi < 0 || xi >= SIZE_X) return BiomeType::GENERIC;
    if (zi < 0 || zi >= SIZE_Z) return BiomeType::GENERIC;
    return biomeColumn[xi][zi];
}

void Chunk::generateSpruceTree1(const ChunkManager* manager, int xi, int zi, int highestY) {
    int globalXi = chunkX * SIZE_X + xi;
    int globalZi = chunkZ * SIZE_Z + zi;
    int baseY = highestY + 1;

    int height = 7 + (int)(Noise::hashInt(globalXi, globalZi, 20) % 5);            // 7-11
    int coneTopY = height - (int)(Noise::hashInt(globalXi, globalZi, 21) % 2) - 3;
    int maxSpread = height - coneTopY;
    int maxRadius = 1 + (int)(Noise::hashInt(globalXi, globalZi, 22) % (maxSpread + 1));

    for (int dy = 0; dy < height - 1; dy++) {
        setBlockDirect(xi, baseY + dy, zi, BlockType::SPRUCE_LOG, manager);
    }

    int radius = 0;
    for (int ly = height; ly >= coneTopY; ly--) {
        int worldLy = baseY + ly;

        for (int dx = -radius; dx <= radius; dx++) {
            for (int dz = -radius; dz <= radius; dz++) {
                int nlXi = xi + dx;
                int nlZi = zi + dz;

                float worldX = gridToWorldX(nlXi);
                float worldY = gridToWorldY(worldLy);
                float worldZ = gridToWorldZ(nlZi);

                if (nlXi >= 0 && nlXi < SIZE_X && nlZi >= 0 && nlZi < SIZE_Z) {
                    if (worldLy >= 0 && worldLy < SIZE_Y && blocks[nlXi][worldLy][nlZi] == BlockType::AIR) {
                        setBlockDirect(nlXi, worldLy, nlZi, BlockType::SPRUCE_LEAVES, manager);
                    }
                } else if (manager) {
                    Chunk* neighbor = manager->getChunkAt(worldX, worldZ);
                    if (neighbor) {
                        int nXi, nYi, nZi;
                        if (neighbor->worldToGrid(worldX, worldY, worldZ, nXi, nYi, nZi)) {
                            if (neighbor->getBlockType(nXi, nYi, nZi) == BlockType::AIR) {
                                neighbor->setBlockDirect(nXi, nYi, nZi, BlockType::SPRUCE_LEAVES, manager);
                            }
                        }
                    }
                }
            }
        }

        if (radius >= 1 && ly == coneTopY + 1) {
            radius--;
        } else if (radius < maxRadius) {
            radius++;
        }
    }
}

void Chunk::generateSpruceTree2(const ChunkManager* manager, int xi, int zi, int highestY) {
    int globalXi = chunkX * SIZE_X + xi;
    int globalZi = chunkZ * SIZE_Z + zi;
    int baseY = highestY + 1;

    int height = 6 + (int)(Noise::hashInt(globalXi, globalZi, 23) % 4);            // 6-9
    int trimTop = 1 + (int)(Noise::hashInt(globalXi, globalZi, 24) % 2);
    int leafLayers = height - trimTop;
    int maxRadius = 2 + (int)(Noise::hashInt(globalXi, globalZi, 25) % 2);         // 2-3

    int radius = (int)(Noise::hashInt(globalXi, globalZi, 26) % 2);
    int growCounter = 1;
    int growFlag = 0;

    for (int ring = 0; ring <= leafLayers; ring++) {
        int worldLy = baseY + height - ring;

        for (int dx = -radius; dx <= radius; dx++) {
            for (int dz = -radius; dz <= radius; dz++) {
                int nlXi = xi + dx;
                int nlZi = zi + dz;

                float worldX = gridToWorldX(nlXi);
                float worldY = gridToWorldY(worldLy);
                float worldZ = gridToWorldZ(nlZi);

                if (nlXi >= 0 && nlXi < SIZE_X && nlZi >= 0 && nlZi < SIZE_Z) {
                    if (worldLy >= 0 && worldLy < SIZE_Y && blocks[nlXi][worldLy][nlZi] == BlockType::AIR) {
                        setBlockDirect(nlXi, worldLy, nlZi, BlockType::SPRUCE_LEAVES, manager);
                    }
                } else if (manager) {
                    Chunk* neighbor = manager->getChunkAt(worldX, worldZ);
                    if (neighbor) {
                        int nXi, nYi, nZi;
                        if (neighbor->worldToGrid(worldX, worldY, worldZ, nXi, nYi, nZi)) {
                            if (neighbor->getBlockType(nXi, nYi, nZi) == BlockType::AIR) {
                                neighbor->setBlockDirect(nXi, nYi, nZi, BlockType::SPRUCE_LEAVES, manager);
                            }
                        }
                    }
                }
            }
        }

        if (radius >= growCounter) {
            radius = growFlag;
            growFlag = 1;
            growCounter++;
            if (growCounter > maxRadius) growCounter = maxRadius;
        } else {
            radius++;
        }
    }

    int trunkTrim = (int)(Noise::hashInt(globalXi, globalZi, 27) % 3);
    int trunkHeight = height - trunkTrim;
    for (int dy = 0; dy < trunkHeight; dy++) {
        setBlockDirect(xi, baseY + dy, zi, BlockType::SPRUCE_LOG, manager);
    }
}

// ---- Roble grande (WorldGenBigTree real, porteado) ----

struct BigTreeBranch {
    int x, y, z;   // punta de la rama, donde va el racimo de hojas
    int trunkY;    // altura en el tronco de donde sale esa rama
};

struct BigTreeRng {
    unsigned int gx, gz;
    int salt;
    BigTreeRng(int gx_, int gz_, int startSalt) : gx((unsigned int)gx_), gz((unsigned int)gz_), salt(startSalt) {}
    float nextFloat() {
        unsigned int h = Noise::hashInt((int)gx, (int)gz, salt++);
        return (float)(h & 0x7fffffff) / (float)0x7fffffff;
    }
};

static const int BIGTREE_AXIS_A[3] = {2, 0, 0};
static const int BIGTREE_AXIS_B[3] = {1, 2, 1};

BlockType Chunk::bigTreeGetBlock(const ChunkManager* manager, int wx, int wy, int wz) const {
    int lyi = wy + 1;
    if (lyi < 0 || lyi >= SIZE_Y) return BlockType::AIR;

    int lxi = wx - chunkX * SIZE_X + SIZE_X / 2;
    int lzi = wz - chunkZ * SIZE_Z + SIZE_Z / 2;
    if (lxi >= 0 && lxi < SIZE_X && lzi >= 0 && lzi < SIZE_Z) {
        return blocks[lxi][lyi][lzi];
    }
    if (!manager) return BlockType::AIR;

    int ncx = chunkFloorDiv(wx + SIZE_X / 2, SIZE_X);
    int ncz = chunkFloorDiv(wz + SIZE_Z / 2, SIZE_Z);
    Chunk* nc = manager->getChunkByChunkCoord(ncx, ncz);
    if (!nc) return BlockType::AIR;
    return nc->getBlockType(wx - ncx * SIZE_X + SIZE_X / 2, lyi, wz - ncz * SIZE_Z + SIZE_Z / 2);
}

void Chunk::bigTreeSetBlock(const ChunkManager* manager, int wx, int wy, int wz, BlockType type) {
    int lyi = wy + 1;
    if (lyi < 0 || lyi >= SIZE_Y) return;

    int lxi = wx - chunkX * SIZE_X + SIZE_X / 2;
    int lzi = wz - chunkZ * SIZE_Z + SIZE_Z / 2;
    if (lxi >= 0 && lxi < SIZE_X && lzi >= 0 && lzi < SIZE_Z) {
        setBlockDirect(lxi, lyi, lzi, type, manager);
        return;
    }
    if (!manager) return;

    int ncx = chunkFloorDiv(wx + SIZE_X / 2, SIZE_X);
    int ncz = chunkFloorDiv(wz + SIZE_Z / 2, SIZE_Z);
    Chunk* nc = manager->getChunkByChunkCoord(ncx, ncz);
    if (!nc) return;
    nc->setBlockDirect(wx - ncx * SIZE_X + SIZE_X / 2, lyi, wz - ncz * SIZE_Z + SIZE_Z / 2, type, manager);
}

static float bigTreeEnvelope(float totalHeight, int layer) {
    if ((float)layer < totalHeight * 0.3f) return -1.618f;
    float half = totalHeight / 2.0f;
    float diff = totalHeight / 2.0f - (float)layer;
    float r;
    if (diff == 0.0f) r = half;
    else if (fabsf(diff) >= half) r = 0.0f;
    else r = sqrtf(half * half - diff * diff);
    return r * 0.5f;
}

static float bigTreeLeafLayerRadius(int layer, int clusterHeight) {
    if (layer < 0 || layer >= clusterHeight) return -1.0f;
    if (layer != 0 && layer != clusterHeight - 1) return 3.0f;
    return 2.0f;
}

static int bigTreeClearance(Chunk* self, const ChunkManager* manager, const int p1[3], const int p2[3]) {
    int d[3];
    int major = 0;
    for (int i = 0; i < 3; i++) {
        d[i] = p2[i] - p1[i];
        if (abs(d[i]) > abs(d[major])) major = i;
    }
    if (d[major] == 0) return -1;

    int a1 = BIGTREE_AXIS_A[major];
    int a2 = BIGTREE_AXIS_B[major];
    int dir = (d[major] > 0) ? 1 : -1;

    float slopeA1 = (float)d[a1] / (float)d[major];
    float slopeA2 = (float)d[a2] / (float)d[major];

    int endExclusive = d[major] + dir;
    int i = 0;
    int pos[3];

    while (i != endExclusive) {
        pos[major] = p1[major] + i;
        pos[a1] = (int)floorf((float)p1[a1] + (float)i * slopeA1);
        pos[a2] = (int)floorf((float)p1[a2] + (float)i * slopeA2);

        BlockType t = self->bigTreeGetBlock(manager, pos[0], pos[1], pos[2]);
        if (t != BlockType::AIR && t != BlockType::OAK_LEAVES) break;

        i += dir;
    }

    return (i == endExclusive) ? -1 : abs(i);
}

static void bigTreePlaceSphereLayer(Chunk* self, const ChunkManager* manager, int cx, int cy, int cz, float radius, int axis, BlockType blockType) {
    if (radius < 0.0f) return;
    int r = (int)(radius + 0.618f);
    int r4 = (int)(radius * radius * 4.0f + 0.5f); // (2·radio)², una sola vez
    int a1 = BIGTREE_AXIS_A[axis];
    int a2 = BIGTREE_AXIS_B[axis];

    int center[3] = {cx, cy, cz};
    int pos[3];

    for (int da = -r; da <= r; da++) {
        for (int db = -r; db <= r; db++) {
            int ea = 2 * (da < 0 ? -da : da) + 1;
            int eb = 2 * (db < 0 ? -db : db) + 1;
            if (ea * ea + eb * eb > r4) continue;

            pos[a1] = center[a1] + da;
            pos[a2] = center[a2] + db;
            pos[axis] = center[axis];

            BlockType existing = self->bigTreeGetBlock(manager, pos[0], pos[1], pos[2]);
            if (existing != BlockType::AIR && existing != BlockType::OAK_LEAVES) continue;

            self->bigTreeSetBlock(manager, pos[0], pos[1], pos[2], blockType);
        }
    }
}

static void bigTreePlaceLeafCluster(Chunk* self, const ChunkManager* manager, int x, int yBase, int z, int clusterHeight) {
    for (int dy = 0; dy < clusterHeight; dy++) {
        float radius = bigTreeLeafLayerRadius(dy, clusterHeight);
        bigTreePlaceSphereLayer(self, manager, x, yBase + dy, z, radius, 1, BlockType::OAK_LEAVES);
    }
}

static void bigTreeDrawLine(Chunk* self, const ChunkManager* manager, const int p1[3], const int p2[3], BlockType blockType) {
    int d[3];
    int major = 0;
    for (int i = 0; i < 3; i++) {
        d[i] = p2[i] - p1[i];
        if (abs(d[i]) > abs(d[major])) major = i;
    }
    if (d[major] == 0) return;

    int a1 = BIGTREE_AXIS_A[major];
    int a2 = BIGTREE_AXIS_B[major];
    int dir = (d[major] > 0) ? 1 : -1;

    float slopeA1 = (float)d[a1] / (float)d[major];
    float slopeA2 = (float)d[a2] / (float)d[major];

    int endExclusive = d[major] + dir;
    int pos[3];

    for (int i = 0; i != endExclusive; i += dir) {
        pos[major] = (int)floorf((float)(p1[major] + i) + 0.5f);
        pos[a1] = (int)floorf((float)p1[a1] + (float)i * slopeA1 + 0.5f);
        pos[a2] = (int)floorf((float)p1[a2] + (float)i * slopeA2 + 0.5f);
        self->bigTreeSetBlock(manager, pos[0], pos[1], pos[2], blockType);
    }
}

static void bigTreeComputeBranches(Chunk* self, const ChunkManager* manager, BigTreeRng& rng,
                                    int baseX, int baseY, int baseZ, float totalHeight,
                                    BigTreeBranch outBranches[], int& outCount, int maxBranches) {
    float branchTopHeight = totalHeight * 0.618f;
    if (branchTopHeight >= totalHeight) branchTopHeight = totalHeight - 1.0f;

    int branchesPerLayer = (int)(1.382f + powf(totalHeight / 13.0f, 2.0f));
    if (branchesPerLayer < 1) branchesPerLayer = 1;

    const int LEAF_CLUSTER_HEIGHT = 4;

    int y = baseY + (int)totalHeight - LEAF_CLUSTER_HEIGHT;
    int topLeafY = baseY + (int)branchTopHeight;

    outCount = 0;
    if (outCount < maxBranches) {
        outBranches[outCount].x = baseX;
        outBranches[outCount].y = y;
        outBranches[outCount].z = baseZ;
        outBranches[outCount].trunkY = topLeafY;
        outCount++;
    }
    y--;

    int layer = y - baseY;

    while (layer >= 0) {
        float envelopeRadius = bigTreeEnvelope(totalHeight, layer);
        if (envelopeRadius < 0.0f) {
            y--;
            layer--;
            continue;
        }

        for (int b = 0; b < branchesPerLayer; b++) {
            float dist = envelopeRadius * (rng.nextFloat() + 0.328f);
            float angle = rng.nextFloat() * 2.0f * 3.14159f;

            int tipX = (int)floorf(dist * sinf(angle) + (float)baseX + 0.5f);
            int tipZ = (int)floorf(dist * cosf(angle) + (float)baseZ + 0.5f);

            int tipLow[3]  = {tipX, y, tipZ};
            int tipHigh[3] = {tipX, y + LEAF_CLUSTER_HEIGHT, tipZ};

            if (bigTreeClearance(self, manager, tipLow, tipHigh) == -1) {
                int trunkPoint[3] = {baseX, baseY, baseZ};
                float horizDist = sqrtf(powf(fabsf((float)(baseX - tipX)), 2.0f) + powf(fabsf((float)(baseZ - tipZ)), 2.0f));
                float slopeDrop = horizDist * 0.381f;
                if ((float)y - slopeDrop > (float)topLeafY) {
                    trunkPoint[1] = topLeafY;
                } else {
                    trunkPoint[1] = (int)((float)y - slopeDrop);
                }

                if (bigTreeClearance(self, manager, trunkPoint, tipLow) == -1) {
                    if (outCount < maxBranches) {
                        outBranches[outCount].x = tipX;
                        outBranches[outCount].y = y;
                        outBranches[outCount].z = tipZ;
                        outBranches[outCount].trunkY = trunkPoint[1];
                        outCount++;
                    }
                }
            }
        }

        y--;
        layer--;
    }
}

static int bigTreeCheckClearance(Chunk* self, const ChunkManager* manager, int baseX, int baseY, int baseZ, int requestedHeight) {
    BlockType below = self->bigTreeGetBlock(manager, baseX, baseY - 1, baseZ);
    if (below != BlockType::GRASS && below != BlockType::DIRT) return -1;

    int p1[3] = {baseX, baseY, baseZ};
    int p2[3] = {baseX, baseY + requestedHeight - 1, baseZ};
    int hit = bigTreeClearance(self, manager, p1, p2);
    if (hit == -1) return requestedHeight;
    if (hit < 6) return -1;
    return hit;
}

bool Chunk::generateBigOakTree(const ChunkManager* manager, int xi, int zi, int highestY) {
    int globalXi = chunkX * SIZE_X + xi;
    int globalZi = chunkZ * SIZE_Z + zi;

    int baseX = (int)floorf(gridToWorldX(xi));
    int baseZ = (int)floorf(gridToWorldZ(zi));
    int baseY = (int)gridToWorldY(highestY + 1);

    BigTreeRng rng(globalXi, globalZi, 100);

    int requestedHeight = 5 + (int)(Noise::hashInt(globalXi, globalZi, 28) % 12);
    int height = bigTreeCheckClearance(this, manager, baseX, baseY, baseZ, requestedHeight);
    if (height < 0) return false;

    BigTreeBranch branches[48];
    int branchCount = 0;
    bigTreeComputeBranches(this, manager, rng, baseX, baseY, baseZ, (float)height, branches, branchCount, 48);

    for (int i = 0; i < branchCount; i++) {
        bigTreePlaceLeafCluster(this, manager, branches[i].x, branches[i].y, branches[i].z, 4);
    }

    // 1.1.2: WorldGenBigTree.func_529_c: the trunk goes up to basePos + (int)(heightLimit * 0.618) (at most heightLimit - 1), the
    // height the branches also start from. It went up to the full height, one block above the top leaf cluster (a log on top of the leaves).
    int trunkHeight = (int)((float)height * 0.618f);
    if (trunkHeight >= height) trunkHeight = height - 1;
    int trunkBase[3] = {baseX, baseY, baseZ};
    int trunkTop[3]  = {baseX, baseY + trunkHeight, baseZ};
    bigTreeDrawLine(this, manager, trunkBase, trunkTop, BlockType::OAK_LOG);

    for (int i = 0; i < branchCount; i++) {
        int relY = branches[i].trunkY - baseY;
        if ((float)relY < (float)height * 0.2f) continue;

        int from[3] = {baseX, branches[i].trunkY, baseZ};
        int to[3]   = {branches[i].x, branches[i].y, branches[i].z};
        bigTreeDrawLine(this, manager, from, to, BlockType::OAK_LOG);
    }

    return true;
}

void Chunk::generateTrees(const ChunkManager* manager, int startXi, int startZi, int& outXi, int& outZi, bool& done) {
    const int BATCH_SIZE = 6;

    int processed = 0;
    int xi = startXi;
    int zi = startZi;

    while (xi < SIZE_X) {
        while (zi < SIZE_Z) {
            if (treesPlacedCount >= MAX_TREES_PER_CHUNK) {
                outXi = SIZE_X;
                outZi = 0;
                done = true;
                return;
            }

            int globalXi = chunkX * SIZE_X + xi;
            int globalZi = chunkZ * SIZE_Z + zi;

            // ChunkProviderGenerate.populate: la cantidad de árboles depende del bioma (bosque, selva y taiga muchos; bosque estacional
            // la mitad; desierto, tundra y llanura ninguno; el resto casi ninguno)
            const BiomeType colBiome = biomeColumn[xi][zi];
            const int treeDenom = BiomeConfig::treeAttemptDenominator(colBiome);
            bool forest = (treeDenom > 0 && treeDenom <= 64); // biomas con bosque: los árboles guardan distancia entre sí
            bool taiga = (colBiome == BiomeType::TAIGA);

            bool attempt = treeDenom > 0 && (Noise::hashInt(globalXi, globalZi, 10) % (unsigned int)treeDenom) == 0;

            if (attempt) {
                bool skip = false;

                if (forest) {
                    unsigned int spacingRoll = Noise::hashInt(globalXi, globalZi, 11) % 3;
                    int minSpacing = 3 + (int)spacingRoll; // la copa tiene radio 2: de 3 a 5 evita que se pisen

                    for (int p = 0; p < treesPlacedCount; p++) {
                        int ddx = treesPlaced[p].xi - xi;
                        int ddz = treesPlaced[p].zi - zi;
                        if (ddx * ddx + ddz * ddz < minSpacing * minSpacing) {
                            skip = true;
                            break;
                        }
                    }
                }

                if (!skip) {
                    int highestY = getHighestSolidY(xi, zi);
                    if (highestY >= 0 && blocks[xi][highestY][zi] == BlockType::GRASS) {
                        int trunkHeight = 4 + (int)(Noise::hashInt(globalXi, globalZi, 12) % 3);

                        bool clearAbove = true;
                        for (int dy = 1; dy <= trunkHeight + 2; dy++) {
                            if (highestY + dy >= SIZE_Y) { clearAbove = false; break; }
                            BlockType aboveType = blocks[xi][highestY + dy][zi];
                            if (aboveType != BlockType::AIR && aboveType != BlockType::SNOW_LAYER) { clearAbove = false; break; }
                        }

                        if (clearAbove) {
                            if (taiga) {
                                bool useTaiga1 = (Noise::hashInt(globalXi, globalZi, 19) % 3) == 0;
                                if (useTaiga1) {
                                    generateSpruceTree1(manager, xi, zi, highestY);
                                } else {
                                    generateSpruceTree2(manager, xi, zi, highestY);
                                }

                                snowifyTreeTop(manager, xi, zi, 5, highestY + 1, 12);

                                if (treesPlacedCount < 16) {
                                    treesPlaced[treesPlacedCount].xi = xi;
                                    treesPlaced[treesPlacedCount].zi = zi;
                                    treesPlacedCount++;
                                }
                            } else {
                                // BiomeGen*.getRandomWorldGenForTrees: selva 1 de cada 3 grande, bosque algo menos, el resto 1 de cada 10
                                unsigned int bigDenom = (colBiome == BiomeType::RAINFOREST) ? 3u : ((colBiome == BiomeType::FOREST) ? 4u : 10u);
                                bool useBigTree = (Noise::hashInt(globalXi, globalZi, 28) % bigDenom) == 0;
                                if (useBigTree && generateBigOakTree(manager, xi, zi, highestY)) {
                                    snowifyTreeTop(manager, xi, zi, 6, highestY + 1, 20);

                                    if (treesPlacedCount < 16) {
                                        treesPlaced[treesPlacedCount].xi = xi;
                                        treesPlaced[treesPlacedCount].zi = zi;
                                        treesPlacedCount++;
                                    }
                                } else {
                                bool isBirch = (colBiome == BiomeType::FOREST) && (Noise::hashInt(globalXi, globalZi, 13) % 5) == 0; // solo el bosque tiene abedules (1 de cada 5)
                                BlockType logType = isBirch ? BlockType::BIRCH_LOG : BlockType::OAK_LOG;
                                BlockType leafType = isBirch ? BlockType::BIRCH_LEAVES : BlockType::OAK_LEAVES;

                                for (int dy = 1; dy <= trunkHeight; dy++) {
                                    setBlockDirect(xi, highestY + dy, zi, logType, manager);
                                }

                                int topLogY = highestY + trunkHeight;

                                for (int layerOffset = -2; layerOffset <= 1; layerOffset++) {
                                    int ly = topLogY + layerOffset;
                                    bool isTopmost = (layerOffset == 1);
                                    int radius = (layerOffset <= -1) ? 2 : 1;

                                    for (int dx = -radius; dx <= radius; dx++) {
                                        for (int dz = -radius; dz <= radius; dz++) {
                                            bool isCorner = (abs(dx) == radius && abs(dz) == radius);
                                            if (isCorner) {
                                                int nlXi2 = xi + dx;
                                                int nlZi2 = zi + dz;
                                                int cornerGlobalXi = chunkX * SIZE_X + nlXi2;
                                                int cornerGlobalZi = chunkZ * SIZE_Z + nlZi2;
                                                unsigned int cornerRoll = Noise::hashInt(cornerGlobalXi, cornerGlobalZi, 14 + ly) % 2;
                                                if (isTopmost || cornerRoll == 0) continue;
                                            }

                                            int nlXi = xi + dx;
                                            int nlZi = zi + dz;

                                            float worldX = gridToWorldX(nlXi);
                                            float worldY = gridToWorldY(ly);
                                            float worldZ = gridToWorldZ(nlZi);

                                            if (nlXi >= 0 && nlXi < SIZE_X && nlZi >= 0 && nlZi < SIZE_Z) {
                                                if (ly >= 0 && ly < SIZE_Y && blocks[nlXi][ly][nlZi] == BlockType::AIR) {
                                                    setBlockDirect(nlXi, ly, nlZi, leafType, manager);
                                                }
                                            } else if (manager) {
                                                Chunk* neighbor = manager->getChunkAt(worldX, worldZ);
                                                if (neighbor) {
                                                    int nXi, nYi, nZi;
                                                    if (neighbor->worldToGrid(worldX, worldY, worldZ, nXi, nYi, nZi)) {
                                                        if (neighbor->getBlockType(nXi, nYi, nZi) == BlockType::AIR) {
                                                            neighbor->setBlockDirect(nXi, nYi, nZi, leafType, manager);
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }

                                snowifyTreeTop(manager, xi, zi, 3, highestY + 1, trunkHeight + 3);

                                if (treesPlacedCount < 16) {
                                    treesPlaced[treesPlacedCount].xi = xi;
                                    treesPlaced[treesPlacedCount].zi = zi;
                                    treesPlacedCount++;
                                }
                            }
                        }
                    }
		    }
                }
            }

            zi++;
            processed++;
            s_heavyDidOne = true;
            if (processed >= BATCH_SIZE || !heavyBudgetLeft()) {
                outXi = xi;
                outZi = zi;
                done = false;
                return;
            }
        }
        zi = 0;
        xi++;
    }

    outXi = SIZE_X;
    outZi = 0;
    done = true;
}

// ---------------------------------------------------------------------
// Vetas de mena: port de WorldGenMinable (Beta 1.7.3)
// ---------------------------------------------------------------------
static const float ORE_SIN32[33] = {
0.000000f,0.098017f,0.195090f,0.290285f,0.382683f,0.471397f,0.555570f,0.634393f,0.707107f,0.773010f,0.831470f,0.881921f,0.923880f,0.956940f,0.980785f,0.995185f,1.000000f,0.995185f,0.980785f,0.956940f,0.923880f,0.881921f,0.831470f,0.773010f,0.707107f,0.634393f,0.555570f,0.471397f,0.382683f,0.290285f,0.195090f,0.098017f,0.000000f
};
static const float ORE_COS32[32] = {
1.000000f,0.995185f,0.980785f,0.956940f,0.923880f,0.881921f,0.831470f,0.773010f,0.707107f,0.634393f,0.555570f,0.471397f,0.382683f,0.290285f,0.195090f,0.098017f,0.000000f,-0.098017f,-0.195090f,-0.290285f,-0.382683f,-0.471397f,-0.555570f,-0.634393f,-0.707107f,-0.773010f,-0.831470f,-0.881921f,-0.923880f,-0.956940f,-0.980785f,-0.995185f
};

struct OreRng {
    unsigned int s;
    unsigned int next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
};

static inline int oreFloorInt(float v) {
    int i = (int)v;
    return (v < (float)i) ? i - 1 : i;
}

// WorldGenMinable for generators 0 and 1: a line of n+1 spheres between two points, radius (sin(i*pi/n)+1)*r0+1 with r0 = rand * n/16.
// Only the cells inside the destination chunk (origin ox, oz) are placed, so each chunk also evaluates the veins that start in its
// neighbours and all of them come out whole, without seams. n = 4, 8, 16 or 32 (or 6 / 7); yBase is added to the start height (clay starts
// near the bottom of the water); yExtra > 0 adds a second die rand(yExtra) (lapis). Returns 0 when the vein was rejected at once.
// 1.2: oreVeinBlob for terrain generators 0 and 1 (Retro), placing exactly the same cells as the 1.0.x float version, but almost without
// float work. Everything is first decided in 32-bit integers: the sphere centres come from the vein's integer origin (Q16, relative to the
// destination chunk), the half radius from the same random number (Q16), and a cell compares its squared distance (Q12 -> Q24) with hr^2.
// The float code of 1.0.x rounds its coordinates (one float ulp of the world coordinate, ~1/4096 block near the origin, more far away),
// so a cell is decided by integers only when it is farther than a tolerance from the sphere's surface; the tolerance covers that rounding
// (it grows with the distance from the origin), and the rare cells inside it run the 1.0.x float expressions (computed lazily, once per
// sphere). Veins whose integer origin is clearly too far from the chunk are dropped before any float operation.
template <typename PlaceFn>
static int oreVeinBlobQ(unsigned int seed, int n, const float* sinTab, const int* sinQ16, int yRange, int yExtra, int yBase,
                        int srcX, int srcZ, int srcW, int ox, int oz, int clipW, int sizeY, int clipD, int topY, PlaceFn place) {
    OreRng rng;
    rng.s = seed | 1u;
    for (int w = 0; w < 4; w++) rng.next();
    auto modRange = [](u32 v, int m) -> int {   // the same values as v % m (no library divide for the ranges in use)
        switch (m) {
            case 77: return (int)umodc<77>(v);
            case 39: return (int)umodc<39>(v);
            case 19: return (int)umodc<19>(v);
            case 17: return (int)umodc<17>(v);
            case 16: return (int)(v & 15u);
            default: return (int)(v % (unsigned)m);
        }
    };
    const int angleIdx = (int)(rng.next() & 31u);
    const int cxi = srcX * srcW + (int)(rng.next() & (unsigned)(srcW - 1));   // srcW = 8 (a power of two: the same as %)
    const int czi = srcZ * srcW + (int)(rng.next() & (unsigned)(srcW - 1));
    int baseY = yBase + modRange(rng.next(), yRange);
    if (yExtra > 0) baseY += modRange(rng.next(), yExtra);
    const int y1i = baseY + (int)umodc<3>(rng.next()) + 2;
    const int y2i = baseY + (int)umodc<3>(rng.next()) + 2;

    // integer rejection, before any float: the float test below can only reject these too
    const int R = (n + (n + 8) / 2 + 7) / 8 + 1;   // ceil(n/8 + (n/8 + 1)/2) + 1
    if (cxi + R < ox || cxi - R >= ox + clipW || czi + R < oz || czi - R >= oz + clipD) return 0;
    {
        const int ymin = y1i < y2i ? y1i : y2i;
        if (ymin - (n + 8 + 15) / 16 > topY) return 0;   // floor(ymin - (n/8 + 1)/2) > topY, exact
    }

    // the 1.0.x vein values (exact rejection test, and the float fallback)
    const float sn = ORE_SIN32[angleIdx], cs = ORE_COS32[angleIdx];
    const float half = (float)n * 0.125f;
    const float cx = (float)cxi, cz = (float)czi;
    const float x1 = cx + sn * half, x2 = cx - sn * half;
    const float z1 = cz + cs * half, z2 = cz - cs * half;
    const float y1 = (float)y1i, y2 = (float)y2i;
    {
        const float rMaxHalf = ((float)n * 0.125f + 1.0f) * 0.5f;
        const float xmin = x1 < x2 ? x1 : x2, xmax = x1 < x2 ? x2 : x1;
        const float zmin = z1 < z2 ? z1 : z2, zmax = z1 < z2 ? z2 : z1;
        const float ymin = y1 < y2 ? y1 : y2;
        if (oreFloorInt(xmax + rMaxHalf) < ox || oreFloorInt(xmin - rMaxHalf) >= ox + clipW) return 0;
        if (oreFloorInt(zmax + rMaxHalf) < oz || oreFloorInt(zmin - rMaxHalf) >= oz + clipD) return 0;
        if (oreFloorInt(ymin - rMaxHalf) > topY) return 0;
    }

    // Q16 end points relative to the chunk (sn * half is the only float product)
    const int sxQ = (int)(sn * half * 65536.0f), szQ = (int)(cs * half * 65536.0f);
    const int X1 = (cxi - ox) * 65536 + sxQ, X2 = (cxi - ox) * 65536 - sxQ;
    const int Z1 = (czi - oz) * 65536 + szQ, Z2 = (czi - oz) * 65536 - szQ;
    const int Y1 = y1i * 65536, Y2 = y2i * 65536;
    auto lerpQ = [n](int a, int b, int i) -> int {   // a + (b - a) * i / n, |b - a| <= 8 blocks
        const int v = (b - a) * i;
        switch (n) {
            case 6: return a + sdivc<6>(v);
            case 7: return a + sdivc<7>(v);
            case 8: return a + (v >> 3);
            case 16: return a + (v >> 4);
            case 32: return a + (v >> 5);
            default: return a + v / n;
        }
    };
    // coordinate error in Q12: the float rounding of the 1.0.x centre (one ulp of the largest world coordinate), the Q12 rounding of a
    // distance, the integer interpolation, plus margin
    int m = (cxi < 0 ? -cxi : cxi);
    { const int mz = czi < 0 ? -czi : czi; if (mz > m) m = mz; }
    m += 8;
    int bits = 0;
    while ((m >> bits) != 0) bits++;   // m < 2^bits: float ulp = 2^(bits - 24) blocks
    const int ulpQ16 = bits > 8 ? 1 << (bits - 8) : 1;
    const int ecQ12 = ((ulpQ16 * 2 + 15) >> 4) + 2;

    for (int i = 0; i <= n; i++) {
        const u32 u = rng.next() & 0xFFFFu;   // every sphere draws its random number, as in 1.0.x
        const int ccx = lerpQ(X1, X2, i), ccy = lerpQ(Y1, Y2, i), ccz = lerpQ(Z1, Z2, i);   // Q16
        // hr = ((sin + 1) * u * n / 2^20 + 1) / 2, Q16
        const int hrQ = (int)((((long long)(sinQ16[i] + 65536) * (long long)(u * (u32)n)) >> 20) + 65536) >> 1;
        int minX = ((ccx - hrQ) >> 16) - 1, maxX = ((ccx + hrQ) >> 16) + 1;
        int minZ = ((ccz - hrQ) >> 16) - 1, maxZ = ((ccz + hrQ) >> 16) + 1;
        int minY = ((ccy - hrQ) >> 16) - 1, maxY = ((ccy + hrQ) >> 16) + 1;
        if (minX < 0) minX = 0;
        if (maxX > clipW - 1) maxX = clipW - 1;
        if (minZ < 0) minZ = 0;
        if (maxZ > clipD - 1) maxZ = clipD - 1;
        if (minY < 0) minY = 0;
        if (maxY > sizeY - 1) maxY = sizeY - 1;
        if (minX > maxX || minY > maxY || minZ > maxZ) continue;
        const int ny = maxY - minY + 1, nz = maxZ - minZ + 1;   // <= 8
        const int hr12 = hrQ >> 4;
        const int hr2 = hr12 * hr12;                                       // Q24
        const int tol = hr12 * (6 * ecQ12 + 3 * 2) + 4 * ecQ12 * ecQ12 + 64;   // + the error of hr (2 in Q12)
        const int lo = hr2 - tol, hi = hr2 + tol;
        int dy2[8], dz2[8];
        for (int y = 0; y < ny; y++) { const int d = (((minY + y) << 16) + 32768 - ccy) >> 4; dy2[y] = d * d; }
        for (int z = 0; z < nz; z++) { const int d = (((minZ + z) << 16) + 32768 - ccz) >> 4; dz2[z] = d * d; }
        bool haveF = false;
        float fcx = 0.0f, fcy = 0.0f, fcz = 0.0f, inv = 0.0f;
        for (int x = minX; x <= maxX; x++) {
            const int dx = ((x << 16) + 32768 - ccx) >> 4, dx2 = dx * dx;
            if (dx2 > hi) continue;
            for (int y = 0; y < ny; y++) {
                const int dxy2 = dx2 + dy2[y];
                if (dxy2 > hi) continue;
                for (int z = 0; z < nz; z++) {
                    const int s = dxy2 + dz2[z];
                    bool inside;
                    if (s < lo) inside = true;
                    else if (s > hi) inside = false;
                    else {   // near the surface: the 1.0.x float test
                        if (!haveF) {
                            haveF = true;
                            const float t = (float)i / (float)n;
                            fcx = x1 + (x2 - x1) * t;
                            fcy = y1 + (y2 - y1) * t;
                            fcz = z1 + (z2 - z1) * t;
                            const float r0 = (float)u * (1.0f / 65536.0f) * (float)n * 0.0625f;
                            const float r = (sinTab[i] + 1.0f) * r0 + 1.0f;
                            inv = 1.0f / (r * 0.5f);
                        }
                        const float fdx = ((float)(ox + x) + 0.5f - fcx) * inv;
                        const float fdy = ((float)(minY + y) + 0.5f - fcy) * inv;
                        const float fdz = ((float)(oz + minZ + z) + 0.5f - fcz) * inv;
                        inside = fdx * fdx + fdy * fdy + fdz * fdz < 1.0f;
                    }
                    if (inside) place(x, minY + y, minZ + z);
                }
            }
        }
    }
    return 1;
}

// 1.1, terrain generator 2: the same veins (WorldGenMinable shape: a line of n+1 spheres of radius (sin(i*pi/n)+1)*r0+1) in integer
// arithmetic only. Positions are Q8 (1/256 block), radii Q8, the cell test compares squared distances in Q16 against hr^2, so a sphere
// costs a few integer operations instead of ~25 software float operations and a division. Not bit-identical to oreVeinBlob: used only by
// worlds created with generator 2 or later.
static const s16 ORE_SINQ12[32] = { 0,401,799,1189,1567,1931,2276,2598,2896,3166,3406,3612,3784,3920,4017,4076,4096,4076,4017,3920,3784,3612,3406,3166,2896,2598,2276,1931,1567,1189,799,401 };   // sin(i*pi/32) * 4096
static const s16 ORE_COSQ12[32] = { 4096,4076,4017,3920,3784,3612,3406,3166,2896,2598,2276,1931,1567,1189,799,401,0,-401,-799,-1189,-1567,-1931,-2276,-2598,-2896,-3166,-3406,-3612,-3784,-3920,-4017,-4076 };   // cos(i*pi/32) * 4096
static const u16 ORE_SINQ8_6[7] = { 0,128,222,256,222,128,0 };
static const u16 ORE_SINQ8_7[8] = { 0,111,200,250,250,200,111,0 };
static const u16 ORE_SINQ8_8[9] = { 0,98,181,237,256,237,181,98,0 };
static const u16 ORE_SINQ8_16[17] = { 0,50,98,142,181,213,237,251,256,251,237,213,181,142,98,50,0 };
static const u16 ORE_SINQ8_32[33] = { 0,25,50,74,98,121,142,162,181,198,213,226,237,245,251,255,256,255,251,245,237,226,213,198,181,162,142,121,98,74,50,25,0 };   // sin(i*pi/n) * 256

// Places the cells of one vein that fall inside the destination chunk (origin ox, oz); returns false if the vein was rejected at once.
// place(xi, yi, zi) gets chunk-local coordinates.
template <typename PlaceFn>
static bool oreVeinBlobFixed(unsigned int seed, int n, const u16* sinQ8, int yRange, int yExtra, int yBase, int srcX, int srcZ, int srcW,
                             int ox, int oz, int clipW, int sizeY, int clipD, int topY, PlaceFn place) {
    OreRng rng;
    rng.s = seed | 1u;
    for (int w = 0; w < 4; w++) rng.next();
    const int angleIdx = (int)(rng.next() & 31u);
    const int halfQ8 = n * 32;                                   // n / 8 blocks
    const int sn = ORE_SINQ12[angleIdx], cs = ORE_COSQ12[angleIdx];
    // (FastDiv.h: Thumb-1 has no divide or long multiply, a % by a variable is a ~90-instruction library call)
    const int cxQ = (srcX * srcW + (int)(rng.next() & (unsigned)(srcW - 1))) * 256;   // srcW is the chunk width (8, a power of two)
    const int czQ = (srcZ * srcW + (int)(rng.next() & (unsigned)(srcW - 1))) * 256;
    auto modRange = [](u32 v, int m) -> int {
        switch (m) {
            case 77: return (int)umodc<77>(v);
            case 39: return (int)umodc<39>(v);
            case 19: return (int)umodc<19>(v);
            case 17: return (int)umodc<17>(v);
            case 16: return (int)(v & 15u);
            default: return (int)(v % (unsigned)m);
        }
    };
    int baseY = yBase + modRange(rng.next(), yRange);
    if (yExtra > 0) baseY += modRange(rng.next(), yExtra);
    const int dxs = (sn * halfQ8) >> 12, dzs = (cs * halfQ8) >> 12;
    const int x1 = cxQ + dxs, x2 = cxQ - dxs, z1 = czQ + dzs, z2 = czQ - dzs;
    const int y1 = (baseY + (int)umodc<3>(rng.next()) + 2) * 256, y2 = (baseY + (int)umodc<3>(rng.next()) + 2) * 256;
    // largest half radius: ((n/8) + 1) / 2 blocks, plus one block of margin
    const int rMax = (halfQ8 + 256) / 2 + 256;
    const int xmin = x1 < x2 ? x1 : x2, xmax = x1 < x2 ? x2 : x1, zmin = z1 < z2 ? z1 : z2, zmax = z1 < z2 ? z2 : z1;
    const int loX = ox * 256, hiX = (ox + clipW) * 256, loZ = oz * 256, hiZ = (oz + clipD) * 256;
    if (xmax + rMax < loX || xmin - rMax >= hiX || zmax + rMax < loZ || zmin - rMax >= hiZ) return false;
    if (((y1 < y2 ? y1 : y2) - rMax) >> 8 > topY) return false;  // the whole vein is above the terrain
    // centres in Q16 so the steps of the odd sizes (6, 7) keep their precision
    auto divN = [n](int v) -> int {
        switch (n) {
            case 6: return sdivc<6>(v);
            case 7: return sdivc<7>(v);
            case 8: return v / 8;
            case 16: return v / 16;
            case 32: return v / 32;
            default: return v / n;
        }
    };
    const int stepX = divN((x2 - x1) << 8), stepY = divN((y2 - y1) << 8), stepZ = divN((z2 - z1) << 8);
    int ax = x1 << 8, ay = y1 << 8, az = z1 << 8;
    for (int i = 0; i <= n; i++, ax += stepX, ay += stepY, az += stepZ) {
        const int r0 = (int)((rng.next() & 0xFFFFu) * (unsigned)n) >> 12;   // rand * n/16, Q8
        const int cx = ax >> 8, cy = ay >> 8, cz = az >> 8;                    // Q8
        if (cx + rMax < loX || cx - rMax >= hiX || cz + rMax < loZ || cz - rMax >= hiZ) continue;
        const int hr = ((((int)sinQ8[i] + 256) * r0 >> 8) + 256) >> 1;         // half radius, Q8
        const int hr2 = hr * hr;                                               // Q16
        int minX = (cx - hr) >> 8, maxX = (cx + hr) >> 8;
        int minY = (cy - hr) >> 8, maxY = (cy + hr) >> 8;
        int minZ = (cz - hr) >> 8, maxZ = (cz + hr) >> 8;
        if (minX < ox) minX = ox;
        if (maxX > ox + clipW - 1) maxX = ox + clipW - 1;
        if (minZ < oz) minZ = oz;
        if (maxZ > oz + clipD - 1) maxZ = oz + clipD - 1;
        if (minY < 0) minY = 0;
        if (maxY > sizeY - 1) maxY = sizeY - 1;
        if (minX > maxX || minY > maxY || minZ > maxZ) continue;
        const int ny = maxY - minY + 1, nz = maxZ - minZ + 1;
        if (ny > 16 || nz > 16) continue;
        int dz2[16];
        for (int z = 0; z < nz; z++) { const int d = (minZ + z) * 256 + 128 - cz; dz2[z] = d * d; }
        for (int x = minX; x <= maxX; x++) {
            const int dx = x * 256 + 128 - cx, dx2 = dx * dx;
            if (dx2 >= hr2) continue;
            for (int y = 0; y < ny; y++) {
                const int dy = (minY + y) * 256 + 128 - cy, dxy2 = dx2 + dy * dy;
                if (dxy2 >= hr2) continue;
                for (int z = 0; z < nz; z++)
                    if (dxy2 + dz2[z] < hr2) place(x - ox, minY + y, minZ + z - oz);
            }
        }
    }
    return true;
}

void Chunk::generateOres(const ChunkManager* manager, int startAttempt, int& outAttempt, bool& done) {
    // Menas como en Beta 1.7.3 (ChunkProviderGenerate.populate + WorldGenMinable). Intentos por chunk de 16x16 en el original; aqui los chunks
    // son de 8x8, o sea 1/4 de eso por origen (lo que es menos de 1 se resuelve con "odds": 1 de cada N origenes intenta una veta):
    //   carbon 20 (tam. 16, altura 0-127), hierro 20 (tam. 8, 0-63), oro 2 (tam. 8, 0-31), redstone 8 (tam. 7, 0-15),
    //   diamante 1 (tam. 7, 0-15), lapislazuli 1 (tam. 6, rand(16)+rand(16)).
    // Alturas: carbon, hierro y oro escaladas al nivel del mar de este terreno (38 en vez de 63); redstone, diamante y lapislazuli quedan
    // junto a la bedrock, sin escalar, como el diamante.
    static float sinTab16[17], sinTab8[9], sinTab32[33];             // sin(i * pi / n), a partir de la tabla de 32 pasos
    static const float sinTab7[8] = { 0.000000f, 0.433884f, 0.781831f, 0.974928f, 0.974928f, 0.781831f, 0.433884f, 0.000000f };
    static const float sinTab6[7] = { 0.000000f, 0.500000f, 0.866025f, 1.000000f, 0.866025f, 0.500000f, 0.000000f };
    static int sinQ16_16[17], sinQ16_8[9], sinQ16_32[33], sinQ16_7[8], sinQ16_6[7];   // 1.2: the same values in Q16 (oreVeinBlobQ)
    static bool sinInit = false;
    if (!sinInit) {
        for (int i = 0; i <= 16; i++) sinTab16[i] = ORE_SIN32[i * 2];
        for (int i = 0; i <= 8; i++)  sinTab8[i] = ORE_SIN32[i * 4];
        for (int i = 0; i <= 32; i++) sinTab32[i] = ORE_SIN32[i];
        for (int i = 0; i <= 16; i++) sinQ16_16[i] = (int)(sinTab16[i] * 65536.0f);
        for (int i = 0; i <= 8; i++)  sinQ16_8[i] = (int)(sinTab8[i] * 65536.0f);
        for (int i = 0; i <= 32; i++) sinQ16_32[i] = (int)(sinTab32[i] * 65536.0f);
        for (int i = 0; i <= 7; i++)  sinQ16_7[i] = (int)(sinTab7[i] * 65536.0f);
        for (int i = 0; i <= 6; i++)  sinQ16_6[i] = (int)(sinTab6[i] * 65536.0f);
        sinInit = true;
    }

    enum OreKind { KIND_NORMAL, KIND_CLAY };   // la arcilla solo reemplaza arena bajo el agua
    struct OreDef { BlockType type; int size; int yRange; int yExtra; int count; int odds; const float* sinTab; int yBase; OreKind kind; };
    // El orden y el indice de cada mena fijan la semilla: carbon 0, hierro 1 y diamante 2 no cambian (los chunks ya generados siguen igual)
    const OreDef ORES[9] = {
        { BlockType::COAL_ORE,     16, 77, 0, 5, 1, sinTab16, 0, KIND_NORMAL },
        { BlockType::IRON_ORE,      8, 39, 0, 5, 1, sinTab8,  0, KIND_NORMAL },
        { BlockType::DIAMOND_ORE,   7, 16, 0, 1, 4, sinTab7,  0, KIND_NORMAL },
        { BlockType::GOLD_ORE,      8, 19, 0, 1, 2, sinTab8,  0, KIND_NORMAL },
        { BlockType::REDSTONE_ORE,  7, 16, 0, 2, 1, sinTab7,  0, KIND_NORMAL },
        { BlockType::LAPIS_ORE,     6, 16, 16, 1, 4, sinTab6, 0, KIND_NORMAL },
        // Parches de tierra (20 por chunk de 16x16, tam. 32) y de grava (10), a cualquier altura bajo tierra (0-127 escalado a 77)
        { BlockType::DIRT,         32, 77, 0, 5, 1, sinTab32, 0, KIND_NORMAL },
        { BlockType::GRAVEL,       32, 77, 0, 5, 2, sinTab32, 0, KIND_NORMAL },
        // Arcilla (WorldGenClay, tam. 32): en el original 10 intentos que solo valen si el origen cae dentro del agua (~1,2 por chunk de
        // 16x16 con agua). Aqui 1 de cada 3 origenes, con la altura entre el fondo y la superficie del agua, y solo reemplaza arena bajo agua.
        { BlockType::CLAY,         32, 17, 0, 1, 3, sinTab32, TERRAIN_SEA_LEVEL - 17, KIND_CLAY },
    };
    const int UNITS_PER_SRC = 5 + 5 + 1 + 1 + 2 + 1 + 5 + 5 + 1;   // suma de count
    const int UNITS = 9 * UNITS_PER_SRC;               // 9 chunks de origen
    // 1.1: as many veins per call as fit in the frame budget (estimated from the last vein; before: one per call)
    u32 lastVein = 0;

    int worked = 0;
    int unit = startAttempt;
    const bool gen2 = WorldConfig::terrainGen() >= 2;

    static_assert(UNITS_PER_SRC == 26, "FastDiv constant");
    while (unit < UNITS) {
        const int src = (int)udivc<26>((u32)unit);   // 1.1: FastDiv.h (the same values as / and %)
        int rest = unit - src * UNITS_PER_SRC;
        int ore = 0, k = rest;
        while (k >= ORES[ore].count) { k -= ORES[ore].count; ore++; }
        const OreDef& def = ORES[ore];

        const int src3 = (int)udivc<3>((u32)src);
        int srcX = chunkX + (src - src3 * 3) - 1;
        int srcZ = chunkZ + src3 - 1;
        unsigned int seed = Noise::hashInt(srcX * 92821 + k * 12007, srcZ * 68917 + ore * 7919, 3100 + ore);
        const BlockType oreType = def.type;

        // este origen no intenta veta (el diamante conserva su sal original, 3300)
        if (def.odds > 1) {
            const u32 h = Noise::hashInt(srcX, srcZ, 3300 + (ore == 2 ? 0 : ore));
            const u32 r = def.odds == 2 ? (h & 1u) : def.odds == 4 ? (h & 3u) : def.odds == 3 ? umodc<3>(h) : h % (unsigned)def.odds;
            if (r != 0u) { unit++; continue; }
        }

        const u32 veinStart = Prof::now();
        if (gen2) {
            // 1.1, generator 2: integer veins, cells written straight into the array (setBlockDirect only updated the occupancy bits and
            // the highest Y here, and replacing stone or sand by an ore, dirt, gravel or clay changes neither)
            const u16* tq = def.size == 6 ? ORE_SINQ8_6 : def.size == 7 ? ORE_SINQ8_7 : def.size == 8 ? ORE_SINQ8_8 : def.size == 16 ? ORE_SINQ8_16 : ORE_SINQ8_32;
            const bool clay = def.kind == KIND_CLAY;
            const bool any = oreVeinBlobFixed(seed, def.size, tq, def.yRange, def.yExtra, def.yBase, srcX, srcZ, SIZE_X,
                                              chunkX * SIZE_X, chunkZ * SIZE_Z, SIZE_X, SIZE_Y, SIZE_Z, highestGeneratedY,
                                              [&](int xi, int yi, int zi) {
                                                  BlockType& b = blocks[xi][yi][zi];
                                                  if (!clay) { if (b == BlockType::STONE) b = oreType; return; }
                                                  if (b != BlockType::SAND) return;
                                                  int up = yi + 1;
                                                  while (up < SIZE_Y && up <= yi + 4 && (blocks[xi][up][zi] == BlockType::SAND || blocks[xi][up][zi] == BlockType::CLAY)) up++;
                                                  if (up < SIZE_Y && isWaterBlock(blocks[xi][up][zi])) b = BlockType::CLAY;
                                              });
            unit++;
            if (any) {
                worked++;
                s_heavyDidOne = true;
                lastVein = Prof::now() - veinStart;
                if (!heavyFits(lastVein)) { outAttempt = unit; done = false; return; }
            }
            continue;
        }
        const int* sinQ = def.sinTab == sinTab16 ? sinQ16_16 : def.sinTab == sinTab8 ? sinQ16_8 : def.sinTab == sinTab7 ? sinQ16_7 :
                          def.sinTab == sinTab6 ? sinQ16_6 : sinQ16_32;
        int tests = oreVeinBlobQ(seed, def.size, def.sinTab, sinQ, def.yRange, def.yExtra, def.yBase,
                                srcX, srcZ, SIZE_X,
                                chunkX * SIZE_X, chunkZ * SIZE_Z, SIZE_X, SIZE_Y, SIZE_Z,
                                highestGeneratedY,
                                [&](int xi, int yi, int zi) {
                                    if (def.kind == KIND_CLAY) {
                                        // WorldGenClay: solo arena, y con agua encima (hasta 4 celdas de arena/arcilla de por medio)
                                        if (blocks[xi][yi][zi] != BlockType::SAND) return;
                                        int up = yi + 1;
                                        while (up < SIZE_Y && up <= yi + 4 && (blocks[xi][up][zi] == BlockType::SAND || blocks[xi][up][zi] == BlockType::CLAY)) up++;
                                        if (up >= SIZE_Y || !isWaterBlock(blocks[xi][up][zi])) return;
                                        setBlockDirect(xi, yi, zi, oreType, manager);
                                    } else if (blocks[xi][yi][zi] == BlockType::STONE) {
                                        setBlockDirect(xi, yi, zi, oreType, manager);
                                    }
                                });
        unit++;

        if (tests > 0) {
            worked++;
            s_heavyDidOne = true;
            lastVein = Prof::now() - veinStart;
            if (!heavyFits(lastVein)) {
                outAttempt = unit;
                done = false;
                return;
            }
        }
    }

    outAttempt = UNITS;
    done = true;
}

void Chunk::generateCactus(const ChunkManager* manager, int startXi, int startZi, int& outXi, int& outZi, bool& done) {
    const int BATCH_SIZE = 8;

    int processed = 0;
    int xi = startXi, zi = startZi;

    while (xi < SIZE_X) {
        while (zi < SIZE_Z) {
            if (biomeColumn[xi][zi] == BiomeType::DESERT) {
                int globalXi = chunkX * SIZE_X + xi;
                int globalZi = chunkZ * SIZE_Z + zi;

                unsigned int attempt = Noise::hashInt(globalXi, globalZi, 300) % 40;
                if (attempt == 0) {
                    int highestY = getHighestSolidY(xi, zi);
                    if (highestY >= 0 && blocks[xi][highestY][zi] == BlockType::SAND) {
                        unsigned int heightRoll = Noise::hashInt(globalXi, globalZi, 301) % 4;
                        int cactusHeight = 1 + (int)heightRoll;

                        bool clear = true;
                        for (int dy = 1; dy <= cactusHeight; dy++) {
                            if (highestY + dy >= SIZE_Y || blocks[xi][highestY + dy][zi] != BlockType::AIR) {
                                clear = false;
                                break;
                            }
                        }

                        if (clear) {
                            const int cdx[4] = {1, -1, 0, 0};
                            const int cdz[4] = {0, 0, 1, -1};
                            bool neighborsClear = true;

                            for (int i = 0; i < 4 && neighborsClear; i++) {
                                int nxi = xi + cdx[i];
                                int nzi = zi + cdz[i];

                                if (nxi >= 0 && nxi < SIZE_X && nzi >= 0 && nzi < SIZE_Z) {
                                    if (blocks[nxi][highestY + 1][nzi] != BlockType::AIR) {
                                        neighborsClear = false;
                                    }
                                } else if (manager) {
                                    float checkWorldX = gridToWorldX(nxi);
                                    float checkWorldY = gridToWorldY(highestY + 1);
                                    float checkWorldZ = gridToWorldZ(nzi);
                                    if (manager->isBlockPresentAt(checkWorldX, checkWorldY, checkWorldZ)) {
                                        neighborsClear = false;
                                    }
                                }
                            }

                            if (neighborsClear) {
                                for (int dy = 1; dy <= cactusHeight; dy++) {
                                    setBlockDirect(xi, highestY + dy, zi, BlockType::CACTUS, manager);
                                }
                            }
                        }
                    }
                }
            }

            zi++;
            processed++;
            s_heavyDidOne = true;
            if (processed >= BATCH_SIZE || !heavyBudgetLeft()) {
                outXi = xi;
                outZi = zi;
                done = false;
                return;
            }
        }
        zi = 0;
        xi++;
    }

    outXi = SIZE_X;
    outZi = 0;
    done = true;
}

// Bloque en una posición local de este chunk, que puede caer en un chunk vecino. 'unknown' es lo que se devuelve
// si el vecino no está cargado.
BlockType Chunk::typeNear(int xi, int yi, int zi, const ChunkManager* manager, BlockType unknown) const {
    if (yi < 0) return BlockType::BEDROCK;
    if (yi >= SIZE_Y) return BlockType::AIR;
    if (xi >= 0 && xi < SIZE_X && zi >= 0 && zi < SIZE_Z) return blocks[xi][yi][zi];
    if (!manager) return unknown;
    // 1.1: integer neighbour lookup (see metaNear)
    static_assert(SIZE_X == 8 && SIZE_Z == 8, "typeNear assumes 8 x 8 chunks");
    Chunk* n = manager->getChunkByChunkCoord(chunkX + (xi >> 3), chunkZ + (zi >> 3));
    if (!n || !n->isGenerationComplete()) return unknown;
    return n->blocks[xi & 7][yi][zi & 7];
}

// BlockTorch.onNeighborBlockChange: la antorcha se cae si no le queda ningún apoyo o si le falta SU apoyo.
// Un vecino sin cargar se da por apoyado, para que no se caigan antorchas en el borde de la ventana de chunks.
void Chunk::checkTorchSupport(int xi, int yi, int zi, const ChunkManager* manager) {
    BlockType t = blocks[xi][yi][zi];
    if (!isTorchBlock(t)) return;

    if (t == BlockType::TORCH) { // metadata 0: todavía sin orientar
        reorientLegacyTorch(xi, yi, zi, manager);
        return;
    }

    auto at = [&](int x, int y, int z) { return typeNear(x, y, z, manager, BlockType::STONE); };
    if (!Torch::mustDrop(at, xi, yi, zi, torchMeta(t))) return;

    float dropX = gridToWorldX(xi);
    float dropY = gridToWorldY(yi);
    float dropZ = gridToWorldZ(zi);

    breakBlockAt(xi, yi, zi, manager);
    PendingDrops::push(dropX, dropY, dropZ, BlockType::TORCH);
}

// BlockTorch.updateTick / onBlockAdded para metadata 0: se orienta con la prioridad -X, +X, -Z, +Z, piso;
// si no tiene ningún apoyo, se cae. Si algún vecino que hay que mirar no está cargado todavía, se decide más tarde.
void Chunk::reorientLegacyTorch(int xi, int yi, int zi, const ChunkManager* manager) {
    if (blocks[xi][yi][zi] != BlockType::TORCH) return;

    auto atAir   = [&](int x, int y, int z) { return typeNear(x, y, z, manager, BlockType::AIR); };
    auto atStone = [&](int x, int y, int z) { return typeNear(x, y, z, manager, BlockType::STONE); };
    int metaA = Torch::autoMeta(atAir, xi, yi, zi);
    int metaS = Torch::autoMeta(atStone, xi, yi, zi);
    if (metaA != metaS) return; // depende de un chunk sin cargar

    if (metaA == 0) { // dropTorchIfCantStay
        float dropX = gridToWorldX(xi);
        float dropY = gridToWorldY(yi);
        float dropZ = gridToWorldZ(zi);
        breakBlockAt(xi, yi, zi, manager);
        PendingDrops::push(dropX, dropY, dropZ, BlockType::TORCH);
        return;
    }
    setBlockDirect(xi, yi, zi, torchFromMeta(metaA), manager);
}

// ItemBlock.onItemUse + BlockTorch.canPlaceBlockAt/onBlockAdded/onBlockPlaced. (xi,yi,zi) es la celda DESTINO de
// esta antorcha y faceCode la cara clickeada (0 abajo, 1 arriba, 2 -Z, 3 +Z, 4 -X, 5 +X).
bool Chunk::tryPlaceTorch(int xi, int yi, int zi, int faceCode, const ChunkManager* manager) {
    if (xi < 0 || xi >= SIZE_X || yi < 0 || yi >= SIZE_Y || zi < 0 || zi >= SIZE_Z) return false;

    // World.canBlockBePlacedAt: en el destino solo se reemplaza aire, agua o la capa de nieve
    BlockType here = blocks[xi][yi][zi];
    if (here != BlockType::AIR && !isLiquidBlock(here) && here != BlockType::SNOW_LAYER && here != BlockType::FIRE) return false;

    auto at = [&](int x, int y, int z) { return typeNear(x, y, z, manager, BlockType::AIR); };
    if (!Torch::canPlaceAt(at, xi, yi, zi)) return false;

    int meta = Torch::autoMeta(at, xi, yi, zi);
    meta = Torch::metaForPlacement(at, xi, yi, zi, faceCode, meta);
    setBlockDirect(xi, yi, zi, torchFromMeta(meta), manager);
    notifyLiquidNeighbors(xi, yi, zi, manager);
    return true;
}

// (xi,yi,zi) es el bloque CLICKEADO. Calcula la celda destino igual que ItemBlock (la nieve se reemplaza en su
// lugar y cuenta como cara 0) y la delega al chunk que la contiene.
bool Chunk::placeTorchFromClick(int xi, int yi, int zi, BlockFace face, const ChunkManager* manager) {
    if (xi >= 0 && xi < SIZE_X && yi >= 0 && yi < SIZE_Y && zi >= 0 && zi < SIZE_Z &&
        blocks[xi][yi][zi] == BlockType::SNOW_LAYER) {
        return tryPlaceTorch(xi, yi, zi, 0, manager);
    }

    int targetXi = xi, targetYi = yi, targetZi = zi, faceCode;
    switch (face) {
        case BlockFace::BOTTOM: targetYi -= 1; faceCode = 0; break;
        case BlockFace::TOP:    targetYi += 1; faceCode = 1; break;
        case BlockFace::NORTH:  targetZi -= 1; faceCode = 2; break;
        case BlockFace::SOUTH:  targetZi += 1; faceCode = 3; break;
        case BlockFace::WEST:   targetXi -= 1; faceCode = 4; break;
        case BlockFace::EAST:   targetXi += 1; faceCode = 5; break;
        default: return false;
    }
    if (targetYi < 0 || targetYi >= SIZE_Y) return false;

    if (targetXi >= 0 && targetXi < SIZE_X && targetZi >= 0 && targetZi < SIZE_Z) {
        return tryPlaceTorch(targetXi, targetYi, targetZi, faceCode, manager);
    }

    if (!manager) return false;
    float worldX = gridToWorldX(targetXi), worldY = gridToWorldY(targetYi), worldZ = gridToWorldZ(targetZi);
    Chunk* neighbor = manager->getChunkAt(worldX, worldZ);
    if (!neighbor || !neighbor->isGenerationComplete()) return false;
    int nXi, nYi, nZi;
    if (!neighbor->worldToGrid(worldX, worldY, worldZ, nXi, nYi, nZi)) return false;
    return neighbor->tryPlaceTorch(nXi, nYi, nZi, faceCode, manager);
}

static void shiftUp1(const unsigned int in[4], unsigned int out[4]) {
    out[0] = in[0] << 1;
    out[1] = (in[1] << 1) | (in[0] >> 31);
    out[2] = (in[2] << 1) | (in[1] >> 31);
    out[3] = (in[3] << 1) | (in[2] >> 31);
}

static void shiftDown1(const unsigned int in[4], unsigned int out[4]) {
    out[3] = in[3] >> 1;
    out[2] = (in[2] >> 1) | (in[3] << 31);
    out[1] = (in[1] >> 1) | (in[2] << 31);
    out[0] = (in[0] >> 1) | (in[1] << 31);
}

// ---- 1.1: cave culling, links between the faces of each 8 x 16 x 8 section (see sectionConn in Chunk.h) ----
static_assert(WorldConfig::SIZE_Y == 128 && Chunk::SECTIONS == 8, "cave culling assumes 8 sections of 16 (u8 masks, 4 occupancy words)");
static const u8 ALL_LINKED[6] = { 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F };

const u8* Chunk::sectionConn(int s) const {
    if (!((secValid >> s) & 1)) return ALL_LINKED;
    return secConn[s];
}

// Air regions found by bit-parallel flooding: each column of the section is a 16-bit mask (bit = layer). A region grows inside the
// column (shift up / down) and to the 4 neighbour columns until it stops changing; then the faces it touches are linked to each other.
void Chunk::computeSection(int s) {
    u16 freeM[SIZE_X][SIZE_Z], seen[SIZE_X][SIZE_Z], reg[SIZE_X][SIZE_Z];
    bool anyFree = false, allFree = true;
    for (int x = 0; x < SIZE_X; x++)
        for (int z = 0; z < SIZE_Z; z++) {
            const u16 solid = (u16)(occupancy[x][z][s >> 1] >> ((s & 1) * 16));
            freeM[x][z] = (u16)~solid;
            seen[x][z] = 0;
            if (freeM[x][z]) anyFree = true;
            if (freeM[x][z] != 0xFFFF) allFree = false;
        }
    for (int f = 0; f < 6; f++) secConn[s][f] = allFree ? 0x3F : 0;
    if (allFree || !anyFree) { secValid |= (u8)(1 << s); return; }

    for (int sx = 0; sx < SIZE_X; sx++)
        for (int sz = 0; sz < SIZE_Z; sz++)
            while (u16 left = (u16)(freeM[sx][sz] & ~seen[sx][sz])) {
                for (int x = 0; x < SIZE_X; x++) for (int z = 0; z < SIZE_Z; z++) reg[x][z] = 0;
                reg[sx][sz] = (u16)(left & (u16)(-(int)left));   // lowest free cell not seen yet
                bool changed = true;
                while (changed) {
                    changed = false;
                    for (int x = 0; x < SIZE_X; x++)
                        for (int z = 0; z < SIZE_Z; z++) {
                            const u16 f = freeM[x][z];
                            if (!f) continue;
                            u16 r = reg[x][z];
                            u16 g = r;
                            if (x > 0) g |= reg[x - 1][z];
                            if (x < SIZE_X - 1) g |= reg[x + 1][z];
                            if (z > 0) g |= reg[x][z - 1];
                            if (z < SIZE_Z - 1) g |= reg[x][z + 1];
                            g &= f;
                            // 1.1: the whole vertical run inside the column at once (before: one cell up and down per sweep of the 64
                            // columns, so a tall shaft took 16 sweeps). The region found is the same connected set.
                            for (;;) { const u16 n = (u16)((g | (g << 1) | (g >> 1)) & f); if (n == g) break; g = n; }
                            if (g != r) { reg[x][z] = g; changed = true; }
                        }
                }
                u8 faces = 0;
                for (int x = 0; x < SIZE_X; x++)
                    for (int z = 0; z < SIZE_Z; z++) {
                        const u16 r = reg[x][z];
                        if (!r) continue;
                        seen[x][z] |= r;
                        if (r & 0x0001) faces |= 1;
                        if (r & 0x8000) faces |= 2;
                        if (z == 0) faces |= 4;
                        if (z == SIZE_Z - 1) faces |= 8;
                        if (x == 0) faces |= 16;
                        if (x == SIZE_X - 1) faces |= 32;
                    }
                for (int f = 0; f < 6; f++) if (faces & (1 << f)) secConn[s][f] |= faces;
            }
    secValid |= (u8)(1 << s);
}

void Chunk::continueSectionVis() {
    if (secValid == 0xFF || cacheRecalcPending) return;
    int done = 0;
    for (int s = 0; s < SECTIONS && heavyBudgetLeft() && (done == 0 || heavyHalfLeft()); s++) {
        if ((secValid >> s) & 1) continue;
        computeSection(s);
        s_heavyDidOne = true;
        done++;
    }
}

void Chunk::rebuildAllOccupancy() {
    for (int xi = 0; xi < SIZE_X; xi++) {
        for (int zi = 0; zi < SIZE_Z; zi++) {
            rebuildColumnOccupancy(xi, zi);
        }
    }
}

void Chunk::rebuildColumnOccupancy(int xi, int zi) {
    secValid = 0;   // 1.1: the cave-culling links of every section are recomputed (computeSection)
    occupancy[xi][zi][0] = 0;
    occupancy[xi][zi][1] = 0;
    occupancy[xi][zi][2] = 0;
    occupancy[xi][zi][3] = 0;

    const u32* occ = occSolidTable();   // 1.1: one bit per type (~6 instructions per cell instead of ~40)
    for (int w = 0; w < 4; w++) {
        u32 bits = 0;
        for (int b = 0; b < 32; b++) {
            const unsigned t = (unsigned)blocks[xi][w * 32 + b][zi];
            bits |= ((occ[t >> 5] >> (t & 31)) & 1u) << b;
        }
        occupancy[xi][zi][w] = bits;
    }
}

void Chunk::computeColumnFacesBitwise(int xi, int zi, const ChunkManager* manager) {
    unsigned int* occ = occupancy[xi][zi];
    // 1.1: ChunkManager::getColumnOccupancy for a column just past this chunk's edge, with integers (no grid -> world -> grid round trip);
    // a missing or unfinished chunk counts as solid, as there
    auto neighborOccupancy = [this](int nxi, int nzi, const ChunkManager* m, unsigned int out[4]) {
        const Chunk* c = m->getChunkByChunkCoord(chunkX + (nxi >> 3), chunkZ + (nzi >> 3));
        if (!c || !c->isGenerationComplete()) { out[0] = out[1] = out[2] = out[3] = 0xFFFFFFFF; return; }
        c->getColumnOccupancyBits(nxi & 7, nzi & 7, out);
    };

    unsigned int aboveMask[4], belowMask[4];
    shiftDown1(occ, aboveMask); // bit yi = ocupación real de yi+1
    shiftUp1(occ, belowMask);   // bit yi = ocupación real de yi-1

    unsigned int topMask[4], bottomMask[4];
    for (int w = 0; w < 4; w++) {
        topMask[w]    = occ[w] & ~aboveMask[w];
        bottomMask[w] = occ[w] & ~belowMask[w];
    }
    bottomMask[0] &= ~1u; // yi=0 nunca muestra cara inferior, regla existente

    // Vecino en la misma dirección — dentro del chunk, o consultando
    // al ChunkManager si estamos justo en el borde
    unsigned int northNeighbor[4] = {0,0,0,0};
    unsigned int southNeighbor[4] = {0,0,0,0};
    unsigned int eastNeighbor[4]  = {0,0,0,0};
    unsigned int westNeighbor[4]  = {0,0,0,0};

    if (zi - 1 >= 0) {
        for (int w = 0; w < 4; w++) northNeighbor[w] = occupancy[xi][zi - 1][w];
    } else if (manager) {
        neighborOccupancy(xi, zi - 1, manager, northNeighbor);
    }

    if (zi + 1 < SIZE_Z) {
        for (int w = 0; w < 4; w++) southNeighbor[w] = occupancy[xi][zi + 1][w];
    } else if (manager) {
        neighborOccupancy(xi, zi + 1, manager, southNeighbor);
    }

    if (xi + 1 < SIZE_X) {
        for (int w = 0; w < 4; w++) eastNeighbor[w] = occupancy[xi + 1][zi][w];
    } else if (manager) {
        neighborOccupancy(xi + 1, zi, manager, eastNeighbor);
    }

    if (xi - 1 >= 0) {
        for (int w = 0; w < 4; w++) westNeighbor[w] = occupancy[xi - 1][zi][w];
    } else if (manager) {
        neighborOccupancy(xi - 1, zi, manager, westNeighbor);
    }

    unsigned int northMask[4], southMask[4], eastMask[4], westMask[4];
    for (int w = 0; w < 4; w++) {
        northMask[w] = occ[w] & ~northNeighbor[w];
        southMask[w] = occ[w] & ~southNeighbor[w];
        eastMask[w]  = occ[w] & ~eastNeighbor[w];
        westMask[w]  = occ[w] & ~westNeighbor[w];
    }

    // 1.1: one pass over the 128 types gives the column range (any non-air block counts, so water, tall grass or a torch above the solid
    // terrain are not lost) and which special kinds the column has; then every face entry is written from a 64-entry table of masks, and
    // only the cells with a face bit set compute their index (lowest set bit, de Bruijn). Before: ~16000 instructions per column (a
    // function call and six bit-field writes per cell), now ~2000. The masks written are the same.
    static FaceMask s_faceLut[64];
    static u8 s_kind[256];   // bit 0 torch / fire / portal, bit 1 water, bit 2 glass or ice, bit 3 cactus
    static bool s_lutReady = false;
    if (!s_lutReady) {
        for (int i = 0; i < 64; i++) {
            FaceMask f;
            f.top = (i & 1) != 0; f.bottom = (i & 2) != 0; f.north = (i & 4) != 0;
            f.south = (i & 8) != 0; f.east = (i & 16) != 0; f.west = (i & 32) != 0;
            s_faceLut[i] = f;
        }
        for (int i = 0; i < 256; i++) {
            const BlockType t = (BlockType)i;
            s_kind[i] = (u8)(((isTorchBlock(t) || t == BlockType::FIRE || t == BlockType::PORTAL) ? 1 : 0) | (t == BlockType::WATER ? 2 : 0) |
                             ((t == BlockType::GLASS || t == BlockType::ICE) ? 4 : 0) | (t == BlockType::CACTUS ? 8 : 0));
        }
        s_lutReady = true;
    }
    int minY = SIZE_Y, maxY = -1;
    unsigned kinds = 0;
    for (int yi = 0; yi < SIZE_Y; yi++) {
        const BlockType t = blocks[xi][yi][zi];
        if (t == BlockType::AIR) continue;
        if (minY == SIZE_Y) minY = yi;
        maxY = yi;
        kinds |= s_kind[(unsigned)t];
    }
    columnMinY[xi][zi] = minY;
    columnMaxY[xi][zi] = maxY;

    // Volcamos el resultado a faceCache (mantiene compatible el resto del código que ya lo consume) y a sideFaceMask (para drawGreedy)
    const FaceMask none = s_faceLut[0];
    for (int yi = 0; yi < SIZE_Y; yi++) faceCache[xi][yi][zi] = none;
    static const u8 DEBRUIJN[32] = { 0, 1, 28, 2, 29, 14, 24, 3, 30, 22, 20, 15, 25, 17, 4, 8, 31, 27, 13, 23, 21, 19, 16, 7, 26, 12, 18, 6, 11, 5, 10, 9 };
    for (int w = 0; w < 4; w++) {
        u32 any = topMask[w] | bottomMask[w] | northMask[w] | southMask[w] | eastMask[w] | westMask[w];
        while (any) {
            const u32 low = any & (0u - any);
            any ^= low;
            const int b = DEBRUIJN[(low * 0x077CB531u) >> 27];
            const int idx = ((topMask[w] >> b) & 1) | (((bottomMask[w] >> b) & 1) << 1) | (((northMask[w] >> b) & 1) << 2) |
                            (((southMask[w] >> b) & 1) << 3) | (((eastMask[w] >> b) & 1) << 4) | (((westMask[w] >> b) & 1) << 5);
            faceCache[xi][w * 32 + b][zi] = s_faceLut[idx];
        }
    }
    if (kinds & 1) {   // antorchas, fuego y portal: FaceMask tf = {} (el constructor pone las seis caras) y top = true
        for (int yi = minY; yi <= maxY; yi++)
            if (s_kind[(unsigned)blocks[xi][yi][zi]] & 1) faceCache[xi][yi][zi] = s_faceLut[63];
    }
    if (kinds & 8) {   // 1.1.1: BlockCactus is not an opaque cube (and is 14/16 wide): the top of the block under a cactus is drawn
        for (int yi = minY; yi < maxY; yi++) {
            if (blocks[xi][yi + 1][zi] != BlockType::CACTUS || blocks[xi][yi][zi] == BlockType::CACTUS) continue;
            if ((occ[yi >> 5] >> (yi & 31)) & 1u) faceCache[xi][yi][zi].top = true;
        }
    }
    if (!(kinds & 6)) return;   // ni agua ni vidrio / hielo: nada mas que calcular

    // 1.1: neighbours across the chunk edge through typeNear (integer lookup, the same result as getBlockTypeAt)
    auto isWaterFaceVisible = [](BlockType neighborType) {
        return neighborType == BlockType::AIR || neighborType == BlockType::TALLGRASS || isTorchBlock(neighborType) || neighborType == BlockType::FIRE || neighborType == BlockType::PORTAL;
    };

    for (int yi = columnMinY[xi][zi]; yi <= columnMaxY[xi][zi] && yi >= 0; yi++) {
        if (blocks[xi][yi][zi] != BlockType::WATER) continue;

        FaceMask wf;

        wf.top    = (yi + 1 >= SIZE_Y) || isWaterFaceVisible(blocks[xi][yi + 1][zi]);
        wf.bottom = (yi == 0) ? false : isWaterFaceVisible(blocks[xi][yi - 1][zi]);

        if (zi + 1 < SIZE_Z) wf.south = isWaterFaceVisible(blocks[xi][yi][zi + 1]);
        else if (manager) wf.south = isWaterFaceVisible(typeNear(xi, yi, zi + 1, manager, BlockType::AIR));
        else wf.south = true;

        if (zi - 1 >= 0) wf.north = isWaterFaceVisible(blocks[xi][yi][zi - 1]);
        else if (manager) wf.north = isWaterFaceVisible(typeNear(xi, yi, zi - 1, manager, BlockType::AIR));
        else wf.north = true;

        if (xi + 1 < SIZE_X) wf.east = isWaterFaceVisible(blocks[xi + 1][yi][zi]);
        else if (manager) wf.east = isWaterFaceVisible(typeNear(xi + 1, yi, zi, manager, BlockType::AIR));
        else wf.east = true;

        if (xi - 1 >= 0) wf.west = isWaterFaceVisible(blocks[xi - 1][yi][zi]);
        else if (manager) wf.west = isWaterFaceVisible(typeNear(xi - 1, yi, zi, manager, BlockType::AIR));
        else wf.west = true;

        faceCache[xi][yi][zi] = wf;
    }

    // Caras del vidrio: se ven contra todo lo que NO sea un cubo opaco, y nunca contra otro vidrio
    auto isGlassFaceVisible = [](BlockType self, BlockType n) {
        if (n == self) return false;   // nunca contra el mismo material (vidrio con vidrio, hielo con hielo)
        switch (n) {
            case BlockType::GLASS:
            case BlockType::ICE:
            case BlockType::WEB:
            case BlockType::AIR:
            case BlockType::TALLGRASS:
            case BlockType::WATER:
            case BlockType::TORCH:
            case BlockType::TORCH_W:
            case BlockType::TORCH_E:
            case BlockType::TORCH_N:
            case BlockType::TORCH_S:
            case BlockType::TORCH_F:
            case BlockType::FIRE:
            case BlockType::PORTAL:
            case BlockType::SNOW_LAYER:
            case BlockType::DEAD_BUSH:
            case BlockType::ROSE:
            case BlockType::DANDELION:
            case BlockType::SAPLING_OAK: case BlockType::SAPLING_SPRUCE: case BlockType::SAPLING_BIRCH:
            case BlockType::MUSHROOM_RED:
            case BlockType::MUSHROOM_BROWN:
            case BlockType::SUGAR_CANE:
            case BlockType::OAK_LEAVES:
            case BlockType::BIRCH_LEAVES:
            case BlockType::SPRUCE_LEAVES:
            case BlockType::CACTUS:
                return true;
            default:
                return isPartialBlock(n); // puertas, trampilla y cama no tapan el vidrio; un bloque opaco si
        }
    };

    for (int yi = columnMinY[xi][zi]; yi <= columnMaxY[xi][zi] && yi >= 0; yi++) {
        const BlockType glassSelf = blocks[xi][yi][zi];
        if (glassSelf != BlockType::GLASS && glassSelf != BlockType::ICE) continue;

        FaceMask gf;

        gf.top    = (yi + 1 >= SIZE_Y) || isGlassFaceVisible(glassSelf, blocks[xi][yi + 1][zi]);
        gf.bottom = (yi == 0) ? false : isGlassFaceVisible(glassSelf, blocks[xi][yi - 1][zi]);

        if (zi + 1 < SIZE_Z) gf.south = isGlassFaceVisible(glassSelf, blocks[xi][yi][zi + 1]);
        else if (manager) gf.south = isGlassFaceVisible(glassSelf, typeNear(xi, yi, zi + 1, manager, BlockType::AIR));
        else gf.south = true;

        if (zi - 1 >= 0) gf.north = isGlassFaceVisible(glassSelf, blocks[xi][yi][zi - 1]);
        else if (manager) gf.north = isGlassFaceVisible(glassSelf, typeNear(xi, yi, zi - 1, manager, BlockType::AIR));
        else gf.north = true;

        if (xi + 1 < SIZE_X) gf.east = isGlassFaceVisible(glassSelf, blocks[xi + 1][yi][zi]);
        else if (manager) gf.east = isGlassFaceVisible(glassSelf, typeNear(xi + 1, yi, zi, manager, BlockType::AIR));
        else gf.east = true;

        if (xi - 1 >= 0) gf.west = isGlassFaceVisible(glassSelf, blocks[xi - 1][yi][zi]);
        else if (manager) gf.west = isGlassFaceVisible(glassSelf, typeNear(xi - 1, yi, zi, manager, BlockType::AIR));
        else gf.west = true;

        faceCache[xi][yi][zi] = gf;
    }
}

void Chunk::getColumnOccupancyBits(int xi, int zi, unsigned int outBits[4]) const {
    if (xi < 0 || xi >= SIZE_X || zi < 0 || zi >= SIZE_Z) {
        outBits[0] = outBits[1] = outBits[2] = outBits[3] = 0xFFFFFFFF; // fuera de rango = sólido, conservador
        return;
    }
    outBits[0] = occupancy[xi][zi][0];
    outBits[1] = occupancy[xi][zi][1];
    outBits[2] = occupancy[xi][zi][2];
    outBits[3] = occupancy[xi][zi][3];
}

void Chunk::recomputeColumn(int xi, int zi, const ChunkManager* manager) {
    markDisplayListDirty();
    rebuildColumnOccupancy(xi, zi);
    computeColumnFacesBitwise(xi, zi, manager);
}

void Chunk::recomputeColumnRange(int xi, int zi, int yiLo, int yiHi, const ChunkManager* manager) {
    markBandRangeDirty(yiLo, yiHi);
    rebuildColumnOccupancy(xi, zi);
    computeColumnFacesBitwise(xi, zi, manager);
}