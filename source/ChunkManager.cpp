#include "Liquid.h"
#include "Redstone.h"
#include "PartialBlocks.h"
#include "FallingBlocks.h"
#include "Teleporter.h"
#include "PendingDrops.h"
#include "ChunkManager.h"
#include "Trees.h"
#include "Governor.h"
#include "WorldConfig.h"
#include "BlockType.h"
#include "Profiler.h"
#include "Caves.h"
#include "Options.h"
#include <malloc.h>
#include <dirent.h>
#include <string.h>
#include <stdlib.h>
#include "WorldSave.h"
#include "Multiplayer.h"
#include <new>
#include <math.h>
#include <stdio.h>

static inline int floorDiv(int a, int b) {
    int d = a / b;
    int r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) d--;
    return d;
}

// Which chunks of the square window are loaded. In dsi (radius 3) the 4 corner chunks are skipped: from the centre chunk they are ~34 blocks away,
// past where the fog reaches full density (85 % of the 25-block render distance), so they were generated, lit and kept in RAM without ever being seen.
// The window becomes a rounded square of 45 chunks instead of 49 (about 124 KB of RAM and their generation time saved). The other modes keep the square:
// their corners are close enough to be visible.
static inline bool cellInWindow(int dx, int dz, int r) {
    if (dx < -r || dx > r || dz < -r || dz > r) return false;
    if (r >= 4) return 4 * (dx * dx + dz * dz) <= (2 * r + 1) * (2 * r + 1);   // 1.1: round window (radius r + 0,5), the corners are in the fog
    if (r >= 3 && (dx == -r || dx == r) && (dz == -r || dz == r)) return false;
    return true;
}

static int windowCountFor(int r) {
    int n = 0;
    for (int dx = -r; dx <= r; dx++) for (int dz = -r; dz <= r; dz++) if (cellInWindow(dx, dz, r)) n++;
    return n;
}

// 1.1: index of the chunk files that exist in the active world folder, read once per ChunkManager (world start, dimension change).
// Every new chunk used to try fopen on its file, and on FAT a missing file means scanning the whole folder (it grows with every saved
// chunk). With the index, chunks without a file skip the SD card completely. Small open-addressing hash set; if the folder cannot be
// listed or there is no RAM for the table, the index is off and every chunk tries its file as before.
namespace {
    u32* s_fileKeys = nullptr;
    int s_fileCap = 0, s_fileCount = 0;
    bool s_fileIndexOn = false;

    bool fileKeyOf(int cx, int cz, u32& key) {
        if (cx < -32767 || cx > 32767 || cz < -32767 || cz > 32767) return false;
        key = ((u32)(cx + 32768) << 16) | (u32)(cz + 32768);   // never 0 (0 = empty slot)
        return true;
    }
    inline int fileSlot(u32 key) { return (int)((key * 2654435761u) >> 8) & (s_fileCap - 1); }

    bool fileIndexInsertRaw(u32 key) {
        int i = fileSlot(key);
        while (s_fileKeys[i] != 0) { if (s_fileKeys[i] == key) return true; i = (i + 1) & (s_fileCap - 1); }
        s_fileKeys[i] = key;
        s_fileCount++;
        return true;
    }

    bool fileIndexGrow() {
        const int newCap = s_fileCap ? s_fileCap * 2 : 1024;
        u32* old = s_fileKeys;
        const int oldCap = s_fileCap;
        u32* n = (u32*)calloc(newCap, sizeof(u32));
        if (!n) return false;
        s_fileKeys = n; s_fileCap = newCap; s_fileCount = 0;
        for (int i = 0; i < oldCap; i++) if (old[i]) fileIndexInsertRaw(old[i]);
        free(old);
        return true;
    }

    void fileIndexFree() {
        free(s_fileKeys);
        s_fileKeys = nullptr; s_fileCap = 0; s_fileCount = 0; s_fileIndexOn = false;
    }

    void fileIndexAdd(int cx, int cz) {
        if (!s_fileIndexOn) return;
        u32 key;
        if (!fileKeyOf(cx, cz, key)) return;
        if ((s_fileCount + 1) * 2 > s_fileCap && !fileIndexGrow()) { fileIndexFree(); return; }   // no RAM: index off, fopen as before
        fileIndexInsertRaw(key);
    }

    // false only when the index is on and knows there is no file
    bool fileMayExist(int cx, int cz) {
        if (ChunkManager::s_noSaves) return false;   // 1.2: guest of a multiplayer game
#ifdef MC_EMULATOR
        (void)cx; (void)cz;
        return false;   // emulator edition: there are no chunk files (each look-up would read the NitroFS tables through the card)
#endif
        if (!s_fileIndexOn) return true;
        u32 key;
        if (!fileKeyOf(cx, cz, key)) return true;
        int i = fileSlot(key);
        while (s_fileKeys[i] != 0) { if (s_fileKeys[i] == key) return true; i = (i + 1) & (s_fileCap - 1); }
        return false;
    }

    void fileIndexBuild(unsigned int seed) {
        fileIndexFree();
        char dirPath[96];
        WorldSave::getActiveWorldPath(dirPath);
        DIR* d = opendir(dirPath);
        if (!d) return;
        if (!fileIndexGrow()) { closedir(d); return; }
        s_fileIndexOn = true;
        while (struct dirent* e = readdir(d)) {
            unsigned int fileSeed; int cx, cz;
            if (strncmp(e->d_name, "mc_chunk_", 9) != 0) continue;
            if (sscanf(e->d_name, "mc_chunk_%u_%d_%d.dat", &fileSeed, &cx, &cz) != 3 || fileSeed != seed) continue;
            fileIndexAdd(cx, cz);
            if (!s_fileIndexOn) break;
        }
        closedir(d);
    }

    // 1.1: libfat looks for free clusters by scanning the FAT forward from a hint that starts at the beginning of the card (and goes back
    // whenever a file is truncated or removed). The first chunk file created after that scanned the whole used part of the card in the
    // middle of the game (407 to 533 ms "chunk save" spikes). Once per boot, on the loading screen, a small file is written (and kept: a
    // remove would move the hint back again), so that scan happens there. Later allocations continue from where it ended.
    void fatWarmUp() {
        static bool done = false;
        if (done) return;
        done = true;
        remove("/mcdsefiles/fatwarm.tmp");   // left by a 1.1 test build (removed first: the write below then finds the hint past it)
        FILE* f = fopen("/mcdsefiles/fatwarm.bin", "wb");
        if (!f) return;
        static const char zeros[512] = {};
        fwrite(zeros, 1, sizeof(zeros), f);
        fclose(f);
    }
}

ChunkManager::ChunkManager(unsigned int seed_, int startChunkX, int startChunkZ) {
    seed = seed_;
    Caves::reset(seed); // caché de cuevas nuevo para este mundo
    skyPendingCount = 0; // la luz pendiente del mundo anterior no vale para este
    Liquid::resetTicks(); // sin ticks de líquidos pendientes de otro mundo
    FallingBlocks::clear(); // ni bloques cayendo del mundo anterior

    // Modo de chunks de Options (fast / ds / dsi). El dsi solo vale en una DSi. 1.1: the pool is sized for the largest mode this hardware
    // runs (dsi on a DSi, ds on a DS), so the mode can change later without reloading (setChunkMode); if the RAM is not enough for it
    // (or too little is left for the display lists), it drops one mode.
    int mode = Options::get().chunkMode;
    if (mode > 2) mode = 1;
    if (mode == 2 && !isDSiMode()) mode = 1;
    int pm = isDSiMode() ? 2 : (s_guestWindows > 0 ? 0 : 1);   // 1.2: a free multiplayer game on a DS host: two fast (3 x 3) windows
    if (s_guestWindows > 1) pm = 1;   // 1.3: a multi host: everyone plays in the ds mode (dsi windows would not fit four times)
    for (;;) {
        const int radius = WorldConfig::radiusForMode(pm);
        maxChunks = windowCountFor(radius) + (radius > 1 ? 3 : 7);
        maxChunks += s_guestWindows * windowCountFor(radius);   // 1.2: the guest's window (1.3: one per guest)
        poolSize = maxChunks + POOL_SPARE;

        poolCount = 0;
        for (int p = 0; p < poolSize; p++) {
            Chunk* ch = new (std::nothrow) Chunk(0, 0, seed);
            if (!ch) break;
            pool[poolCount] = ch;
            poolInUse[poolCount] = false;
            poolCount++;
        }
        struct mallinfo mi = mallinfo();
        const long freeKB = ((long)(getHeapLimit() - getHeapEnd()) + (long)mi.fordblks) / 1024;
        const long needKB = (pm == 2) ? 2500 : 0;   // margen para las listas de dibujo (dsi: ~97 chunks)
        if (pm == 0 || (poolCount >= poolSize && freeKB >= needKB)) break;
        for (int p = 0; p < poolCount; p++) delete pool[p];
        poolCount = 0;
        pm--;
    }
    poolMode = pm;
    guestCap = s_guestWindows; guestOn[0] = guestOn[1] = guestOn[2] = false;
    applyMode(mode < pm ? mode : pm);
    forceRecenter = false;
    if (s_noSaves) fileIndexFree();   // 1.2: guest: no chunk files
    else {
        fileIndexBuild(seed);   // 1.1: which chunk files exist (see fileMayExist)
        fatWarmUp();            // 1.1: see fatWarmUp
    }
#ifndef MC_EMULATOR
    {   // 1.2.2: RAM cache size: on a DSi a quarter of the free RAM, at most 2 MB; on a DS only 8 chunks, and only with RAM to spare
        const long freeKB = (long)Prof::freeRamKB();
        long kb = isDSiMode() ? (freeKB / 4 < 2048 ? freeKB / 4 : 2048) : (freeKB > 1200 ? 96 : 0);
        cacheCap = (int)(kb * 1024 / CACHE_BYTES);
        if (cacheCap > CACHE_MAX) cacheCap = CACHE_MAX;
        if (cacheCap < 4) cacheCap = 0;
    }
#endif

    for (int i = 0; i < maxChunks; i++) {
        chunks[i] = nullptr;
        slotUsed[i] = false;
        wasComplete[i] = false;
        awaitingLoad[i] = false;
        loadingBiome[i] = false;
        borderRefreshPending[i] = false;
    }

    centerIndex = -1;
    lastUsedChunk = nullptr;

    fillPending = windowRadius > 1;   // el resto de la ventana se pide en el primer update tras terminar el 3 x 3
    for (int dx = -1; dx <= 1; dx++) {
        for (int dz = -1; dz <= 1; dz++) {
            int slot = findOrCreateSlot(startChunkX + dx, startChunkZ + dz);
            if (dx == 0 && dz == 0) {
                centerIndex = slot;
            }
        }
    }
}

void ChunkManager::applyMode(int mode) {
    activeMode = mode;
    windowRadius = WorldConfig::radiusForMode(mode);
    windowSide = 2 * windowRadius + 1;
    windowCount = windowCountFor(windowRadius);
    WorldConfig::setChunkMode(windowRadius, mode == 0 ? 1 : (mode == 1 ? 3 : 4), 1);   // dsi: 4 columnas por cuadro con el mismo tiempo que ds (el doble estiraba los cuadros)
}

int ChunkManager::setChunkMode(int mode) {
    if (mode < 0) mode = 0;
    if (mode > poolMode) mode = poolMode;
    if (mode == activeMode) return mode;
    applyMode(mode);
    forceRecenter = true;   // next update: the targets of the new window, nearest first (see recX)
    return mode;
}

ChunkManager::~ChunkManager() {
    // chunks[] y la cola de guardado apuntan dentro del pool: se borra solo el pool
    finishCurrentSave();   // 1.1: never leave a chunk file half written
    cancelLoad();
    for (int k = 0; k < cacheCount; k++) delete[] cache[k].data;   // 1.2.2: unsaved (saveModifiedChunks wrote them if the game saved)
    cacheCount = 0;
    fileIndexFree();
    for (int p = 0; p < poolCount; p++) {
        delete pool[p];
    }
}

// floor((worldPos + SIZE_X / 2) / SIZE_X) without calling floorf and without a float divide/multiply:
// truncate once, fix the sign only for negative values (checked on the float's sign bit, so positives pay no soft-float compare),
// then an arithmetic shift does the floor division by 8.
MC_HOT int ChunkManager::worldToChunkCoord(float worldPos) const {
    static_assert(WorldConfig::SIZE_X == 8 && WorldConfig::SIZE_Z == 8, "worldToChunkCoord assumes 8 x 8 chunks (shift by 3)");
    const float a = worldPos + (float)(WorldConfig::SIZE_X / 2);
    int i = (int)a;                                   // truncates toward zero
    u32 bits;
    __builtin_memcpy(&bits, &a, sizeof(bits));
    if ((bits >> 31) && (float)i != a) i--;           // negative and not already an integer: truncation rounded up, step down
    return i >> 3;                                    // arithmetic shift = floor(i / 8)
}

MC_HOT int ChunkManager::findSlot(int cx, int cz) const {
    const int key = ((cx & 15) << 4) | (cz & 15);
    const int hint = chunkLookup[key];
    if (hint < maxChunks && slotUsed[hint] && chunkPosX[hint] == cx && chunkPosZ[hint] == cz) return hint;
    SlotMiss& m = slotMiss[key];
    if (m.version == slotVersion && m.cx == cx && m.cz == cz) return -1;   // 1.1: known to be missing, nothing changed since
    for (int i = 0; i < maxChunks; i++) {
        if (slotUsed[i] && chunkPosX[i] == cx && chunkPosZ[i] == cz) {
            chunkLookup[key] = (unsigned char)i;
            return i;
        }
    }
    m.cx = cx; m.cz = cz; m.version = slotVersion;
    return -1;
}

Chunk* ChunkManager::acquireChunk(int cx, int cz) {
    for (int attempt = 0; attempt < 2; attempt++) {
        for (int p = 0; p < poolCount; p++) {
            if (!poolInUse[p]) {
                poolInUse[p] = true;
                pool[p]->~Chunk();                 // libera sus display lists
                new (pool[p]) Chunk(cx, cz, seed); // reusa la MISMA memoria
                return pool[p];
            }
        }
        flushOnePendingSave(); // no hay libres: se guarda uno ya y se reutiliza
    }
    return nullptr;
}

void ChunkManager::releaseChunk(Chunk* c) {
    if (lastUsedChunk == c) lastUsedChunk = nullptr;
    if (lastLightChunk == c) lastLightChunk = nullptr;
    for (int p = 0; p < poolCount; p++) {
        if (pool[p] == c) {
            poolInUse[p] = false;
            c->freeDisplayLists();
            return;
        }
    }
}

