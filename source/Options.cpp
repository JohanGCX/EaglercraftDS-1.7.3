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
    s_data.terrainChoice = 0;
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
    s_data.viewBobbing = true;
    s_data.lrJump = false;
    FILE* f = fopen(OPTIONS_PATH, "rb");
    if (!f) return;
    unsigned char buf[43];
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
        if (n >= 25) s_data.terrainChoice = buf[24] <= 3 ? buf[24] : 0;   // 1.2: 0/1 as the old ON/OFF; 2 = Instant, 3 = Superflat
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
        if (n >= 42) s_data.viewBobbing = (buf[41] != 0);            // 1.2, appended
        if (n >= 43) s_data.lrJump = (buf[42] != 0);                 // 1.2, appended
        if (n >= 31) s_data.guiScale = (buf[30] <= 3) ? buf[30] : 1;   // 1.1, appended (0 = 9 px, 1 = 18 px default, 2 = 12 px, 3 = 15 px)
        if (n >= 30) s_data.lookSensitivity = (buf[29] >= 1 && buf[29] <= 20) ? buf[29] : 10;   // 1.1, appended: older files keep 100 %
    }
    fclose(f);
}

// 1.2: local multiplayer preset: the player's own values while it is active
static bool s_preset = false;
static unsigned char s_ownChunkMode = 1;

void Options::beginPreset(unsigned char chunkMode) {
    if (!s_preset) s_ownChunkMode = s_data.chunkMode;
    s_preset = true;
    s_data.chunkMode = chunkMode;
}

void Options::endPreset() {
    if (!s_preset) return;
    s_preset = false;
    s_data.chunkMode = s_ownChunkMode;
}

bool Options::presetActive() { return s_preset; }

static bool s_guest = false, s_guestOp = false;
static bool s_ownNoDamage = false, s_ownCreative = false, s_ownKeepInv = false;

void Options::beginGuestRules() {
    if (!s_guest) { s_ownNoDamage = s_data.noDamage; s_ownCreative = s_data.pseudoCreative; s_ownKeepInv = s_data.keepInventory; }
    s_guest = true; s_guestOp = false;
    s_data.noDamage = false; s_data.pseudoCreative = false; s_data.keepInventory = false;
}

void Options::endGuestRules() {
    if (!s_guest) return;
    s_guest = false; s_guestOp = false;
    s_data.noDamage = s_ownNoDamage; s_data.pseudoCreative = s_ownCreative; s_data.keepInventory = s_ownKeepInv;
}

void Options::setGuestOp(bool op) {
    if (!s_guest) return;
    s_guestOp = op;
    if (!op) { s_data.noDamage = false; s_data.pseudoCreative = false; }   // revoking OP turns them off
}

void Options::setGuestKeepInventory(bool on) { if (s_guest) s_data.keepInventory = on; }
bool Options::guestActive() { return s_guest; }
bool Options::guestLocked() { return s_guest && !s_guestOp; }

static bool saveFile();

bool Options::save() {
    if (!s_preset && !s_guest) return saveFile();
    // the file keeps the player's own values (the preset and the guest rules only last while the game is shared)
    const Data keep = s_data;
    if (s_preset) s_data.chunkMode = s_ownChunkMode;
    if (s_guest) { s_data.noDamage = s_ownNoDamage; s_data.pseudoCreative = s_ownCreative; s_data.keepInventory = s_ownKeepInv; }
    const bool ok = saveFile();
    s_data = keep;
    return ok;
}

static bool saveFile() {
    FILE* f = fopen(OPTIONS_PATH, "wb");
    if (!f) return false;
    unsigned char buf[43] = { 'M', 'C', 'O', '1', (unsigned char)(s_data.debugLargeChest ? 1 : 0), s_data.chunkMode,
                              s_data.seedMode, (unsigned char)(s_data.customSeedSet ? 1 : 0),
                              (unsigned char)(s_data.customSeed & 0xFF), (unsigned char)((s_data.customSeed >> 8) & 0xFF),
                              (unsigned char)((s_data.customSeed >> 16) & 0xFF), (unsigned char)((s_data.customSeed >> 24) & 0xFF),
                              s_data.controlMode, (unsigned char)(s_data.autoJump ? 1 : 0), (unsigned char)(s_data.clockCompassInvUpdate ? 1 : 0), (unsigned char)(s_data.particles ? 1 : 0), (unsigned char)(s_data.sound ? 1 : 0), (unsigned char)(s_data.inventoryMap ? 0 : 1), (unsigned char)(s_data.debugScreenOptions ? 1 : 0), s_data.difficulty, s_data.renderQuality, (unsigned char)(s_data.spikeLog ? 1 : 0), (unsigned char)(s_data.debugCoordsOnly ? 1 : 0), (unsigned char)(s_data.oldMobSpawnLimit ? 1 : 0), s_data.terrainChoice, (unsigned char)(s_data.music ? 1 : 0), 0, s_data.musicVolume, s_data.musicWait, s_data.lookSensitivity, s_data.guiScale, (unsigned char)(s_data.frameRate30 ? 1 : 0), (unsigned char)(s_data.fog ? 1 : 0), s_data.lodWalls, (unsigned char)(s_data.fps60 ? 1 : 0),
                              (unsigned char)(s_data.pseudoCreative ? 1 : 0), (unsigned char)(s_data.minimap ? 1 : 0),
                              (unsigned char)(s_data.noDamage ? 1 : 0), (unsigned char)(s_data.fpsCoords ? 1 : 0),
                              (unsigned char)(s_data.keepInventory ? 1 : 0), (unsigned char)(s_data.mcpeTouch ? 1 : 0),
                              (unsigned char)(s_data.viewBobbing ? 1 : 0), (unsigned char)(s_data.lrJump ? 1 : 0) };
    const bool ok = fwrite(buf, 1, sizeof(buf), f) == sizeof(buf);
    fclose(f);
    return ok;
}
