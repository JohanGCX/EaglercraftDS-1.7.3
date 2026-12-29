#ifndef CHUNKMANAGER_H
#define CHUNKMANAGER_H

#include "Chunk.h"

class ChunkManager {
public:
    // Capacidad maxima (modo dsi: ventana de 7 x 7 + reserva); el tamano real de cada modo se fija en el constructor
    static const int MAX_RADIUS = WorldConfig::MAX_VIEW_RADIUS;
    // 1.2: twice the window, for the host's second window around its guest (only allocated on a DSi host, see s_guestWindow)
    static const int CAP_CHUNKS = 2 * (2 * MAX_RADIUS + 1) * (2 * MAX_RADIUS + 1) + 3;
    static const int POOL_SPARE = 2;
    int chunkCount() const { return maxChunks; }
    // 1.1: chunk mode change without reloading the world. The pool is allocated once for the largest mode the hardware runs (ds on a DS,
    // dsi on a DSi), so a switch only changes the window: new chunks come in nearest first, the ones outside stay as a cache until
    // their slot is needed. Returns the mode really applied.
    int setChunkMode(int mode);
    int chunkMode() const { return activeMode; }
    bool nearChunksPending() const;   // 1.1: a chunk of the 3 x 3 around the player is missing or not drawable yet
    int poolKB() const { return (poolSize * (int)sizeof(Chunk)) / 1024; }   // RAM fija de todos los chunks del pozo (la consola la muestra)
    bool isSolidAt(float x, float y, float z) const;
    void drawAll(float playerX, float playerY, float playerZ, float lookDirX, float lookDirY, float lookDirZ);
    ChunkManager(unsigned int seed, int startChunkX = 0, int startChunkZ = 0);
    ~ChunkManager();

    // Llamar cada frame: genera columnas pendientes de todos los
    // chunks activos, y asegura que el chunk del jugador + sus 8
    // vecinos existan
    void update(float playerX, float playerZ);
    void refreshNeighborFace(float worldX, float worldY, float worldZ) const;

    // Retorna el chunk que contiene la posición de mundo dada, o
    // nullptr si no está cargado
    Chunk* getChunkAt(float worldX, float worldZ) const;

    // true solo cuando TODOS los chunks activos terminaron de generar
    bool isGenerationComplete() const;
    int loadPercent(int radius = -1) const;   // 1.1: radius >= 0: only the chunks within that many of the centre (hot respawn: 1)
    bool isNearComplete(int radius) const;    // 1.1: the chunks within 'radius' of the centre exist and are generated   // 1.1: the loading screen bar: how far the chunks isGenerationComplete waits for are, 0..100

    Chunk* getCenterChunk() const { return chunks[centerIndex]; }
    unsigned int getSeed() const { return seed; }
    int saveModifiedChunks();
    // 1.2.2: main.cpp, every iteration: a quiet moment (standing still, a menu or the pause open) when a cached chunk may be written
    void setQuiet(bool q) { quietNow = q; }
    int cachedChunks() const { return cacheCount; }
    int saveFailures = 0;   // 1.2: chunk files that could not be written by the last saveModifiedChunks (pause menu: "Save failed")   // 1.1: also finishes the queued saves of chunks already out of the window (they were lost on quit)
    bool isBlockPresentAt(float x, float y, float z) const;
    void forceFullRecalculation() const;
    BlockType getBlockTypeAt(float x, float y, float z) const;
    BiomeType getBiomeAt(float worldX, float worldZ) const;
    int heavyWorkRotationStart = 0;
    int pendingLoadSlots[CAP_CHUNKS];
    int pendingLoadCount = 0;
    int pendingSaveCount = 0;
    bool awaitingLoad[CAP_CHUNKS];
    bool borderRefreshPending[CAP_CHUNKS]; // un vecino acaba de completarse: falta recalcular las caras de la orilla (de a un chunk por cuadro)
    Chunk* pendingSaveChunks[CAP_CHUNKS] = {};
    bool getColumnOccupancy(float worldX, float worldZ, unsigned int outBits[4]) const;
    
    void propagateBlockLight(float worldX, float worldY, float worldZ, u8 level) const;
    void removeBlockLight(float worldX, float worldY, float worldZ) const;
    void propagateSkyColumn(float worldX, float worldZ) const;

    Chunk* getChunkByChunkCoord(int cx, int cz) const;