void ChunkManager::cancelLoad() {
    if (loadSlot < 0) return;
    fclose((FILE*)loadFile);
    loadFile = nullptr;
    loadSlot = -1;
}

void ChunkManager::stepLoad() {
    PROFSTEP("load: read");
    const int i = loadSlot;
    const bool ok = chunks[i]->readLoadPiece(loadFile, loadPiece);
    loadPiece++;
    if (ok && loadPiece < Chunk::LOAD_PIECES) return;
    const bool blocksOk = ok || loadPiece > 2;   // a short read in the metadata piece (old files) keeps the blocks
    cancelLoad();
    if (blocksOk && chunks[i]->finishLoad(loadName, ok)) {
        loadingBiome[i] = true;                 // awaitingLoad sigue en true hasta que termine
    } else {
        awaitingLoad[i] = false;                // archivo corto o danado: el chunk se genera de la semilla
    }
}

void ChunkManager::finishCurrentSave() {
    while (saveCur) stepPendingSave();
}

void ChunkManager::stepPendingSave() {
    PROFSTEP("chunk save");
    if (!saveCur) {
        if (pendingSaveCount <= 0) return;
        Chunk* c = pendingSaveChunks[--pendingSaveCount];
        if (!c->isGenerationComplete()) { releaseChunk(c); return; }   // never write an incomplete chunk (as saveToFile)
        char name[96];
        c->getSaveFilename(name);
        // rewritten in place when the file exists (see Chunk::saveToFile); a new file is created directly
        FILE* f = fileMayExist(c->getChunkX(), c->getChunkZ()) ? fopen(name, "r+b") : nullptr;
        if (!f) f = fopen(name, "wb");
        if (f) fileIndexAdd(c->getChunkX(), c->getChunkZ());
        if (!f) { releaseChunk(c); return; }
        saveCur = c; saveFile = f; savePiece = 0;
        return;
    }
    if (savePiece < Chunk::SAVE_PIECES && saveCur->writeSavePiece(saveFile, savePiece)) {
        savePiece++;
        return;
    }
    fclose((FILE*)saveFile);   // all pieces written (or a write failed, as saveToFile: the file stays as it is)
    if (!saveKeep) releaseChunk(saveCur);
    saveKeep = false;
    saveCur = nullptr; saveFile = nullptr;
}

bool ChunkManager::rescuePendingSave(int i) {
    const int cx = chunkPosX[i], cz = chunkPosZ[i];
    Chunk* r = nullptr;
    if (saveCur && saveCur->getChunkX() == cx && saveCur->getChunkZ() == cz) {
        r = saveCur;
        saveKeep = true;
        finishCurrentSave();   // the rest of a save already in pieces (rare: walking back within a few frames)
    } else {
        for (int k = pendingSaveCount - 1; k >= 0; k--) {
            Chunk* c = pendingSaveChunks[k];
            if (c->getChunkX() != cx || c->getChunkZ() != cz) continue;
            r = c;
            for (int j = k; j + 1 < pendingSaveCount; j++) pendingSaveChunks[j] = pendingSaveChunks[j + 1];
            pendingSaveCount--;
            break;
        }
    }
    if (!r) return false;
    releaseChunk(chunks[i]);   // the fresh object made for the slot (it was only waiting for its file)
    chunks[i] = r;             // still modified: saved again when it leaves the window
    r->restartLighting();
    awaitingLoad[i] = false;
    loadingBiome[i] = false;
    borderRefreshPending[i] = false;
    wasComplete[i] = false;    // its first heavy update refreshes the neighbours' borders
    slotVersion++;
    return true;
}

void ChunkManager::finishSavesOf(int cx, int cz) {
    if (saveCur && saveCur->getChunkX() == cx && saveCur->getChunkZ() == cz) finishCurrentSave();
    for (int k = pendingSaveCount - 1; k >= 0; k--) {
        Chunk* c = pendingSaveChunks[k];
        if (c->getChunkX() != cx || c->getChunkZ() != cz) continue;
        char name[96];
        c->getSaveFilename(name);
        if (c->saveToFile(name)) fileIndexAdd(c->getChunkX(), c->getChunkZ());
        for (int j = k; j + 1 < pendingSaveCount; j++) pendingSaveChunks[j] = pendingSaveChunks[j + 1];
        pendingSaveCount--;
        releaseChunk(c);
    }
}

void ChunkManager::flushOnePendingSave() {
    PROFSTEP("chunk save");
    if (saveCur) { finishCurrentSave(); return; }
    if (pendingSaveCount <= 0) return;
    pendingSaveCount--;
    Chunk* toSave = pendingSaveChunks[pendingSaveCount];
    char oldFilename[96];
    toSave->getSaveFilename(oldFilename);
    if (toSave->saveToFile(oldFilename)) fileIndexAdd(toSave->getChunkX(), toSave->getChunkZ());
    else saveFailures++;
    releaseChunk(toSave);
}

int ChunkManager::findOrCreateSlot(int cx, int cz, const int* protectX, const int* protectZ, int protectCount) {
    // Si ya existe, retornamos su índice
    for (int i = 0; i < maxChunks; i++) {
        if (slotUsed[i] && chunkPosX[i] == cx && chunkPosZ[i] == cz) {
            return i;
        }
    }

    // Buscamos un slot libre
    for (int i = 0; i < maxChunks; i++) {
        if (!slotUsed[i]) {
            chunks[i] = acquireChunk(cx, cz);
            if (!chunks[i]) return -1;

            chunkPosX[i] = cx;
            chunkPosZ[i] = cz;
            slotUsed[i] = true;
            slotVersion++;

            // La carga de archivo se ENCOLA, no ocurre aquí — evita
            // ráfagas de varias aperturas de archivo en el mismo frame
            if (pendingLoadCount < maxChunks) {
                pendingLoadSlots[pendingLoadCount] = i;
                pendingLoadCount++;
		awaitingLoad[i] = true; loadingBiome[i] = false; 
		borderRefreshPending[i] = false;
            }

            return i;
        }
    }

    // No hay slots libres: liberamos el chunk cargado más lejano del
    // nuevo centro (cx, cz), asumiendo que ya no es vecino relevante
    int farthestIndex = -1;
    int farthestDistSq = -1;

    for (int i = 0; i < maxChunks; i++) {
        if (i == centerIndex) continue;

        bool isProtected = false;
        for (int p = 0; p < protectCount; p++) {
            if (chunkPosX[i] == protectX[p] && chunkPosZ[i] == protectZ[p]) { isProtected = true; break; }
        }
        if (isProtected) continue;

        int ddx = chunkPosX[i] - cx;
        int ddz = chunkPosZ[i] - cz;
        int distSq = ddx * ddx + ddz * ddz;

        if (distSq > farthestDistSq) {
            farthestDistSq = distSq;
            farthestIndex = i;
        }
    }

    if (farthestIndex == -1) return -1;
    if (farthestIndex == loadSlot) cancelLoad();   // 1.1: its file was being read in pieces

    if (lastUsedChunk == chunks[farthestIndex]) {
        lastUsedChunk = nullptr;
    }
    if (lastLightChunk == chunks[farthestIndex]) {
        lastLightChunk = nullptr;
    }

    // Si tiene cambios sin guardar, el guardado real se DIFIERE (cola
    // de abajo, uno por frame) en vez de escribirse acá mismo — evitar
    // ráfagas de varias escrituras de archivo en el mismo frame,
    // mismo motivo que ya tiene la cola de carga.
#ifdef MC_EMULATOR
    const bool keepIt = false;   // emulator edition: nothing is saved, so a modified chunk that leaves the window is regenerated when it comes back
#else
    const bool keepIt = chunks[farthestIndex]->isModified() && !s_noSaves;
#endif
    if (keepIt && cachePut(chunks[farthestIndex])) {   // 1.2.2: into the RAM cache, written later at a quiet moment
        releaseChunk(chunks[farthestIndex]);
    } else if (keepIt && pendingSaveCount < maxChunks) {
        pendingSaveChunks[pendingSaveCount++] = chunks[farthestIndex];
    } else {
        releaseChunk(chunks[farthestIndex]);
    }

    // El chunk nuevo se crea YA (barato, sin E/S) — igual que el
    // camino de slot libre, arranca a generar terreno fresco de
    // inmediato mientras su archivo guardado (si existe) se carga
    // más adelante, en cola, sin bloquear este frame.
    chunks[farthestIndex] = acquireChunk(cx, cz);
    if (!chunks[farthestIndex]) { slotUsed[farthestIndex] = false; slotVersion++; return -1; }

    if (pendingLoadCount < maxChunks) {
        pendingLoadSlots[pendingLoadCount] = farthestIndex;
        pendingLoadCount++;
        awaitingLoad[farthestIndex] = true; loadingBiome[farthestIndex] = false;
        borderRefreshPending[farthestIndex] = false;
    }

    chunkPosX[farthestIndex] = cx;
    chunkPosZ[farthestIndex] = cz;
    wasComplete[farthestIndex] = false;
    slotVersion++;

    return farthestIndex;
}

