#include "Options.h"
#include <nds.h>
#include <stdio.h>
#include <string.h>

static const char* OPTIONS_PATH = "/mcdsefiles/options.dat";
static Options::Data s_data = { false, 0, 0, false, 0, 0, true, true, true, true, 2, true };  // cofre de depuracion apagado, modo fast y seed random (load() ajusta el modo segun el aparato)

Options::Data& Options::get() { return s_data; }

// Formato: "MCO1", banderas (bit 0 = debugLargeChest), modo de chunks, modo de seed, seed custom puesta (0/1), seed custom (4 bytes).
// Los archivos viejos son mas cortos: lo que falta queda en su valor por defecto.
void Options::load() {
    s_data.debugLargeChest = false;
    s_data.chunkMode = isDSiMode() ? 2 : 0;   // sin opcion guardada: DS normal arranca en fast, DSi en dsi
    s_data.seedMode = 0;
    s_data.customSeedSet = false;
    s_data.customSeed = 0;
    s_data.controlMode = 0;
    s_data.autoJump = true;
    s_data.clockCompassInvUpdate = true;
    s_data.particles = true;
    s_data.sound = true;
    s_data.music = true;
    s_data.musicWait = 1;
    s_data.musicVolume = 3;
    s_data.difficulty = 2;
    s_data.inventoryMap = true;
    s_data.debugScreenOptions = false;
    s_data.spikeLog = false;
    s_data.debugCoordsOnly = false;
    s_data.renderQuality = 0;
    s_data.oldMobSpawnLimit = false;
    s_data.oldTerrainGenerator = false;
    s_data.lookSensitivity = 10;   // 100 %
    s_data.guiScale = 1;           // normal (2x, the 1.0.x size)
    s_data.frameRate30 = true;     // 30 fps
    s_data.fog = true;
    s_data.lodWalls = 0;
    s_data.fps60 = false;
    s_data.pseudoCreative = false;
    s_data.minimap = true;
    s_data.noDamage = false;
    s_data.fpsCoords = false;
    s_data.keepInventory = false;
    s_data.mcpeTouch = false;
    FILE* f = fopen(OPTIONS_PATH, "rb");
    if (!f) return;
    unsigned char buf[41];
    size_t n = fread(buf, 1, sizeof(buf), f);
    if (n >= 5 && memcmp(buf, "MCO1", 4) == 0) {
        s_data.debugLargeChest = (buf[4] & 1) != 0;
        if (n >= 6 && buf[5] <= 2) s_data.chunkMode = buf[5];
        if (s_data.chunkMode == 2 && !isDSiMode()) s_data.chunkMode = 1;   // el archivo vino de una DSi: en una DS normal el modo dsi no existe, pasa a ds
        if (n >= 8) {
            s_data.seedMode = (buf[6] == 1) ? 1 : 0;
            s_data.customSeedSet = (buf[7] == 1);
        }
        if (n >= 12) s_data.customSeed = (unsigned int)buf[8] | ((unsigned int)buf[9] << 8) | ((unsigned int)buf[10] << 16) | ((unsigned int)buf[11] << 24);
        if (n >= 14) {
            s_data.controlMode = (buf[12] == 1) ? 1 : 0;
            s_data.autoJump = (buf[13] != 0);
        }
        if (n >= 15) s_data.clockCompassInvUpdate = (buf[14] != 0);
        if (n >= 16) s_data.particles = (buf[15] != 0);
        if (n >= 17) s_data.sound = (buf[16] != 0);
        if (n >= 18) s_data.inventoryMap = (buf[17] == 0);   // se guarda invertido (1 = desactivado): los archivos viejos con 0 quedan en true
        if (n >= 19) s_data.debugScreenOptions = (buf[18] == 1);
        if (n >= 20) s_data.difficulty = (buf[19] <= 3) ? buf[19] : 2;
        if (n >= 21) s_data.renderQuality = buf[20] == 0 ? 0 : 1;   // 1.1: high -> max; balanced / fast -> intelligent
        if (n >= 22) s_data.spikeLog = (buf[21] == 1);
        if (n >= 23) s_data.debugCoordsOnly = (buf[22] == 1);
        if (n >= 24) s_data.oldMobSpawnLimit = (buf[23] == 1);
        if (n >= 25) s_data.oldTerrainGenerator = (buf[24] == 1);
        if (n >= 29) s_data.musicWait = (buf[28] <= 2) ? buf[28] : 1;
        if (n >= 28) s_data.musicVolume = (buf[27] <= 5) ? buf[27] : 3;   // byte 26: reservado (era fastMusic en una version de prueba)
        if (n >= 26) s_data.music = (buf[25] != 0);   // appended at the end: older files keep music on
        if (n >= 32) s_data.frameRate30 = (buf[31] != 0);   // 1.1, appended
        if (n >= 33) s_data.fog = (buf[32] != 0);            // 1.1, appended
        if (n >= 34) s_data.lodWalls = buf[33] <= 2 ? buf[33] : 0;   // 1.1, appended
        if (n >= 35) s_data.fps60 = (buf[34] != 0);                  // 1.1, appended
        if (n >= 36) s_data.pseudoCreative = (buf[35] != 0);         // 1.1, appended
        if (n >= 37) s_data.minimap = (buf[36] != 0);                // 1.1, appended
        if (n >= 38) s_data.noDamage = (buf[37] != 0);               // 1.1, appended
        if (n >= 39) s_data.fpsCoords = (buf[38] != 0);              // 1.1, appended
        if (n >= 40) s_data.keepInventory = (buf[39] != 0);          // 1.1.1, appended
        if (n >= 41) s_data.mcpeTouch = (buf[40] != 0);              // 1.1.1, appended
        if (n >= 31) s_data.guiScale = (buf[30] <= 3) ? buf[30] : 1;   // 1.1, appended (0 = 9 px, 1 = 18 px default, 2 = 12 px, 3 = 15 px)
        if (n >= 30) s_data.lookSensitivity = (buf[29] >= 1 && buf[29] <= 20) ? buf[29] : 10;   // 1.1, appended: older files keep 100 %
    }
    fclose(f);
}