    void relightNewAirCell(float worldX, float worldY, float worldZ) const;
    void removeSkyLightAt(float worldX, float worldY, float worldZ) const;

    int getSkylightSubtract() const { return skylightSubtract; }
    void setSkylightSubtract(int v);

    // 1.2: tdx / tdz = the neighbour the light is meant to flow into: only cells next to a non-opaque cell there are seeded (most of a
    // height step faces stone, and every seed cost six neighbour tests in the flood)
    void seedSkyRange(int bx, int bz, int yFrom, int yTo, int tdx = 0, int tdz = 0) const;

    // Líquidos (agua y lava de Beta 1.7.3)
    void tickLiquids();                                       // una vez por tick del juego (20 Hz)
    void liquidBlockChanged(int gx, int gy, int gz) const;    // un bloque cambió: avisa a sus 6 vecinos
    // Empuje de las corrientes sobre una caja del mundo (World.handleMaterialAcceleration); mat 1 = agua, 2 = lava
    bool liquidAcceleration(float minX, float minY, float minZ, float maxX, float maxY, float maxZ, int mat, float out[3]) const;
    // Pone una fuente de líquido como el balde: setBlockAndMetadataWithNotify(corriente, nivel 0)
    void placeLiquidSource(int gx, int gy, int gz, BlockType flowingType) const;
    bool setBlockGlobal(int gx, int gy, int gz, BlockType type) const; // pone un bloque (con avisos a los vecinos) en una celda global cargada
    // 1.2: local multiplayer (Multiplayer.cpp)
    static bool s_noSaves;   // guest: nothing of the host's world is read from or written to this SD (set before constructing)
    // Host on a DSi: the pool gets room for a second window (the same size as the player's) centred on the guest, so the guest can go
    // anywhere: its chunks are loaded, simulated and saved here but not drawn (set before constructing).
    // 1.3: how many guest windows (0..3): 1 for a 2-player host, one per guest for a multi host (those play in the ds mode, so the pool
    // is sized for ds windows: 25 + 3 + 3 x 25 chunks, about 3.3 MB on the DSi)
    static int s_guestWindows;
    // Each frame on the host: guest k's position (on = it is in this dimension). False if this pool has no room for it (no guest window
    // was asked for): then the guest must stay near the host. setGuestCenter = guest 0.
    bool setGuestCenter(bool on, float worldX, float worldZ) { return setGuestCenterAt(0, on, worldX, worldZ); }
    bool setGuestCenterAt(int k, bool on, float worldX, float worldZ);
    bool guestWindowActive() const { return guestOn[0] || guestOn[1] || guestOn[2]; }
    int guestWindowCapacity() const { return guestCap; }
    Chunk* findChunkAnywhere(int cx, int cz) const;   // the window, or still waiting in the save queue
    bool chunkFileMayExist(int cx, int cz) const;
    // A cell set from the other console: false if its chunk is not loaded and complete. notify (host): the neighbours react as to any change.
    bool applyCell(int gx, int gy, int gz, BlockType t, int meta, bool notify) const;
    void remoteChunkApplied(Chunk* c);   // after Chunk::remoteDataApplied: the neighbours refresh their borders
    int slotCount() const { return maxChunks; }
    Chunk* chunkInSlot(int i) const { return slotUsed[i] && !awaitingLoad[i] ? chunks[i] : nullptr; }
    bool ignite(int gx, int gy, int gz) const; // mechero: fuego en la celda si ahí hay aire
    bool extinguishFire(int gx, int gy, int gz) const; // World.onBlockHit: apaga el fuego de esa celda
    // Teleporter: busca el portal más cercano (en los chunks cargados) o construye uno, y da dónde queda el jugador (ojos)
    bool teleportToPortal(float worldX, float eyeY, float worldZ, unsigned int randSeed, float& outX, float& outEyeY, float& outZ) const;
    // Balde (ItemBucket.onItemRightClick): coordenadas de celda global (gx = chunkX*8 + xi, gy = yi, gz = chunkZ*8 + zi)
    bool isLiquidSourceAt(float x, float y, float z) const;               // fuente (nivel 0) de agua o lava
    BlockType bucketTakeSource(int gx, int gy, int gz) const;             // vacío -> lleno; AIR si no era una fuente
    bool bucketPlaceSource(int gx, int gy, int gz, BlockType flowingType) const; // lleno -> pone la fuente
    bool lavaInBox(float minX, float minY, float minZ, float maxX, float maxY, float maxZ) const; // World.isMaterialInBB
    bool anyLiquidInBox(float minX, float minY, float minZ, float maxX, float maxY, float maxZ) const; // World.getIsAnyLiquid
    bool portalInBox(float minX, float minY, float minZ, float maxX, float maxY, float maxZ) const;
    bool fireInBox(float minX, float minY, float minZ, float maxX, float maxY, float maxZ) const;      // World.isBoundingBoxBurning (fuego)    // Entity.doBlockCollisions: ¿toca un portal?
    bool typeInBox(BlockType t, float minX, float minY, float minZ, float maxX, float maxY, float maxZ) const; // ¿hay algún bloque de ese tipo en la caja?
    bool isInsideOfMaterial(float worldX, float testWorldY, float worldZ, bool lava) const;   // Entity.isInsideOfMaterial (agua o lava), con la altura de la superficie
    bool insideOpaqueBlock(float worldX, float testWorldY, float worldZ, float width = 0.6f) const;   // Entity.isEntityInsideOpaqueBlock (jugador de 0,6 de ancho; tendido en la cama, 0,2 como setSize(0.2, 0.2) de sleepInBedAt)

private:
    Chunk* chunks[CAP_CHUNKS];
    int chunkPosX[CAP_CHUNKS]; // coordenadas de chunk de cada slot
    int chunkPosZ[CAP_CHUNKS];
    bool slotUsed[CAP_CHUNKS];
    bool wasComplete[CAP_CHUNKS];