void ChunkManager::update(float playerX, float playerZ) {
    auto needsHeavyWork = [this](int i) {
	if (awaitingLoad[i]) return false;
        return !chunks[i]->isGenerationComplete() || chunks[i]->isCacheRecalcPending() || chunks[i]->isInitialSkyLightPending() || chunks[i]->isEmitterReseedPending();
    };
    if (centerIndex >= 0) {
        int ccx = chunkPosX[centerIndex];
        int ccz = chunkPosZ[centerIndex];
        for (int i = 0; i < maxChunks; i++) {
            if (!slotUsed[i]) continue;
            int dx = chunkPosX[i] - ccx;
            int dz = chunkPosZ[i] - ccz;
            chunks[i]->setInWindow(cellInWindow(dx, dz, windowRadius));   // display lists: only the host's own window (the guest's is not drawn)
        }
    }

    if (loadSlot >= 0) {
        stepLoad();
    } else if (pendingLoadCount > 0) {
        pendingLoadCount--;
        int i = pendingLoadSlots[pendingLoadCount];

        if (slotUsed[i] && loadFromCache(i)) {
            // 1.2.2: back from the RAM cache, nothing to read
        } else if (slotUsed[i] && rescuePendingSave(i)) {
            // 1.2: back from the save queue, nothing to read
        } else if (slotUsed[i]) {
            finishSavesOf(chunkPosX[i], chunkPosZ[i]);   // 1.1: walking back to a chunk whose save is still in pieces
            Chunk::getSaveFilenameFor(chunkPosX[i], chunkPosZ[i], seed, loadName);
            FILE* f = nullptr;
            if (fileMayExist(chunkPosX[i], chunkPosZ[i])) { PROFSTEP("load: open"); f = fopen(loadName, "rb"); }
            if (f) {   // 1.1: read in pieces over the next frames (stepLoad); bioma y colores se calculan despues, repartidos (abajo)
                loadSlot = i; loadFile = f; loadPiece = 0;
            } else {
                awaitingLoad[i] = false;                // sin archivo: el chunk se genera de la semilla
            }
        }
    }

    if (saveCur || pendingSaveCount > 0) stepPendingSave();
    else if (cacheCount > 0) {   // 1.2.2: one cached chunk to the SD card at a quiet moment (or steadily when the cache fills up)
        if (cacheWriteWait > 0) cacheWriteWait--;
        const bool high = cacheCount * 4 >= cacheCap * 3;
        if (cacheWriteWait == 0 && loadSlot < 0 && (quietNow || high)) {
            cacheWriteOne();
            cacheWriteWait = quietNow ? 30 : 60;
        }
    }

    // Cuántos chunks distintos reciben su turno normal de trabajo
    // este frame — 1 es muy lento en total, 9 (todos) causa los
    // picos originales. Ajustable a prueba y error.
    const int MAX_CONCURRENT_HEAVY_CHUNKS = Chunk::heavyBudgetBoosted() ? 5 : 3;   // 1.1: more chunks when the frame has spare time

    int processedHeavy = 0;
    Chunk::beginHeavyFrame();
    Caves::beginFrame();

    // 1.1: in an iteration that neither draws nor ticks, part of the heavy time (up to 5 ms, counted in the heavy budget) builds the first
    // display lists of the nearest finished chunk, so it appears sooner (and the hole where it is not drawn yet closes sooner)
    if (Chunk::heavyBudgetBoosted() && !Governor::skipHeavy()) {
        const int ccx = centerIndex >= 0 ? chunkPosX[centerIndex] : 0;
        const int ccz = centerIndex >= 0 ? chunkPosZ[centerIndex] : 0;
        int best = -1, bestKey = 0x7FFFFFFF;
        for (int i = 0; i < maxChunks; i++) {
            if (!slotUsed[i] || !chunks[i]->wantsFirstBuild()) continue;
            const int key = priorityKey(chunkPosX[i] - ccx, chunkPosZ[i] - ccz);
            if (key < bestKey) { bestKey = key; best = i; }
        }
        if (best >= 0) {
            PROFSTEP("list prebuild");
            PROF(Prof::DL_REBUILD);
            Chunk::beginRebuildWindow(33514u * 5);
            chunks[best]->prebuildDisplayList(this);
        }
    }

    // Un chunk recien leido del disco termina su bioma/colores en varios cuadros (el mas cercano primero); los demas esperan su turno
    if (!Governor::skipHeavy()) {
        const int ccx = centerIndex >= 0 ? chunkPosX[centerIndex] : 0;
        const int ccz = centerIndex >= 0 ? chunkPosZ[centerIndex] : 0;
        int best = -1, bestKey = 0x7FFFFFFF;
        for (int i = 0; i < maxChunks; i++) {
            if (!slotUsed[i] || !loadingBiome[i]) continue;
            const int ddx = chunkPosX[i] - ccx, ddz = chunkPosZ[i] - ccz;
            const int key = ddx * ddx + ddz * ddz;
            if (key < bestKey) { bestKey = key; best = i; }
        }
        if (best >= 0 && chunks[best]->continueLoad()) {
            loadingBiome[best] = false;
            awaitingLoad[best] = false;
            chunks[best]->beginFullFaceCacheRecalc();
        }
    }

    // Primero los chunks más cercanos al jugador: al llegar a terreno nuevo, el de debajo de los pies se completa antes que los del borde
    // de la ventana (antes se rotaba entre todos por igual y con 25 chunks el de los pies tardaba mucho)
    int heavyOrder[CAP_CHUNKS], heavyKey[CAP_CHUNKS], heavyCount = 0;
    {
        const int ccx = centerIndex >= 0 ? chunkPosX[centerIndex] : 0;
        const int ccz = centerIndex >= 0 ? chunkPosZ[centerIndex] : 0;
        for (int i = 0; i < maxChunks; i++) {
            if (!slotUsed[i] || !needsHeavyWork(i)) continue;
            const int ddx = chunkPosX[i] - ccx, ddz = chunkPosZ[i] - ccz;
            int key;
            if (cellInWindow(ddx, ddz, windowRadius)) key = priorityKey(ddx, ddz);
            else if ((key = guestWindowKey(chunkPosX[i], chunkPosZ[i])) >= 0) {   // 1.2: a guest's window, nearest to its guest first
            } else continue;   // 1.1: chunks kept outside the window (smaller mode) wait
            int p = heavyCount++;
            while (p > 0 && heavyKey[p - 1] > key) { heavyKey[p] = heavyKey[p - 1]; heavyOrder[p] = heavyOrder[p - 1]; p--; }
            heavyKey[p] = key; heavyOrder[p] = i;
        }
    }

    // 1.1.2: the chunk that owns the shared lake table goes first, wherever it is in the order (even outside the window), so it writes
    // its lake and frees the table. Before, when the 3-5 nearest unfinished chunks were all waiting for it and it was not among them (or
    // a recentre had left it outside the window), it never got a turn and the world never finished loading (most likely in the dsi
    // window, with many chunks in the lake phase at once).
    int ownerSlot = -1;
    if (const Chunk* owner = Chunk::lakeOwner()) {
        for (int i = 0; i < maxChunks; i++) if (slotUsed[i] && chunks[i] == owner) { ownerSlot = i; break; }
        if (ownerSlot >= 0 && !Governor::skipHeavy() && Chunk::heavyBudgetLeft()) {
            Chunk::takeLakeWait();
            chunks[ownerSlot]->update(this);
            processedHeavy++;
        }
    }

    for (int k = 0; k < heavyCount; k++) {
        int i = heavyOrder[k];
        if (i == ownerSlot) continue;   // already had its turn above
        if (processedHeavy >= MAX_CONCURRENT_HEAVY_CHUNKS || Governor::skipHeavy()) continue;   // Governor: tras un cuadro lento se salta el trabajo pesado
        if (!Chunk::heavyBudgetLeft()) break;

        Chunk::takeLakeWait();
        chunks[i]->update(this);
        if (!Chunk::takeLakeWait()) processedHeavy++;   // 1.1.2: a chunk that only waited for the lake table does not use a turn

        bool isCompleteNow = chunks[i]->isGenerationComplete();
        if (isCompleteNow && !wasComplete[i]) {
            int cx = chunkPosX[i];
            int cz = chunkPosZ[i];

            int neighborOffsets[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
            for (int n = 0; n < 4; n++) {
                for (int j = 0; j < maxChunks; j++) {
                    if (slotUsed[j] &&
                        chunkPosX[j] == cx + neighborOffsets[n][0] &&
                        chunkPosZ[j] == cz + neighborOffsets[n][1] &&
                        chunks[j]->isGenerationComplete()) {
                        borderRefreshPending[j] = true;   // antes: los 4 vecinos de golpe en este cuadro (~9 ms cada uno)
                    }
                }
            }
        }
        wasComplete[i] = isCompleteNow;
    }

    if (!Governor::skipHeavy()) continueSkyFlood();

    // Un vecino por cuadro (28 columnas, ~9 ms). Varias terminaciones seguidas sobre el mismo vecino se resuelven con un solo recálculo.
    if (!Governor::skipHeavy()) {
        int j = heavyWorkRotationStart % maxChunks;   // 1.1: the same order as (start + k) % maxChunks, one division per frame
        if (j < 0) j += maxChunks;
        for (int k = 0; k < maxChunks; k++, j = (j + 1 == maxChunks) ? 0 : j + 1) {
            if (!slotUsed[j] || !borderRefreshPending[j]) continue;
            if (chunks[j]->isGenerationComplete()) {
                PROFSTEP("neighbors");
                if (chunks[j]->refreshBorderFaces(this, 7)) borderRefreshPending[j] = false;   // 7 columnas por cuadro (antes las 28 de golpe: ~12-19 ms)
                break;
            }
            borderRefreshPending[j] = false;
        }
    }

    // Chunks SIN trabajo pesado (ya completos, sin recálculo
    // pendiente) igual reciben su update normal, es barato
    {
    PROFSTEP("light updates");   // 1.1: named for the spike log
    for (int i = 0; i < maxChunks; i++) {
        if (!slotUsed[i]) continue;
        if (needsHeavyWork(i)) continue; // ya se procesó arriba si le tocaba
        // Un chunk que espera su carga no cuenta como "con trabajo pesado" (needsHeavyWork da false), pero tampoco es un chunk terminado: llamarle
        // update acá lo hacía generar columnas fuera del presupuesto, uno por chunk nuevo (3 al cruzar un borde: cuadros de 38 a 50 ms)
        if (awaitingLoad[i]) continue;

        chunks[i]->update(this);
        wasComplete[i] = chunks[i]->isGenerationComplete();
    }
    }

    heavyWorkRotationStart = (heavyWorkRotationStart + 1) % maxChunks;

    // Histéresis: en vez de recentrar apenas el chunk "matemático" del
    // jugador cambia (que puede oscilar frame a frame si está parado
    // justo en el límite entre dos chunks), solo recentramos cuando el
    // jugador se alejó claramente del centro actual — más de medio
    // chunk MÁS un margen. Evita el parpadeo de expulsar/recrear
    // chunks en cadena al caminar justo sobre un borde.
    const float RECENTER_MARGIN = 1.0f;

    bool needsRecenter = (centerIndex == -1) || forceRecenter;
    forceRecenter = false;
    if (fillPending && isGenerationComplete()) {   // el 3 x 3 inicial ya está: se crea el resto de la ventana (ya con el juego en marcha)
        fillPending = false;
        needsRecenter = true;
    }
    if (!needsRecenter) {
        float currentCenterX = chunkPosX[centerIndex] * WorldConfig::SIZE_X;
        float currentCenterZ = chunkPosZ[centerIndex] * WorldConfig::SIZE_Z;
        needsRecenter = fabsf(playerX - currentCenterX) > (WorldConfig::SIZE_X / 2.0f + RECENTER_MARGIN) ||
                        fabsf(playerZ - currentCenterZ) > (WorldConfig::SIZE_Z / 2.0f + RECENTER_MARGIN);
    }

    if (needsRecenter) {
        PROFSTEP("recenter");   // 1.1: named, so the spike log shows what a window move costs (evictions, new chunk objects)
        int playerChunkX = worldToChunkCoord(playerX);
        int playerChunkZ = worldToChunkCoord(playerZ);

        // Calculamos las posiciones objetivo ANTES de pedir ninguna, así ningún findOrCreateSlot individual puede expulsar un chunk que otra
        // va a necesitar dentro de este mismo recentrado. 1.1: sorted nearest first and created a few per frame (below), not all at once
        int idx = 0;
        for (int dx = -windowRadius; dx <= windowRadius; dx++) {
            for (int dz = -windowRadius; dz <= windowRadius; dz++) {
                if (!cellInWindow(dx, dz, windowRadius)) continue;   // dsi: no corners
                const int key = priorityKey(dx, dz);
                int p = idx++;
                while (p > 0) {
                    const int qx = recX[p - 1] - playerChunkX, qz = recZ[p - 1] - playerChunkZ;
                    if (priorityKey(qx, qz) <= key) break;
                    recX[p] = recX[p - 1]; recZ[p] = recZ[p - 1]; p--;
                }
                recX[p] = playerChunkX + dx;
                recZ[p] = playerChunkZ + dz;
            }
        }
        // 1.2: then each guest's window (the cells not already in the host's or an earlier guest's), nearest to its guest first
        for (int g = 0; g < 3; g++) {
            if (!guestOn[g]) continue;
            const int gEnd = idx;
            for (int dx = -windowRadius; dx <= windowRadius; dx++) {
                for (int dz = -windowRadius; dz <= windowRadius; dz++) {
                    if (!cellInWindow(dx, dz, windowRadius)) continue;
                    const int tx = guestCX[g] + dx, tz = guestCZ[g] + dz;
                    if (cellInWindow(tx - playerChunkX, tz - playerChunkZ, windowRadius)) continue;
                    bool dup = false;
                    for (int h = 0; h < g && !dup; h++) if (guestOn[h] && cellInWindow(tx - guestCX[h], tz - guestCZ[h], windowRadius)) dup = true;
                    if (dup) continue;
                    if (idx >= CAP_CHUNKS) break;
                    const int key = dx * dx + dz * dz;
                    int p = idx++;
                    while (p > gEnd) {
                        const int qx = recX[p - 1] - guestCX[g], qz = recZ[p - 1] - guestCZ[g];
                        if (qx * qx + qz * qz <= key) break;
                        recX[p] = recX[p - 1]; recZ[p] = recZ[p - 1]; p--;
                    }
                    recX[p] = tx; recZ[p] = tz;
                }
            }
        }
        recCount = idx;
        recNext = 0;
        recCX = playerChunkX;
        recCZ = playerChunkZ;
    }

    // 1.1: a window move used to evict and create every new chunk in one frame (5 in ds mode, 7 in dsi: recenter 11 to 48 ms). Now at most
    // MAX_NEW_PER_FRAME new chunk objects per frame, nearest first; chunks already loaded cost nothing. A new chunk does not force a queued
    // save through in the same frame (8 to 10 ms) unless it is next to the player: it waits until the save queue frees a pool object.
    if (recNext < recCount) {
        PROFSTEP("recenter");
        const int MAX_NEW_PER_FRAME = 2;
        int created = 0;
        while (recNext < recCount) {
            const int tx = recX[recNext], tz = recZ[recNext];
            int slot = findSlot(tx, tz);
            if (slot < 0) {
                if (created >= MAX_NEW_PER_FRAME) break;
                const int ddx = tx - recCX, ddz = tz - recCZ;
                if (ddx * ddx + ddz * ddz > 2 && (saveCur || pendingSaveCount > 0)) {
                    bool freeObject = false;
                    for (int q = 0; q < poolCount; q++) if (!poolInUse[q]) { freeObject = true; break; }
                    if (!freeObject) break;
                }
                slot = findOrCreateSlot(tx, tz, recX, recZ, recCount);
                created++;
            }
            if (tx == recCX && tz == recCZ) centerIndex = slot;
            recNext++;
        }
    }
}

bool ChunkManager::nearChunksPending() const {
    if (centerIndex < 0) return true;
    const int ccx = chunkPosX[centerIndex], ccz = chunkPosZ[centerIndex];
    for (int dx = -1; dx <= 1; dx++)
        for (int dz = -1; dz <= 1; dz++) {
            const int s = findSlot(ccx + dx, ccz + dz);
            if (s < 0 || (!chunks[s]->hasBuiltDisplayList() && !chunks[s]->isFarInSmart())) return true;   // 1.1: far terrain on purpose counts as ready
        }
    return false;
}

void ChunkManager::setSkylightSubtract(int v) {
    // 1.2.2: the far terrain's value is a static of Chunk, so it is set even when this manager already has v. A new manager starts at 0
    // (day): entering a world at day after leaving one at night returned here early and the far terrain kept the night value
    Chunk::setLodSkySubtract(v);
    if (v == skylightSubtract) return;
    skylightSubtract = v;
    for (int i = 0; i < maxChunks; i++) {
        if (slotUsed[i]) chunks[i]->markLightDirty();
    }
}

Chunk* ChunkManager::getChunkAt(float worldX, float worldZ) const {
    int cx = worldToChunkCoord(worldX);
    int cz = worldToChunkCoord(worldZ);

    if (lastUsedChunk && lastUsedChunkX == cx && lastUsedChunkZ == cz) {
        return lastUsedChunk;
    }

    const int s = findSlot(cx, cz);
    if (s < 0) return nullptr;
    lastUsedChunk = chunks[s];
    lastUsedChunkX = cx;
    lastUsedChunkZ = cz;
    return chunks[s];
}

bool ChunkManager::isGenerationComplete() const {
    const int ccx = centerIndex >= 0 ? chunkPosX[centerIndex] : 0;
    const int ccz = centerIndex >= 0 ? chunkPosZ[centerIndex] : 0;
    for (int i = 0; i < maxChunks; i++) {
        if (!slotUsed[i] || chunks[i]->isGenerationComplete()) continue;
        // 1.1: a chunk left outside the window gets no heavy work (update) until the window comes back to it, so it must not count here.
        // A saved world whose player is far from the start chunk recentres the window on the loading screen and left a few unfinished
        // chunks of the first window in the spare slots: the loading screen then waited for them forever.
        if (centerIndex >= 0 && !cellInWindow(chunkPosX[i] - ccx, chunkPosZ[i] - ccz, windowRadius)) continue;
        return false;
    }
    return true;
}

bool ChunkManager::isNearComplete(int radius) const {
    if (centerIndex < 0) return false;
    const int ccx = chunkPosX[centerIndex], ccz = chunkPosZ[centerIndex];
    for (int dx = -radius; dx <= radius; dx++)
        for (int dz = -radius; dz <= radius; dz++) {
            const int s = findSlot(ccx + dx, ccz + dz);
            if (s < 0 || !chunks[s]->isGenerationComplete()) return false;
        }
    return true;
}

int ChunkManager::loadPercent(int radius) const {
    const int ccx = centerIndex >= 0 ? chunkPosX[centerIndex] : 0;
    const int ccz = centerIndex >= 0 ? chunkPosZ[centerIndex] : 0;
    if (radius >= 0) {   // hot respawn: the 3 x 3 the game waits for (a chunk not created yet counts as 0)
        int sum = 0, n = 0;
        for (int dx = -radius; dx <= radius; dx++)
            for (int dz = -radius; dz <= radius; dz++) {
                const int s = findSlot(ccx + dx, ccz + dz);
                sum += s >= 0 ? chunks[s]->progress256() : 0;
                n++;
            }
        return sum * 100 / (n * 256);
    }
    int sum = 0, n = 0;
    for (int i = 0; i < maxChunks; i++) {   // the same chunks as isGenerationComplete
        if (!slotUsed[i]) continue;
        if (centerIndex >= 0 && !cellInWindow(chunkPosX[i] - ccx, chunkPosZ[i] - ccz, windowRadius) && !chunks[i]->isGenerationComplete()) continue;
        sum += chunks[i]->progress256();
        n++;
    }
    return n ? sum * 100 / (n * 256) : 0;
}

bool ChunkManager::isSolidAt(float x, float y, float z) const {
    Chunk* c = getChunkAt(x, z);

    if (!c) return true;
    if (!c->isGenerationComplete()) return true;

    return c->isSolidAt(x, y, z);
}

void ChunkManager::drawAll(float playerX, float playerY, float playerZ, float lookDirX, float lookDirY, float lookDirZ) {
    {   // 1.1: remembered for the generation order (priorityKey)
        const float hl2 = lookDirX * lookDirX + lookDirZ * lookDirZ;
        if (hl2 > 0.01f) {
            const float inv = 1.0f / sqrtf(hl2);
            lastLookX = lookDirX * inv; lastLookZ = lookDirZ * inv;
            lastLookX8 = (int)(lastLookX * 256.0f); lastLookZ8 = (int)(lastLookZ * 256.0f);
        }
    }
    const float CHUNK_RADIUS = 6.0f;
    const float maxDist = WorldConfig::renderDistance() + CHUNK_RADIUS;
    const float maxDistSq = maxDist * maxDist;

    // Juntamos los índices de los chunks que van a dibujarse este
    // frame junto con su distancia al jugador, para poder ordenarlos
    // de más cerca a más lejos: así, si el presupuesto de polígonos
    // se llena a mitad de frame (chequeo dentro de Chunk::draw), lo
    // que se pierde son los chunks más LEJANOS, no bloques al azar
    // cerca del jugador.
    int drawOrder[CAP_CHUNKS];
    float drawDistSq[CAP_CHUNKS];
    int drawCount = 0;

    for (int i = 0; i < maxChunks; i++) {
        if (!slotUsed[i]) continue;
        if (!chunks[i]->isGenerationComplete()) continue;
        if (chunks[i]->isCacheRecalcPending() && !chunks[i]->hasBuiltDisplayList()) continue;

        float centerX = chunkPosX[i] * WorldConfig::SIZE_X;
        float centerZ = chunkPosZ[i] * WorldConfig::SIZE_Z;

        float dx = centerX - playerX;
        float dz = centerZ - playerZ;
        float distSq = dx * dx + dz * dz;

        if (distSq > maxDistSq) continue;

        // Para decidir INCLUSIÓN usamos distancia real al jugador
        // (arriba), pero para el ORDEN usamos distancia en grilla de
        // chunks al centro actual — son números enteros que solo
        // cambian en un recentrado real (ya protegido por histéresis),
        // así que el orden queda estable frame a frame y no se ve
        // afectado por el bamboleo normal de cámara/colisión, que es
        // lo que causaba que el chunk cortado por el presupuesto
        // cambiara sin ningún motivo real.
        int gdx = chunkPosX[i] - chunkPosX[centerIndex];
        int gdz = chunkPosZ[i] - chunkPosZ[centerIndex];
        float sortKey = (float)(gdx * gdx + gdz * gdz);

        drawOrder[drawCount] = i;
        drawDistSq[drawCount] = sortKey;
        drawCount++;
    }

    // Insertion sort por distancia ascendente — con máximo 9 chunks
    // no hace falta nada más elaborado.
    for (int a = 1; a < drawCount; a++) {
        int idx = drawOrder[a];
        float dist = drawDistSq[a];
        int b = a - 1;
        while (b >= 0 && drawDistSq[b] > dist) {
            drawOrder[b + 1] = drawOrder[b];
            drawDistSq[b + 1] = drawDistSq[b];
            b--;
        }
        drawOrder[b + 1] = idx;
        drawDistSq[b + 1] = dist;
    }

    // 1.1: cave culling. Breadth-first walk from the camera's section: a neighbour section is reached through a face only if the current
    // section links the face it was entered by to that face (Chunk::sectionConn), and never back against a direction already taken
    // (as Minecraft's RenderGlobal). Sections not reached are not drawn. Chunks without links yet count as open (all faces linked).
    u8 visMask[CAP_CHUNKS];
    {
        const int camCX = worldToChunkCoord(playerX), camCZ = worldToChunkCoord(playerZ);
        const int camY = (int)floorf(playerY + 1.5f);   // grid layer of the eye (world y = layer - 1, a block centred on its layer)
        const int startSlot = findSlot(camCX, camCZ);
        if (startSlot < 0 || camY < 0 || camY >= WorldConfig::SIZE_Y) {
            for (int i = 0; i < maxChunks; i++) visMask[i] = 0xFF;   // camera outside the world or its chunk: no culling
        } else {
            struct Node { u8 slot, sec; s8 entry; u8 dirs; };
            static Node queue[CAP_CHUNKS * Chunk::SECTIONS];
            u8 seen[CAP_CHUNKS];
            s8 nb[CAP_CHUNKS][4];   // 1.1: horizontal neighbour slots, looked up once per frame (-2 = not looked up yet, -1 = none)
            for (int i = 0; i < maxChunks; i++) { visMask[i] = 0; seen[i] = 0; nb[i][0] = nb[i][1] = nb[i][2] = nb[i][3] = -2; }
            static const int DX[6] = { 0, 0, 0, 0, -1, 1 }, DY[6] = { -1, 1, 0, 0, 0, 0 }, DZ[6] = { 0, 0, -1, 1, 0, 0 };
            int head = 0, tail = 0;
            const int startSec = camY >> 4;
            queue[tail++] = { (u8)startSlot, (u8)startSec, -1, 0 };
            seen[startSlot] |= (u8)(1 << startSec);
            while (head < tail) {
                const Node n = queue[head++];
                visMask[n.slot] |= (u8)(1 << n.sec);
                const u8* conn = chunks[n.slot]->sectionConn(n.sec);
                const int ncx = chunkPosX[n.slot], ncz = chunkPosZ[n.slot];
                for (int d = 0; d < 6; d++) {
                    if (n.dirs & (1 << (d ^ 1))) continue;                       // never back against a direction already taken
                    if (n.entry >= 0 && !(conn[n.entry] & (1 << d))) continue;  // no air path from the entry face to this one
                    const int sec = n.sec + DY[d];
                    if (sec < 0 || sec >= Chunk::SECTIONS) continue;
                    int slot = n.slot;
                    if (DX[d] || DZ[d]) {
                        s8& cached = nb[n.slot][d - 2];
                        if (cached == -2) cached = (s8)findSlot(ncx + DX[d], ncz + DZ[d]);
                        slot = cached;
                        if (slot < 0) continue;
                    }
                    if (seen[slot] & (1 << sec)) continue;
                    seen[slot] |= (u8)(1 << sec);
                    queue[tail++] = { (u8)slot, (u8)sec, (s8)(d ^ 1), (u8)(n.dirs | (1 << d)) };
                }
            }
        }
    }

    int vertBudget = 1 << 30; // 1.1: no fixed soft cap (it cut single bands out of far chunks); 1.1.2: set per chunk from the GPU's own count, below
    int rebuildBandBudget = Governor::skipHeavy() ? 0 : 64; // 64 ya no limita en la práctica: manda el presupuesto de tiempo; 0 = Governor salta las listas este cuadro
    Chunk::beginRebuildFrame();

    // 1.1.2: a live cap on what the GPU already holds this frame. The DS keeps at most 2048 polygons and 6144 vertices per frame and drops
    // everything sent after that (with the dsi window, max and stretched LOD walls the terrain alone could reach it: broken lines, and the
    // dropped items, particles... drawn after the terrain vanished). The geometry engine counts what it has kept so far (after clipping),
    // so before each chunk the vertex budget is what is left under VERT_LIMIT; the chunks go nearest first, so what is cut is the farthest
    // terrain, in the fog. The rebuilds still run (Chunk::draw does them before drawing). A cut also tells adaptDetail the GPU is full.
    const int VERT_LIMIT = 5500, POLY_LIMIT = 1850;   // room left for what comes after the terrain (items, particles, clouds, weather)
    bool capNoted = false;
    for (int k = 0; k < drawCount; k++) {
        int i = drawOrder[k];
        const int usedV = GFX_VERTEX_RAM_USAGE, usedP = GFX_POLYGON_RAM_USAGE;
        // 1.2: after the first cut nothing farther is drawn either: a smaller far chunk could still fit, and those gaps showed as holes
        vertBudget = (usedP > POLY_LIMIT || usedV >= VERT_LIMIT || Chunk::drawCutThisFrame()) ? 0 : VERT_LIMIT - usedV;
        if (vertBudget == 0 && !capNoted) { capNoted = true; Chunk::noteGpuCap(); }
        chunks[i]->setVisibleSections(visMask[i]);   // 1.1: cave culling
        chunks[i]->draw(playerX, playerY, playerZ, lookDirX, lookDirY, lookDirZ, this, &vertBudget, &rebuildBandBudget);
    }
}

void ChunkManager::refreshNeighborFace(float worldX, float worldY, float worldZ) const {
    Chunk* c = getChunkAt(worldX, worldZ);
    if (!c) return;

    int xi, yi, zi;
    if (!c->worldToGrid(worldX, worldY, worldZ, xi, yi, zi)) return;

    c->recomputeColumn(xi, zi, this);
}

Chunk* ChunkManager::getChunkByChunkCoord(int cx, int cz) const {
    if (lastLightChunk && lastLightChunkX == cx && lastLightChunkZ == cz) {
        return lastLightChunk;
    }
    const int s = findSlot(cx, cz);
    if (s < 0) return nullptr;
    lastLightChunk = chunks[s];
    lastLightChunkX = cx;
    lastLightChunkZ = cz;
    return chunks[s];
}

void ChunkManager::floodFillSkyLight(LightNode* seeds, int seedCount) const {
    static const int OFFSETS[6][3] = {
        {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}
    };

    // Chunks de 8 x 8: el chunk y la posición local salen con desplazamientos (floorDiv eran 12 divisiones por software en cada paso) y se
    // recuerda el último chunk consultado, porque casi todos los vecinos caen en el mismo
    static_assert(WorldConfig::SIZE_X == 8 && WorldConfig::SIZE_Z == 8, "floodFillSkyLight asume chunks de 8 x 8");
    int cacheCx = 0x7FFFFFFF, cacheCz = 0;
    Chunk* cacheChunk = nullptr;

    int head = 0, tail = 0;
    for (int s = 0; s < seedCount && tail < LIGHT_QUEUE_CAPACITY; s++) {
        lightQueue[tail++] = seeds[s];
    }

    int steps = 0;
    while (head != tail) {
        if (++steps > SKY_FLOOD_STEPS_PER_CALL) break; // tanda agotada: lo que queda se guarda abajo para los próximos cuadros
        LightNode node = lightQueue[head++];
        if (head >= LIGHT_QUEUE_CAPACITY) head = 0;

        if (node.level <= 1) continue;

        for (int d = 0; d < 6; d++) {
            int nx = node.bx + OFFSETS[d][0];
            int ny = node.by + OFFSETS[d][1];
            int nz = node.bz + OFFSETS[d][2];
            if (ny < 0 || ny >= WorldConfig::SIZE_Y) continue;

            int ncx = nx >> 3;   // piso, también con negativos (desplazamiento aritmético)
            int ncz = nz >> 3;
            Chunk* nc;
            if (ncx == cacheCx && ncz == cacheCz) {
                nc = cacheChunk;
            } else {
                nc = getChunkByChunkCoord(ncx, ncz);
                cacheCx = ncx; cacheCz = ncz; cacheChunk = nc;
            }
            if (!nc) continue;

            int lxi = nx & 7;
            int lzi = nz & 7;

            const unsigned nbFlags = blockTypeFlags()[(unsigned)nc->getBlockType(lxi, ny, lzi)];   // 1.1: one table read for both tests
            if (nbFlags & BTF_LIGHT_OPAQUE) continue;

            const int dimmed = (int)node.level - 1 - ((nbFlags & BTF_LIGHT_DIM) ? 3 : 0);
            if (dimmed <= 0) continue;
            u8 newLevel = (u8)dimmed;
            if (nc->getSkyLight(lxi, ny, lzi) >= newLevel) continue;

            nc->setSkyLight(lxi, ny, lzi, newLevel);

            int nextTail = (tail + 1) % LIGHT_QUEUE_CAPACITY;
            if (nextTail == head) continue;
            lightQueue[tail] = { nx, ny, nz, newLevel };
            tail = nextTail;
        }
    }

    // Lo que no alcanzó en esta tanda queda pendiente (si el pendiente se llena, se pierde, como antes con el corte)
    while (head != tail && skyPendingCount < LIGHT_QUEUE_CAPACITY) {
        skyPending[skyPendingCount++] = lightQueue[head];
        head = (head + 1) % LIGHT_QUEUE_CAPACITY;
    }
}

void ChunkManager::continueSkyFlood() const {
    if (skyPendingCount == 0) return;
    PROFSTEP("pending light");
    const int TAKE = 64;
    LightNode seeds[TAKE];
    int take = skyPendingCount < TAKE ? skyPendingCount : TAKE;
    for (int i = 0; i < take; i++) seeds[i] = skyPending[skyPendingCount - take + i];
    skyPendingCount -= take;
    floodFillSkyLight(seeds, take);   // lo que sobre vuelve a quedar pendiente
}

void ChunkManager::seedSkyRange(int bx, int bz, int yFrom, int yTo, int tdx, int tdz) const {
    if (yFrom < 0) yFrom = 0;
    if (yTo > WorldConfig::SIZE_Y) yTo = WorldConfig::SIZE_Y;
    if (yFrom >= yTo) return;
    static_assert(WorldConfig::SIZE_X == 8 && WorldConfig::SIZE_Z == 8, "seedSkyRange assumes 8 x 8 chunks");

    // 1.2: shifts instead of floorDiv (two software divisions per call)
    Chunk* c = getChunkByChunkCoord(bx >> 3, bz >> 3);
    if (!c) return;
    const int lxi = bx & 7, lzi = bz & 7;
    const Chunk* t = nullptr;
    int txi = 0, tzi = 0;
    if (tdx || tdz) {
        t = getChunkByChunkCoord((bx + tdx) >> 3, (bz + tdz) >> 3);
        if (!t) return;   // the flood could not enter it either
        txi = (bx + tdx) & 7; tzi = (bz + tdz) & 7;
    }

    LightNode seeds[WorldConfig::SIZE_Y];
    int n = 0;
    for (int y = yFrom; y < yTo; y++) {
        u8 lvl = c->getSkyLight(lxi, y, lzi);
        if (lvl <= 1) continue;
        if (t && (blockTypeFlags()[(unsigned)t->getBlockType(txi, y, tzi)] & BTF_LIGHT_OPAQUE)) continue;
        seeds[n++] = { bx, y, bz, lvl };
    }
    if (n) floodFillSkyLight(seeds, n);
}

void ChunkManager::propagateSkyColumn(float worldX, float worldZ) const {
    Chunk* c = getChunkAt(worldX, worldZ);
    if (!c) return;

    int xi, yi, zi;
    float topY = c->gridToWorldY(WorldConfig::SIZE_Y - 1);
    if (!c->worldToGrid(worldX, topY, worldZ, xi, yi, zi)) return;

    int bx = c->getChunkX() * WorldConfig::SIZE_X + xi;
    int bz = c->getChunkZ() * WorldConfig::SIZE_Z + zi;

    static const int OFFSETS[6][3] = {
        {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}
    };

    LightNode seeds[WorldConfig::SIZE_Y];
    int seedCount = 0;
    int relightCount = 0;
    int relightProbes = 0; // presupuesto de sondeos a vecinos, no de celdas
    bool blocked = false;
    int colLevel = 15;

    for (int y = WorldConfig::SIZE_Y - 1; y >= 0; y--) {
        if (!blocked && isLightOpaque(c->getBlockType(xi, y, zi))) {
            blocked = true;
        }

        if (!blocked) {
            colLevel -= lightDim(c->getBlockType(xi, y, zi));   // agua y hielo oscurecen
            if (colLevel < 0) colLevel = 0;
            c->setSkyLight(xi, y, zi, (u8)colLevel);
            seeds[seedCount++] = { bx, y, bz, (u8)colLevel };
        } else {
            u8 oldLevel = c->getSkyLight(xi, y, zi);
            if (oldLevel > 0) {
                c->setSkyLight(xi, y, zi, 0);

                if (relightProbes < MAX_FLOOD_STEPS_PER_CALL) {
                    for (int d = 0; d < 6; d++) {
                        relightProbes++;
                        int nx = bx + OFFSETS[d][0];
                        int ny = y + OFFSETS[d][1];
                        int nz = bz + OFFSETS[d][2];
                        if (ny < 0 || ny >= WorldConfig::SIZE_Y) continue;

                        int ncx = floorDiv(nx, WorldConfig::SIZE_X);
                        int ncz = floorDiv(nz, WorldConfig::SIZE_Z);
                        Chunk* nc = getChunkByChunkCoord(ncx, ncz);
                        if (!nc) continue;

                        int lxi = nx - ncx * WorldConfig::SIZE_X;
                        int lzi = nz - ncz * WorldConfig::SIZE_Z;

                        u8 neighborLevel = nc->getSkyLight(lxi, ny, lzi);
                        if (neighborLevel > 0 && relightCount < LIGHT_QUEUE_CAPACITY) {
                            relightSeeds[relightCount++] = { nx, ny, nz, neighborLevel };
                        }
                    }
                }
            }
        }
    }

    floodFillSkyLight(seeds, seedCount);
    floodFillSkyLight(relightSeeds, relightCount);
}

void ChunkManager::relightNewAirCell(float worldX, float worldY, float worldZ) const {
    Chunk* c = getChunkAt(worldX, worldZ);
    if (!c) return;

    int xi, yi, zi;
    if (!c->worldToGrid(worldX, worldY, worldZ, xi, yi, zi)) return;

    int bx = c->getChunkX() * WorldConfig::SIZE_X + xi;
    int bz = c->getChunkZ() * WorldConfig::SIZE_Z + zi;

    static const int OFFSETS[6][3] = {
        {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}
    };

    u8 bestSky = 0, bestBlock = 0;
    for (int d = 0; d < 6; d++) {
        int nx = bx + OFFSETS[d][0];
        int ny = yi + OFFSETS[d][1];
        int nz = bz + OFFSETS[d][2];
        if (ny < 0 || ny >= WorldConfig::SIZE_Y) continue;

        int ncx = floorDiv(nx, WorldConfig::SIZE_X);
        int ncz = floorDiv(nz, WorldConfig::SIZE_Z);
        Chunk* nc = getChunkByChunkCoord(ncx, ncz);
        if (!nc) continue;

        int lxi = nx - ncx * WorldConfig::SIZE_X;
        int lzi = nz - ncz * WorldConfig::SIZE_Z;

        u8 s = nc->getSkyLight(lxi, ny, lzi);
        u8 bl = nc->getBlockLight(lxi, ny, lzi);
        if (s > bestSky) bestSky = s;
        if (bl > bestBlock) bestBlock = bl;
    }

    // "Heredar" del vecino más brillante, con el decaimiento normal
    // de -1, y desde ahí inundar hacia afuera con el mecanismo ya
    // existente — así la luz entra de costado por la nueva abertura,
    // no solo desde arriba.
    if (bestSky > 1) {
        u8 newLevel = bestSky - 1;
        if (c->getSkyLight(xi, yi, zi) < newLevel) {
            c->setSkyLight(xi, yi, zi, newLevel);
            LightNode seed = { bx, yi, bz, newLevel };
            floodFillSkyLight(&seed, 1);
        }
    }
    if (bestBlock > 1) {
        u8 newLevel = bestBlock - 1;
        if (c->getBlockLight(xi, yi, zi) < newLevel) {
            c->setBlockLight(xi, yi, zi, newLevel);
            LightNode seed = { bx, yi, bz, newLevel };
            floodFillBlockLight(&seed, 1);
        }
    }
}

void ChunkManager::removeSkyLightAt(float worldX, float worldY, float worldZ) const {
    Chunk* startChunk = getChunkAt(worldX, worldZ);
    if (!startChunk) return;

    int xi, yi, zi;
    if (!startChunk->worldToGrid(worldX, worldY, worldZ, xi, yi, zi)) return;

    u8 oldLevel = startChunk->getSkyLight(xi, yi, zi);
    if (oldLevel == 0) return;

    int bx = startChunk->getChunkX() * WorldConfig::SIZE_X + xi;
    int bz = startChunk->getChunkZ() * WorldConfig::SIZE_Z + zi;

    startChunk->setSkyLight(xi, yi, zi, 0);

    static const int OFFSETS[6][3] = {
        {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}
    };

    int head = 0, tail = 0;
    lightQueue[tail++] = { bx, yi, bz, oldLevel };
    int relightCount = 0;

    // 1.2: the column below lost the open sky. Its cells keep full sky light (15) only through this cell (light that spreads drops by
    // at least 1), so they go too. Before, they were equal to the removed level, so the removal took them as light sources and lit
    // everything again: a sealed room kept its sky light and darkened with the night instead of being dark.
    if (oldLevel == 15) {
        for (int y = yi - 1; y >= 0; --y) {
            if (startChunk->getSkyLight(xi, y, zi) != 15 || isLightOpaque(startChunk->getBlockType(xi, y, zi))) break;
            startChunk->setSkyLight(xi, y, zi, 0);
            lightQueue[tail++] = { bx, y, bz, 15 };
        }
    }

    int steps = 0;
    while (head != tail) {
        if (++steps > MAX_FLOOD_STEPS_PER_CALL * 4) break;   // 1.2: x4: a cut removal left cells at 0 (a sealed room or a column under a roof)
        LightNode node = lightQueue[head++];
        if (head >= LIGHT_QUEUE_CAPACITY) head = 0;

        for (int d = 0; d < 6; d++) {
            int nx = node.bx + OFFSETS[d][0];
            int ny = node.by + OFFSETS[d][1];
            int nz = node.bz + OFFSETS[d][2];
            if (ny < 0 || ny >= WorldConfig::SIZE_Y) continue;

            int ncx = floorDiv(nx, WorldConfig::SIZE_X);
            int ncz = floorDiv(nz, WorldConfig::SIZE_Z);
            Chunk* nc = getChunkByChunkCoord(ncx, ncz);
            if (!nc) continue;

            int lxi = nx - ncx * WorldConfig::SIZE_X;
            int lzi = nz - ncz * WorldConfig::SIZE_Z;

            u8 neighborLevel = nc->getSkyLight(lxi, ny, lzi);
            if (neighborLevel == 0) continue;

            if (neighborLevel < node.level) {
                nc->setSkyLight(lxi, ny, lzi, 0);

                int nextTail = (tail + 1) % LIGHT_QUEUE_CAPACITY;
                if (nextTail == head) continue;
                lightQueue[tail] = { nx, ny, nz, neighborLevel };
                tail = nextTail;
            } else if (relightCount < LIGHT_QUEUE_CAPACITY) {
                relightSeeds[relightCount++] = { nx, ny, nz, neighborLevel };
            }
        }
    }

    floodFillSkyLight(relightSeeds, relightCount);
}

// Núcleo compartido: inunda hacia afuera desde una o varias semillas
// ya escritas en el mundo con su nivel correcto, sin cruzar bloques
// opacos, sin sobrescribir nada que ya tenga luz igual o mayor. Lo
// usan tanto colocar una antorcha (1 semilla) como la fase 2 de
// removeBlockLight (varias semillas a la vez).
void ChunkManager::floodFillBlockLight(LightNode* seeds, int seedCount) const {
    static const int OFFSETS[6][3] = {
        {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}
    };

    // Igual que la del cielo: sin divisiones por software y recordando el último chunk (eran ~30 ms por cada 400 pasos)
    int cacheCx = 0x7FFFFFFF, cacheCz = 0;
    Chunk* cacheChunk = nullptr;

    int head = 0, tail = 0;
    for (int s = 0; s < seedCount && tail < LIGHT_QUEUE_CAPACITY; s++) {
        lightQueue[tail++] = seeds[s];
    }

    int steps = 0;
    while (head != tail) {
        if (++steps > MAX_FLOOD_STEPS_PER_CALL) break; // presupuesto agotado: cortar, no trabar
        LightNode node = lightQueue[head++];
        if (head >= LIGHT_QUEUE_CAPACITY) head = 0;

        if (node.level <= 1) continue;

        for (int d = 0; d < 6; d++) {
            int nx = node.bx + OFFSETS[d][0];
            int ny = node.by + OFFSETS[d][1];
            int nz = node.bz + OFFSETS[d][2];
            if (ny < 0 || ny >= WorldConfig::SIZE_Y) continue;

            int ncx = nx >> 3;
            int ncz = nz >> 3;
            Chunk* nc;
            if (ncx == cacheCx && ncz == cacheCz) {
                nc = cacheChunk;
            } else {
                nc = getChunkByChunkCoord(ncx, ncz);
                cacheCx = ncx; cacheCz = ncz; cacheChunk = nc;
            }
            if (!nc) continue; // vecino no cargado: se retoma si carga después

            int lxi = nx & 7;
            int lzi = nz & 7;

            if (isLightOpaque(nc->getBlockType(lxi, ny, lzi))) continue;

            u8 newLevel = node.level - 1;
            if (nc->getBlockLight(lxi, ny, lzi) >= newLevel) continue;

            nc->setBlockLight(lxi, ny, lzi, newLevel);

            int nextTail = (tail + 1) % LIGHT_QUEUE_CAPACITY;
            if (nextTail == head) continue; // cola llena (caso extremo): se descarta este nodo
            lightQueue[tail] = { nx, ny, nz, newLevel };
            tail = nextTail;
        }
    }
}

void ChunkManager::propagateBlockLight(float worldX, float worldY, float worldZ, u8 level) const {
    Chunk* startChunk = getChunkAt(worldX, worldZ);
    if (!startChunk) return;

    int xi, yi, zi;
    if (!startChunk->worldToGrid(worldX, worldY, worldZ, xi, yi, zi)) return;

    int bx = startChunk->getChunkX() * WorldConfig::SIZE_X + xi;
    int bz = startChunk->getChunkZ() * WorldConfig::SIZE_Z + zi;

    startChunk->setBlockLight(xi, yi, zi, level);

    LightNode seed = { bx, yi, bz, level };
    floodFillBlockLight(&seed, 1);
}

void ChunkManager::removeBlockLight(float worldX, float worldY, float worldZ) const {
    Chunk* startChunk = getChunkAt(worldX, worldZ);
    if (!startChunk) return;

    int xi, yi, zi;
    if (!startChunk->worldToGrid(worldX, worldY, worldZ, xi, yi, zi)) return;

    u8 oldLevel = startChunk->getBlockLight(xi, yi, zi);
    if (oldLevel == 0) return;

    int bx = startChunk->getChunkX() * WorldConfig::SIZE_X + xi;
    int bz = startChunk->getChunkZ() * WorldConfig::SIZE_Z + zi;

    startChunk->setBlockLight(xi, yi, zi, 0);

    static const int OFFSETS[6][3] = {
        {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}
    };

    // Fase 1: apagar todo lo que dependía de esta fuente, juntando de
    // paso los "bordes" (vecinos con luz propia independiente) como
    // semillas para la fase 2.
    int head = 0, tail = 0;
    lightQueue[tail++] = { bx, yi, bz, oldLevel };
    int relightCount = 0;

    int steps = 0;
    while (head != tail) {
        if (++steps > MAX_FLOOD_STEPS_PER_CALL) break;
        LightNode node = lightQueue[head++];
        if (head >= LIGHT_QUEUE_CAPACITY) head = 0;

        for (int d = 0; d < 6; d++) {
            int nx = node.bx + OFFSETS[d][0];
            int ny = node.by + OFFSETS[d][1];
            int nz = node.bz + OFFSETS[d][2];
            if (ny < 0 || ny >= WorldConfig::SIZE_Y) continue;

            int ncx = floorDiv(nx, WorldConfig::SIZE_X);
            int ncz = floorDiv(nz, WorldConfig::SIZE_Z);
            Chunk* nc = getChunkByChunkCoord(ncx, ncz);
            if (!nc) continue;

            int lxi = nx - ncx * WorldConfig::SIZE_X;
            int lzi = nz - ncz * WorldConfig::SIZE_Z;

            u8 neighborLevel = nc->getBlockLight(lxi, ny, lzi);
            if (neighborLevel == 0) continue;

            if (neighborLevel < node.level) {
                // Dependía de esta fuente: apagar y seguir la cadena.
                nc->setBlockLight(lxi, ny, lzi, 0);

                int nextTail = (tail + 1) % LIGHT_QUEUE_CAPACITY;
                if (nextTail == head) continue;
                lightQueue[tail] = { nx, ny, nz, neighborLevel };
                tail = nextTail;
            } else if (relightCount < LIGHT_QUEUE_CAPACITY) {
                // Tiene luz propia (de otra fuente): semilla para
                // re-propagar en la fase 2, sin tocarlo ahora.
                relightSeeds[relightCount++] = { nx, ny, nz, neighborLevel };
            }
        }
    }

    // Fase 2: re-inundar desde todos los bordes recolectados, de una
    // sola pasada (inundación multi-fuente).
    floodFillBlockLight(relightSeeds, relightCount);
}

// ---- 1.2.2: RAM cache of modified chunks (see ChunkManager.h) ----
int ChunkManager::cacheFind(int cx, int cz) const {
    for (int k = 0; k < cacheCount; k++) if (cache[k].cx == cx && cache[k].cz == cz) return k;
    return -1;
}

void ChunkManager::cacheDrop(int k) {
    delete[] cache[k].data;
    for (int j = k; j + 1 < cacheCount; j++) cache[j] = cache[j + 1];   // oldest first stays first
    cacheCount--;
}

bool ChunkManager::cachePut(Chunk* c) {
    if (cacheCap == 0 || Mp::active() || !c->isGenerationComplete()) return false;
    const int old = cacheFind(c->getChunkX(), c->getChunkZ());
    if (old >= 0) cacheDrop(old);
    if (cacheCount >= cacheCap) return false;
    u8* d = new (std::nothrow) u8[CACHE_BYTES];
    if (!d) return false;
    memcpy(d, c->rawBlocks(), Chunk::RAW_BLOCKS);
    memcpy(d + Chunk::RAW_BLOCKS, c->rawMeta(), Chunk::RAW_META);
    cache[cacheCount].cx = c->getChunkX();
    cache[cacheCount].cz = c->getChunkZ();
    cache[cacheCount].data = d;
    cacheCount++;
    return true;
}

bool ChunkManager::loadFromCache(int i) {
    const int k = cacheFind(chunkPosX[i], chunkPosZ[i]);
    if (k < 0) return false;
    memcpy(chunks[i]->rawBlocks(), cache[k].data, Chunk::RAW_BLOCKS);
    memcpy(chunks[i]->rawMeta(), cache[k].data + Chunk::RAW_BLOCKS, Chunk::RAW_META);
    chunks[i]->finishLoadFromMemory();
    loadingBiome[i] = true;   // as after a file load: awaitingLoad stays true until the biome and colours are done
    cacheDrop(k);
    return true;
}

void ChunkManager::cacheWriteOne() {
    if (cacheCount <= 0) return;
    PROFSTEP("chunk cache write");
    const CacheEntry e = cache[0];
    char name[96];
    Chunk::getSaveFilenameFor(e.cx, e.cz, seed, name);
    // rewritten in place when the file exists (as Chunk::saveToFile); one write for the whole chunk: each SD operation is what costs
    FILE* f = fileMayExist(e.cx, e.cz) ? fopen(name, "r+b") : nullptr;
    if (!f) f = fopen(name, "wb");
    bool ok = false;
    if (f) {
        ok = fwrite(e.data, 1, CACHE_BYTES, f) == (size_t)CACHE_BYTES;
        fclose(f);
        fileIndexAdd(e.cx, e.cz);
    }
    if (!ok) saveFailures++;
    cacheDrop(0);
}

int ChunkManager::saveModifiedChunks() {
    int savedCount = 0;
    saveFailures = 0;
    if (s_noSaves) return 0;   // 1.2: guest: the host saves
    finishCurrentSave();
    while (pendingSaveCount > 0) flushOnePendingSave();
    while (cacheCount > 0) { cacheWriteOne(); savedCount++; }   // 1.2.2: the chunks waiting in the RAM cache

    for (int i = 0; i < maxChunks; i++) {
        if (!slotUsed[i]) continue;
        if (!chunks[i]->isModified()) continue;

        char filename[96]; // antes 32
        chunks[i]->getSaveFilename(filename);

        if (chunks[i]->saveToFile(filename)) {
            fileIndexAdd(chunks[i]->getChunkX(), chunks[i]->getChunkZ());
            savedCount++;
        } else {
            saveFailures++;
        }
    }

    return savedCount;
}

bool ChunkManager::isBlockPresentAt(float x, float y, float z) const {
    Chunk* c = getChunkAt(x, z);
    if (!c) return false;
    if (!c->isGenerationComplete()) return false;

    int xi, yi, zi;
    if (!c->worldToGrid(x, y, z, xi, yi, zi)) return false;

    BlockType type = c->getBlockType(xi, yi, zi);
    // el fuego no tiene caja (isCollidable() == false) y el portal es un plano fino sin colisión: el rayo los atraviesa
    return type != BlockType::AIR && !isLiquidBlock(type) && type != BlockType::FIRE && type != BlockType::PORTAL;
}

void ChunkManager::forceFullRecalculation() const {
    for (int i = 0; i < maxChunks; i++) {
        if (!slotUsed[i]) continue;
        if (!chunks[i]->isGenerationComplete()) continue;

        chunks[i]->recalculateFullFaceCache(this);
    }
}

BlockType ChunkManager::getBlockTypeAt(float x, float y, float z) const {
    Chunk* c = getChunkAt(x, z);
    if (!c) return BlockType::AIR;
    if (!c->isGenerationComplete()) return BlockType::AIR;

    int xi, yi, zi;
    if (!c->worldToGrid(x, y, z, xi, yi, zi)) return BlockType::AIR;

    return c->getBlockType(xi, yi, zi);
}

BiomeType ChunkManager::getBiomeAt(float worldX, float worldZ) const {
    Chunk* c = getChunkAt(worldX, worldZ);
    if (!c) return BiomeType::OCEAN; // sin datos, tratamos como agua para no spawnear ahí

    float safeY = c->gridToWorldY(0);
    int xi, yi, zi;
    if (!c->worldToGrid(worldX, safeY, worldZ, xi, yi, zi)) return BiomeType::OCEAN;

    return c->getBiomeAt(xi, zi);
}

bool ChunkManager::getColumnOccupancy(float worldX, float worldZ, unsigned int outBits[4]) const {
    Chunk* c = getChunkAt(worldX, worldZ);
    if (!c || !c->isGenerationComplete()) {
        outBits[0] = outBits[1] = outBits[2] = outBits[3] = 0xFFFFFFFF; // sin datos = sólido, conservador (mismo criterio que isSolidAt)
        return false;
    }

    int xi, yi, zi;
    float safeY = c->gridToWorldY(0);
    if (!c->worldToGrid(worldX, safeY, worldZ, xi, yi, zi)) {
        outBits[0] = outBits[1] = outBits[2] = outBits[3] = 0xFFFFFFFF;
        return false;
    }

    c->getColumnOccupancyBits(xi, zi, outBits);
    return true;
}

// =====================================================================================================================
// Líquidos de Beta 1.7.3: el ChunkManager es el mundo de la simulación (celdas globales: gx = chunkX*8 + xi, gy = yi,
// gz = chunkZ*8 + zi). Una celda sin cargar cuenta como piedra, así que nada fluye hacia ella.
// =====================================================================================================================
namespace {
    unsigned int s_liquidRng = 12345u;

    struct LiquidWorld {
        ChunkManager* m;

        static int floorDiv(int v, int d) { return v >= 0 ? v / d : -((-v + d - 1) / d); }

        Chunk* chunkOf(int gx, int gz, int& xi, int& zi) const {
            int cx = floorDiv(gx, WorldConfig::SIZE_X), cz = floorDiv(gz, WorldConfig::SIZE_Z);
            Chunk* c = m->getChunkByChunkCoord(cx, cz);
            if (!c || !c->isGenerationComplete()) return nullptr;
            xi = gx - cx * WorldConfig::SIZE_X;
            zi = gz - cz * WorldConfig::SIZE_Z;
            return c;
        }
        BlockType getType(int gx, int gy, int gz) {
            if (gy < 0) return BlockType::STONE;
            if (gy >= WorldConfig::SIZE_Y) return BlockType::AIR;
            int xi, zi; Chunk* c = chunkOf(gx, gz, xi, zi);
            return c ? c->getBlockType(xi, gy, zi) : BlockType::STONE;
        }
        int getMeta(int gx, int gy, int gz) {
            if (gy < 0 || gy >= WorldConfig::SIZE_Y) return 0;
            int xi, zi; Chunk* c = chunkOf(gx, gz, xi, zi);
            return c ? c->getLiquidMeta(xi, gy, zi) : 0;
        }
        bool inRange(int gx, int gy, int gz) {
            if (gy < 0 || gy >= WorldConfig::SIZE_Y) return false;
            int xi, zi; return chunkOf(gx, gz, xi, zi) != nullptr;
        }
        void putCell(int gx, int gy, int gz, BlockType t, int meta) {
            int xi, zi; Chunk* c = chunkOf(gx, gz, xi, zi);
            if (c) c->putLiquidCell(xi, gy, zi, t, meta, m);
        }
        void pushTick(int gx, int gy, int gz, BlockType t, int delay) {
            int xi, zi; if (chunkOf(gx, gz, xi, zi)) Liquid::pushTick(gx, gy, gz, t, delay);
        }
        int randInt(int n) {
            s_liquidRng = s_liquidRng * 1664525u + 1013904223u;
            return (int)((s_liquidRng >> 8) % (unsigned int)n);
        }
        // flowIntoBlock: el agua rompe lo que desplaza y suelta lo que soltaría
        void dropItem(int gx, int gy, int gz, BlockType old) {
            BlockType drop = BlockType::AIR;
            if (isTorchBlock(old)) drop = BlockType::TORCH;
            else if (old == BlockType::CROPS) drop = BlockType::SEEDS;   // el agua arrastra el cultivo (se suelta una semilla; la Beta suelta segun la etapa)
            else if (isCrossPlant(old) || old == BlockType::CACTUS) drop = getDropType(old);   // el cactus suelta su ítem al romperse solo o al desplazarlo el agua
            if (drop == BlockType::AIR) return;
            PendingDrops::push((float)gx - WorldConfig::SIZE_X / 2.0f + 0.5f, (float)gy - 1.0f,
                               (float)gz - WorldConfig::SIZE_Z / 2.0f + 0.5f, drop);
        }
        void otherNeighbor(int gx, int gy, int gz) {
            int xi, zi; Chunk* c = chunkOf(gx, gz, xi, zi);
            if (c && gy >= 0 && gy < WorldConfig::SIZE_Y && isTorchBlock(c->getBlockType(xi, gy, zi))) c->checkTorchSupport(xi, gy, zi, m);
        }
        void mixEffect() {}   // sonido y humo
        // BlockSand: el bloque pasa a ser una entidad que cae (centro del cubo en coordenadas de mundo)
        bool spawnFalling(int gx, int gy, int gz, BlockType t) {
            return FallingBlocks::spawn((float)gx - WorldConfig::SIZE_X / 2.0f + 0.5f, (float)gy - 1.0f, (float)gz - WorldConfig::SIZE_Z / 2.0f + 0.5f, t);
        }
    };

    const int LIQUID_TICKS_PER_STEP = 24;   // tope por tick del juego; lo que sobra espera al siguiente, en el mismo orden

    // Block.lightOpacity > 2: bloques opacos enteros, agua, lava y hielo (las hojas son 1 y el vidrio 0)
    bool opaqueForGrass(BlockType t) {
        return (isNormalCube(t) && !isLeavesBlock(t) && t != BlockType::GLASS) || t == BlockType::GLOWSTONE || isLiquidBlock(t) || t == BlockType::ICE;
    }

    // World.getBlockLightValue: la luz del cielo menos la de la hora, o la de bloque, la mayor. Fuera del mundo por arriba: 15; sin chunk cargado: -1
    int lightAtGlobal(const ChunkManager& cm, int gx, int gy, int gz) {
        if (gy >= WorldConfig::SIZE_Y) return 15;
        if (gy < 0) return 0;
        const int cx = gx >= 0 ? gx / WorldConfig::SIZE_X : -((-gx + WorldConfig::SIZE_X - 1) / WorldConfig::SIZE_X);
        const int cz = gz >= 0 ? gz / WorldConfig::SIZE_Z : -((-gz + WorldConfig::SIZE_Z - 1) / WorldConfig::SIZE_Z);
        Chunk* c = cm.getChunkByChunkCoord(cx, cz);
        // 1.1: a chunk whose sky light is still being computed reads as "unknown" (before, its light read 0: grass turned to dirt)
        if (!c || !c->isGenerationComplete() || c->isInitialSkyLightPending()) return -1;
        const int xi = gx - cx * WorldConfig::SIZE_X, zi = gz - cz * WorldConfig::SIZE_Z;
        int sky = (int)c->getSkyLight(xi, gy, zi) - cm.getSkylightSubtract();
        if (sky < 0) sky = 0;
        const int bl = (int)c->getBlockLight(xi, gy, zi);
        return sky > bl ? sky : bl;
    }

    BlockType typeAtGlobal(const ChunkManager& cm, int gx, int gy, int gz) {
        if (gy < 0) return BlockType::STONE;
        if (gy >= WorldConfig::SIZE_Y) return BlockType::AIR;
        const int cx = gx >= 0 ? gx / WorldConfig::SIZE_X : -((-gx + WorldConfig::SIZE_X - 1) / WorldConfig::SIZE_X);
        const int cz = gz >= 0 ? gz / WorldConfig::SIZE_Z : -((-gz + WorldConfig::SIZE_Z - 1) / WorldConfig::SIZE_Z);
        Chunk* c = cm.getChunkByChunkCoord(cx, cz);
        if (!c || !c->isGenerationComplete()) return BlockType::STONE;   // lo que no esta cargado no cambia
        return c->getBlockType(gx - cx * WorldConfig::SIZE_X, gy, gz - cz * WorldConfig::SIZE_Z);
    }

    // BlockCactus / BlockReed.updateTick (Beta 1.7.3): con aire encima y una columna de menos de 3, la metadata sube 1 por tick aleatorio y al
    // pasar de 15 crece un bloque arriba. Aqui sin metadata (cada cambio rehace la malla del chunk): 1 de cada 16 ticks, el mismo promedio.
    // Cactus: si el bloque nuevo toca algo solido a los lados (BlockCactus.canBlockStay), se rompe y suelta el cactus (asi funcionan las granjas).
    void plantGrowTick(ChunkManager& cm, BlockType t, int gx, int gy, int gz, unsigned int& rng) {
        if (gy + 1 >= WorldConfig::SIZE_Y || typeAtGlobal(cm, gx, gy + 1, gz) != BlockType::AIR) return;
        int h = 1;
        while (h < 3 && typeAtGlobal(cm, gx, gy - h, gz) == t) h++;
        if (h >= 3) return;
        rng = rng * 1664525u + 1013904223u;
        if (((rng >> 8) & 15) != 0) return;
        if (t == BlockType::CACTUS) {
            static const int D[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            for (int d = 0; d < 4; d++) {
                const BlockType n = typeAtGlobal(cm, gx + D[d][0], gy + 1, gz + D[d][1]);
                if (isNormalCube(n) || n == BlockType::GLASS || isLeavesBlock(n) || n == BlockType::CACTUS) {
                    PendingDrops::push((float)gx - WorldConfig::SIZE_X / 2.0f + 0.5f, (float)gy, (float)gz - WorldConfig::SIZE_Z / 2.0f + 0.5f, BlockType::CACTUS);
                    return;
                }
            }
        }
        cm.setBlockGlobal(gx, gy + 1, gz, t);
    }

    // World.getFullBlockLightValue: la luz del cielo sin restar la hora, o la de bloque, la mayor. sky15 = le da el cielo (canBlockSeeTheSky)
    int fullLightAtGlobal(const ChunkManager& cm, int gx, int gy, int gz, bool& sky15) {
        sky15 = false;
        if (gy >= WorldConfig::SIZE_Y) { sky15 = true; return 15; }
        if (gy < 0) return 0;
        const int cx = gx >= 0 ? gx / WorldConfig::SIZE_X : -((-gx + WorldConfig::SIZE_X - 1) / WorldConfig::SIZE_X);
        const int cz = gz >= 0 ? gz / WorldConfig::SIZE_Z : -((-gz + WorldConfig::SIZE_Z - 1) / WorldConfig::SIZE_Z);
        Chunk* c = cm.getChunkByChunkCoord(cx, cz);
        // 1.1: while a chunk's sky light is still being computed its light reads 0, and every flower, sapling and tall grass of a new chunk
        // broke and dropped its item (the flowers and seeds lying around in new worlds). Such a chunk is "unknown", as an unloaded one.
        if (!c || !c->isGenerationComplete() || c->isInitialSkyLightPending()) return -1;
        const int xi = gx - cx * WorldConfig::SIZE_X, zi = gz - cz * WorldConfig::SIZE_Z;
        const int sky = (int)c->getSkyLight(xi, gy, zi), bl = (int)c->getBlockLight(xi, gy, zi);
        // World.canBlockSeeTheSky uses the height map, not the light: nothing opaque above (the light flood between chunks may lag behind)
        sky15 = sky >= 15 || (c->isSkyBaseReady() && gy >= c->getSkyBottom(xi, zi));
        return sky > bl ? sky : bl;
    }

    // BlockMushroom.canBlockStay: luz (sin la hora) menor a 13 y un bloque opaco debajo
    bool mushroomCanStay(const ChunkManager& cm, int gx, int gy, int gz) {
        if (gy < 1 || gy >= WorldConfig::SIZE_Y) return false;
        bool sky;
        const int l = fullLightAtGlobal(cm, gx, gy, gz, sky);
        return l >= 0 && l < 13 && isNormalCube(typeAtGlobal(cm, gx, gy - 1, gz));
    }

    // BlockMushroom.updateTick: 1 de cada 100 ticks aleatorios pone otro hongo igual en una celda vecina (x y z +-1, y de -1 a +1) si esta libre y le sirve
    void mushroomTick(ChunkManager& cm, BlockType t, int gx, int gy, int gz, unsigned int& rng) {
        auto next = [&](unsigned int n) { rng = rng * 1664525u + 1013904223u; return (int)((rng >> 8) % n); };
        if (next(100) != 0) return;
        const int x = gx + next(3) - 1;
        const int y = gy + next(2) - next(2);
        const int z = gz + next(3) - 1;
        if (typeAtGlobal(cm, x, y, z) == BlockType::AIR && mushroomCanStay(cm, x, y, z)) cm.setBlockGlobal(x, y, z, t);
    }

    // BlockFlower.updateTick -> func_268_h (flores, brotes, pasto alto y arbusto seco): si ya no tiene luz 8 (o cielo) o su suelo, se rompe y
    // suelta lo suyo. Devuelve true si la planta se cayo.
    bool plantStayTick(ChunkManager& cm, BlockType t, int gx, int gy, int gz, unsigned int& rng) {
        if (gy < 1) return false;
        bool sky;
        const int l = fullLightAtGlobal(cm, gx, gy, gz, sky);
        if (l < 0) return false;
        const BlockType below = typeAtGlobal(cm, gx, gy - 1, gz);
        const bool ground = (t == BlockType::DEAD_BUSH) ? below == BlockType::SAND   // BlockDeadBush: sobre arena
                          : (below == BlockType::GRASS || below == BlockType::DIRT || below == BlockType::FARMLAND);
        if (ground && (l >= 8 || sky)) return false;
        BlockType drop = BlockType::AIR;
        if (t == BlockType::TALLGRASS) {   // BlockTallGrass.idDropped: 1 de cada 8, semillas
            rng = rng * 1664525u + 1013904223u;
            if (((rng >> 8) & 7) == 0) drop = BlockType::SEEDS;
        } else if (t != BlockType::DEAD_BUSH) drop = getDropType(t);   // el arbusto seco no suelta nada
        if (drop != BlockType::AIR)
            PendingDrops::push((float)gx - WorldConfig::SIZE_X / 2.0f + 0.5f, (float)gy - 1.0f, (float)gz - WorldConfig::SIZE_Z / 2.0f + 0.5f, drop);
        cm.setBlockGlobal(gx, gy, gz, BlockType::AIR);
        return true;
    }

    // BlockGrass.updateTick (Beta 1.7.3): tapado (luz < 4 encima y un bloque opaco) vuelve a tierra 1 de cada 4 veces; con luz 9 o mas encima,
    // prueba una celda al azar de 3 x 5 x 3 (de 3 abajo a 1 arriba) y si es tierra con luz 4 o mas y nada opaco encima, se vuelve pasto
    void grassTick(ChunkManager& cm, int gx, int gy, int gz, unsigned int& rng) {
        auto next = [&](unsigned int n) { rng = rng * 1664525u + 1013904223u; return (int)((rng >> 8) % n); };
        const int lightUp = lightAtGlobal(cm, gx, gy + 1, gz);
        if (lightUp < 0) return;
        if (lightUp < 4 && opaqueForGrass(typeAtGlobal(cm, gx, gy + 1, gz))) {
            if (next(4) != 0) return;
            cm.setBlockGlobal(gx, gy, gz, BlockType::DIRT);
        } else if (lightUp >= 9) {
            const int x = gx + next(3) - 1, y = gy + next(5) - 3, z = gz + next(3) - 1;
            if (typeAtGlobal(cm, x, y, z) != BlockType::DIRT) return;
            const int l = lightAtGlobal(cm, x, y + 1, z);
            if (l >= 4 && !opaqueForGrass(typeAtGlobal(cm, x, y + 1, z))) cm.setBlockGlobal(x, y, z, BlockType::GRASS);
        }
    }
}

void ChunkManager::tickLiquids() {
    Liquid::advanceTime();
    LiquidWorld lw{ this };
    Liquid::Sim<LiquidWorld> sim(lw);
    int gx, gy, gz; BlockType t;
    for (int n = 0; n < LIQUID_TICKS_PER_STEP && Liquid::popDue(gx, gy, gz, t); n++) {
        sim.runScheduled(gx, gy, gz, t);
    }

    // Ticks aleatorios (World.updateBlocksAndPlayCaveSounds): en el original son 80 celdas por chunk de 16x16x128 y por tick; aquí,
    // 20 por chunk de 8x8x128. La lava quieta puede prender fuego a lo inflamable que tiene encima (BlockStationary.updateTick).
    static unsigned int s_randomTickRng = 2463534242u;
    const int rcx = centerIndex >= 0 ? chunkPosX[centerIndex] : 0, rcz = centerIndex >= 0 ? chunkPosZ[centerIndex] : 0;
    for (int i = 0; i < maxChunks; i++) {
        Chunk* c = chunks[i];
        if (!slotUsed[i] || !c || !c->isGenerationComplete()) continue;
        if (centerIndex >= 0 && (chunkPosX[i] - rcx > 3 || rcx - chunkPosX[i] > 3 || chunkPosZ[i] - rcz > 3 || rcz - chunkPosZ[i] > 3) &&
            !inGuestWindow(chunkPosX[i], chunkPosZ[i])) continue;   // 1.1: as the 1.0.x dsi window (radius 5: 4x the CPU); 1.2: and the guest's
        for (int k = 0; k < 20; k++) {
            s_randomTickRng = s_randomTickRng * 1664525u + 1013904223u;
            unsigned int r = s_randomTickRng >> 8;
            int xi = (int)(r % WorldConfig::SIZE_X);
            int yi = (int)((r / WorldConfig::SIZE_X) % WorldConfig::SIZE_Y);
            int zi = (int)((r / (WorldConfig::SIZE_X * WorldConfig::SIZE_Y)) % WorldConfig::SIZE_Z);
            const BlockType rt = c->getBlockType(xi, yi, zi);
            if (rt == BlockType::LAVA) {
                sim.lavaRandomTick(c->getChunkX() * WorldConfig::SIZE_X + xi, yi, c->getChunkZ() * WorldConfig::SIZE_Z + zi);
            } else if (rt == BlockType::CROPS) {   // BlockCrops.updateTick: se mantiene en pie y crece
                Partial::cropsTick(*this, c->getChunkX() * WorldConfig::SIZE_X + xi, yi, c->getChunkZ() * WorldConfig::SIZE_Z + zi);
            } else if (isSapling(rt)) {   // BlockSapling.updateTick: super.updateTick (sin luz o suelo se cae) y despues crece con luz suficiente
                const int sgx = c->getChunkX() * WorldConfig::SIZE_X + xi, sgz = c->getChunkZ() * WorldConfig::SIZE_Z + zi;
                if (!plantStayTick(*this, rt, sgx, yi, sgz, s_randomTickRng)) Trees::saplingTick(*this, sgx, yi, sgz);
            } else if (rt == BlockType::DANDELION || rt == BlockType::ROSE || rt == BlockType::TALLGRASS || rt == BlockType::DEAD_BUSH) {
                plantStayTick(*this, rt, c->getChunkX() * WorldConfig::SIZE_X + xi, yi, c->getChunkZ() * WorldConfig::SIZE_Z + zi, s_randomTickRng);
            } else if (rt == BlockType::MUSHROOM_RED || rt == BlockType::MUSHROOM_BROWN) {   // se extienden (BlockMushroom no revisa si se cae)
                mushroomTick(*this, rt, c->getChunkX() * WorldConfig::SIZE_X + xi, yi, c->getChunkZ() * WorldConfig::SIZE_Z + zi, s_randomTickRng);
            } else if (isLeavesBlock(rt)) {   // BlockLeaves.updateTick: las marcadas se caen si no hay tronco cerca
                if (c->getLiquidMeta(xi, yi, zi) & 8) Trees::leafTick(*this, c->getChunkX() * WorldConfig::SIZE_X + xi, yi, c->getChunkZ() * WorldConfig::SIZE_Z + zi);
            } else if (rt == BlockType::ICE || rt == BlockType::SNOW_LAYER || rt == BlockType::SNOW_BLOCK) {
                // BlockIce / BlockSnow / BlockSnowBlock.updateTick: con luz de bloque mayor a 11 (el hielo resta su opacidad 3: mayor a 8) se derriten
                const int meltLight = (rt == BlockType::ICE) ? 8 : 11;
                if ((int)c->getBlockLight(xi, yi, zi) > meltLight) {
                    const int mgx = c->getChunkX() * WorldConfig::SIZE_X + xi, mgz = c->getChunkZ() * WorldConfig::SIZE_Z + zi;
                    if (rt == BlockType::SNOW_BLOCK) {   // dropBlockAsItem: 4 bolas de nieve
                        for (int q = 0; q < 4; q++)
                            PendingDrops::push((float)mgx - WorldConfig::SIZE_X / 2.0f + 0.5f, (float)yi - 1.0f, (float)mgz - WorldConfig::SIZE_Z / 2.0f + 0.5f, BlockType::SNOWBALL);
                    }
                    setBlockGlobal(mgx, yi, mgz, rt == BlockType::ICE ? BlockType::WATER : BlockType::AIR);
                }
            } else if (rt == BlockType::CACTUS || rt == BlockType::SUGAR_CANE) {   // crecen hasta 3 bloques de alto
                plantGrowTick(*this, rt, c->getChunkX() * WorldConfig::SIZE_X + xi, yi, c->getChunkZ() * WorldConfig::SIZE_Z + zi, s_randomTickRng);
            } else if (rt == BlockType::GRASS) {   // BlockGrass.updateTick: el pasto se extiende a la tierra de al lado (o muere tapado)
                grassTick(*this, c->getChunkX() * WorldConfig::SIZE_X + xi, yi, c->getChunkZ() * WorldConfig::SIZE_Z + zi, s_randomTickRng);
            } else if (rt == BlockType::FARMLAND) {   // BlockFarmland.updateTick: se hidrata o se seca (1 de cada 5 ticks aleatorios)
                s_randomTickRng = s_randomTickRng * 1664525u + 1013904223u;
                Partial::farmlandTick(*this, c->getChunkX() * WorldConfig::SIZE_X + xi, yi, c->getChunkZ() * WorldConfig::SIZE_Z + zi, (int)((s_randomTickRng >> 8) % 5u));
            } else if (Redstone::isRandomTicking(rt) || isRepeaterBlock(rt)) {   // botones, placas, antorchas, mena encendida y repetidores (tickOnLoad del original)
                Redstone::randomTick(*this, c->getChunkX() * WorldConfig::SIZE_X + xi, yi, c->getChunkZ() * WorldConfig::SIZE_Z + zi, rt);
            }
        }
    }
}

void ChunkManager::liquidBlockChanged(int gx, int gy, int gz) const {
    Redstone::blockChanged(*this, gx, gy, gz);   // la redstone avisa a sus vecinos (cables, antorchas, puertas...)
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    Liquid::Sim<LiquidWorld> sim(lw);
    sim.notifyNeighbors(gx, gy, gz);
    // el bloque recien puesto por el jugador: BlockSand.onBlockAdded (los vecinos ya se avisaron arriba)
    const BlockType self = lw.getType(gx, gy, gz);
    if (self == BlockType::SAND || self == BlockType::GRAVEL) lw.pushTick(gx, gy, gz, self, Liquid::tickRateOf(self));
}

// El mundo va desplazado respecto de las celdas de la simulación: x' = x + 4, y' = y + 1.5, z' = z + 4
bool ChunkManager::liquidAcceleration(float minX, float minY, float minZ, float maxX, float maxY, float maxZ,
                                      int mat, float out[3]) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    Liquid::Sim<LiquidWorld> sim(lw);
    double v[3];
    bool any = sim.materialAcceleration(minX + 4.0, minY + 1.5, minZ + 4.0, maxX + 4.0, maxY + 1.5, maxZ + 4.0, mat, v);
    out[0] = (float)v[0]; out[1] = (float)v[1]; out[2] = (float)v[2];
    return any;
}

bool ChunkManager::lavaInBox(float minX, float minY, float minZ, float maxX, float maxY, float maxZ) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    int x0 = (int)floorf(minX + 4.0f), x1 = (int)floorf(maxX + 4.0f + 1.0f);
    int y0 = (int)floorf(minY + 1.5f), y1 = (int)floorf(maxY + 1.5f + 1.0f);
    int z0 = (int)floorf(minZ + 4.0f), z1 = (int)floorf(maxZ + 4.0f + 1.0f);
    for (int x = x0; x < x1; x++)
        for (int y = y0; y < y1; y++)
            for (int z = z0; z < z1; z++)
                if (isLavaBlock(lw.getType(x, y, z))) return true;
    return false;
}