bool Options::save() {
    FILE* f = fopen(OPTIONS_PATH, "wb");
    if (!f) return false;
    unsigned char buf[41] = { 'M', 'C', 'O', '1', (unsigned char)(s_data.debugLargeChest ? 1 : 0), s_data.chunkMode,
                              s_data.seedMode, (unsigned char)(s_data.customSeedSet ? 1 : 0),
                              (unsigned char)(s_data.customSeed & 0xFF), (unsigned char)((s_data.customSeed >> 8) & 0xFF),
                              (unsigned char)((s_data.customSeed >> 16) & 0xFF), (unsigned char)((s_data.customSeed >> 24) & 0xFF),
                              s_data.controlMode, (unsigned char)(s_data.autoJump ? 1 : 0), (unsigned char)(s_data.clockCompassInvUpdate ? 1 : 0), (unsigned char)(s_data.particles ? 1 : 0), (unsigned char)(s_data.sound ? 1 : 0), (unsigned char)(s_data.inventoryMap ? 0 : 1), (unsigned char)(s_data.debugScreenOptions ? 1 : 0), s_data.difficulty, s_data.renderQuality, (unsigned char)(s_data.spikeLog ? 1 : 0), (unsigned char)(s_data.debugCoordsOnly ? 1 : 0), (unsigned char)(s_data.oldMobSpawnLimit ? 1 : 0), (unsigned char)(s_data.oldTerrainGenerator ? 1 : 0), (unsigned char)(s_data.music ? 1 : 0), 0, s_data.musicVolume, s_data.musicWait, s_data.lookSensitivity, s_data.guiScale, (unsigned char)(s_data.frameRate30 ? 1 : 0), (unsigned char)(s_data.fog ? 1 : 0), s_data.lodWalls, (unsigned char)(s_data.fps60 ? 1 : 0),
                              (unsigned char)(s_data.pseudoCreative ? 1 : 0), (unsigned char)(s_data.minimap ? 1 : 0),
                              (unsigned char)(s_data.noDamage ? 1 : 0), (unsigned char)(s_data.fpsCoords ? 1 : 0),
                              (unsigned char)(s_data.keepInventory ? 1 : 0), (unsigned char)(s_data.mcpeTouch ? 1 : 0) };
    const bool ok = fwrite(buf, 1, sizeof(buf), f) == sizeof(buf);
    fclose(f);
    return ok;
}