    int centerIndex; // índice del chunk donde está el jugador actualmente

    unsigned int seed;

    MC_HOT int worldToChunkCoord(float worldPos) const;
    // Slot of the chunk at chunk coordinates (cx, cz), or -1 if it is not loaded. Tries a small direct-mapped table first and
    // falls back to the linear scan. Every hint is checked against slotUsed/chunkPosX/chunkPosZ, so a stale entry can only cost
    // a scan, never return the wrong chunk (that is why nobody has to keep the table up to date).
    MC_HOT int findSlot(int cx, int cz) const;
    mutable unsigned char chunkLookup[256] = {};   // index: ((cx & 15) << 4) | (cz & 15); an 11 x 11 window never collides with itself
    // 1.1: chunks that are NOT loaded (the neighbours of the window edge, light and face queries past it) cost a full scan of every slot on
    // each query. A miss is remembered with the slot layout version; any change of slotUsed / chunkPosX / chunkPosZ bumps the version.
    struct SlotMiss { int cx, cz; unsigned int version; };
    mutable SlotMiss slotMiss[256] = {};
    unsigned int slotVersion = 1;
    int findOrCreateSlot(int cx, int cz, const int* protectX = nullptr, const int* protectZ = nullptr, int protectCount = 0);
    mutable Chunk* lastUsedChunk = nullptr;
    mutable int lastUsedChunkX = 0;
    mutable int lastUsedChunkZ = 0;
    mutable Chunk* lastLightChunk = nullptr;
    mutable int lastLightChunkX = 0;
    mutable int lastLightChunkZ = 0;

    struct LightNode { int bx, by, bz; u8 level; };
    static const int LIGHT_QUEUE_CAPACITY = 4096;
    static const int MAX_FLOOD_STEPS_PER_CALL = 400;
    // La luz del cielo se inunda en tandas chicas: lo que no entra en una tanda queda pendiente y sigue en los próximos cuadros
    // (antes una sola tanda de 400 pasos tardaba 25 a 80 ms en el bosque, y lo que sobraba se perdía)
    static const int SKY_FLOOD_STEPS_PER_CALL = 80;
    mutable LightNode skyPending[LIGHT_QUEUE_CAPACITY];
    mutable int skyPendingCount = 0;
    mutable LightNode lightQueue[LIGHT_QUEUE_CAPACITY];
    mutable LightNode relightSeeds[LIGHT_QUEUE_CAPACITY];

    void floodFillBlockLight(LightNode* seeds, int seedCount) const;
    void floodFillSkyLight(LightNode* seeds, int seedCount) const;
    void continueSkyFlood() const;   // una tanda de lo pendiente (se llama una vez por cuadro)

    int skylightSubtract = 0;