void ChunkManager::placeLiquidSource(int gx, int gy, int gz, BlockType flowingType) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    Liquid::Sim<LiquidWorld> sim(lw);
    sim.setBlockAndMetadataWithNotify(gx, gy, gz, flowingType, 0);
}

// World.getIsAnyLiquid: ¿alguna celda que toca la caja es agua o lava? (mismo cambio de coordenadas que lavaInBox)
bool ChunkManager::anyLiquidInBox(float minX, float minY, float minZ, float maxX, float maxY, float maxZ) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    int x0 = (int)floorf(minX + 4.0f), x1 = (int)floorf(maxX + 4.0f + 1.0f);
    int y0 = (int)floorf(minY + 1.5f), y1 = (int)floorf(maxY + 1.5f + 1.0f);
    int z0 = (int)floorf(minZ + 4.0f), z1 = (int)floorf(maxZ + 4.0f + 1.0f);
    for (int x = x0; x < x1; x++)
        for (int y = y0; y < y1; y++)
            for (int z = z0; z < z1; z++)
                if (isLiquidBlock(lw.getType(x, y, z))) return true;
    return false;
}

bool ChunkManager::isLiquidSourceAt(float x, float y, float z) const {
    Chunk* c = getChunkAt(x, z);
    if (!c || !c->isGenerationComplete()) return false;
    int xi, yi, zi;
    if (!c->worldToGrid(x, y, z, xi, yi, zi)) return false;
    return isLiquidBlock(c->getBlockType(xi, yi, zi)) && c->getLiquidMeta(xi, yi, zi) == 0;
}

// ItemBucket: con el balde vacío, solo las fuentes se toman (los riachuelos no); la celda queda en aire
BlockType ChunkManager::bucketTakeSource(int gx, int gy, int gz) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    BlockType t = lw.getType(gx, gy, gz);
    if (!isLiquidBlock(t) || lw.getMeta(gx, gy, gz) != 0) return BlockType::AIR;
    Liquid::Sim<LiquidWorld> sim(lw);
    sim.setBlockWithNotify(gx, gy, gz, BlockType::AIR);
    return isWaterBlock(t) ? BlockType::WATER_BUCKET : BlockType::LAVA_BUCKET;
}

// ItemBucket: con el balde lleno se pone una fuente donde hay aire o algo que no es sólido (reemplaza sin soltar)
bool ChunkManager::bucketPlaceSource(int gx, int gy, int gz, BlockType flowingType) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    if (!lw.inRange(gx, gy, gz)) return false;
    if (isMaterialSolid(lw.getType(gx, gy, gz))) return false;
    if (Liquid::isHell() && isWaterBlock(flowingType)) return true; // en el Nether el agua se evapora: el balde se vacía y no queda nada
    Liquid::Sim<LiquidWorld> sim(lw);
    sim.setBlockAndMetadataWithNotify(gx, gy, gz, flowingType, 0);
    return true;
}