    Chunk* pool[CAP_CHUNKS + POOL_SPARE];
    bool poolInUse[CAP_CHUNKS + POOL_SPARE];
    int poolCount = 0;
    int poolSize = 0;
    int windowRadius = 1, windowSide = 3, windowCount = 9, maxChunks = 16;
    bool loadingBiome[CAP_CHUNKS] = {};   // leido del disco, calculando bioma y colores en varios cuadros (awaitingLoad sigue en true)
    bool fillPending = false;   // los chunks de la ventana más allá de los primeros 3 x 3 se crean ya con el juego en marcha, no en la pantalla de carga
    Chunk* acquireChunk(int cx, int cz);
    void releaseChunk(Chunk* c);
    void flushOnePendingSave();      // the whole save of one queued chunk, now (no free pool object)
    // 1.1: queued saves are written in pieces, one per frame: open, 6 x 2 KB, close (before: the whole file in one frame, ~9 ms)
    void stepPendingSave();
    void finishCurrentSave();        // completes the save in progress at once
    void finishSavesOf(int cx, int cz);   // before reading a chunk file: its queued or unfinished save goes first
    // 1.2: walking back to a chunk that is still waiting in the save queue: that object (blocks, metadata, edits) goes back into slot i
    // instead of being written and read again (the synchronous save + load gave the 50-57 ms "chunk save" spikes). False if none.
    bool rescuePendingSave(int i);
    bool saveKeep = false;   // 1.2: saveCur was taken back into the window: the end of its save must not release it
    // 1.1: chunk file being read in pieces (one per frame), see stepLoad
    void stepLoad();
    void cancelLoad();
    int loadSlot = -1;
    void* loadFile = nullptr;
    int loadPiece = 0;
    char loadName[96];
    int activeMode = 1, poolMode = 1;   // 1.1: current chunk mode, and the mode the pool was sized for
    bool forceRecenter = false;         // 1.1: the window changed: recompute the targets
    void applyMode(int mode);
    Chunk* saveCur = nullptr;
    // 1.2.2: write-back RAM cache of modified chunks that left the window. Each SD operation costs 30-150 ms on a DSi started from
    // TWiLight Menu++ (whatever its size), so instead of being written at once a chunk waits here (blocks + metadata, 12 KB) and is
    // written whole at a quiet moment, at most one every 30 iterations (every 60 while moving once the cache is 3/4 full). Walking back
    // takes it from here with no SD access. Save game, leaving and changing dimension write the rest (saveModifiedChunks). Off on the
    // guest, in multiplayer and in the emulator edition; when full, chunks go to the old save queue.
    struct CacheEntry { int cx, cz; u8* data; };
    static const int CACHE_MAX = 192;
    static const int CACHE_BYTES = Chunk::RAW_BLOCKS + Chunk::RAW_META;
    CacheEntry cache[CACHE_MAX];
    int cacheCount = 0, cacheCap = 0, cacheWriteWait = 0;
    bool quietNow = false;
    bool cachePut(Chunk* c);
    int cacheFind(int cx, int cz) const;
    void cacheDrop(int k);
    bool loadFromCache(int i);
    void cacheWriteOne();
    // 1.1: targets of the window move in progress (nearest first), created a few per frame
    int recX[CAP_CHUNKS], recZ[CAP_CHUNKS];
    int recCount = 0, recNext = 0, recCX = 0, recCZ = 0;
    // 1.2: the guest's window (host)
    int guestCap = 0;                          // guest windows this pool has room for
    bool guestOn[3] = {};
    int guestCX[3] = {}, guestCZ[3] = {};
    bool inGuestWindow(int cx, int cz) const;   // any of them (the same shape as the player's window)
    int guestWindowKey(int cx, int cz) const;   // heavy-work order inside the guest windows (-1 = in none)
    // 1.1: last horizontal look direction (from drawAll): chunks in front of the camera are generated before the ones behind it
    float lastLookX = 0.0f, lastLookZ = 0.0f;
    int lastLookX8 = 0, lastLookZ8 = 0;   // the same direction in 8.8 fixed point (priorityKey runs for every chunk every iteration)
    int priorityKey(int ddx, int ddz) const {
        const int d2 = ddx * ddx + ddz * ddz;
        int key = 2 * d2;
        const int dot = ddx * lastLookX8 + ddz * lastLookZ8;              // Q8
        if (dot < 0 && dot * dot > 7864 * d2) key += 5;   // more than ~110 degrees off the view (0.12 in Q16): about one ring later
        return key;
    }
    void* saveFile = nullptr;
    int savePiece = 0;
};

#endif