// ItemFlintAndSteel.onItemUse: el fuego solo se pone donde hay aire (si el fuego no puede quedarse, se apaga solo)
bool ChunkManager::ignite(int gx, int gy, int gz) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    if (!lw.inRange(gx, gy, gz) || lw.getType(gx, gy, gz) != BlockType::AIR) return false;
    Liquid::Sim<LiquidWorld> sim(lw);
    sim.setBlockWithNotify(gx, gy, gz, BlockType::FIRE);
    return true;
}

// ¿alguna celda que toca la caja es un portal? (mismo cambio de coordenadas que lavaInBox)
bool ChunkManager::portalInBox(float minX, float minY, float minZ, float maxX, float maxY, float maxZ) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    int x0 = (int)floorf(minX + 4.0f), x1 = (int)floorf(maxX + 4.0f + 1.0f);
    int y0 = (int)floorf(minY + 1.5f), y1 = (int)floorf(maxY + 1.5f + 1.0f);
    int z0 = (int)floorf(minZ + 4.0f), z1 = (int)floorf(maxZ + 4.0f + 1.0f);
    for (int x = x0; x < x1; x++)
        for (int y = y0; y < y1; y++)
            for (int z = z0; z < z1; z++)
                if (lw.getType(x, y, z) == BlockType::PORTAL) return true;
    return false;
}

// Teleporter (Minecraft.usePortal -> Teleporter.func_4107_a). El mundo de este juego va desplazado respecto de las celdas del original:
// x' = x + 4, y' = y + 1.5, z' = z + 4. La búsqueda se limita a las columnas de los chunks cargados (las demás no tienen portal ni aire).
bool ChunkManager::teleportToPortal(float worldX, float eyeY, float worldZ, unsigned int randSeed, float& outX, float& outEyeY, float& outZ) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    Liquid::Sim<LiquidWorld> sim(lw);

    Teleporter::Bounds b = { 0x7FFFFFFF, -0x7FFFFFFF, 0x7FFFFFFF, -0x7FFFFFFF };
    for (int i = 0; i < maxChunks; i++) {
        Chunk* c = chunks[i];
        if (!slotUsed[i] || !c || !c->isGenerationComplete()) continue;
        int x0 = c->getChunkX() * WorldConfig::SIZE_X, z0 = c->getChunkZ() * WorldConfig::SIZE_Z;
        if (x0 < b.x0) b.x0 = x0;
        if (x0 + WorldConfig::SIZE_X - 1 > b.x1) b.x1 = x0 + WorldConfig::SIZE_X - 1;
        if (z0 < b.z0) b.z0 = z0;
        if (z0 + WorldConfig::SIZE_Z - 1 > b.z1) b.z1 = z0 + WorldConfig::SIZE_Z - 1;
    }
    if (b.x0 > b.x1 || b.z0 > b.z1) return false;

    // usePortal vuelve a fijar la posición con setLocationAndAngles(x, posY, z): a los ojos se les suma otra vez la altura de los ojos
    const double posX = (double)worldX + 4.0, posY = (double)eyeY + 1.5 + 1.62, posZ = (double)worldZ + 4.0;
    Lakes::JRandom rng((long long)randSeed);
    Teleporter::Spot spot;
    if (!Teleporter::placeInPortal(sim, rng, b, posX, posY, posZ, spot)) return false;

    outX = (float)(spot.x - 4.0);
    outEyeY = (float)(spot.y - 1.5) + 1.62f;   // spot.y son los pies
    outZ = (float)(spot.z - 4.0);
    return true;
}

// World.onBlockHit: el fuego de la celda se quita (setBlockWithNotify a aire)
bool ChunkManager::extinguishFire(int gx, int gy, int gz) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    if (!lw.inRange(gx, gy, gz) || lw.getType(gx, gy, gz) != BlockType::FIRE) return false;
    Liquid::Sim<LiquidWorld> sim(lw);
    sim.setBlockWithNotify(gx, gy, gz, BlockType::AIR);
    return true;
}

// ¿alguna celda que toca la caja tiene fuego? (mismo cambio de coordenadas que portalInBox)
bool ChunkManager::fireInBox(float minX, float minY, float minZ, float maxX, float maxY, float maxZ) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    int x0 = (int)floorf(minX + 4.0f), x1 = (int)floorf(maxX + 4.0f + 1.0f);
    int y0 = (int)floorf(minY + 1.5f), y1 = (int)floorf(maxY + 1.5f + 1.0f);
    int z0 = (int)floorf(minZ + 4.0f), z1 = (int)floorf(maxZ + 4.0f + 1.0f);
    for (int x = x0; x < x1; x++)
        for (int y = y0; y < y1; y++)
            for (int z = z0; z < z1; z++)
                if (lw.getType(x, y, z) == BlockType::FIRE) return true;
    return false;
}

bool ChunkManager::typeInBox(BlockType t, float minX, float minY, float minZ, float maxX, float maxY, float maxZ) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    int x0 = (int)floorf(minX + 4.0f), x1 = (int)floorf(maxX + 4.0f) + 1;
    int y0 = (int)floorf(minY + 1.5f), y1 = (int)floorf(maxY + 1.5f) + 1;
    int z0 = (int)floorf(minZ + 4.0f), z1 = (int)floorf(maxZ + 4.0f) + 1;
    for (int x = x0; x < x1; x++)
        for (int y = y0; y < y1; y++)
            for (int z = z0; z < z1; z++)
                if (lw.inRange(x, y, z) && lw.getType(x, y, z) == t) return true;
    return false;
}

// Entity.isInsideOfMaterial: la celda donde está el punto de prueba (los ojos + 0,12) es del material y el punto queda por debajo de la
// superficie del líquido (BlockFluid.getPercentAir: nivel del agua en esa celda; una fuente llega al borde de arriba)
bool ChunkManager::isInsideOfMaterial(float worldX, float testWorldY, float worldZ, bool lava) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    const int gx = (int)floorf(worldX + 4.0f), gz = (int)floorf(worldZ + 4.0f);
    const float mcY = testWorldY + 1.5f;
    const int gy = (int)floorf(mcY);
    if (!lw.inRange(gx, gy, gz)) return false;
    const BlockType t = lw.getType(gx, gy, gz);
    if (lava ? !isLavaBlock(t) : !isWaterBlock(t)) return false;
    int meta = lw.getMeta(gx, gy, gz);
    if (meta >= 8) meta = 0;                                  // agua que cae: celda llena
    const float percentAir = (float)(meta + 1) / 9.0f;
    const float level = (float)(gy + 1) - (percentAir - 1.0f / 9.0f);
    return mcY < level;
}

// Entity.isEntityInsideOpaqueBlock: 8 puntos alrededor de la cabeza (0,54 de ancho, 0,1 de alto) dentro de un bloque cúbico y sólido
bool ChunkManager::insideOpaqueBlock(float worldX, float testWorldY, float worldZ, float width) const {
    for (int i = 0; i < 8; i++) {
        const float dx = ((float)((i >> 0) % 2) - 0.5f) * width * 0.9f;
        const float dy = ((float)((i >> 1) % 2) - 0.5f) * 0.1f;
        const float dz = ((float)((i >> 2) % 2) - 0.5f) * width * 0.9f;
        if (isNormalCube(getBlockTypeAt(worldX + dx, testWorldY + dy, worldZ + dz))) return true;
    }
    return false;
}

// Pone un bloque en una celda global (la usan los cofres de depuración al crear un mundo)
bool ChunkManager::s_noSaves = false;
int ChunkManager::s_guestWindows = 0;

bool ChunkManager::inGuestWindow(int cx, int cz) const {
    for (int g = 0; g < 3; g++) if (guestOn[g] && cellInWindow(cx - guestCX[g], cz - guestCZ[g], windowRadius)) return true;
    return false;
}

int ChunkManager::guestWindowKey(int cx, int cz) const {
    int best = -1;
    for (int g = 0; g < 3; g++) {
        if (!guestOn[g]) continue;
        const int gdx = cx - guestCX[g], gdz = cz - guestCZ[g];
        if (!cellInWindow(gdx, gdz, windowRadius)) continue;
        const int key = 2 * (gdx * gdx + gdz * gdz) + 1;   // after the host's ring of the same distance
        if (best < 0 || key < best) best = key;
    }
    return best;
}

bool ChunkManager::setGuestCenterAt(int k, bool on, float worldX, float worldZ) {
    if (k < 0 || k >= 3) return false;
    if (k >= guestCap || !on) {
        guestOn[k] = false;   // its chunks stay as a cache (no work) until their slots are needed
        return false;
    }
    const int gx = worldToChunkCoord(worldX), gz = worldToChunkCoord(worldZ);
    if (!guestOn[k]) { guestOn[k] = true; guestCX[k] = gx; guestCZ[k] = gz; forceRecenter = true; return true; }
    // the same hysteresis as the player's window: half a chunk and one block past the centre
    const float RECENTER_MARGIN = 1.0f;
    if (fabsf(worldX - (float)(guestCX[k] * WorldConfig::SIZE_X)) > WorldConfig::SIZE_X / 2.0f + RECENTER_MARGIN ||
        fabsf(worldZ - (float)(guestCZ[k] * WorldConfig::SIZE_Z)) > WorldConfig::SIZE_Z / 2.0f + RECENTER_MARGIN) {
        guestCX[k] = gx; guestCZ[k] = gz; forceRecenter = true;
    }
    return true;
}

Chunk* ChunkManager::findChunkAnywhere(int cx, int cz) const {
    const int i = findSlot(cx, cz);
    if (i >= 0 && !awaitingLoad[i]) return chunks[i];
    if (saveCur && saveCur->getChunkX() == cx && saveCur->getChunkZ() == cz) return saveCur;
    for (int k = pendingSaveCount - 1; k >= 0; k--)
        if (pendingSaveChunks[k]->getChunkX() == cx && pendingSaveChunks[k]->getChunkZ() == cz) return pendingSaveChunks[k];
    return nullptr;
}

bool ChunkManager::chunkFileMayExist(int cx, int cz) const { return fileMayExist(cx, cz); }

bool ChunkManager::applyCell(int gx, int gy, int gz, BlockType t, int meta, bool notify) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    if (!lw.inRange(gx, gy, gz)) return false;
    int xi, zi;
    Chunk* c = lw.chunkOf(gx, gz, xi, zi);
    if (c->getBlockType(xi, gy, zi) == t && c->getLiquidMeta(xi, gy, zi) == (meta & 15)) return true;
    c->putLiquidCell(xi, gy, zi, t, meta & 15, this);
    if (notify) liquidBlockChanged(gx, gy, gz);
    return true;
}

void ChunkManager::remoteChunkApplied(Chunk* c) {
    for (int i = 0; i < maxChunks; i++) if (slotUsed[i] && chunks[i] == c) wasComplete[i] = false;   // its next heavy update refreshes the neighbours
}

bool ChunkManager::setBlockGlobal(int gx, int gy, int gz, BlockType type) const {
    LiquidWorld lw{ const_cast<ChunkManager*>(this) };
    if (!lw.inRange(gx, gy, gz)) return false;
    Liquid::Sim<LiquidWorld> sim(lw);
    sim.setBlockWithNotify(gx, gy, gz, type);
    return true;
}