#include <nds.h>
#include <time.h>
#include <stdio.h>
#include <fat.h>
#include <errno.h>
#include <dirent.h>
#include <unistd.h>
#ifdef __BLOCKSDS__
#include <nds/arm9/dldi.h>
#endif
#include <filesystem.h>
#include <math.h>
#include "ScreenImage.h"
#include "Renderer.h"
#include "ChunkManager.h"
#include "Player.h"
#include "Raycaster.h"
#include "Furnace.h"
#include "Texture.h"
#include "TextureAnim.h"
#include "Health.h"
#include "HealthHud.h"
#include "GameOverScreen.h"
#include "Options.h"
#include "SettingsMenu.h"
#include "PauseScreen.h"
#include "DebugChests.h"
#include "SheepModel.h"
#include "SheepManager.h"
#include "MobCull.h"
#include "AnimalManager.h"
#include "Maps.h"
#include "MapTexture.h"
#include "PumpkinBlur.h"
#include "McpeTouch.h"
#include "Minimap.h"
#include "DebugMenu.h"
#include "InfoOverlay.h"
#include "Weather.h"
#include "PortalLinks.h"
#include "Spawners.h"
#include "Sky.h"
#include "StartupSplash.h"
#include "Clouds.h"
#include "Particles.h"
#include "Sound.h"
#include "Music.h"
#include "TexturePack.h"
#include "TexturePackMenu.h"
#include "Skins.h"
#include "Trees.h"
#include "Controls.h"
#include "WorldConfig.h"
#include "MinecartManager.h"
#include "MinecartModel.h"
#include "BoatManager.h"
#include "PaintingManager.h"
#include "SignManager.h"
#include "TntManager.h"
#include "Projectiles.h"
#include "FishingHook.h"
#include "AnimItems.h"
#include "Dispenser.h"
#include "NoteBlocks.h"
#include "BoatModel.h"
#include "AnimalModel.h"
#include "HostileModel.h"
#include "HostileManager.h"
#include "Governor.h"
#include "Biome.h"
#include "Noise.h"
#include "SubScreenMenu.h"
#include "TopScreenMenu.h"
#include "WorldConfig.h"
#include "WorldSave.h"
#include "Liquid.h"
#include "ChestStore.h"
#include "BlockType.h"
#include "DroppedItem.h"
#include "GameplayHotbar.h"
#include "HotbarIcons.h"
#include "FallingBlocks.h"
#include "SteveModel.h"
#include "InventoryTop.h"
#include "ChatLog.h"
#include "Inventory.h"
#include "LoadingScreen.h"
#include "InventoryScreen.h"
#include "CraftingScreen.h"
#include "Recipes.h"
#include "PendingDrops.h"
#include "WorldSelectMenu.h"
#include "LocalMultiplayerMenu.h"
#include "JoinMenu.h"
#include "Net.h"
#include "Multiplayer.h"
#include "NameTag.h"
#include "MobSync.h"
#include "NewWorldMenu.h"
#include "Profiler.h"
#include "HandAnimations.h"
#include "PartialBlocks.h"
#include "Redstone.h"
#include "Pistons.h"
#include "Sleeping.h"

constexpr bool USE_WORLD_VIEW_BOBBING = true;  // el mismo balanceo también en la cámara del mundo

// Color del fondo y de la niebla del Nether, en la escala de 5 bits de la DS (0 a 31). La Beta usa (0.2, 0.03, 0.03), o sea (6, 1, 1):
// un marrón rojizo muy oscuro. Subí el rojo (y un poco el verde) para un Nether más rojizo.
constexpr int NETHER_SKY_R = 6, NETHER_SKY_G = 1, NETHER_SKY_B = 1;

enum GameState {
    STATE_MENU,
    STATE_WORLD_SELECT,
    STATE_CREATE_WORLD,
    STATE_LOADING,
    STATE_PLAYING,
    STATE_OPTIONS,
    STATE_TEXTUREPACKS,
    STATE_MULTIPLAYER,   // 1.2: Local Multiplayer screen (username, Host Game, Join Game)
    STATE_JOIN           // 1.2: Join Game list
};

// 1.1: 0 = nothing pending, 1 = loading just ended (the loading screen is still shown), 2 = first frame flushed, switch to 3D at the vblank
static int s_reveal3D = 0;

static void findLandChunkOffset(unsigned int seed, int& outChunkX, int& outChunkZ) {
    Noise::setSeed(seed);

    outChunkX = 0;
    outChunkZ = 0;

    float centerBiomeX = (float)(WorldConfig::SIZE_X / 2) * BiomeConfig::BIOME_NOISE_SCALE;
    float centerBiomeZ = (float)(WorldConfig::SIZE_Z / 2) * BiomeConfig::BIOME_NOISE_SCALE;
    float centerValue = Noise::biomeNoise2D(centerBiomeX, centerBiomeZ);

    if (BiomeConfig::getBiomeFromNoise(centerValue) != BiomeType::OCEAN) {
        return; // el origen ya es tierra, no hace falta buscar más
    }

    const int SEARCH_RADIUS_CHUNKS = 50;
    for (int radius = 1; radius <= SEARCH_RADIUS_CHUNKS; radius++) {
        for (int dx = -radius; dx <= radius; dx++) {
            for (int dz = -radius; dz <= radius; dz++) {
                float globalXi = dx * WorldConfig::SIZE_X + WorldConfig::SIZE_X / 2;
                float globalZi = dz * WorldConfig::SIZE_Z + WorldConfig::SIZE_Z / 2;

                float biomeValue = Noise::biomeNoise2D(globalXi * BiomeConfig::BIOME_NOISE_SCALE,
                                                         globalZi * BiomeConfig::BIOME_NOISE_SCALE);

                if (BiomeConfig::getBiomeFromNoise(biomeValue) != BiomeType::OCEAN) {
                    outChunkX = dx;
                    outChunkZ = dz;
                    return;
                }
            }
        }
    }
    // Si no se encontró nada en 50 chunks de radio (extremadamente
    // improbable), nos quedamos en el origen tal como estaba
}

static void getFaceOffset(BlockFace face, int& dx, int& dy, int& dz) {
    dx = dy = dz = 0;
    switch (face) {
        case BlockFace::NORTH:  dz = -1; break;
        case BlockFace::SOUTH:  dz = 1; break;
        case BlockFace::EAST:   dx = 1; break;
        case BlockFace::WEST:   dx = -1; break;
        case BlockFace::TOP:    dy = 1; break;
        case BlockFace::BOTTOM: dy = -1; break;
        default: break;
    }
}

// El frente del horno mira hacia el jugador (Player: forward = (-sin yaw, -cos yaw))
static int furnaceFrontDirFromYaw(float yawDeg) {
    float r = yawDeg * 3.14159265f / 180.0f;
    float s = sinf(r), c = cosf(r);
    if (fabsf(c) >= fabsf(s)) return (c > 0.0f) ? 0 : 1; // sur / norte
    return (s > 0.0f) ? 3 : 2;                           // este / oeste
}

bool inventoryOpen = false;
bool craftingOpen = false;

// Redstone: las cajas de las entidades que pisan las placas de presion (jugador, ovejas y objetos sueltos)
struct RedstoneEntityCtx { Player* const* player; DroppedItem* items; int itemCount; };
static void redstoneEnumerateEntities(void* user, Redstone::EntitySink sink, void* ctx) {
    const RedstoneEntityCtx* e = (const RedstoneEntityCtx*)user;
    const Player* p = *e->player;
    if (p) sink(ctx, p->x - 0.3f, p->y - 1.62f, p->z - 0.3f, p->x + 0.3f, p->y + 0.18f, p->z + 0.3f, false);
    float sb[12][6];
    const int n = SheepManager::collectBoxes(sb, 12);
    for (int i = 0; i < n; i++) sink(ctx, sb[i][0], sb[i][1], sb[i][2], sb[i][3], sb[i][4], sb[i][5], false);
    float cb[MinecartManager::MAX_CARTS][6];
    const int cn = MinecartManager::collectBoxes(cb, MinecartManager::MAX_CARTS);
    for (int i = 0; i < cn; i++) sink(ctx, cb[i][0], cb[i][1], cb[i][2], cb[i][3], cb[i][4], cb[i][5], true);   // las vagonetas pisan las placas de madera (no son mobs)
    for (int i = 0; i < e->itemCount; i++) {
        if (!e->items[i].isActive()) continue;
        const float x = e->items[i].getX(), y = e->items[i].getY(), z = e->items[i].getZ();
        sink(ctx, x - 0.125f, y - 0.125f, z - 0.125f, x + 0.125f, y + 0.125f, z + 0.125f, true);   // EntityItem: caja de 0,25
    }
}

// Redstone: las cajas de las vagonetas (el riel detector)
static void redstoneEnumerateMinecarts(void* user, Redstone::EntitySink sink, void* ctx) {
    (void)user;
    float cb[MinecartManager::MAX_CARTS][6];
    const int cn = MinecartManager::collectBoxes(cb, MinecartManager::MAX_CARTS);
    for (int i = 0; i < cn; i++) sink(ctx, cb[i][0], cb[i][1], cb[i][2], cb[i][3], cb[i][4], cb[i][5], false);
}

// 1.1: debug options -> pseudo-creative (Options::pseudoCreative): flying, no damage, nothing is used up (blocks, items, durability,
// buckets, arrows), blocks break after one tick without drops, and Throw deletes the held stack
static inline bool pseudoCreativeOn() { return Options::get().pseudoCreative; }

static void throwOneFromSlot(Inventory& inventory, DroppedItem droppedItems[], int maxItems,
                              int slotIndex, Player* player, bool wholeStack = false) {
    if (inventory.isSlotEmpty(slotIndex)) return;
    if (pseudoCreativeOn()) {   // 1.1: pseudo-creative: the stack disappears (hotbar Throw and inventory Throw alike)
        inventory.removeFromSlot(slotIndex, inventory.getSlotCount(slotIndex));
        return;
    }

    BlockType typeToThrow = inventory.getSlotType(slotIndex);
    bool tool = hasDurability(typeToThrow);
    int toolDurability = tool ? inventory.getSlotDurability(slotIndex) : -1;
    int amount = (wholeStack && !tool) ? inventory.getSlotCount(slotIndex) : 1;

    float dirX, dirY, dirZ;
    player->getLookDirection(dirX, dirY, dirZ);

    float velX = dirX * 0.3f;
    float velZ = dirZ * 0.3f;
    float velY = dirY * 0.3f + 0.1f;

    float throwX = player->x + dirX * 0.5f;
    float throwY = player->y - 0.3f;
    float throwZ = player->z + dirZ * 0.5f;

    for (int i = 0; i < maxItems; i++) {
        if (!droppedItems[i].isActive()) {
            droppedItems[i].spawn(throwX, throwY, throwZ, typeToThrow, true, velX, velY, velZ, toolDurability, amount);
            inventory.removeFromSlot(slotIndex, amount);
            return;
        }
    }
    // sin lugar en la lista de ítems sueltos: no se tira nada (antes el ítem se perdía)
}

static void drawBreakingOverlay(Chunk* chunk, int xi, int yi, int zi, float progress) {
    int stage = (int)(progress * 10.0f);
    if (stage > 9) stage = 9;
    if (stage < 0) return;

    // la grieta sigue la caja de seleccion (puerta, antorcha, nieve...), no la celda entera
    float bd[6];
    if (!chunk->getSelectionBounds(xi, yi, zi, bd)) return;

    const float e = 0.006f;   // un poco mas grande que la caja: el buffer de profundidad de la DS es de 15 bits
    const float x0 = bd[0] - 0.5f - e, y0 = bd[1] - 0.5f - e, z0 = bd[2] - 0.5f - e;
    const float x1 = bd[3] - 0.5f + e, y1 = bd[4] - 0.5f + e, z1 = bd[5] - 0.5f + e;

    float worldX = chunk->gridToWorldX(xi);
    float worldY = chunk->gridToWorldY(yi);
    float worldZ = chunk->gridToWorldZ(zi);

    const int u0 = stage * 16, v0 = 15 * 16;
    const int u1 = u0 + 16, v1 = v0 + 16;

    glBindTexture(0, Texture::textureID);
    glColor3b(255, 255, 255);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(5));   // sin culling: se ve desde cualquier lado y el orden de los vertices no importa

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
        glTranslatef(worldX, worldY, worldZ);
        glBegin(GL_QUADS);
#define BV(U, V, X, Y, Z) GFX_TEX_COORD = TEXTURE_PACK(inttot16(U), inttot16(V)); glVertex3v16(floattov16(X), floattov16(Y), floattov16(Z));
            BV(u0, v1, x0, y0, z1) BV(u1, v1, x1, y0, z1) BV(u1, v0, x1, y1, z1) BV(u0, v0, x0, y1, z1)   // +Z
            BV(u1, v1, x0, y0, z0) BV(u0, v1, x1, y0, z0) BV(u0, v0, x1, y1, z0) BV(u1, v0, x0, y1, z0)   // -Z
            BV(u0, v1, x0, y0, z0) BV(u1, v1, x0, y0, z1) BV(u1, v0, x0, y1, z1) BV(u0, v0, x0, y1, z0)   // -X
            BV(u0, v1, x1, y0, z1) BV(u1, v1, x1, y0, z0) BV(u1, v0, x1, y1, z0) BV(u0, v0, x1, y1, z1)   // +X
            BV(u0, v0, x0, y1, z1) BV(u1, v0, x1, y1, z1) BV(u1, v1, x1, y1, z0) BV(u0, v1, x0, y1, z0)   // arriba
            BV(u0, v0, x0, y0, z0) BV(u1, v0, x1, y0, z0) BV(u1, v1, x1, y0, z1) BV(u0, v1, x0, y0, z1)   // abajo
#undef BV
        glEnd();
    glPopMatrix(1);

    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG);   // el formato base de Renderer::setupProjection
}

// Velo del portal (GuiIngame.renderPortalOverlay): la textura del portal a pantalla completa, más opaca cuanto más tiempo llevás
// adentro (alfa = t^4 * 0,8 + 0,2). Sin animación ni la ondulación de cámara del original.
static void drawPortalOverlay(float timeInPortal) {
    float v = timeInPortal;
    if (v < 1.0f) {
        v *= v;
        v *= v;
        v = v * 0.8f + 0.2f;
    }
    int alpha = (int)(v * 30.0f);
    if (alpha < 1) alpha = 1;
    if (alpha > 30) alpha = 30;

    const int u0 = 14 * 16, v0 = 0; // celda (14,0) del atlas del terreno
    const int u1 = u0 + 16, v1 = v0 + 16;

    glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(7)); // sin niebla; con otro ID para mezclarse con lo que hay detrás
    glBindTexture(0, Texture::textureID);
    glColor3b(255, 255, 255);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
        glLoadIdentity();
        glTranslatef(0.0f, 0.0f, -0.15f); // pegado a la cámara, como la mira
        const float hw = 0.16f, hh = 0.12f; // un poco más que la mitad de la pantalla a esa distancia
        glBegin(GL_QUADS);
            GFX_TEX_COORD = TEXTURE_PACK(inttot16(u0), inttot16(v1)); glVertex3v16(floattov16(-hw), floattov16(-hh), floattov16(0));
            GFX_TEX_COORD = TEXTURE_PACK(inttot16(u1), inttot16(v1)); glVertex3v16(floattov16( hw), floattov16(-hh), floattov16(0));
            GFX_TEX_COORD = TEXTURE_PACK(inttot16(u1), inttot16(v0)); glVertex3v16(floattov16( hw), floattov16( hh), floattov16(0));
            GFX_TEX_COORD = TEXTURE_PACK(inttot16(u0), inttot16(v0)); glVertex3v16(floattov16(-hw), floattov16( hh), floattov16(0));
        glEnd();
    glPopMatrix(1);

    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG); // el formato base de Renderer::setupProjection
}

// ItemRenderer.renderFireInFirstPerson: dos llamas (terrain.png 31 y 47) a los lados de la pantalla, con alfa 0,9, mientras el jugador arde.
// Las texturas animadas del original no existen aqui: cada llama alterna entre las dos celdas y se espeja cada pocos ticks para que parpadee.
static void drawFireOverlay(u32 frames) {
    const int t = (int)(frames / 3);   // ticks de mundo
    // (1 << 11): los poligonos translucidos tambien escriben profundidad. Con glFlush(0) el hardware ordena los translucidos por su cuenta, y el agua
    // (translucida) a veces se dibujaba despues y tapaba las llamas. Ahora el agua que cae detras de las llamas no pasa la prueba de profundidad.
    glPolyFmt(POLY_ALPHA(28) | POLY_CULL_NONE | POLY_ID(15) | (1 << 11));
    glBindTexture(0, Texture::textureID);
    glColor3b(255, 255, 255);
    for (int k = 0; k < 2; k++) {
        const int cellRow = 1 + ((k + (t >> 1)) & 1);   // fila 1 (celda 31) o fila 2 (celda 47)
        int u0 = 15 * 16, u1 = u0 + 16;
        if (((t >> 2) + k) & 1) { int tmp = u0; u0 = u1; u1 = tmp; }   // espejo
        const int v0 = cellRow * 16, v1 = v0 + 16;
        const float sgn = (float)(k * 2 - 1);
        glMatrixMode(GL_MODELVIEW);
        glPushMatrix();
            glLoadIdentity();
            glTranslatef(0.0f, 0.0f, -0.15f);
            glTranslatef(-sgn * 0.24f * 0.3f, -0.3f * 0.3f, 0.0f);   // la escena del original (1 bloque a 0,5) llevada al plano de 0,15
            glRotateY(sgn * 10.0f);
            const float h = 0.15f;   // medio lado: 1 * 0,3 / 2
            glBegin(GL_QUADS);
                GFX_TEX_COORD = TEXTURE_PACK(inttot16(u1), inttot16(v1)); glVertex3v16(floattov16(-h), floattov16(-h), floattov16(0));
                GFX_TEX_COORD = TEXTURE_PACK(inttot16(u0), inttot16(v1)); glVertex3v16(floattov16( h), floattov16(-h), floattov16(0));
                GFX_TEX_COORD = TEXTURE_PACK(inttot16(u0), inttot16(v0)); glVertex3v16(floattov16( h), floattov16( h), floattov16(0));
                GFX_TEX_COORD = TEXTURE_PACK(inttot16(u1), inttot16(v0)); glVertex3v16(floattov16(-h), floattov16( h), floattov16(0));
            glEnd();
        glPopMatrix(1);
    }
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG);
}

// GuiGameOver.drawScreen: drawGradientRect(0, 0, ancho, alto, 0x60500000, 0xA0803030), un degradado a rojo vino sobre toda la pantalla de arriba.
// La DS admite una sola transparencia por polígono: se usa la promedio (0x80 = 16/31); el degradado de color sí se conserva.
static void drawDeathOverlay() {
    glPolyFmt(POLY_ALPHA(16) | POLY_CULL_NONE | POLY_ID(11));
    glBindTexture(0, 0); // sin textura, color plano

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
        glLoadIdentity();
        glTranslatef(0.0f, 0.0f, -0.15f); // pegado a la cámara, como la mira
        const float hw = 0.16f, hh = 0.12f;
        glBegin(GL_QUADS);
            glColor3b(0x80, 0x30, 0x30); glVertex3v16(floattov16(-hw), floattov16(-hh), floattov16(0)); // abajo: 0xA0803030
            glColor3b(0x80, 0x30, 0x30); glVertex3v16(floattov16( hw), floattov16(-hh), floattov16(0));
            glColor3b(0x50, 0x00, 0x00); glVertex3v16(floattov16( hw), floattov16( hh), floattov16(0)); // arriba: 0x60500000
            glColor3b(0x50, 0x00, 0x00); glVertex3v16(floattov16(-hw), floattov16( hh), floattov16(0));
        glEnd();
    glPopMatrix(1);

    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG); // el formato base de Renderer::setupProjection
}

// Velo de la cama (GuiIngame): 0x101020 con hasta 220/255 de alfa mientras duermes; amount de 0 a 1 (Sleeping::overlayAmount)
static void drawSleepOverlay(float amount) {
    int alpha = (int)(amount * 220.0f / 255.0f * 31.0f + 0.5f);
    if (alpha < 1) return;   // alfa 0 en la DS dibuja solo las aristas
    if (alpha > 31) alpha = 31;
    glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(12));
    glBindTexture(0, 0); // sin textura, color plano
    glColor3b(0x10, 0x10, 0x20);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
        glLoadIdentity();
        glTranslatef(0.0f, 0.0f, -0.15f); // pegado a la cámara, como la mira
        const float hw = 0.16f, hh = 0.12f;
        glBegin(GL_QUADS);
            glVertex3v16(floattov16(-hw), floattov16(-hh), floattov16(0));
            glVertex3v16(floattov16( hw), floattov16(-hh), floattov16(0));
            glVertex3v16(floattov16( hw), floattov16( hh), floattov16(0));
            glVertex3v16(floattov16(-hw), floattov16( hh), floattov16(0));
        glEnd();
    glPopMatrix(1);

    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG); // el formato base de Renderer::setupProjection
}

// Opcion inventoryMap (como la Legacy Edition): el jugador siempre lleva un mapa, de preferencia en la ultima casilla de la barra (slot 9)
static void ensureInventoryMap(Inventory* inv) {
    if (!inv || !Options::get().inventoryMap) return;
    for (int i = 0; i < Inventory::TOTAL_SIZE; i++)
        if (!inv->isSlotEmpty(i) && inv->getSlotType(i) == BlockType::MAP) return;
    int slot = -1;
    if (inv->isSlotEmpty(Inventory::HOTBAR_SIZE - 1)) slot = Inventory::HOTBAR_SIZE - 1;
    else for (int i = 0; i < Inventory::TOTAL_SIZE && slot < 0; i++) if (inv->isSlotEmpty(i)) slot = i;
    if (slot < 0) return;
    inv->setSlotDirect(slot, BlockType::MAP, 1);
    inv->setSlotDurability(slot, 0);   // sin asignar: se le da su numero la primera vez que se lleva en la mano
}

// Una flecha del jugador o del dispensador pega al jugador (EntityPlayer.attackEntityFrom): vida, invulnerabilidad y empuje. Devuelve false si no hizo dano.
struct ArrowHurtCtx { HealthState* hs; Player** player; };
static bool arrowHurtsPlayer(void* c, int amount, float srcX, float srcZ, bool hasSource) {
    ArrowHurtCtx* a = (ArrowHurtCtx*)c;
    const bool newHit = !((float)a->hs->heartsLife > (float)Health::HEARTS_HALVES_LIFE / 2.0f);
    if (!Health::attack(*a->hs, amount)) return false;
    Sound::playerHurt();
    if (newHit && hasSource && *a->player) (*a->player)->knockBack(srcX, srcZ);
    return true;
}

// Ciclo de dia y noche de la Beta 1.7.3: 24000 ticks de mundo a 20 por segundo (20 minutos). El juego corre a 60 cuadros por segundo, asi que
// gameTimeTicks cuenta cuadros (3 por tick de mundo). WorldProvider.calculateCelestialAngle + World.calculateSkylightSubtracted.
static const u32 FRAMES_PER_WORLD_TICK = 3;
static const u32 WORLD_DAY_TICKS = 24000;

// Debug screen counters (1.1 phase 0): drawn 3D frames and 20 Hz logic ticks since the last print, and the peak polygon/vertex count the GPU stored
static u32 s_dbgDraws = 0, s_dbgTicks = 0, s_dbgWindowStart = 0;
// 1.1: the same counters for the status line written every second to spikes.txt (Prof::statLine)
static u32 s_statDraws = 0, s_statTicks = 0, s_statStart = 0, s_statSeconds = 0;
static int s_statPolyPeak = 0, s_statVertPeak = 0;
static int s_dbgPolyPeak = 0, s_dbgVertPeak = 0;
static const u32 CYCLE_TICKS = WORLD_DAY_TICKS * FRAMES_PER_WORLD_TICK;
static const u32 DEBUG_NOON_TICKS = 6000 * FRAMES_PER_WORLD_TICK;        // para la depuracion (B): mediodia
static const u32 DEBUG_MIDNIGHT_TICKS = 18000 * FRAMES_PER_WORLD_TICK;   // y medianoche

static float computeCelestialAngle(u32 frames) {
    const float t = (float)(frames % CYCLE_TICKS) / (float)FRAMES_PER_WORLD_TICK;
    float a = t / (float)WORLD_DAY_TICKS - 0.25f;
    if (a < 0.0f) a += 1.0f;
    if (a > 1.0f) a -= 1.0f;
    const float raw = a;
    a = 1.0f - (float)((cos((double)a * 3.14159265358979) + 1.0) / 2.0);
    return raw + (a - raw) / 3.0f;
}

// brillo del cielo 0..1 (el cos(angulo)*2+0.5 recortado de World.calculateSkylightSubtracted y WorldProvider.func_4096_a)
// 1.2: the item named on the inventory's top screen: the slot picked to move, otherwise the item in hand
static BlockType invTopLabel(const Inventory& inv, int picked, int held) {
    const int s = picked >= 0 ? picked : held;
    return (s >= 0 && !inv.isSlotEmpty(s)) ? inv.getSlotType(s) : BlockType::AIR;
}
static u32 s_invModelFrames = 0;
static int s_chatPrime = 0;   // 1.2: playing iterations since the world started (the chat skips the names already there at first)   // 1.2: 60 Hz count that drives the inventory player's sway (MCPE getTimeS)

static float computeSkyBrightness(u32 frames) {
    float f = cosf(computeCelestialAngle(frames) * 3.14159265f * 2.0f) * 2.0f + 0.5f;
    if (f < 0.0f) f = 0.0f;
    if (f > 1.0f) f = 1.0f;
    return f;
}

static float computeNightFactor(u32 frames) { return 1.0f - computeSkyBrightness(frames); }

// World.calculateSkylightSubtracted: 0 (dia) a 11 (noche cerrada)
static int computeSkylightSubtract(u32 frames) {
    const float wf = (1.0f - Weather::rain(1.0f) * 5.0f / 16.0f) * (1.0f - Weather::thunder(1.0f) * 5.0f / 16.0f);
    int v = (int)((1.0f - computeSkyBrightness(frames) * wf) * 11.0f);
    if (v < 0) v = 0;
    if (v > 11) v = 11;
    return v;
}

// 1.2: NitroFS with BlocksDS. nitroFSInit(NULL) opens the .nds named by argv[0]. TWiLight Menu++ in DS mode (nds-bootstrap) passes
// a path on the DSi SD ("sd:/...") while only the DLDI drive ("fat:/", the same card through nds-bootstrap) is mounted in DS mode,
// so the same path is tried on the other drive too. s_nitroPath keeps the argv[0] seen, for the error screen.
static char s_nitroPath[96] = "(none)";
__attribute__((unused)) static bool openNitroFS() {
    const bool haveArgv = __system_argv->argvMagic == ARGV_MAGIC && __system_argv->argc >= 1 && __system_argv->argv && __system_argv->argv[0];
    if (haveArgv) snprintf(s_nitroPath, sizeof(s_nitroPath), "%s", __system_argv->argv[0]);
    if (nitroFSInit(nullptr)) return true;
    if (!haveArgv) return false;
    const char* a = __system_argv->argv[0];
    char alt[300];
    if (strncmp(a, "sd:", 3) == 0) { snprintf(alt, sizeof(alt), "fat:%s", a + 3); if (nitroFSInit(alt)) return true; }
    else if (strncmp(a, "fat:", 4) == 0) { snprintf(alt, sizeof(alt), "sd:%s", a + 4); if (nitroFSInit(alt)) return true; }
    else if (a[0] == '/') {
        snprintf(alt, sizeof(alt), "fat:%s", a); if (nitroFSInit(alt)) return true;
        snprintf(alt, sizeof(alt), "sd:%s", a);  if (nitroFSInit(alt)) return true;
    }
    return false;
}

int main(void) {
    // 1.2: boot marker (diagnosis of the DSi-mode white screens): both screens turn dark blue as soon as main() runs. If they stay white,
    // the program never got here (the loader, or the ARM7 core, stopped first). The console and the splash cover it right after.
    videoSetMode(MODE_0_2D); videoSetModeSub(MODE_0_2D);
    BG_PALETTE[0] = RGB15(0, 0, 12); BG_PALETTE_SUB[0] = RGB15(0, 0, 12);
    // DSi mode: ask for the 133 MHz ARM9 clock (SCFG_CLK bit 0). If the launcher already left it on this changes nothing; on a regular DS it is skipped.
    // All frame budgets are measured with the bus timers (33.5 MHz), which do not change, so the same budget simply does more work.
#ifndef MC_NO_DSI_BOOST
    if (isDSiMode()) *(volatile u16*)0x04004004 |= 1;
#endif
    consoleDemoInit();

    Renderer renderer;
    renderer.init();
    renderer.setupProjection();

    // 1.1: libfat and NitroFS start before the logos, because every full-screen image (logos, menus, inventories) now lives in NitroFS
#ifdef MC_EMULATOR
    // Emulator edition: emulators such as DraStic or melonDS for Android have no SD card, and libfat there fails or never returns.
    // libfat is not started. With no loader path (emulators boot the .nds directly), NitroFS reads the .nds through direct card reads,
    // which every emulator supports. Paths like /mcdsefiles/... then point inside NitroFS, where they do not exist: every save and every
    // option file simply fails, and the game runs with defaults.
    const bool fatReady = false;
    const int fatErr = 0;
    iprintf("\x1b[2J Emulator edition (no saves)\n\n boot: NitroFS...\n");
    const bool nitroReady = nitroFSInit(nullptr);
    iprintf(nitroReady ? " boot: NitroFS OK\n" : " boot: NitroFS FAILED\n");
#else
    // 1.2: where the DLDI driver (the SD card in DS mode) runs. Holding L while booting forces the ARM9 (as devkitPro's libfat), R the ARM7.
#ifdef __BLOCKSDS__
    scanKeys();
    {
        const u32 k = keysHeld();
        if (k & KEY_L) dldiSetMode(DLDI_MODE_ARM9);
        else if (k & KEY_R) dldiSetMode(DLDI_MODE_ARM7);
        else if (!isDSiMode() && io_dldi_data && !(io_dldi_data->ioInterface.features & FEATURE_ARM7_CAPABLE)) {
            // 1.2: the driver nds-bootstrap gives in DS mode (TWiLight Menu++ on a DSi) only starts on the ARM7, although its header does not
            // say so (tested: R works, ARM9 fails). Flashcart drivers start on the ARM9 as always. So: try the ARM9, use the ARM7 if it fails.
            if (io_dldi_data->ioInterface.features & FEATURE_SLOT_NDS) sysSetCardOwner(BUS_OWNER_ARM9);
            if (io_dldi_data->ioInterface.features & FEATURE_SLOT_GBA) sysSetCartOwner(BUS_OWNER_ARM9);
            const bool ok9 = io_dldi_data->ioInterface.startup() && io_dldi_data->ioInterface.isInserted();
            dldiSetMode(ok9 ? DLDI_MODE_ARM9 : DLDI_MODE_ARM7);
        }
    }
#endif
    // 1.2: a bigger FAT sector cache. fatInitDefault() of BlocksDS only uses the free part of the DLDI area (~12-16 KB); devkitPro's libfat
    // had 64 KB, and with 16 KB every chunk file, NitroFS image and music block read the FAT and the folders from the card again (menus
    // taking seconds, stutter while chunks load). DSi mode has 16 MB: 256 KB. DS mode: 40 KB (RAM is short there). Pages of 4 KB.
    const bool fatReady = fatInit(isDSiMode() ? 64 : 10, true);
    const int fatErr = errno;
    char fatCwd[128] = "";
    if (fatReady && !getcwd(fatCwd, sizeof(fatCwd))) fatCwd[0] = 0;
    const bool nitroReady = openNitroFS();
    // 1.2: BlocksDS' nitroFSInit makes nitro:/ the current directory. Every save path is absolute without a drive (/mcdsefiles/...), so
    // after it they all pointed inside the .nds: no worlds, no options, nothing written. Back to the SD card's directory set by fatInit.
    if (fatReady && (!fatCwd[0] || chdir(fatCwd) != 0) && chdir("fat:/") != 0) chdir("sd:/");
#endif
    if (!nitroReady) {
        // Without NitroFS the menus would be blank: say why and how to fix it (the game keeps going, the touch buttons still work)
        consoleDemoInit();
        iprintf("\x1b[2J\n NitroFS could not be opened.\n\n The menus and inventories are\n stored inside the .nds file.\n\n Start the game from a loader\n that passes the .nds path\n (TWiLight Menu++, nds-bootstrap,\n a recent flashcart kernel).\n");
        iprintf("\n %s mode, FAT %s (err %d)\n argv[0]: %.60s\n", isDSiMode() ? "DSi" : "DS", fatReady ? "ok" : "failed", fatErr, s_nitroPath);   // 1.2
#ifdef __BLOCKSDS__
        if (!isDSiMode() && io_dldi_data)
            iprintf(" DLDI: %.26s\n feat %lx, on ARM%d\n", io_dldi_data->friendlyName, (unsigned long)io_dldi_data->ioInterface.features,
                    dldiGetMode() == DLDI_MODE_ARM7 ? 7 : 9);
#endif
        iprintf("\n Press any button to continue.");
        do { swiWaitForVBlank(); scanKeys(); } while (!keysDown());
    }

    // 1.2: storage check, held SELECT while booting: what the game sees of the SD card (the worlds and the options are in /mcdsefiles)
    scanKeys();
    if (keysHeld() & KEY_SELECT) {
        consoleDemoInit();
        char cwd[80] = "?";
        if (!getcwd(cwd, sizeof(cwd))) snprintf(cwd, sizeof(cwd), "(getcwd failed)");
        iprintf("\x1b[2J Storage check (SELECT at boot)\n\n %s mode, FAT %s (err %d)\n NitroFS %s\n cwd: %.50s\n argv0: %.50s\n\n",
                isDSiMode() ? "DSi" : "DS", fatReady ? "ok" : "FAILED", fatErr, nitroReady ? "ok" : "FAILED", cwd, s_nitroPath);
        static const char* const DIRS[] = { "/mcdsefiles", "/mcdsefiles/worlds", "sd:/mcdsefiles", "fat:/mcdsefiles", "/" };
        for (const char* path : DIRS) {
            DIR* d = opendir(path);
            int n = 0;
            if (d) { while (readdir(d)) n++; closedir(d); }
            iprintf(" %-19s %s", path, d ? "" : "missing\n");
            if (d) iprintf("%d entries\n", n);
        }
        {
            DIR* d = opendir("/mcdsefiles/worlds");
            if (d) {
                iprintf(" worlds:");
                int shown = 0;
                while (struct dirent* e = readdir(d)) { if (shown < 6) iprintf(" %.12s", e->d_name); shown++; }
                closedir(d);
                iprintf("\n");
            }
        }
        errno = 0;
        FILE* tf = fopen("/mcdsefiles/sdtest.txt", "wb");
        const bool wrote = tf && fwrite("ok\n", 1, 3, tf) == 3;
        const int werr = errno;
        if (tf) fclose(tf);
        iprintf("\n write /mcdsefiles/sdtest.txt:\n %s (err %d)\n\n Press A to continue.", wrote ? "ok" : "FAILED", werr);
        do { swiWaitForVBlank(); scanKeys(); } while (!(keysDown() & KEY_A));
    }

    StartupSplash::show();   // logos de Eagtek y Mojang (1 s cada uno) al arrancar, antes de cargar nada

    u32 gameTimeTicks = 0;
    int dlMaxKB = 0;
    int lastSkylightStep = -1;

    // Dimensiones: 0 = superficie, -1 = Nether. Quedarse 4 s dentro de un portal (EntityPlayerSP.onLivingUpdate) lleva al otro mundo.
    int currentDimension = 0;
    float timeInPortal = 0.0f;
    int timeUntilPortal = 20;      // EntityPlayer.timeUntilPortal arranca en 20
    bool inPortalFlag = false;
    unsigned char chunkModeAtOptions = 0;
    bool reloadChunkModeRequested = false;
    bool arrivalPending = false;   // al terminar de cargar el mundo nuevo, el jugador aparece en (arrivalX, arrivalZ)
    HealthState healthState;       // vida del jugador (Health.h)
    bool hudHeadInWater = false;   // la cabeza bajo el agua: muestra las burbujas
    float deathCamX = 0.0f, deathCamY = 0.0f, deathCamZ = 0.0f;   // donde estaban los ojos al morir: la camara se queda ahi, fija
    float trampleWalked = 0.0f, tramplePrevX = 0.0f, tramplePrevZ = 0.0f;   // Entity.distanceWalkedModified: cada paso de mas de 1 sobre tierra de cultivo la puede pisotear
    int trampleNextStep = 1;
    bool tramplePrevValid = false;
    bool deathHandled = false;     // la muerte ya se procesó (el inventario se suelta una sola vez)
    // 1.2 phase 6 (local multiplayer, Nether): waiting in a portal for the other player; dead in the Nether waiting to respawn; the next
    // portal arrival goes where the host is (the guest following it) instead of looking for a portal
    bool mpPortalReady = false, mpRespawnWait = false, mpFollowHost = false;
    bool respawnPending = false;
    bool hotRespawn = false;   // 1.1: respawn on the surface without reloading the world: the chunk window just moves to the spawn point   // al terminar de cargar, el jugador aparece en el punto de aparición del mundo
    float arrivalX = 0.0f, arrivalZ = 0.0f;
    bool portalLinkUsed = false;   // 1.2: the arrival point was moved to a remembered portal (PortalLinks)
    float portalLinkX = 0.0f, portalLinkZ = 0.0f;

    // Dormir (EntityPlayer.sleeping / sleepTimer / bedChunkCoordinates / playerSpawnCoordinate). Las celdas son globales (gx, gy, gz) de la mitad de la cama con el bit 8
    bool sleeping = false;
    int sleepTimer = 0;                   // sube a 100 durmiendo (velo y noche saltada) y a 110 al despertar (el velo se va)
    int bedGx = 0, bedGy = 0, bedGz = 0;  // la cama donde se duerme
    int bedDir = 0;                       // su direccion (metadata & 3)
    int sleepLastHealth = 20;             // para despertar al recibir dano
    bool bedSpawnSet = false;             // hay punto de reaparicion en una cama (bed.dat)
    float worldSpawnX = 0.0f, worldSpawnZ = 0.0f;   // punto de aparicion del mundo: a lo que apunta la brujula
    bool worldSpawnSet = false;
    int bedSpawnGx = 0, bedSpawnGy = 0, bedSpawnGz = 0;
    bool respawnAtBed = false;            // el mundo que se esta cargando para reaparecer esta centrado en la cama

    bool controlsInverted = false;
    bool hasSavedWorld = false;
    bool consoleVisible = false;
    bool debugMenuOpen = false;   // 1.1: the debug menu (DebugMenu) is on the bottom screen; the game keeps running
    bool autoJumpEnabled = true;
    int controlMode = 0;
    bool thirdPerson = false;     // camara en tercera persona (minibutton2), vista trasera de Beta 1.7.3
    bool paused = false;          // menu de pausa abierto: el juego se detiene (GuiIngameMenu.doesGuiPauseGame); siguen la musica y la carga de chunks
    int pauseView = 0;            // 0 = cerrado, 1 = menu de pausa, 2 = opciones (consola)
    bool saveRequested = false;   // boton Save game del menu de pausa
    bool quitRequested = false;   // boton Quit to title del menu de pausa
    bool pauseSaved = false;      // 1.2: the world was saved from this visit to the pause menu (no "Quit without saving?"; Save greyed)

    Chunk* miningChunk = nullptr;
    int miningXi = -1, miningYi = -1, miningZi = -1;
    int miningChunkX = 0, miningChunkZ = 0;
    float miningDamage = 0.0f;   // PlayerControllerSP.curBlockDamage: 0 a 1, se rompe al llegar a 1 (ver getBlockStrength en BlockType.h)
    int miningHitWait = 0;       // PlayerControllerSP.blockHitWait: pausa de 5 ticks tras romper un bloque

    unsigned int canaryBeforeSlot = 0xDEADBEEF;
    int selectedSlot = 0;
    unsigned int canaryAfterSlot = 0xCAFEBABE;

    int craftingSelectedRecipe = -1;
    int inventorySelectedSlot = -1;
    bool craftingUsingTable = false;
    bool furnaceOpen = false;
    FurnaceData* openFurnace = nullptr;
    int furnaceSelectedSlot = 0;
    bool chestOpen = false;       // menú del cofre abierto (la pantalla de arriba muestra el cofre; la de abajo, el inventario)
    ChestView chestView;
    int chestSelectedSlot = 0;
    int furnaceLastLeftSlot = 0;
    bool furnaceLitOpen = false;

    static int prevSelectedSlotDiag = 0;
    int prevDurabilityDiag[Inventory::TOTAL_SIZE] = {0};
    bool diagInitialized = false;
    bool selectedSlotChangedByTouch = false;

    if (!fatReady) {
#ifndef MC_EMULATOR
        iprintf("ERROR: libfat init failed\n");
#endif
    } else {
        iprintf("libfat initialized\n");
    }
    // NitroFS (started before the logos): files packed inside the .nds (nitrofiles/: music and, since 1.1, the 2D screens)
    if (!nitroReady) iprintf("NitroFS not available\n");
#ifdef MC_EMULATOR
    iprintf(" boot: profiler\n");
#endif
    Prof::init();
    WorldSave::ensureDirectoryStructure();
#ifdef MC_EMULATOR
    iprintf(" boot: folders\n");
#endif
#ifdef MC_EMULATOR
    iprintf(" boot: options\n");
#endif
    Options::load();
#ifdef MC_EMULATOR
    iprintf(" boot: sound\n");
#endif
    Sound::init();   // los menus tambien suenan
    Controls::load();   // perfiles de controles (controlsprofile.dat)
    autoJumpEnabled = Options::get().autoJump;
    controlMode = Options::get().controlMode;
    WorldSave::recoverInterruptedSession();

#ifdef MC_EMULATOR
    iprintf(" boot: textures\n");
#endif
    if (Texture::loadItemsAtlas()) {
        iprintf("Items loaded OK\n");
    } else {
        iprintf("ERROR loading items\n");
    }

    if (Texture::loadTerrainAtlas()) {
        iprintf("Terrain loaded OK\n");
    } else {
        iprintf("ERROR loading terrain\n");
    }

    if (Texture::loadIconsAtlas()) {
        iprintf("Icons loaded OK\n");
    } else {
        iprintf("ERROR loading icons\n");
    }
    SheepModel::init();
    MinecartModel::init();
    BoatModel::init();
    AnimalModel::init();
    HostileModel::init();
    SteveModel::init();
    TextureAnim::init(); // fuego y portal animados (el atlas del terreno ya está cargado)
    AnimItems::init();   // brujula y reloj animados (el atlas de items ya esta cargado)
    Texture::initArmorData();   // 1.1: armor textures from NitroFS into RAM, before the texture pack may replace them
#ifdef MC_EMULATOR
    iprintf(" boot: texture pack\n");
#endif
#ifndef MC_EMULATOR   // emulator edition: no SD card, so no texture packs or skins (and no cache to write)
    TexturePack::boot();   // el texture pack elegido (terrain e items); si ya no esta o fallo, vuelve a Default
#endif

#ifdef MC_EMULATOR
    iprintf(" boot: skin\n");
#endif
#ifndef MC_EMULATOR   // emulator edition: no SD card, so no texture packs or skins (and no cache to write)
    Skins::boot();   // la skin elegida se escribe sobre char.png antes de subirla; si ya no esta o fallo, vuelve a Default
#endif
    if (Texture::loadSkinAtlas()) {
        iprintf("Skin loaded OK\n");
    } else {
        iprintf("ERROR loading skin\n");
    }

    // Las texturas de entidades van al final: asi, al soltarlas para el panorama del menu, quedan juntas con el espacio libre (32 KB seguidos)
    if (Texture::loadSheepAtlas()) {
        iprintf("Sheep loaded OK\n");
    } else {
        iprintf("ERROR loading sheep\n");
    }
    if (Texture::loadCartAtlas()) {
        iprintf("Minecart loaded OK\n");
    } else {
        iprintf("ERROR loading minecart\n");
    }
    if (Texture::loadBoatAtlas()) {
        iprintf("Boat loaded OK\n");
    } else {
        iprintf("ERROR loading boat\n");
    }
    if (Texture::loadAnimalAtlases()) {
        iprintf("Animals loaded OK\n");
    } else {
        iprintf("ERROR loading animals\n");
    }
    if (Texture::loadHostileAtlases()) {
        iprintf("Hostiles loaded OK\n");
    } else {
        iprintf("ERROR loading hostiles\n");
    }

#ifdef MC_EMULATOR
    iprintf(" boot: menus\n");
#endif
    StartupSplash::finish();   // todo cargado: la pantalla de abajo vuelve a la normalidad y el menu toma las dos pantallas
    SubScreenMenu::init(WorldSave::worldSlotExists(1));
    TopScreenMenu::initFromSplash();   // 1.1: Mojang logo -> panorama directly

    GameState state = STATE_MENU;
    bool mpHostMode = false;   // 1.2: the world selector was opened from Local Multiplayer -> Host Game
    Mp::WorldInfo guestInfo = {};   // 1.2: guest of a local multiplayer game: the host's world (startWorld takes it while Mp::isGuest())
    bool guestStart = false;        // 1.2: the guest appears next to the host when the loading ends
    const char* mpLeaveMsg = nullptr;   // 1.2: the guest leaves the world because of this (back to Join Game with the message)

    ChunkManager* chunkManager = nullptr;
    Player* player = nullptr;

    const int MAX_DROPPED_ITEMS = 64; // al morir se sueltan hasta 36 pilas del inventario de golpe (1.1: 64, the items no longer merge on the ground)
    static DroppedItem droppedItems[MAX_DROPPED_ITEMS];   // 1.1: static (main RAM) instead of the small main stack: 64 x 104 bytes
    RedstoneEntityCtx redstoneCtx = { &player, droppedItems, MAX_DROPPED_ITEMS };

    unsigned int canaryBeforeInventoryPtr = 0xFEEDFACE;
    Inventory* inventory = nullptr;
    unsigned int canaryAfterInventoryPtr = 0xBAADF00D;

    unsigned int entropyCounter = 0;
    int frameCounter = 0;
    int framesSinceRender = 0;   // 1.1: vblank periods since the last drawn 3D frame (30 fps: draw every 2, 20 fps: every 3)
    // 1.1: real-time pacing. Each loop iteration measures how many vblank periods really passed (hardware timer) instead of assuming one.
    // frameCounter (3 per 20 Hz tick) and the world clock advance by that much, so the logic keeps 20 ticks per second even when drawing or
    // chunk work makes an iteration long: a late tick runs in the next iteration without waiting for the vblank, and while more than one tick
    // is late the 3D frame is skipped and the chunk work is cut (catch-up). Before, a long iteration simply made the whole game slower.
    const u32 FRAME_TICKS = 560190;   // 33513982 / 59,8261 Hz
    u32 paceLast = 0, paceAcc = 0;
    bool paceInit = false;           // false: the next in-game iteration starts the clock again (world start, reload, dimension change)
    int elapsedFrames = 0;

    // 1.2: this console for the multiplayer session (Mp::update), every iteration while a world is open
    auto mpUpdate = [&](bool loading) {
        if (!Mp::active() || !chunkManager || !player) return Mp::EV_NONE;
        Mp::Local me;
        me.cm = chunkManager;
        me.x = player->x; me.y = player->y; me.z = player->z; me.yaw = player->yaw; me.pitch = player->pitch;
        me.sneaking = player->isSneaking();
        me.dimension = currentDimension;
        me.time = gameTimeTicks;
        me.seed = chunkManager->getSeed();
        me.terrainGen = WorldConfig::terrainGen();
        me.spawnX = worldSpawnX; me.spawnZ = worldSpawnZ; me.spawnSet = worldSpawnSet;
        me.loading = loading;
        // phase 4: what the other console draws of this player
        me.held = (inventory && !inventory->isSlotEmpty(selectedSlot)) ? (u8)inventory->getSlotType(selectedSlot) : 0;
        me.swing = HandAnimations::getSwingProgress(1.0f);
        for (int a = 0; a < 4; a++) {
            const int as = Inventory::ARMOR_BASE + a;
            me.armor[a] = (inventory && !inventory->isSlotEmpty(as) && isArmor(inventory->getSlotType(as))) ? (signed char)armorMaterial(inventory->getSlotType(as)) : (signed char)-1;
        }
        if (inventory && !inventory->isSlotEmpty(Inventory::ARMOR_BASE) && inventory->getSlotType(Inventory::ARMOR_BASE) == BlockType::PUMPKIN) me.armor[0] = SteveModel::PUMPKIN_HEAD;
        me.hurt = healthState.hurtTime > 0;
        me.dead = healthState.dead;
        me.asleep = sleeping && sleepTimer >= Sleeping::FULL_ASLEEP;
        me.portalReady = mpPortalReady;
        me.respawnWait = mpRespawnWait;
        me.sleepDir = sleeping ? bedDir : -1;
        me.riding = MinecartManager::isRiding() || BoatManager::isRiding() || AnimalManager::isRiding();
        me.inv = inventory;
        me.health = healthState.health;
        Mp::setDroppedItems(droppedItems, MAX_DROPPED_ITEMS);   // phase 5: the world's items (host: shared; guest: forwarded to the host)
        return Mp::update(me);
    };

    auto startWorld = [&](bool loadExisting, int worldNum, const char* newName, bool useCustomSeed, unsigned int customSeed) {
        state = STATE_LOADING;
        TopScreenMenu::suspend();
        LoadingScreen::show(loadExisting ? "Loading level" : "Generating level");   // Minecraft.startWorld -> changeWorld2
        hotRespawn = false; respawnPending = false; arrivalPending = false;   // 1.1: nothing left from the last world
        ChatLog::clear(); s_chatPrime = 0;   // 1.2: the multiplayer chat starts empty

        const bool guest = Mp::isGuest();   // 1.2: the host's world: nothing of it is read from or written to this SD
        if (guest) {
            WorldSave::beginSessionGuest();
        } else if (loadExisting) {
            WorldSave::beginSessionLoad(worldNum);
        } else {
            WorldSave::beginSessionNew();
            WorldSave::writeActiveWorldName(newName);   // nombre propio (vacio = World N)
        }

        char metaPath[80];
        WorldSave::getBaseFilePath("meta.dat", metaPath);

        static WorldMetadata loadedMeta;
        hasSavedWorld = !guest && loadExisting && WorldSave::loadMetadata(loadedMeta, metaPath);

        // Terrain generator: a new world uses the current one (or the original one with debug options -> oldterraingenerator); a saved world keeps
        // the one it was made with (meta.dat written before this field existed reads it as 0 = original generator), so old worlds do not get seams
        // between saved and newly generated chunks.
        {
            const int choice = Options::get().terrainChoice;   // 1.2: Debug Options -> Terrain Gen
            const int newWorldGen = choice == 1 ? 0 : choice == 2 ? WorldConfig::TERRAIN_INSTANT : choice == 3 ? WorldConfig::TERRAIN_SUPERFLAT
                                                                          : WorldConfig::CURRENT_TERRAIN_GEN;
            int tg = guest ? guestInfo.terrainGen : loadExisting ? (hasSavedWorld ? loadedMeta.terrainGen : 0) : newWorldGen;
            if (!WorldConfig::validTerrainGen(tg)) tg = 0;
            WorldConfig::setTerrainGen(tg);
        }

        unsigned int worldSeed;
        inventory = new Inventory();

        // Dimensión guardada (dim.dat: -1 = Nether). Un mundo sin ese archivo está en la superficie.
        currentDimension = 0;
        if (hasSavedWorld) {
            char dimPath[80];
            WorldSave::getBaseFilePath("dim.dat", dimPath);
            FILE* dimFile = fopen(dimPath, "rb");
            if (dimFile) {
                int savedDim = 0;
                if (fread(&savedDim, sizeof(int), 1, dimFile) == 1 && savedDim == -1) currentDimension = -1;
                fclose(dimFile);
            }
        }
        if (guest) currentDimension = guestInfo.dimension == -1 ? -1 : 0;   // 1.2: the host's dimension
        WorldSave::setActiveDimension(currentDimension);
        Chunk::setDimension(currentDimension);
        Liquid::setHell(currentDimension == -1);
        timeInPortal = 0.0f;
        timeUntilPortal = 20;
        inPortalFlag = false;
        arrivalPending = false;
        healthState = HealthState();
        deathHandled = false;
        respawnPending = false;
        sleeping = false; sleepTimer = 0; respawnAtBed = false;
        bedSpawnSet = false;
        worldSpawnSet = false;
        AnimItems::reset();
        if (hasSavedWorld) {
            char healthPath[80];
            WorldSave::getBaseFilePath("health.dat", healthPath);
            FILE* healthFile = fopen(healthPath, "rb");
            if (healthFile) {
                int h = 0;
                if (fread(&h, sizeof(int), 1, healthFile) == 1 && h >= 1 && h <= Health::MAX_HEALTH) { healthState.health = h; healthState.prevHealth = h; }
                fclose(healthFile);
            }
            // bed.dat: el punto de reaparicion en una cama (flag, gx, gy, gz)
            char bedPath[80];
            WorldSave::getBaseFilePath("bed.dat", bedPath);
            FILE* bedFile = fopen(bedPath, "rb");
            if (bedFile) {
                int v[4] = { 0, 0, 0, 0 };
                if (fread(v, sizeof(int), 4, bedFile) == 4 && v[0] == 1) { bedSpawnSet = true; bedSpawnGx = v[1]; bedSpawnGy = v[2]; bedSpawnGz = v[3]; }
                fclose(bedFile);
            }
        }

        if (guest) {
            worldSeed = guestInfo.seed;
        } else if (hasSavedWorld) {
            worldSeed = loadedMeta.seed;
        } else if (useCustomSeed) {
            worldSeed = customSeed;   // la que se escribio en Create world, o la "custom default seed" de Options
        } else {
            touchPosition seedTouch;
            touchRead(&seedTouch);
            worldSeed = entropyCounter ^ (seedTouch.px * 7919) ^ (seedTouch.py * 104729);
        }

        int startChunkX, startChunkZ;
        findLandChunkOffset(worldSeed, startChunkX, startChunkZ);
        if (guest) {   // 1.2: the window starts around the host
            startChunkX = (int)floorf(guestInfo.x / (float)WorldConfig::SIZE_X + 0.5f);
            startChunkZ = (int)floorf(guestInfo.z / (float)WorldConfig::SIZE_Z + 0.5f);
        } else if (currentDimension == -1) { // un mundo guardado dentro del Nether: la ventana de chunks arranca donde está el jugador
            startChunkX = (int)floorf(loadedMeta.playerX / (float)WorldConfig::SIZE_X + 0.5f);
            startChunkZ = (int)floorf(loadedMeta.playerZ / (float)WorldConfig::SIZE_Z + 0.5f);
        }
        ScreenImage::cacheClear(); chunkManager = new ChunkManager(worldSeed, startChunkX, startChunkZ);
        renderer.setupProjection(); glMatrixMode(GL_MODELVIEW);   // la niebla y el plano lejano dependen del modo de chunks que acaba de fijar el ChunkManager

        player = new Player();
        inventoryOpen = false;
        craftingOpen = false;
        inventorySelectedSlot = -1;
        craftingSelectedRecipe = -1;
        craftingUsingTable = false;
	furnaceOpen = false;
        openFurnace = nullptr;
        chestOpen = false;
        Furnace::clearAll();
        ChestStore::clearAll();
MinecartManager::clear();
BoatManager::clear(); Maps::reset(); Weather::reset(); Spawners::clear(); Clouds::reset(); Particles::clear();
PaintingManager::clear();
SignManager::clear();
HostileManager::clearWolves();
TntManager::clear();
Projectiles::clear(); FishingHook::clear();
Dispenser::clearQueue();
NoteBlocks::clearAll(); Minimap::reset();
        if (hasSavedWorld) {
            char furnPath[80];
            WorldSave::getActiveFilePath("furnaces.dat", furnPath);
            Furnace::loadFromFile(furnPath);
            char chestPath[80];
            WorldSave::getActiveFilePath("chests.dat", chestPath);
            ChestStore::loadFromFile(chestPath);
{ char cartPath[80]; WorldSave::getActiveFilePath("carts.dat", cartPath); MinecartManager::loadFromFile(cartPath); }
{ char boatPath[80]; WorldSave::getActiveFilePath("boats.dat", boatPath); BoatManager::loadFromFile(boatPath); }
Weather::load(); PortalLinks::load();
{ char paintPath[80]; WorldSave::getActiveFilePath("paintings.dat", paintPath); PaintingManager::loadFromFile(paintPath); }
{ char signPath[80]; WorldSave::getActiveFilePath("signs.dat", signPath); SignManager::loadFromFile(signPath); }
{ char wolfPath[80]; WorldSave::getActiveFilePath("wolves.dat", wolfPath); HostileManager::loadWolves(wolfPath); }
{ char notePath[80]; WorldSave::getActiveFilePath("notes.dat", notePath); NoteBlocks::loadFromFile(notePath); }
{ char mmPath[80]; WorldSave::getActiveFilePath("minimap.dat", mmPath); Minimap::load(mmPath); }
        }
        if (hasSavedWorld) {
            player->x = loadedMeta.playerX;
            player->y = loadedMeta.playerY;
            player->z = loadedMeta.playerZ;
            player->yaw = loadedMeta.playerYaw;
            player->pitch = loadedMeta.playerPitch;
            gameTimeTicks = loadedMeta.gameTimeTicks;
            for (int i = 0; i < Inventory::TOTAL_SIZE; i++) {
                inventory->setSlotDirect(i, (BlockType)loadedMeta.hotbarType[i], loadedMeta.hotbarCount[i]);
                inventory->setSlotDurability(i, loadedMeta.hotbarDurability[i]);
            }
            if (loadedMeta.spawnSet) { worldSpawnX = loadedMeta.spawnX; worldSpawnZ = loadedMeta.spawnZ; worldSpawnSet = true; }   // los mundos viejos lo fijan en el primer tick
            for (int i = 0; i < Inventory::ARMOR_SLOTS; i++) {   // armadura puesta (campos al final de WorldMetadata; los mundos viejos traen ceros)
                inventory->setSlotDirect(Inventory::ARMOR_BASE + i, (BlockType)loadedMeta.armorType[i], loadedMeta.armorType[i] ? 1 : 0);
                inventory->setSlotDurability(Inventory::ARMOR_BASE + i, loadedMeta.armorDurability[i]);
            }
        } else if (guest) {   // 1.2: next to the host (placed when the loading ends), the host's time and spawn
            player->x = guestInfo.x; player->y = guestInfo.y; player->z = guestInfo.z; player->yaw = guestInfo.yaw;
            gameTimeTicks = guestInfo.time;
            if (guestInfo.spawnSet) { worldSpawnX = guestInfo.spawnX; worldSpawnZ = guestInfo.spawnZ; worldSpawnSet = true; }
            ensureInventoryMap(inventory);
            guestStart = true;
        } else {
            gameTimeTicks = 0; // mundo nuevo: siempre arranca de día, no hereda la hora de la sesión anterior
            // el inventario arranca vacío: lo de depuración ahora viene en los cofres grandes (opción "debug large chest")
            ensureInventoryMap(inventory);   // inventoryMap solo aplica al crear un mundo desde cero
        }

	lastSkylightStep = -1;
	HandAnimations::reset(); SteveModel::reset(player ? player->yaw : 0.0f);

        frameCounter = 0;
        paceInit = false;   // 1.1: the pacing clock restarts with the world
        dlMaxKB = 0;
        Prof::resetMinRam();
        Chunk::resetGenStats();
    };

    // Viaje por el portal (Minecraft.usePortal): x y z se dividen por 8 al ir al Nether y se multiplican por 8 al volver; la altura no
    // cambia. Se guarda lo de la dimensión actual, se crea el mundo de la otra y se espera a que se genere (pantalla de carga).
    // Falta Teleporter: por ahora el jugador aparece en la superficie del terreno, sin buscar ni construir un portal de llegada.
    bool keepEntitiesOnLoad = false;   // tras recargar por cambio de chunk mode: conservar mobs e items
    bool reloadWorldPending = false;   // recarga en la misma dimension y posicion (cambio de chunk mode en partida)
    auto changeDimension = [&](bool reload = false) {
        const int newDim = reload ? currentDimension : ((currentDimension == -1) ? 0 : -1);
        const unsigned int seed = chunkManager->getSeed();
        float nx = player->x, nz = player->z;
        if (!reload) { if (newDim == -1) { nx /= 8.0f; nz /= 8.0f; } else { nx *= 8.0f; nz *= 8.0f; } }
        // 1.2: portal linking (PortalLinks.h): remember the portal left through; if a portal used before lies within Beta's 128-block
        // search of the arrival point, the new chunk window is centred on it so the Teleporter (which searches the loaded window) finds it.
        // The guest follows the host and keeps no list.
        portalLinkUsed = false;
        if (!reload && !Mp::isGuest()) {
            PortalLinks::remember(currentDimension, player->x, player->y, player->z);
            float lx, ly, lz;
            if (PortalLinks::nearest(newDim, nx, player->y, nz, lx, ly, lz)) {
                nx = lx; nz = lz;
                portalLinkUsed = true; portalLinkX = lx; portalLinkZ = lz;
            }
        }

        state = STATE_LOADING;
        TopScreenMenu::suspend();
        LoadingScreen::show(reload ? "Loading level" : (newDim == -1 ? "Entering the Nether" : "Leaving the Nether"));   // Minecraft.usePortal

        chunkManager->saveModifiedChunks();
        char furnPath[80];
        WorldSave::getActiveFilePath("furnaces.dat", furnPath);
        Furnace::saveToFile(furnPath);
        char chestPath[80];
        WorldSave::getActiveFilePath("chests.dat", chestPath);
        ChestStore::saveToFile(chestPath);
{ char cartPath[80]; WorldSave::getActiveFilePath("carts.dat", cartPath); MinecartManager::saveToFile(cartPath); }
{ char boatPath[80]; WorldSave::getActiveFilePath("boats.dat", boatPath); BoatManager::saveToFile(boatPath); Maps::flush(); Weather::save(); }
{ char paintPath[80]; WorldSave::getActiveFilePath("paintings.dat", paintPath); PaintingManager::saveToFile(paintPath); }
{ char signPath[80]; WorldSave::getActiveFilePath("signs.dat", signPath); SignManager::saveToFile(signPath); }
{ char wolfPath[80]; WorldSave::getActiveFilePath("wolves.dat", wolfPath); HostileManager::saveWolves(wolfPath); }
{ char notePath[80]; WorldSave::getActiveFilePath("notes.dat", notePath); NoteBlocks::saveToFile(notePath); }
{ char mmPath[80]; WorldSave::getActiveFilePath("minimap.dat", mmPath); Minimap::save(mmPath); }

        delete chunkManager;
        chunkManager = nullptr;
        if (!reload) for (int i = 0; i < MAX_DROPPED_ITEMS; i++) droppedItems[i] = DroppedItem();
        PendingDrop discarded;
        while (PendingDrops::pop(discarded)) {}
        Furnace::clearAll();
        ChestStore::clearAll();
MinecartManager::clear();
BoatManager::clear(); Maps::reset(); Weather::reset(); Spawners::clear(); Clouds::reset(); Particles::clear();
PaintingManager::clear();
SignManager::clear();
HostileManager::clearWolves();
TntManager::clear();
Projectiles::clear(); FishingHook::clear();
Dispenser::clearQueue();
NoteBlocks::clearAll(); Minimap::reset();
        furnaceOpen = false;
        openFurnace = nullptr;
        chestOpen = false;
        miningChunk = nullptr;
        miningDamage = 0.0f; miningHitWait = 0;

        currentDimension = newDim;
        WorldSave::setActiveDimension(newDim);
        WorldSave::ensureDimensionFolder();
        Chunk::setDimension(newDim);
        Liquid::setHell(newDim == -1);

        const int cx = (int)floorf(nx / (float)WorldConfig::SIZE_X + 0.5f);
        const int cz = (int)floorf(nz / (float)WorldConfig::SIZE_Z + 0.5f);
        ScreenImage::cacheClear(); chunkManager = new ChunkManager(seed, cx, cz);
        renderer.setupProjection(); glMatrixMode(GL_MODELVIEW);   // la niebla y el plano lejano dependen del modo de chunks que acaba de fijar el ChunkManager

        WorldSave::getActiveFilePath("furnaces.dat", furnPath);
        Furnace::loadFromFile(furnPath);
        WorldSave::getActiveFilePath("chests.dat", chestPath);
        ChestStore::loadFromFile(chestPath);
{ char cartPath[80]; WorldSave::getActiveFilePath("carts.dat", cartPath); MinecartManager::loadFromFile(cartPath); }
{ char boatPath[80]; WorldSave::getActiveFilePath("boats.dat", boatPath); BoatManager::loadFromFile(boatPath); }
Weather::load(); PortalLinks::load();
{ char paintPath[80]; WorldSave::getActiveFilePath("paintings.dat", paintPath); PaintingManager::loadFromFile(paintPath); }
{ char signPath[80]; WorldSave::getActiveFilePath("signs.dat", signPath); SignManager::loadFromFile(signPath); }
{ char wolfPath[80]; WorldSave::getActiveFilePath("wolves.dat", wolfPath); HostileManager::loadWolves(wolfPath); }
{ char notePath[80]; WorldSave::getActiveFilePath("notes.dat", notePath); NoteBlocks::loadFromFile(notePath); }
{ char mmPath[80]; WorldSave::getActiveFilePath("minimap.dat", mmPath); Minimap::load(mmPath); }

        player->x = nx;
        player->z = nz;
        arrivalPending = !reload;
        reloadWorldPending = reload;
        arrivalX = nx;
        arrivalZ = nz;
        timeInPortal = 0.0f;
        timeUntilPortal = 10; // Minecraft.usePortal: timeUntilPortal = 10 al viajar
        mpPortalReady = false;
        inPortalFlag = false;
        HandAnimations::reset(); SteveModel::reset(player ? player->yaw : 0.0f);
        lastSkylightStep = -1;
        frameCounter = 0;
        paceInit = false;   // 1.1: the pacing clock restarts with the world
    };

    // Minecraft.respawn: si el mundo no permite reaparecer (el Nether) el jugador pasa primero a la superficie; luego aparece en el punto de aparición
    // del mundo, el mismo que se busca al crear uno. Se guarda lo hecho, se vuelve a crear el mundo y se espera a que se genere (pantalla de carga).
    auto respawnPlayer = [&]() {
        mpRespawnWait = false; mpPortalReady = false; mpFollowHost = false;
        const unsigned int seed = chunkManager->getSeed();
        state = STATE_LOADING;
        TopScreenMenu::suspend();
        LoadingScreen::show("Respawning");   // Minecraft.respawn

        if (currentDimension == 0) {
            // 1.1: dying on the surface, the world stays as it is (Minecraft.respawn in the same dimension): nothing is saved, deleted or
            // read again. The player goes to the spawn chunk (or the bed's), the chunk window follows it, and the game waits only for the
            // 3 x 3 chunks around it (often already loaded: then the respawn is immediate). Mobs, drops, machines keep running.
            int startChunkX, startChunkZ;
            findLandChunkOffset(seed, startChunkX, startChunkZ);
            respawnAtBed = false;
            if (bedSpawnSet) {
                startChunkX = (int)floorf((float)bedSpawnGx / (float)WorldConfig::SIZE_X);
                startChunkZ = (int)floorf((float)bedSpawnGz / (float)WorldConfig::SIZE_Z);
                respawnAtBed = true;
            }
            furnaceOpen = false; openFurnace = nullptr; chestOpen = false;
            miningChunk = nullptr;
            miningDamage = 0.0f; miningHitWait = 0;
            delete player;
            player = new Player();
            player->x = (float)(startChunkX * WorldConfig::SIZE_X) + 0.5f;   // the middle of the chunk (worldToChunkCoord: floor((x + 4) / 8))
            player->z = (float)(startChunkZ * WorldConfig::SIZE_Z) + 0.5f;
            player->y = 100.0f;
            healthState = HealthState();
            sleeping = false; sleepTimer = 0;
            deathHandled = false;
            respawnPending = true;
            hotRespawn = true;
            timeInPortal = 0.0f;
            timeUntilPortal = 20;
            inPortalFlag = false;
            arrivalPending = false;
            HandAnimations::reset(); SteveModel::reset(player->yaw);
            lastSkylightStep = -1;
            frameCounter = 0;
            paceInit = false;
            return;
        }

        chunkManager->saveModifiedChunks();
        char furnPath[80];
        WorldSave::getActiveFilePath("furnaces.dat", furnPath);
        Furnace::saveToFile(furnPath);
        char chestPath[80];
        WorldSave::getActiveFilePath("chests.dat", chestPath);
        ChestStore::saveToFile(chestPath);
{ char cartPath[80]; WorldSave::getActiveFilePath("carts.dat", cartPath); MinecartManager::saveToFile(cartPath); }
{ char boatPath[80]; WorldSave::getActiveFilePath("boats.dat", boatPath); BoatManager::saveToFile(boatPath); Maps::flush(); Weather::save(); }
{ char paintPath[80]; WorldSave::getActiveFilePath("paintings.dat", paintPath); PaintingManager::saveToFile(paintPath); }
{ char signPath[80]; WorldSave::getActiveFilePath("signs.dat", signPath); SignManager::saveToFile(signPath); }
{ char wolfPath[80]; WorldSave::getActiveFilePath("wolves.dat", wolfPath); HostileManager::saveWolves(wolfPath); }
{ char notePath[80]; WorldSave::getActiveFilePath("notes.dat", notePath); NoteBlocks::saveToFile(notePath); }
{ char mmPath[80]; WorldSave::getActiveFilePath("minimap.dat", mmPath); Minimap::save(mmPath); }

        delete chunkManager;
        chunkManager = nullptr;
        // Entity en el mundo: los objetos que soltaste al morir se quedan donde cayeron (esperan quietos hasta que su chunk se cargue). Solo se pierden los del Nether, porque se reaparece en la superficie
        if (currentDimension != 0) { for (int i = 0; i < MAX_DROPPED_ITEMS; i++) droppedItems[i] = DroppedItem(); }
        PendingDrop discarded;
        while (PendingDrops::pop(discarded)) {}
        Furnace::clearAll();
        ChestStore::clearAll();
MinecartManager::clear();
BoatManager::clear(); Maps::reset(); Weather::reset(); Spawners::clear(); Clouds::reset(); Particles::clear();
PaintingManager::clear();
SignManager::clear();
HostileManager::clearWolves();
TntManager::clear();
Projectiles::clear(); FishingHook::clear();
Dispenser::clearQueue();
NoteBlocks::clearAll(); Minimap::reset();
        furnaceOpen = false;
        openFurnace = nullptr;
        chestOpen = false;
        miningChunk = nullptr;
        miningDamage = 0.0f; miningHitWait = 0;

        currentDimension = 0;
        WorldSave::setActiveDimension(0);
        WorldSave::ensureDimensionFolder();
        Chunk::setDimension(0);
        Liquid::setHell(false);

        int startChunkX, startChunkZ;
        findLandChunkOffset(seed, startChunkX, startChunkZ);
        respawnAtBed = false;
        if (bedSpawnSet) {   // Minecraft.respawn: junto a la cama donde dormiste (si sigue ahi); la ventana de chunks arranca en su chunk
            startChunkX = (int)floorf((float)bedSpawnGx / (float)WorldConfig::SIZE_X);
            startChunkZ = (int)floorf((float)bedSpawnGz / (float)WorldConfig::SIZE_Z);
            respawnAtBed = true;
        }
        ScreenImage::cacheClear(); chunkManager = new ChunkManager(seed, startChunkX, startChunkZ);
        renderer.setupProjection(); glMatrixMode(GL_MODELVIEW);   // la niebla y el plano lejano dependen del modo de chunks que acaba de fijar el ChunkManager

        WorldSave::getActiveFilePath("furnaces.dat", furnPath);
        Furnace::loadFromFile(furnPath);
        WorldSave::getActiveFilePath("chests.dat", chestPath);
        ChestStore::loadFromFile(chestPath);
{ char cartPath[80]; WorldSave::getActiveFilePath("carts.dat", cartPath); MinecartManager::loadFromFile(cartPath); }
{ char boatPath[80]; WorldSave::getActiveFilePath("boats.dat", boatPath); BoatManager::loadFromFile(boatPath); }
Weather::load(); PortalLinks::load();
{ char paintPath[80]; WorldSave::getActiveFilePath("paintings.dat", paintPath); PaintingManager::loadFromFile(paintPath); }
{ char signPath[80]; WorldSave::getActiveFilePath("signs.dat", signPath); SignManager::loadFromFile(signPath); }
{ char wolfPath[80]; WorldSave::getActiveFilePath("wolves.dat", wolfPath); HostileManager::loadWolves(wolfPath); }
{ char notePath[80]; WorldSave::getActiveFilePath("notes.dat", notePath); NoteBlocks::loadFromFile(notePath); }
{ char mmPath[80]; WorldSave::getActiveFilePath("minimap.dat", mmPath); Minimap::load(mmPath); }

        delete player;
        player = new Player();       // cuerpo entero otra vez, quieto; el inventario sigue siendo el que quedó tras soltarlo todo
        healthState = HealthState(); // vida llena
        sleeping = false; sleepTimer = 0;
        deathHandled = false;
        respawnPending = true;
        timeInPortal = 0.0f;
        timeUntilPortal = 20;
        inPortalFlag = false;
        arrivalPending = false;
        HandAnimations::reset(); SteveModel::reset(player ? player->yaw : 0.0f);
        lastSkylightStep = -1;
        frameCounter = 0;
        paceInit = false;   // 1.1: the pacing clock restarts with the world
    };

    // Bloque en una celda global (STONE si el chunk no está cargado)
    auto typeAtCell = [&](int gx, int gy, int gz) -> BlockType {
        if (gy < 0 || gy >= WorldConfig::SIZE_Y) return BlockType::AIR;
        const int SX = WorldConfig::SIZE_X, SZ = WorldConfig::SIZE_Z;
        int cx = (gx >= 0) ? gx / SX : -((-gx + SX - 1) / SX);
        int cz = (gz >= 0) ? gz / SZ : -((-gz + SZ - 1) / SZ);
        Chunk* c = chunkManager->getChunkByChunkCoord(cx, cz);
        if (!c || !c->isGenerationComplete()) return BlockType::STONE;
        return c->getBlockType(gx - cx * SX, gy, gz - cz * SZ);
    };

    // Metadata de una celda global (0 si el chunk no está cargado)
    auto metaAtCell = [&](int gx, int gy, int gz) -> int {
        if (gy < 0 || gy >= WorldConfig::SIZE_Y) return 0;
        const int SX = WorldConfig::SIZE_X, SZ = WorldConfig::SIZE_Z;
        int cx = (gx >= 0) ? gx / SX : -((-gx + SX - 1) / SX);
        int cz = (gz >= 0) ? gz / SZ : -((-gz + SZ - 1) / SZ);
        Chunk* c = chunkManager->getChunkByChunkCoord(cx, cz);
        if (!c || !c->isGenerationComplete()) return 0;
        return c->getLiquidMeta(gx - cx * SX, gy, gz - cz * SZ);
    };

    // EntityPlayer.wakeUpPlayer: donde queda el jugador al levantarse (los ojos). Junto a la cama si hay sitio; si la cama ya no esta, donde estaba su celda.
    auto computeWakeSpot = [&](float& nx, float& ny, float& nz) {
        nx = player->x; ny = player->y; nz = player->z;
        int ox, oy, oz;
        if (typeAtCell(bedGx, bedGy, bedGz) == BlockType::BED_BLOCK) {
            if (!Sleeping::nearestEmpty(typeAtCell, bedGx, bedGy, bedGz, bedDir, ox, oy, oz)) { ox = bedGx; oy = bedGy + 1; oz = bedGz; }   // sin sitio: encima de la cama
        } else {
            ox = bedGx; oy = bedGy; oz = bedGz;
        }
        Sleeping::standingEye(ox, oy, oz, nx, ny, nz);
    };

    // EntityPlayer.wakeUpPlayer(resetTimer, updateFlag, setSpawn): resetTimer = el velo se va de golpe; setSpawn = la cama pasa a ser el punto de reaparicion
    auto wakeUp = [&](bool resetTimer, bool setSpawn) {
        if (!sleeping) return;
        float nx, ny, nz;
        computeWakeSpot(nx, ny, nz);
        sleeping = false;
        sleepTimer = resetTimer ? 0 : Sleeping::FULL_ASLEEP;
        if (setSpawn) { bedSpawnSet = true; bedSpawnGx = bedGx; bedSpawnGy = bedGy; bedSpawnGz = bedGz; }
        player->teleportTo(nx, ny, nz);
    };

    // BlockBed.blockActivated + EntityPlayer.sleepInBedAt. (gx, gy, gz): la celda de cama que se tocó
    auto useBed = [&](int gx, int gy, int gz) {
        int meta = metaAtCell(gx, gy, gz);
        if (!(meta & 8)) {   // se actua sobre la mitad con el bit 8
            int dx, dz;
            Partial::bedOffset(meta & 3, dx, dz);
            gx += dx; gz += dz;
            if (typeAtCell(gx, gy, gz) != BlockType::BED_BLOCK) return;
            meta = metaAtCell(gx, gy, gz);
        }
        const int dir = meta & 3;

        if (currentDimension == -1) {   // !canRespawnHere: la cama explota (fuerza 5, con fuego)
            int dx, dz;
            Partial::bedOffset(dir, dx, dz);
            chunkManager->setBlockGlobal(gx, gy, gz, BlockType::AIR);
            gx += dx; gz += dz;   // la Beta mueve aqui el centro de la explosion
            if (typeAtCell(gx, gy, gz) == BlockType::BED_BLOCK) chunkManager->setBlockGlobal(gx, gy, gz, BlockType::AIR);
            HostileManager::explodeAt((double)(gx - WorldConfig::SIZE_X / 2) + 0.5, (double)(gy - 1), (double)(gz - WorldConfig::SIZE_Z / 2) + 0.5, 5.0f, true);
            return;
        }

        // sleepInBedAt: NOT_POSSIBLE_NOW de dia (sin chat no hay mensaje) y TOO_FAR_AWAY a mas de 3 de ancho, 2 de alto
        if (sleeping || healthState.dead) return;
        if (computeSkylightSubtract(gameTimeTicks) < 4) {
            if (Mp::active()) ChatLog::add("You can only sleep at night", 0xFFFFFF);   // 1.2: tile.bed.noSleep (the chat exists only in multiplayer)
            return;
        }
        if (fabsf(player->x - (float)(gx - 4)) > 3.0f || fabsf((player->y + 0.5f) - (float)(gy - 1)) > 2.0f || fabsf(player->z - (float)(gz - 4)) > 3.0f) return;

        float ex, ey, ez;
        Sleeping::eyePosition(gx, gy, gz, dir, ex, ey, ez);
        sleeping = true;
        sleepTimer = 0;
        bedGx = gx; bedGy = gy; bedGz = gz; bedDir = dir;
        sleepLastHealth = healthState.health;
        player->teleportTo(ex, ey, ez);
    };

    // BlockChest.blockActivated: abre el cofre (y su pareja, si es doble). No se abre con un bloque sólido encima del cofre o de su pareja.
    // Opción "debug large chest": dos cofres grandes con todos los bloques y objetos, cerca del jugador y en su chunk (ver DebugChests.h).
    // En el océano, o si no hay un sitio llano, no se genera nada.
    auto placeDebugChests = [&]() {
        const int SX = WorldConfig::SIZE_X, SZ = WorldConfig::SIZE_Z;
        const int pgx = (int)floorf(player->x + 4.0f), pgz = (int)floorf(player->z + 4.0f);
        const int x0 = (int)floorf((float)pgx / (float)SX) * SX, z0 = (int)floorf((float)pgz / (float)SZ) * SZ;

        DebugChests::Site sites[4];
        if (!DebugChests::findSite(typeAtCell, x0, z0, SX, SZ, pgx, pgz, 3.0f, nullptr, sites[0])) return;
        int siteCount = 1;
        if (DebugChests::findSite(typeAtCell, x0, z0, SX, SZ, pgx, pgz, 5.0f, &sites[0], sites[1])) siteCount = 2;
        if (siteCount == 2 && DebugChests::findSite(typeAtCell, x0, z0, SX, SZ, pgx, pgz, 7.0f, &sites[0], sites[2], &sites[1])) siteCount = 3;
        if (siteCount == 3 && DebugChests::findSite(typeAtCell, x0, z0, SX, SZ, pgx, pgz, 9.0f, &sites[0], sites[3], &sites[1], &sites[2])) siteCount = 4;

        BlockType items[DebugChests::MAX_ITEMS];
        const int itemCount = DebugChests::buildItemList(items);

        for (int s = 0; s < siteCount; s++) {
            const DebugChests::Site& st = sites[s];
            const int hx = st.gx + (st.alongX ? 1 : 0), hz = st.gz + (st.alongX ? 0 : 1);

            // la mitad baja del terreno se rellena con tierra hasta la altura de los cofres
            for (int y = st.groundA + 1; y < st.gy; y++) chunkManager->setBlockGlobal(st.gx, y, st.gz, BlockType::DIRT);
            for (int y = st.groundB + 1; y < st.gy; y++) chunkManager->setBlockGlobal(hx, y, hz, BlockType::DIRT);

            chunkManager->setBlockGlobal(st.gx, st.gy, st.gz, BlockType::CHEST);
            chunkManager->setBlockGlobal(hx, st.gy, hz, BlockType::CHEST);

            // part[0] (casillas 0..26) es la mitad de menor x o z, como en el menú del cofre doble
            ChestData* halves[2] = { ChestStore::findOrCreate(st.gx, st.gy, st.gz), ChestStore::findOrCreate(hx, st.gy, hz) };
            for (int i = 0; i < 54; i++) {
                const int itemIndex = s * 54 + i;
                if (itemIndex >= itemCount || !halves[i / 27]) continue;
                const BlockType t = items[itemIndex];
                ChestSlot& slot = halves[i / 27]->slot[i % 27];
                slot.type = (u8)t;
                slot.count = (u8)maxStackFor(t);   // pilas completas; herramientas y baldes, de a uno
                slot.durability = (u16)(hasDurability(t) ? getToolMaxDurability(t) : 0);
            }
        }
    };

    auto openChest = [&](int gx, int gy, int gz) {
        static const int D[4][2] = { {-1, 0}, {1, 0}, {0, -1}, {0, 1} };
        if (isNormalCube(typeAtCell(gx, gy + 1, gz))) return;
        for (int i = 0; i < 4; i++) {
            if (typeAtCell(gx + D[i][0], gy, gz + D[i][1]) == BlockType::CHEST &&
                isNormalCube(typeAtCell(gx + D[i][0], gy + 1, gz + D[i][1]))) return;
        }

        ChestData* self = ChestStore::findOrCreate(gx, gy, gz);
        if (!self) return;
        ChestView v;
        v.rows = 3;
        v.part[0] = self;
        v.part[1] = nullptr;
        for (int i = 0; i < 4; i++) {
            if (typeAtCell(gx + D[i][0], gy, gz + D[i][1]) != BlockType::CHEST) continue;
            ChestData* other = ChestStore::findOrCreate(gx + D[i][0], gy, gz + D[i][1]);
            if (!other) return;
            v.rows = 6;
            // InventoryLargeChest: arriba va el cofre de menor x o z (el del oeste o el del norte)
            if (i == 0 || i == 2) { v.part[0] = other; v.part[1] = self; }
            else                  { v.part[0] = self;  v.part[1] = other; }
        }

        chestView = v;
        chestOpen = true;
        chestSelectedSlot = 0;
        craftingOpen = false;
        inventoryOpen = true; // la pantalla de abajo reutiliza el inventario
        if (Mp::isGuest()) {   // 1.2: the host's contents (they replace what is shown as soon as they arrive)
            int cells[2][3];
            for (int k = 0; k < (v.part[1] ? 2 : 1); k++) { cells[k][0] = v.part[k]->gx; cells[k][1] = v.part[k]->gy; cells[k][2] = v.part[k]->gz; }
            Mp::containerOpened(cells, v.part[1] ? 2 : 1);
        }
        inventorySelectedSlot = -1;
        CraftingScreen::showChestTop(chestView, chestSelectedSlot);
        InventoryScreen::show(*inventory, selectedSlot, -1);
    };

    // BlockDispenser.blockActivated: el menu del dispensador (9 casillas en 3 x 3 arriba, el inventario abajo)
    auto openDispenser = [&](int gx, int gy, int gz) {
        ChestData* self = ChestStore::findOrCreate(gx, gy, gz);
        if (!self) return;
        ChestView v;
        v.rows = 1;
        v.dispenser = true;
        v.part[0] = self;
        v.part[1] = nullptr;
        chestView = v;
        if (Mp::isGuest()) { const int cells[1][3] = { { gx, gy, gz } }; Mp::containerOpened(cells, 1); }   // 1.2: the host's contents
        chestOpen = true;
        chestSelectedSlot = 0;
        craftingOpen = false;
        inventoryOpen = true;
        inventorySelectedSlot = -1;
        CraftingScreen::showChestTop(chestView, chestSelectedSlot);
        InventoryScreen::show(*inventory, selectedSlot, -1);
    };

    // EntityMinecart.interact (vagoneta con cofre): el menu del cofre con las 27 casillas de la vagoneta (guardadas en ChestStore con su identificador)
    auto openCartChest = [&](int uid) {
        if (uid < 0) return;
        ChestData* self = ChestStore::findOrCreate(uid, MinecartManager::CHEST_KEY_Y, 0);
        if (!self) return;
        ChestView v;
        v.rows = 3;
        v.part[0] = self;
        v.part[1] = nullptr;
        chestView = v;
        chestOpen = true;
        chestSelectedSlot = 0;
        craftingOpen = false;
        inventoryOpen = true;
        inventorySelectedSlot = -1;
        CraftingScreen::showChestTop(chestView, chestSelectedSlot);
        InventoryScreen::show(*inventory, selectedSlot, -1);
    };

    // BlockChest.onBlockRemoval: lo que había en una casilla sale como ítems sueltos (pilas de 10 a 30); lo que no entra en la lista
    // de ítems va al inventario y, si tampoco cabe, se pierde (igual que con el horno)
    auto spillStack = [&](BlockType type, int count, int durability, float bx, float by, float bz) {
        const bool tool = hasDurability(type);
        int left = count;
        while (left > 0) {
            int freeIdx = -1;
            for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                if (!droppedItems[i].isActive()) { freeIdx = i; break; }
            }
            if (freeIdx == -1) break;
            int piece = tool ? 1 : (10 + rand() % 21);
            if (piece > left) piece = left;
            if (tool) { droppedItems[freeIdx].spawn(bx, by, bz, type, true, 0.0f, 0.1f, 0.0f, durability); droppedItems[freeIdx].setPickupDelay(10); }   // 1.1: not a player throw
            else      droppedItems[freeIdx].spawn(bx, by, bz, type, false, 0.0f, 0.0f, 0.0f, -1, piece);
            left -= piece;
        }
        if (tool) {
            while (left > 0 && inventory->addToolWithDurability(type, durability)) left--;
        } else if (left > 0) {
            bool usedNewSlot;
            left = inventory->addItem(type, left, usedNewSlot);
        }
    };

    // 1.2: a chest or dispenser broken by the guest of a local multiplayer game: what the host holds there is spilled here
    auto spillContainerAt = [&](int gx, int gy, int gz) {
        const float bx = (float)gx - WorldConfig::SIZE_X / 2.0f + 0.5f, by = (float)gy - 1.0f, bz = (float)gz - WorldConfig::SIZE_Z / 2.0f + 0.5f;
        if (FurnaceData* fd = Furnace::find(gx, gy, gz)) {   // a furnace: its three slots
            for (int s = 0; s < 3; s++)
                if (!fd->slot[s].empty && fd->slot[s].count > 0) spillStack(fd->slot[s].type, fd->slot[s].count, fd->slot[s].durability, bx, by, bz);
            Furnace::remove(gx, gy, gz);
            return;
        }
        ChestData* cd = ChestStore::find(gx, gy, gz);
        if (!cd) return;
        for (int s = 0; s < ChestStore::SLOTS; s++)
            if (cd->slot[s].count) spillStack((BlockType)cd->slot[s].type, cd->slot[s].count, cd->slot[s].durability, bx, by, bz);
        ChestStore::remove(gx, gy, gz);
    };

    auto closeFurnaceMenu = [&]() {
        furnaceOpen = false;
        openFurnace = nullptr;
        chestOpen = false;
        inventoryOpen = false;
        inventorySelectedSlot = -1;
        videoSetMode(MODE_0_3D);
        if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
    };

    while (pmMainLoop()) {
	u32 frameStartTicks = Prof::now();
        entropyCounter++;

        scanKeys();
        if (state == STATE_PLAYING && player && chunkManager) {
            Music::setListener(player->x, player->y, player->z, player->yaw);   // el disco de la jukebox suena desde su bloque
            int rgx, rgy, rgz;
            if (Music::recordCell(rgx, rgy, rgz)) {   // la jukebox desaparecio sin sacar el disco (TNT...): se calla, como BlockJukeBox.onBlockRemoval
                const int rcx = rgx >= 0 ? rgx / WorldConfig::SIZE_X : -((-rgx + WorldConfig::SIZE_X - 1) / WorldConfig::SIZE_X);
                const int rcz = rgz >= 0 ? rgz / WorldConfig::SIZE_Z : -((-rgz + WorldConfig::SIZE_Z - 1) / WorldConfig::SIZE_Z);
                if (chunkManager->getChunkByChunkCoord(rcx, rcz) && Partial::jukeboxRecord(*chunkManager, rgx, rgy, rgz) == BlockType::AIR) Music::stopRecordAt(rgx, rgy, rgz);
            }
        }
        Music::update(state == STATE_PLAYING);   // background music (streams from /mcdsefiles/music), 1.2: in the menus too
        Net::update();   // 1.2: local multiplayer link (one frame each way per iteration, keepalive, handshake); idle when not in use
        u32 keys_down = keysDown();
        u32 keys_held = keysHeld();
        // 1.2: held D-pad keeps moving the selection in the menus and in the chest grid (libnds key repeat: first repeat after 15 scans,
        // then every 4). Only for menu navigation: the game itself keeps reading keys_down / keys_held.
        static bool s_repeatSet = false;
        if (!s_repeatSet) { keysSetRepeat(15, 4); s_repeatSet = true; }
        const u32 DPAD_KEYS = KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT;
        const u32 navDown = keys_down | (keysDownRepeat() & DPAD_KEYS);
        const u32 navDownUD = keys_down | (keysDownRepeat() & (KEY_UP | KEY_DOWN));   // settings: left / right change values, no repeat there
        s_invModelFrames++;
        {   // 1.2: Debug Options "L+R Jump" (experimental): in game, L and R held together are a jump, not a break and a place
            const bool chord = Options::get().lrJump && state == STATE_PLAYING && !paused && !inventoryOpen && !craftingOpen && !furnaceOpen &&
                               !chestOpen && (keys_held & KEY_L) && (keys_held & KEY_R);
            if (chord) { keys_held &= ~(u32)(KEY_L | KEY_R); keys_down &= ~(u32)(KEY_L | KEY_R); }
            Controls::setForcedJump(chord);
        }

        // El panorama vive en el menú principal, en opciones y en la selección de mundo: en cualquier otro estado se libera (y el juego recupera su VRAM y su proyección)
        if (state != STATE_MENU && state != STATE_OPTIONS && state != STATE_TEXTUREPACKS && state != STATE_WORLD_SELECT && state != STATE_CREATE_WORLD &&
            state != STATE_MULTIPLAYER && state != STATE_JOIN) TopScreenMenu::suspend();

        if (state == STATE_MENU) {
            TopScreenMenu::tick();
            // 1.1: GuiMainMenu (BetaGui): touch or D-pad + A; the click sound is played by the menu
            const SubScreenMenu::Action ma = SubScreenMenu::update(navDown);
            if (ma == SubScreenMenu::SINGLEPLAYER) {
                mpHostMode = false;
                state = STATE_WORLD_SELECT;
                WorldSelectMenu::init();
            } else if (ma == SubScreenMenu::LOCAL_MULTIPLAYER) {   // 1.2
                state = STATE_MULTIPLAYER;
                LocalMultiplayerMenu::open();
            } else if (ma == SubScreenMenu::OPTIONS) {
                state = STATE_OPTIONS;
                SettingsMenu::open();
            } else if (ma == SubScreenMenu::TEXTURE_PACKS) {
                state = STATE_TEXTUREPACKS;
                TexturePackMenu::open(false);
            } else if (ma == SubScreenMenu::SKINS) {
                state = STATE_TEXTUREPACKS;   // el mismo menu de lista, con las skins
                TopScreenMenu::setPlayerShown(true);   // 1.2: the title without the logo and the player in 3D with the skin chosen
                TexturePackMenu::open(true);
            }

            swiWaitForVBlank();
            continue;
        }

        if (state == STATE_MULTIPLAYER) {   // 1.2: Local Multiplayer (ROADMAP-MULTIPLAYER.md, phase 2)
            TopScreenMenu::tick();
            const LocalMultiplayerMenu::Action la = LocalMultiplayerMenu::update(navDown);
            if (la == LocalMultiplayerMenu::BACK) {
                state = STATE_MENU;
                SubScreenMenu::init(WorldSave::worldSlotExists(1));
            } else if (la == LocalMultiplayerMenu::HOST) {
                mpHostMode = true;
                state = STATE_WORLD_SELECT;
                WorldSelectMenu::init(true);
            } else if (la == LocalMultiplayerMenu::JOIN) {
                state = STATE_JOIN;
                JoinMenu::open();
            }
            swiWaitForVBlank();
            continue;
        }

        if (state == STATE_JOIN) {
            TopScreenMenu::tick();
            const JoinMenu::Action ja = JoinMenu::update(navDown, keys_held);
            if (ja == JoinMenu::BACK) {
                Mp::end();
                state = STATE_MULTIPLAYER;
                LocalMultiplayerMenu::open();
            } else if (ja == JoinMenu::JOINED) {
                Mp::beginGuest(JoinMenu::hostName());   // 1.2: the host sends its world info first
            }
            if (state == STATE_JOIN && Mp::isGuest()) {
                if (Net::joinState() != Net::JOIN_ACCEPTED) Mp::end();   // disconnected (the menu shows why) or Disconnect pressed
                else if (Mp::pollJoin(guestInfo)) {
                    startWorld(false, 0, nullptr, false, 0);   // the host's world, as a guest (see startWorld)
                    LoadingScreen::show("Joining world");
                }
            }
            swiWaitForVBlank();
            continue;
        }

        if (state == STATE_TEXTUREPACKS) {
            TopScreenMenu::tick();
            if (TexturePackMenu::update(navDown, keys_held)) {
                TopScreenMenu::setPlayerShown(false);
                state = STATE_MENU;
                SubScreenMenu::init(WorldSave::worldSlotExists(1));
            }

            swiWaitForVBlank();
            continue;
        }

        if (state == STATE_OPTIONS) {
            TopScreenMenu::tick();
            if (SettingsMenu::update(navDownUD, keys_held)) {
                autoJumpEnabled = Options::get().autoJump;
                controlMode = Options::get().controlMode;
                state = STATE_MENU;
                SubScreenMenu::init(WorldSave::worldSlotExists(1));
            }

            swiWaitForVBlank();
            continue;
        }

        if (state == STATE_WORLD_SELECT) {
            TopScreenMenu::tick();
            // 1.1: GuiSelectWorld (BetaGui); delete and rename are handled inside, the click sounds too
            const WorldSelectMenu::Action wa = WorldSelectMenu::update(navDown, keys_held);
            if (wa == WorldSelectMenu::BACK) {
                if (mpHostMode) {   // 1.2: back to Local Multiplayer
                    state = STATE_MULTIPLAYER;
                    LocalMultiplayerMenu::open();
                } else {
                    state = STATE_MENU;
                    SubScreenMenu::init(WorldSave::worldSlotExists(1));
                    TopScreenMenu::init();
                }
            } else if (wa == WorldSelectMenu::CREATE) {
                state = STATE_CREATE_WORLD;
                NewWorldMenu::open();
            } else if (wa == WorldSelectMenu::PLAY) {
                const int selected = WorldSelectMenu::playWorldNum();
                if (selected > 0 && mpHostMode) {   // 1.2: advertise the world (the beacon carries the username and the world name)
                    char wname[40];
                    if (!WorldSave::readWorldName(selected, wname, sizeof(wname))) snprintf(wname, sizeof(wname), "World %d", selected);
                    if (Net::hostBegin(LocalMultiplayerMenu::username(), wname, LocalMultiplayerMenu::maxGuests())) Mp::beginHost();   // 1.2: fixed preset before the world opens
                }
                if (selected > 0) startWorld(true, selected, nullptr, false, 0);
            }

            swiWaitForVBlank();
            continue;
        }

        if (state == STATE_CREATE_WORLD) {
            TopScreenMenu::tick();
            const NewWorldMenu::Result cwResult = NewWorldMenu::update(navDown);
            if (cwResult == NewWorldMenu::RES_CANCEL) {
                state = STATE_WORLD_SELECT;
                WorldSelectMenu::init(mpHostMode);
            } else if (cwResult == NewWorldMenu::RES_CREATE) {
                if (mpHostMode && Net::hostBegin(LocalMultiplayerMenu::username(), NewWorldMenu::getName(), LocalMultiplayerMenu::maxGuests())) Mp::beginHost();   // 1.2
                // Seed: la escrita aqui; si se dejo vacia y las opciones piden una custom, esa; si no, aleatoria
                unsigned int cwSeed = 0;
                bool cwUseSeed = NewWorldMenu::getSeed(cwSeed);
                if (!cwUseSeed && Options::get().seedMode == 1 && Options::get().customSeedSet) {
                    cwUseSeed = true;
                    cwSeed = Options::get().customSeed;
                }
                startWorld(false, 0, NewWorldMenu::getName(), cwUseSeed, cwSeed);
            }
            swiWaitForVBlank();
            continue;
        }

        if (state == STATE_LOADING) {
            Governor::setEnabled(false);       // cargando: lo que importa es terminar
            Chunk::setBudgetPercent(200);   // 1.1: doubled slices (more steps and chunks per update, less per-call overhead)
            // 1.1: the loading screen is static, so instead of one ~6 ms update per vblank (a third of the CPU) keep working until ~15 ms of
            // this frame are used. Each update() starts its own heavy-work budget, so the chunks get the same slices, just more per frame.
            {
                const u32 loadStart = Prof::now();
                do {
                    chunkManager->update(player->x, player->z);
                } while (!(hotRespawn ? chunkManager->isNearComplete(1) : chunkManager->isGenerationComplete()) && Prof::now() - loadStart < 33514u * 30);   // 1.1: ~2 vblanks of work per wait (was 15 ms)
                LoadingScreen::progress(hotRespawn ? chunkManager->loadPercent(1) : chunkManager->loadPercent());   // 1.1: the "Building terrain" bar
            }
            {   // 1.2: the multiplayer session keeps going on the loading screen (the guest gets the host's chunks here)
                const Mp::Event lev = mpUpdate(true);
                if ((lev == Mp::EV_LOST || lev == Mp::EV_HOST_LEFT) && Mp::isGuest()) {
                    mpLeaveMsg = lev == Mp::EV_LOST ? "Connection lost" : "The host closed the world";
                    quitRequested = true;
                    state = STATE_PLAYING;   // the quit path below takes it back to the menus
                    swiWaitForVBlank();
                    continue;
                }
            }

            bool mpHostThere = true;   // 1.2 phase 6: a guest following the host waits until the host has arrived (its final position)
            if (arrivalPending && mpFollowHost) { Mp::Partner pt; mpHostThere = !Mp::partner(pt) || (pt.dim == currentDimension && !pt.loading); }
            if ((hotRespawn ? chunkManager->isNearComplete(1) : chunkManager->isGenerationComplete()) && Mp::guestSynced() && mpHostThere) {
                if (arrivalPending && mpFollowHost) {
                    arrivalPending = false; mpFollowHost = false;
                    Mp::Partner pt;
                    if (Mp::partner(pt) && pt.dim == currentDimension) { player->teleportTo(pt.x, pt.y, pt.z); player->yaw = pt.yaw; }
                    else { player->x = arrivalX; player->z = arrivalZ; }
                } else if (arrivalPending) {
                    // Llegada por un portal (Teleporter): el portal más cercano en los chunks cargados o, si no hay, uno nuevo
                    arrivalPending = false;
                    float tx, ty, tz;
                    if (chunkManager->teleportToPortal(arrivalX, player->y, arrivalZ, (unsigned int)gameTimeTicks * 2654435761u + 12345u, tx, ty, tz)) {
                        player->teleportTo(tx, ty, tz);
                        if (!Mp::isGuest()) {   // 1.2: a remembered portal that is gone is forgotten; the arrival portal is remembered
                            if (portalLinkUsed && (fabsf(tx - portalLinkX) > 3.0f || fabsf(tz - portalLinkZ) > 3.0f))
                                PortalLinks::forget(currentDimension, portalLinkX, 0.0f, portalLinkZ);
                            PortalLinks::remember(currentDimension, tx, ty, tz);
                        }
                        portalLinkUsed = false;
                    } else {
                        player->x = arrivalX;
                        player->z = arrivalZ;
                    }
                } else if (reloadWorldPending) {
                    reloadWorldPending = false; keepEntitiesOnLoad = true;   // cambio de chunk mode en partida: el jugador sigue donde estaba
                } else if (guestStart && !respawnPending) {   // 1.2: the guest appears where the host was
                    guestStart = false;
                    player->teleportTo(guestInfo.x, guestInfo.y, guestInfo.z);
                    player->yaw = guestInfo.yaw;
                } else if (!hasSavedWorld || respawnPending) {
                    const bool wasRespawn = respawnPending;
                    respawnPending = false;
                    Chunk* center = chunkManager->getCenterChunk();

                    int spawnXi = WorldConfig::SIZE_X / 2;
                    int spawnZi = WorldConfig::SIZE_Z / 2;

                    float centerWorldX = center->gridToWorldX(spawnXi);
                    float centerWorldZ = center->gridToWorldZ(spawnZi);

                    auto isRealLand = [&](float testX, float testZ) -> bool {
                        if (chunkManager->getBiomeAt(testX, testZ) == BiomeType::OCEAN) return false;

                        Chunk* c = chunkManager->getChunkAt(testX, testZ);
                        if (!c) return false;

                        int cxi, cyi, czi;
                        float probeY = c->gridToWorldY(0);
                        if (!c->worldToGrid(testX, probeY, testZ, cxi, cyi, czi)) return false;

                        int highestY = c->getHighestSolidY(cxi, czi);
                        if (highestY < 0) return false;

                        BlockType surfaceType = c->getBlockType(cxi, highestY, czi);
                        return !isLiquidBlock(surfaceType);
                    };

                    bool foundLand = false;
                    float foundWorldX = centerWorldX;
                    float foundWorldZ = centerWorldZ;

                    if (isRealLand(centerWorldX, centerWorldZ)) {
                        foundLand = true;
                    } else {
                        const int SEARCH_RADIUS_BLOCKS = 10;
                        for (int radius = 1; radius <= SEARCH_RADIUS_BLOCKS && !foundLand; radius++) {
                            for (int dx = -radius; dx <= radius && !foundLand; dx++) {
                                for (int dz = -radius; dz <= radius && !foundLand; dz++) {
                                    float testWorldX = centerWorldX + dx;
                                    float testWorldZ = centerWorldZ + dz;

                                    if (isRealLand(testWorldX, testWorldZ)) {
                                        foundWorldX = testWorldX;
                                        foundWorldZ = testWorldZ;
                                        foundLand = true;
                                    }
                                }
                            }
                        }
                    }

                    Chunk* spawnChunk = chunkManager->getChunkAt(foundWorldX, foundWorldZ);
                    if (spawnChunk) {
                        int sxi, syi, szi;
                        float probeY = spawnChunk->gridToWorldY(0);
                        if (spawnChunk->worldToGrid(foundWorldX, probeY, foundWorldZ, sxi, syi, szi)) {
                            int highestY = spawnChunk->getHighestSolidY(sxi, szi);
                            if (highestY >= 0) {
                                float spawnWorldY = spawnChunk->gridToWorldY(highestY);
                                player->y = spawnWorldY + 0.5f + 1.62f;
                                player->x = foundWorldX;
                                player->z = foundWorldZ;
                            }
                        }
                    }
                    if (!wasRespawn) { worldSpawnX = player->x; worldSpawnZ = player->z; worldSpawnSet = true; }   // mundo nuevo: la brujula apunta aqui
                    if (!wasRespawn && Options::get().debugLargeChest) placeDebugChests();

                    if (wasRespawn && respawnAtBed) {
                        // Minecraft.respawn + EntityPlayer.func_25060_a: junto a la cama si sigue en pie y tiene un sitio libre al lado; si no, al punto del mundo
                        respawnAtBed = false;
                        int ox, oy, oz;
                        if (typeAtCell(bedSpawnGx, bedSpawnGy, bedSpawnGz) == BlockType::BED_BLOCK &&
                            Sleeping::nearestEmpty(typeAtCell, bedSpawnGx, bedSpawnGy, bedSpawnGz, metaAtCell(bedSpawnGx, bedSpawnGy, bedSpawnGz) & 3, ox, oy, oz)) {
                            float bx, by, bz;
                            Sleeping::standingEye(ox, oy, oz, bx, by, bz);
                            player->teleportTo(bx, by, bz);
                        } else {
                            bedSpawnSet = false;   // la cama ya no esta (tile.bed.notValid): se vuelve a cargar para aparecer en el punto del mundo
                            respawnPlayer();
                            continue;
                        }
                    }
                }
        if (!hotRespawn) {   // 1.1: a hot respawn keeps the world as it was: no full face recalculation, mobs, pistons and redstone keep going
		chunkManager->forceFullRecalculation();
        if (!keepEntitiesOnLoad) SheepManager::clear((unsigned int)chunkManager->getSeed() ^ (unsigned int)gameTimeTicks);   // sin ovejas al entrar; aparecen solas
        Pistons::reset();
        Redstone::reset();                                                                         // sin ticks de redstone pendientes del mundo anterior
        }
        keepEntitiesOnLoad = false;
        hotRespawn = false;
        Redstone::setEntityEnumerator(redstoneEnumerateEntities, &redstoneCtx);
        Redstone::setMinecartEnumerator(redstoneEnumerateMinecarts, nullptr);
        SheepManager::setActive(currentDimension == 0 && !Mp::isGuest());                          // ninguna en el Nether (1.2: the guest has no mobs of its own)

                state = STATE_PLAYING;

                // 1.1: the loading screen stays up until the first 3D image is ready: switching to 3D here showed for one frame whatever the
                // 3D engine held (black bars). The mode changes in the vblank after the first glFlush (see s_reveal3D).
                s_reveal3D = 1;
                debugMenuOpen = false; HotbarIcons::setSuppressed(false);
                if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); } // antes: GameplayHotbar::show();
                consoleVisible = false;;
            }

            swiWaitForVBlank();
            continue;
        }

        // --- STATE_PLAYING ---
        // Game Over (GuiGameOver): Respawn reaparece; Title menu sale al menú sin guardar, con lo que el mundo vuelve a antes de morir
        bool titleMenuRequested = false;
        // 1.2 phase 6: dead in the Nether with another player still there (alive, or dead without pressing Respawn): Respawn waits for it
        auto mpMustWaitRespawn = [&]() -> bool {
            if (currentDimension == -1 && Mp::multi()) {   // 1.3: until nobody is left in the Nether but the dead who also wait
                const Mp::Others o = Mp::othersIn(-1);
                return o.alive > 0 || o.dead > o.waiting;
            }
            Mp::Partner pt;
            return currentDimension == -1 && Mp::partner(pt) && pt.dim == -1 && !(pt.dead && pt.respawnWait);
        };
        if (healthState.dead && mpRespawnWait && !mpMustWaitRespawn()) { respawnPlayer(); continue; }
        if (healthState.dead && (keys_down & (KEY_TOUCH | KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_A))) {
            const GameOverScreen::Action ga = GameOverScreen::update(keys_down);   // 1.1: GuiGameOver (BetaGui), touch or D-pad + A
            if (ga == GameOverScreen::RESPAWN) {
                if (mpMustWaitRespawn()) { mpRespawnWait = true; GameOverScreen::setWaiting(true); }
                else { respawnPlayer(); continue; }
            }
            if (ga == GameOverScreen::TITLE) titleMenuRequested = true;
        }
        static bool touchSuppressed = false;   // el toque que abre o cierra la debug screen no debe hacer nada mas hasta soltar
        if (!(keys_held & KEY_TOUCH)) touchSuppressed = false;
        // Menu de pausa (START o minibutton1): el juego no se congela. Si el jugador muere con el menu abierto, lo reemplaza la pantalla de Game Over.
        if (healthState.dead) { paused = false; pauseView = 0; }
        {
            touchPosition pTouch;
            touchRead(&pTouch);
            const bool canPause = !inventoryOpen && !craftingOpen && !furnaceOpen && !chestOpen;
            // 1.1: minibutton3 opens the debug menu (the game keeps running); its Show Console opens the debug screen, and with that open,
            // touching anywhere closes it and goes back to the hotbar
            if (healthState.dead && debugMenuOpen) { debugMenuOpen = false; HotbarIcons::setSuppressed(false); }
            const DebugMenu::State dbgState = { currentDimension == 0, Weather::rainingFlag(), computeNightFactor(gameTimeTicks) > 0.5f,
                                                Mp::isHost(), Mp::multi() ? Net::maxGuests() : 1,
                                                { Mp::guestPresentAt(0), Mp::guestPresentAt(1), Mp::guestPresentAt(2) },
                                                { Mp::guestOpAt(0), Mp::guestOpAt(1), Mp::guestOpAt(2) },
                                                { Mp::guestNameAt(0), Mp::guestNameAt(1), Mp::guestNameAt(2) } };
            if (Mp::isHost()) {   // 1.2: Rain and Time asked by a guest with OP
                const Mp::WorldRequest wr = Mp::popWorldRequest();
                if (wr == Mp::REQ_RAIN && currentDimension == 0) Weather::setRain(!Weather::rainingFlag());
                else if (wr == Mp::REQ_TIME) gameTimeTicks = dbgState.night ? DEBUG_NOON_TICKS : DEBUG_MIDNIGHT_TICKS;
            }
            if (!paused && !healthState.dead && (keys_down & KEY_TOUCH)) {
                if (consoleVisible) {
                    consoleVisible = false;
                    GameplayHotbar::invalidate();   // render() recrea el fondo de la hotbar en la pantalla de abajo; la de arriba no se toca
                    HotbarIcons::render(*inventory, selectedSlot);
                    touchSuppressed = true;
                } else if (!debugMenuOpen && canPause && GameplayHotbar::isMiniButton3Touched(pTouch.px, pTouch.py)) {
                    Sound::uiClick();
                    debugMenuOpen = true;
                    HotbarIcons::setSuppressed(true);
                    DebugMenu::open(dbgState);
                    touchSuppressed = true;
                } else if (debugMenuOpen && !touchSuppressed) {
                    const DebugMenu::Action da = DebugMenu::update(navDownUD, dbgState);
                    if (da == DebugMenu::TOGGLE_RAIN) { if (Mp::isGuest()) Mp::requestWorld(Mp::REQ_RAIN); else Weather::setRain(!Weather::rainingFlag()); }
                    else if (da == DebugMenu::TOGGLE_TIME) { if (Mp::isGuest()) Mp::requestWorld(Mp::REQ_TIME); else gameTimeTicks = dbgState.night ? DEBUG_NOON_TICKS : DEBUG_MIDNIGHT_TICKS; }   // noon / midnight
                    else if (da == DebugMenu::TOGGLE_OP) { const int ok = DebugMenu::opTarget(); Mp::setGuestOpAt(ok, !Mp::guestOpAt(ok)); touchSuppressed = true; }
                    else if (da == DebugMenu::CLOSE || da == DebugMenu::SHOW_CONSOLE) {
                        debugMenuOpen = false;
                        HotbarIcons::setSuppressed(false);
                        if (da == DebugMenu::SHOW_CONSOLE) {
                            consoleVisible = true;
                            Prof::flushSpikes();   // al abrir la consola (un momento quieto) se guardan los picos anotados
                            consoleDemoInit();
                        } else {
                            GameplayHotbar::invalidate();
                            HotbarIcons::render(*inventory, selectedSlot);
                        }
                    }
                    if (da != DebugMenu::NONE) touchSuppressed = true;
                }
            } else if (debugMenuOpen && !paused && !healthState.dead) {
                DebugMenu::update(0, dbgState);   // the rain started or stopped on its own, the day turned to night...: the labels follow
            }
            if ((keys_down & KEY_TOUCH) && !paused && !healthState.dead && canPause && !consoleVisible && !debugMenuOpen && !touchSuppressed &&
                GameplayHotbar::isMiniButton2Touched(pTouch.px, pTouch.py)) {
                thirdPerson = !thirdPerson;   // minibutton2: tercera persona
                Sound::uiClick();
            }
            const bool miniPause = (keys_down & KEY_TOUCH) && !paused && !touchSuppressed && !debugMenuOpen && GameplayHotbar::isMiniButton1Touched(pTouch.px, pTouch.py);
            const bool closeNow = paused && pauseView == 1 && (keys_down & (KEY_START | KEY_B));   // 1.1: B closes it too (Esc in the Beta)
            auto closePause = [&]() {
                paused = false; pauseView = 0;
                pauseSaved = false;   // 1.2: playing again: Save is available again and quitting asks again
                if (consoleVisible) { consoleDemoInit(); }
                else {
                    GameplayHotbar::invalidate();   // la imagen de pausa es de 8 bits: render() vuelve a crear el fondo de la hotbar (16 bits) sin tocar la pantalla de arriba
                    HotbarIcons::render(*inventory, selectedSlot);
                }
            };
            if (!healthState.dead && !paused && canPause && ((keys_down & KEY_START) || miniPause)) {
                // The debug screen and the pause menu share the bottom screen: with the debug screen open, its print every 30 frames (and every
                // consoleDemoInit while it is "visible") wrote over the pause image and the Options list, so the menu looked frozen. Pausing closes it.
                consoleVisible = false;
                if (debugMenuOpen) { debugMenuOpen = false; HotbarIcons::setSuppressed(false); }   // the pause menu takes the bottom screen
                paused = true; pauseView = 1;
                pauseSaved = false;
                PauseScreen::setSaveEnabled(true);
                Sound::uiClick();
                PauseScreen::show();
            } else if (closeNow) {
                Sound::uiClick();
                closePause();
            } else if (paused && pauseView == 1 && keys_down) {
                const PauseScreen::Button pb = PauseScreen::update(keys_down);   // 1.1: GuiIngameMenu (BetaGui), touch or D-pad + A; plays the click
                if (pb == PauseScreen::BTN_BACK) closePause();
                else if (pb == PauseScreen::BTN_OPTIONS) { pauseView = 2; chunkModeAtOptions = Options::get().chunkMode; SettingsMenu::open(); }
                else if (pb == PauseScreen::BTN_SAVE) {   // 1.2
                    if (Mp::isGuest()) PauseScreen::setStatus("Only the host can save", 0xFFFFFF);
                    else {
                        saveRequested = true;
                        PauseScreen::setSaveEnabled(false);   // 1.2: greyed while saving and after it worked (no save spam)
                        PauseScreen::setStatus("Saving...", 0xFFFFFF);
                    }
                }
                else if (pb == PauseScreen::BTN_QUIT) {
                    // 1.2: not saved from this pause menu: ask first (the guest has nothing to save, the host keeps its data)
#ifdef MC_EMULATOR
                    const bool askFirst = false;   // emulator edition: nothing can be saved, so there is nothing to ask
#else
                    const bool askFirst = !pauseSaved && !Mp::isGuest();
#endif
                    if (!askFirst) quitRequested = true;
                    else { pauseView = 3; PauseScreen::showConfirm(); }
                }
            } else if (paused && pauseView == 3) {
                const PauseScreen::Confirm pc = PauseScreen::updateConfirm(keys_down);
                if (pc == PauseScreen::CONFIRM_QUIT) quitRequested = true;
                else if (pc == PauseScreen::CONFIRM_CANCEL) { pauseView = 1; PauseScreen::show(); }
            } else if (paused && pauseView == 2) {
                if (SettingsMenu::update(navDownUD, keys_held)) {
                    autoJumpEnabled = Options::get().autoJump;
                    controlMode = Options::get().controlMode;
                    if (Options::get().chunkMode != chunkModeAtOptions) reloadChunkModeRequested = true;   // se aplica al instante: se recarga el mundo con el modo nuevo
                    pauseView = 1;
                    PauseScreen::show();
                }
            }
        }
        if (reloadChunkModeRequested && !quitRequested && !titleMenuRequested) {
            // 1.1: the chunk mode changes without reloading the world (ChunkManager::setChunkMode): the window grows or shrinks around the
            // player, the projection and the fog follow the new render distance. The game stays paused in the menu as before.
            reloadChunkModeRequested = false;
            chunkManager->setChunkMode(Options::get().chunkMode);
            renderer.setupProjection(); glMatrixMode(GL_MODELVIEW);
        }
        if (quitRequested || titleMenuRequested) {
            quitRequested = false; paused = false; pauseView = 0;
            Prof::flushSpikes();   // se guardan los picos anotados antes de salir
            state = STATE_MENU;
            const bool wasGuest = Mp::isGuest();
            Mp::end();     // 1.2: says goodbye to the other console, restores the options
            Net::stop();   // 1.2: no longer hosting / joined
            mpHostMode = false;

            WorldSave::endSession();

            delete chunkManager;
            delete player;
            delete inventory;
            chunkManager = nullptr;
            player = nullptr;
            inventory = nullptr;

            if (wasGuest) {   // 1.2: back to the multiplayer screens (Join Game with the reason, if the link ended it)
                TopScreenMenu::init();
                if (mpLeaveMsg) { state = STATE_JOIN; JoinMenu::openMessage(mpLeaveMsg); }
                else { state = STATE_MULTIPLAYER; LocalMultiplayerMenu::open(); }
                mpLeaveMsg = nullptr;
                continue;
            }
            SubScreenMenu::init(WorldSave::worldSlotExists(1));
            TopScreenMenu::init();

            continue;
        }

        {   // 1.1: real-time pacing (see paceInit)
            const u32 nowT = Prof::now();
            if (!paceInit) { paceInit = true; paceLast = nowT; paceAcc = FRAME_TICKS; }
            paceAcc += nowT - paceLast;
            paceLast = nowT;
            elapsedFrames = (int)(paceAcc / FRAME_TICKS);
            paceAcc -= (u32)elapsedFrames * FRAME_TICKS;
            if (elapsedFrames > 6) elapsedFrames = 6;   // a long stall (a save, a menu) is not caught up: the game just goes on
            if (!paused || Mp::active()) frameCounter += elapsedFrames;   // 1.2: a shared world does not stop for one player's pause menu
            if (frameCounter > 9) frameCounter = 9;      // at most 3 ticks behind
            framesSinceRender += elapsedFrames;
        }
        const bool catchUp = frameCounter >= 6;         // more than one 20 Hz tick late: no 3D frame and little chunk work this iteration
        // 1.1: the chunk budgets follow what this iteration will do (it is known now): an iteration that neither draws nor runs a tick has
        // most of its vblank period free and gets twice the time; one that does both gets half. Replaces the Governor, which cut the budget
        // after every drawn frame at 30 fps (those normally take 20+ ms) and so halved world generation.
        // 1.1: at 30 fps, while a chunk next to the player (the 3 x 3 around it) cannot be drawn yet, the 3D drops to 20 fps: the third of
        // the drawing time it saves goes to world generation, so the holes close sooner. Back to 30 as soon as the 3 x 3 is complete.
        // 1.1: debug option 60 fps: every vblank (every 2 while chunks next to the player are still missing)
        const int renderIntervalNow = Options::get().fps60 ? (chunkManager->nearChunksPending() ? 2 : 1)
                                    : (Options::get().frameRate30 && !chunkManager->nearChunksPending()) ? 2 : 3;
        const bool willRender = (framesSinceRender >= renderIntervalNow && !catchUp) || framesSinceRender >= 6;
        const bool willTick = (!paused || Mp::active()) && frameCounter >= 3;
        Governor::setEnabled(false);
        Chunk::setBudgetPercent(catchUp ? 25 : (willRender && willTick) ? 50 : (willRender || willTick) ? 100 : 200);
        {
            float ucx = player->x, ucz = player->z;
            Mp::Remote ur;
            const bool urOk = Mp::isHost() && Mp::remote(ur);
            if (Mp::isHost()) {   // 1.2: the host keeps a window around its guest (no tether); the mobs live around both. 1.3: around each guest
                bool wideNow = false;
                for (int k = 0; k < 3; k++) {
                    Mp::Remote gk;
                    const bool on = Mp::guestAt(k, gk);
                    const bool has = chunkManager->setGuestCenterAt(k, on, on ? gk.x : 0.0f, on ? gk.z : 0.0f);
                    if (has) wideNow = true;
                    MobCull::Anchor& an = MobCull::anchorAt(k);
                    an.on = has;
                    if (has) { an.x = gk.x; an.y = gk.y; an.z = gk.z; }
                }
                if (Mp::multi()) wideNow = chunkManager->guestWindowCapacity() >= Net::maxGuests();   // every guest gets one: no tether for anybody
                Mp::setWide(wideNow);
            } else {
                for (int k = 0; k < 3; k++) MobCull::anchorAt(k).on = false;
            }
            if (Mp::active()) {   // 1.2: both consoles on a DSi: the shared preset grows to the dsi chunk mode (7 x 7), and back when the guest leaves
                // a free game on a DS host: the fast mode (3 x 3) for both, the host's pool only has room for that (two windows)
                const int want = Mp::isHost() ? ((Mp::hostFree() && !isDSiMode()) ? 0 : (Mp::guestPresent() && isDSiMode() && Mp::peerIsDSi() && !Mp::multi()) ? 2 : 1)
                                              : (Mp::hostFastMode() ? 0 : (Mp::hostDsiMode() && isDSiMode()) ? 2 : 1);
                if (want != chunkManager->chunkMode()) {
                    Options::get().chunkMode = (unsigned char)chunkManager->setChunkMode(want);
                    renderer.setupProjection(); glMatrixMode(GL_MODELVIEW);   // fog and far plane follow the render distance
                }
                if (Mp::isHost()) { Mp::setDsiMode(chunkManager->chunkMode() == 2); Mp::setFastMode(chunkManager->chunkMode() == 0); }
            }
            // 1.2: a dead host's chunk window follows its living guest (the dead one cannot move; the guest needs the world around it)
            if (Mp::isHost() && healthState.dead && urOk && !ur.dead && !Mp::wide()) { ucx = ur.x; ucz = ur.z; }
            {   // 1.2.2: a quiet moment for the RAM cache of chunks to write one to the SD card (ChunkManager::cachePut)
                const float mvx = player->getTickMoveX(), mvz = player->getTickMoveZ();
                chunkManager->setQuiet(paused || inventoryOpen || craftingOpen || chestOpen || furnaceOpen || mvx * mvx + mvz * mvz < 0.0004f);
            }
            PROF(Prof::UPDATE); chunkManager->update(ucx, ucz);
        }
        {   // 1.2: local multiplayer session: messages, chunk data, player state
            const Mp::Event pev = mpUpdate(false);
            if (Mp::active()) {   // 1.2: the chat's "<name> joined the game." (yellow, as the Beta server's "\u00a7e")
                char jn[20], line[48];
                if (s_chatPrime == 0 && Mp::isGuest()) { snprintf(line, sizeof(line), "%s joined the game.", Net::myName()); ChatLog::add(line, 0xFFFF55); }
                const bool quiet = Mp::isGuest() && s_chatPrime < 120;   // a guest that just came in: the others were already there
                if (s_chatPrime < 120) s_chatPrime++;
                while (Mp::popJoined(jn, sizeof(jn))) {
                    if (quiet) continue;
                    snprintf(line, sizeof(line), "%s joined the game.", jn);
                    ChatLog::add(line, 0xFFFF55);
                }
            }
            static bool mpChestWasOpen = false;   // 1.2: the guest's open container: its menu closed, or the host changed it
            if (Mp::isGuest()) {
                if (mpChestWasOpen && !chestOpen) Mp::containerClosed();
                if (chestOpen && Mp::takeContainerRefresh()) CraftingScreen::showChestTop(chestView, chestSelectedSlot);
            }
            mpChestWasOpen = chestOpen;
            {   // 1.2 phase 6: the host went through a portal with this guest: the same dimension, next to it
                int td;
                if (Mp::popTravel(td) && td != currentDimension && !healthState.dead) {
                    if (sleeping) { sleeping = false; sleepTimer = 0; }
                    mpFollowHost = true;
                    changeDimension();
                    continue;
                }
                // 1.3: safety net: a living guest in another dimension than its living host (it joined while the others were going
                // through a portal, a lost travel message...) follows it by itself after 2 seconds
                static int mpDimMismatch = 0;
                Mp::Partner hp;
                if (Mp::isGuest() && !healthState.dead && !sleeping && Mp::partner(hp) && !hp.dead && !hp.loading && hp.dim != currentDimension) {
                    if (++mpDimMismatch > 120) {
                        mpDimMismatch = 0;
                        mpFollowHost = true;
                        changeDimension();
                        continue;
                    }
                } else mpDimMismatch = 0;
            }
            if (Mp::isGuest()) {   // 1.2: the pig the guest rides, for the host (nobody else mounts it)
                static int mpRideWas = -1;
                const int ri = AnimalManager::ridingIndex();
                const int rideNow = ri >= 0 ? ri + SheepManager::ANIMAL_BASE : -1;
                if (rideNow != mpRideWas) { Mp::rideMob(rideNow); mpRideWas = rideNow; }
            }
            static bool mpFurnaceWasOpen = false;   // 1.2: the same for a furnace
            if (Mp::isGuest() && mpFurnaceWasOpen && !furnaceOpen) Mp::containerClosed();
            mpFurnaceWasOpen = furnaceOpen;
            {   // 1.2: what the host did with the guest's item on one of its mobs: the item is used up here
                int rs, rh, rb;
                while (Mp::popMobResult(rs, rh, rb)) {
                    if (!inventory || inventory->isSlotEmpty(rs) || (int)inventory->getSlotType(rs) != rh) continue;
                    if (rb & 8) inventory->setSlotDirect(rs, BlockType::MILK_BUCKET, 1);
                    else if (!pseudoCreativeOn()) {
                        if (rb & 2) inventory->reduceDurability(rs, 1);
                        if (rb & (1 | 4 | 16)) inventory->removeOneFromSlot(rs);
                    }
                    if (consoleVisible) { consoleDemoInit(); } else if (!inventoryOpen && !craftingOpen) { HotbarIcons::render(*inventory, selectedSlot); }
                }
            }
            {   // 1.2: the guest's inventory and health as the host kept them (players/<name>.dat), when it joins again
                Mp::PlayerData pd;
                if (Mp::takeInventory(pd) && inventory) {
                    for (int i = 0; i < Inventory::SLOT_COUNT && i < 40; i++) {
                        inventory->setSlotDirect(i, (BlockType)pd.type[i], pd.count[i]);
                        inventory->setSlotDurability(i, pd.durability[i]);
                    }
                    if (pd.health >= 1 && pd.health <= Health::MAX_HEALTH) { healthState.health = pd.health; healthState.prevHealth = pd.health; }
                    if (consoleVisible) { consoleDemoInit(); } else if (!inventoryOpen && !craftingOpen) { HotbarIcons::render(*inventory, selectedSlot); }
                }
            }
            if ((pev == Mp::EV_LOST || pev == Mp::EV_HOST_LEFT) && Mp::isGuest() && !quitRequested) {
                mpLeaveMsg = pev == Mp::EV_LOST ? "Connection lost" : "The host closed the world";
                quitRequested = true;
            }
        }

        touchPosition touchXY;
        touchRead(&touchXY);
        bool touching = !healthState.dead && !paused && !touchSuppressed && !consoleVisible && !debugMenuOpen && (keys_held & KEY_TOUCH) != 0; // muerto: la pantalla de abajo es la de Game Over

        // Un toque que empezo en la zona de camara y se arrastra sobre un boton no lo activa (igual que los minibotones, que solo cuentan al tocar)
        static bool camDragTouch = false;
        // 1.1.2: with MCPE Touch the touch zone is the camera in both control modes (xyba: instead of jumping)
        const bool touchCamera = controlMode != 1 || Options::get().mcpeTouch;
        if (keys_down & KEY_TOUCH) camDragTouch = !inventoryOpen && !craftingOpen && touchCamera && GameplayHotbar::isTouchZone(touchXY.px, touchXY.py);
        if (!(keys_held & KEY_TOUCH)) camDragTouch = false;

        bool btn1Touched = touching && !camDragTouch && GameplayHotbar::isButton1Touched(touchXY.px, touchXY.py);
        bool btn3Touched = touching && !camDragTouch && GameplayHotbar::isButton3Touched(touchXY.px, touchXY.py);
        static bool btn3WasTouched = false;
        if (btn3Touched && !btn3WasTouched && !inventoryOpen && !craftingOpen) { Sound::uiClick(); player->setSneak(!player->isSneaking()); }   // boton Crouch: alterna
        btn3WasTouched = btn3Touched;
	bool btn2Touched = touching && !camDragTouch && GameplayHotbar::isButton2Touched(touchXY.px, touchXY.py);

        static bool btn1WasTouched = false;
        if (btn1Touched && !btn1WasTouched) Sound::uiClick();
        if (btn1Touched && !btn1WasTouched && (furnaceOpen || chestOpen)) {
            closeFurnaceMenu();
        } else if (btn1Touched && !btn1WasTouched) {
            craftingOpen = !craftingOpen;
            if (craftingOpen) inventoryOpen = false;

            if (craftingOpen) {
                craftingSelectedRecipe = -1;
                CraftingScreen::resetPage();
		craftingUsingTable = false;
                CraftingScreen::showTop(craftingSelectedRecipe, craftingUsingTable);
                CraftingScreen::show(*inventory, craftingSelectedRecipe, craftingUsingTable);
            } else {
                videoSetMode(MODE_0_3D);
                if (consoleVisible) {
                    consoleDemoInit();
                } else {
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            }
        }
        btn1WasTouched = btn1Touched;

	if (craftingOpen) {
            static bool craftTapWasTouching = false;
            if (touching && !craftTapWasTouching) {
                if (CraftingScreen::isPreviousTouched(touchXY.px, touchXY.py) || CraftingScreen::isNextTouched(touchXY.px, touchXY.py)) {
                    Sound::uiClick();
                    if (CraftingScreen::changePage(CraftingScreen::isNextTouched(touchXY.px, touchXY.py) ? 1 : -1))
                        CraftingScreen::show(*inventory, craftingSelectedRecipe, craftingUsingTable);
                } else if (CraftingScreen::isCraftTouched(touchXY.px, touchXY.py)) {
                    Sound::uiClick();
                    if (craftingSelectedRecipe != -1 && canCraft(*inventory, RECIPES[craftingSelectedRecipe])) {
                        doCraft(*inventory, RECIPES[craftingSelectedRecipe]);

                        if (!canCraft(*inventory, RECIPES[craftingSelectedRecipe])) {
                            craftingSelectedRecipe = -1;
                        }

                        CraftingScreen::showTop(craftingSelectedRecipe, craftingUsingTable);
                        CraftingScreen::show(*inventory, craftingSelectedRecipe, craftingUsingTable);
                    }
                } else {
                    int tapped = CraftingScreen::getTouchedRecipeSlot(touchXY.px, touchXY.py);
                    if (tapped != -1) {
                        craftingSelectedRecipe = tapped;
                        CraftingScreen::showTop(craftingSelectedRecipe, craftingUsingTable);
                        CraftingScreen::show(*inventory, craftingSelectedRecipe, craftingUsingTable);
                    }
                }
            }
            craftTapWasTouching = touching;
        }

        static bool btn2WasTouched = false;
        if (btn2Touched && !btn2WasTouched) Sound::uiClick();
        if (btn2Touched && !btn2WasTouched && (furnaceOpen || chestOpen)) {
            closeFurnaceMenu();
        } else if (btn2Touched && !btn2WasTouched) {
            inventoryOpen = !inventoryOpen;
            if (inventoryOpen) craftingOpen = false;
            inventorySelectedSlot = -1;

            if (inventoryOpen) {
                InventoryTop::show(invTopLabel(*inventory, inventorySelectedSlot, selectedSlot));   // 1.2: dirt + tooltip, the player in 3D in front
                InventoryScreen::show(*inventory, selectedSlot, inventorySelectedSlot);
            } else {
                // 1.2: the 3D buffer still holds the inventory's player: the dirt stays until the first world image is queued (s_reveal3D)
                if (InventoryTop::shown()) { videoSetMode(MODE_5_2D | DISPLAY_BG3_ACTIVE); s_reveal3D = 1; }
                else videoSetMode(MODE_0_3D);
                if (consoleVisible) {
                    consoleDemoInit();
                } else {
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            }
        }
        btn2WasTouched = btn2Touched;

	const bool uiBlockingBase = inventoryOpen || craftingOpen || paused || healthState.dead; // muerto: sin controles
	bool uiBlocking = uiBlockingBase || sleeping;   // dormido tampoco se actua; mirar, agacharse y la tercera persona quedan libres (para ver al jugador tendido)

        // Levantarse (GuiSleepMP "Leave Bed"): cualquier direccion de la cruceta, o A en el modo normal (EntityPlayer.wakeUpPlayer(false, true, true))
        if (sleeping && !uiBlockingBase) {
            const u32 leaveKeys = (u32)(Controls::key(Controls::FORWARD) | Controls::key(Controls::BACK) | Controls::key(Controls::STRAFE_LEFT) | Controls::key(Controls::STRAFE_RIGHT) | Controls::key(Controls::JUMP));
            if (keys_down & leaveKeys) wakeUp(false, true);
        }

        if (!uiBlockingBase) {
            // camara por botones: vale en los dos perfiles (en el normal vienen sin asignar y la camara va por touch)
            player->handleButtonLook((keys_held & Controls::key(Controls::LOOK_LEFT)) != 0, (keys_held & Controls::key(Controls::LOOK_RIGHT)) != 0,
                                     (keys_held & Controls::key(Controls::LOOK_UP)) != 0, (keys_held & Controls::key(Controls::LOOK_DOWN)) != 0);
            if (!touchCamera) {   // xyba without MCPE Touch: the touch zone jumps (below)
                player->handleTouch(false, touchXY.px, touchXY.py);
                McpeTouch::reset();
            } else {
                bool inGroundArea = GameplayHotbar::isTouchZone(touchXY.px, touchXY.py);
                if (touching && inGroundArea) {
                    player->handleTouch(touching, touchXY.px, touchXY.py);
                } else {
                    player->handleTouch(false, touchXY.px, touchXY.py);
                }
                // 1.1.1: MCPE Touch (Controls): hold to break, tap to place; the camera keeps following the drag (McpeTouch.h)
                if (Options::get().mcpeTouch) {
                    const float mx = player->getTickMoveX(), my = player->getTickMoveY(), mz = player->getTickMoveZ();
                    McpeTouch::update(touching && inGroundArea, touchXY.px, touchXY.py, mx * mx + my * my + mz * mz > 0.01f);
                } else {
                    McpeTouch::reset();
                }
            }
        } else {
            player->handleTouch(false, touchXY.px, touchXY.py); // resetea estado, evita saltos al cerrar
            McpeTouch::reset();
        }

	if (inventoryOpen && !furnaceOpen && !chestOpen) {
            static bool invTapWasTouching = false;
            if (touching && !invTapWasTouching) {
                int tapped = InventoryScreen::getTouchedSlot(touchXY.px, touchXY.py);
                if (tapped != -1) {
                    if (inventorySelectedSlot == -1 && !inventory->isSlotEmpty(tapped)) {
                        inventorySelectedSlot = tapped;
                        InventoryScreen::show(*inventory, selectedSlot, inventorySelectedSlot);
                    } else {
                        // 1.2: L held moves one item, R held half the stack; what stays in the slot keeps it selected, to drop more
                        const int split = (keys_held & KEY_L) ? 1 : (keys_held & KEY_R) ? 2 : 0;
                        if (inventorySelectedSlot != -1 && inventory->moveSome(inventorySelectedSlot, tapped, split)) {
                            if (inventory->isSlotEmpty(inventorySelectedSlot)) inventorySelectedSlot = -1;
                        } else {
                            inventory->swapOrMerge(inventorySelectedSlot, tapped);
                            inventorySelectedSlot = -1;
                        }
                        InventoryScreen::show(*inventory, selectedSlot, inventorySelectedSlot);
                    }
                }
            }
            invTapWasTouching = touching;
        }

        static int furnacePullInv = -1, furnacePullSlot = -1;   // 1.2: L/R pull from the furnace (see the tap below)
        static const FurnaceData* furnacePullFurnace = nullptr;
        if (!furnaceOpen) furnacePullInv = -1;
	if (furnaceOpen) {
            // Si el horno abierto fue destruido con el menú abierto, se cierra el menú
            if (!openFurnace || !openFurnace->used) {
                closeFurnaceMenu();
            } else {
                int prevSlot = furnaceSelectedSlot;
                if (keys_down & KEY_UP)    furnaceSelectedSlot = Furnace::SLOT_INGREDIENT;
                if (keys_down & KEY_DOWN)  furnaceSelectedSlot = Furnace::SLOT_FUEL;
                if (keys_down & KEY_RIGHT) furnaceSelectedSlot = Furnace::SLOT_RESULT;
                if ((keys_down & KEY_LEFT) && furnaceSelectedSlot == Furnace::SLOT_RESULT) {
                    furnaceSelectedSlot = furnaceLastLeftSlot;
                }
                if (furnaceSelectedSlot != Furnace::SLOT_RESULT) furnaceLastLeftSlot = furnaceSelectedSlot;

                if (furnaceSelectedSlot != prevSlot) {
                    CraftingScreen::showFurnaceTop(furnaceLitOpen, openFurnace, furnaceSelectedSlot);
                }

                // 1.2: L/R pull, as in the chest: the inventory slot that just received part of the ingredient / fuel slot keeps
                // taking from it on repeated L/R taps; any other tap, slot, furnace or closing the menu resets it
                static bool furnaceTapWasTouching = false;
                if (touching && !furnaceTapWasTouching) {
                    int tapped = InventoryScreen::getTouchedSlot(touchXY.px, touchXY.py);
                    const int split = (keys_held & KEY_L) ? 1 : (keys_held & KEY_R) ? 2 : 0;   // 1.2: L one, R half
                    bool pulled = false;
                    if (tapped != -1 && tapped < Inventory::ARMOR_BASE) {
                        const FurnaceSlot& fs = openFurnace->slot[furnaceSelectedSlot];
                        const bool pull = split && tapped == furnacePullInv && furnaceSelectedSlot == furnacePullSlot &&
                                          openFurnace == furnacePullFurnace;
                        const bool fromFurnace = !fs.empty && (inventory->isSlotEmpty(tapped) ||
                                                               (pull && inventory->getSlotType(tapped) == fs.type));
                        if (Furnace::transferWithInventory(*inventory, tapped, *openFurnace, furnaceSelectedSlot, split, pull)) {
                            pulled = split && fromFurnace && !openFurnace->slot[furnaceSelectedSlot].empty;
                            CraftingScreen::showFurnaceTop(furnaceLitOpen, openFurnace, furnaceSelectedSlot);
                            InventoryScreen::show(*inventory, selectedSlot, -1);
                        }
                    }
                    if (pulled) { furnacePullInv = tapped; furnacePullSlot = furnaceSelectedSlot; furnacePullFurnace = openFurnace; }
                    else furnacePullInv = -1;
                }
                furnaceTapWasTouching = touching;
            }
        }

	// 1.2: L/R pull from the chest: the inventory slot and chest slot of the last L/R move chest -> inventory. Tapping that inventory
        // slot again with L/R (same chest slot selected) keeps taking from the chest; any other tap, slot or a closed chest resets it
        static int chestPullInv = -1;
        static const ChestSlot* chestPullSlot = nullptr;
        if (!chestOpen) { chestPullInv = -1; chestPullSlot = nullptr; }
	if (chestOpen) {
            // Si el cofre abierto (o su pareja) se rompió con el menú abierto, el menú se cierra
            bool intact = true;
            for (int p = 0; p < 2; p++) {
                ChestData* part = chestView.part[p];
                if (!part) continue;
                if (!part->used) intact = false;
                else if (chestView.dispenser) { if (!isDispenserBlock(typeAtCell(part->gx, part->gy, part->gz))) intact = false; }
                else if (part->gy != MinecartManager::CHEST_KEY_Y && typeAtCell(part->gx, part->gy, part->gz) != BlockType::CHEST) intact = false;   // el cofre de una vagoneta no es un bloque
            }
            if (!intact) {
                closeFurnaceMenu();
            } else {
                const int total = chestView.dispenser ? 9 : chestView.rows * 9;
                int prevSlot = chestSelectedSlot;
                const int cols = chestView.dispenser ? 3 : 9;   // el dispensador es una cuadricula de 3 x 3
                // 1.2: held keys repeat (navDown), and past an edge the selection wraps to the other side of the row / column
                const int rows = total / cols;
                if (navDown & KEY_LEFT)  chestSelectedSlot = chestSelectedSlot % cols > 0 ? chestSelectedSlot - 1 : chestSelectedSlot + cols - 1;
                if (navDown & KEY_RIGHT) chestSelectedSlot = chestSelectedSlot % cols < cols - 1 ? chestSelectedSlot + 1 : chestSelectedSlot - (cols - 1);
                if (navDown & KEY_UP)    chestSelectedSlot = chestSelectedSlot >= cols ? chestSelectedSlot - cols : chestSelectedSlot + (rows - 1) * cols;
                if (navDown & KEY_DOWN)  chestSelectedSlot = chestSelectedSlot + cols < total ? chestSelectedSlot + cols : chestSelectedSlot % cols;
                if (chestSelectedSlot != prevSlot) CraftingScreen::showChestTop(chestView, chestSelectedSlot);

                static bool chestTapWasTouching = false;
                if (touching && !chestTapWasTouching) {
                    int tapped = InventoryScreen::getTouchedSlot(touchXY.px, touchXY.py);
                    ChestSlot* cs = chestView.slotAt(chestSelectedSlot);
                    const int split = (keys_held & KEY_L) ? 1 : (keys_held & KEY_R) ? 2 : 0;   // 1.2: L one, R half
                    bool pulled = false;
                    if (tapped != -1 && tapped < Inventory::ARMOR_BASE && cs) {
                        const bool pull = split && tapped == chestPullInv && cs == chestPullSlot;
                        const bool fromChest = cs->count > 0 && (inventory->isSlotEmpty(tapped) ||
                                                                 (pull && inventory->getSlotType(tapped) == (BlockType)cs->type));   // what this tap will do
                        if (ChestStore::transferWithInventory(*inventory, tapped, *cs, split, pull)) {
                            pulled = split && fromChest && cs->count > 0;   // something left to keep pulling
                            CraftingScreen::showChestTop(chestView, chestSelectedSlot);
                            InventoryScreen::show(*inventory, selectedSlot, -1);
                        }
                    }
                    if (pulled) { chestPullInv = tapped; chestPullSlot = cs; }
                    else { chestPullInv = -1; chestPullSlot = nullptr; }
                }
                chestTapWasTouching = touching;
            }
        }

        if (!uiBlockingBase && !consoleVisible && (keys_down & Controls::key(Controls::SNEAK))) {
            player->setSneak(!player->isSneaking());   // el boton de agacharse del perfil alterna (en xyba va sin asignar: se agacha con el boton tactil)
        }

        if (!uiBlockingBase && !consoleVisible && (keys_down & Controls::key(Controls::THIRD_PERSON))) {
            thirdPerson = !thirdPerson;   // en modo normal, Y alterna la tercera persona (tirar un objeto: boton Throw)
        }

        // 1.1: the debug keys (B day / night, Y rain, X damage) are buttons of the debug menu now (DebugMenu), at any difficulty
        player->setAllowFlying(pseudoCreativeOn());   // 1.1: flying (Beta 1.8 style, double jump) only in pseudo-creative

	static bool throwWasTouched = false;
        bool throwTouchedNow = touching && !camDragTouch && !uiBlocking && GameplayHotbar::isThrowTouched(touchXY.px, touchXY.py);
        if (throwTouchedNow && !throwWasTouched) {
            Sound::uiClick();
            throwOneFromSlot(*inventory, droppedItems, MAX_DROPPED_ITEMS, selectedSlot, player);
            if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
        }
        throwWasTouched = throwTouchedNow;

	if (inventoryOpen) {
            static bool invThrowWasTouched = false;
            bool invThrowTouchedNow = touching && GameplayHotbar::isInventoryThrowTouched(touchXY.px, touchXY.py);
            if (invThrowTouchedNow && !invThrowWasTouched && inventorySelectedSlot != -1) {
                Sound::uiClick();
                throwOneFromSlot(*inventory, droppedItems, MAX_DROPPED_ITEMS, inventorySelectedSlot, player, true);
                InventoryScreen::show(*inventory, selectedSlot, inventorySelectedSlot);
            }
            invThrowWasTouched = invThrowTouchedNow;
        }

        static int hotbarRowTouchFrames = 0;
        bool hotbarRowTouched = touching && touchXY.py <= 29;

        if (hotbarRowTouched) {
            hotbarRowTouchFrames++;
        } else {
            hotbarRowTouchFrames = 0;
        }

        if (hotbarRowTouched && hotbarRowTouchFrames == 2 && !uiBlocking) {
            int tappedSlot = touchXY.px / 28;
            if (tappedSlot >= 0 && tappedSlot < Inventory::HOTBAR_SIZE && tappedSlot != selectedSlot) {
                selectedSlot = tappedSlot;
                selectedSlotChangedByTouch = true;
                if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
            }
        }

        // Salto por touch — solo tiene sentido en modo botones, ya que
        // en modo normal esa zona ya se usa para mirar
        bool touchJumpHeld = false;
        if (!uiBlocking && !touchCamera) {
            bool inGroundArea = GameplayHotbar::isTouchZone(touchXY.px, touchXY.py);
            touchJumpHeld = touching && inGroundArea;
        }

        for (int lf = 0; lf < elapsedFrames; lf++)   // 1.1: the look buttons turn per vblank period, also when an iteration took two
            player->handleInput(paused ? 0 : Controls::gameHeld(keys_held), *chunkManager);   // en pausa la camara tampoco se mueve

        // en pausa frameCounter no avanza: la interpolacion queda fija y la imagen quieta. 1.1: frameCounter already counts this iteration and
        // may reach 3 (the tick runs at the end of the iteration): the interpolation stops at the next tick, it never extrapolates
        float partialTick = (frameCounter < 3 ? frameCounter : 3) / 3.0f;

        float bobX, bobY, bobRoll;
        player->getViewBob(partialTick, bobX, bobY, bobRoll);
        const float hurtRoll = Health::hurtCameraRoll(healthState, partialTick) + Health::deathCameraRoll(healthState, partialTick);

        // Game over: el FOV se achica (EntityRenderer.getFOVModifier). Se escalan x e y del espacio de la cámara, que equivale a achicar el ángulo.
        // No se toca la pila de proyección (tiene un solo nivel): la matriz de la cámara se reinicia en cada cuadro y el zoom no se acumula.
        float deathZoom = 1.0f;
        if (healthState.dead) {
            const float f = Health::deathFovFactor(healthState, partialTick);
            const float tan35 = 0.70020753f; // tan(35 grados): la mitad del FOV de 70
            deathZoom = tan35 / tanf(atanf(tan35) / f);
        } // EntityRenderer.hurtCameraEffect

        float tpCamDist = 0.0f;   // 1.2: how far behind the eyes the third-person camera is (for the view culling of the terrain)
        if (USE_WORLD_VIEW_BOBBING) {
            player->applyCamera(partialTick, 0.0f); // mantiene lo que Player calcula internamente
            float rx, ry, rz;
            player->getRenderPosition(partialTick, rx, ry, rz);

            // Mismo orden que EntityRenderer: balanceo primero, después orientar la cámara
            glMatrixMode(GL_MODELVIEW);
            glLoadIdentity();
            if (deathZoom != 1.0f) glScalef(deathZoom, deathZoom, 1.0f);
            glRotatef(hurtRoll, 0.0f, 0.0f, 1.0f); // el temblor por daño va antes del balanceo, como en EntityRenderer.orientCamera
            if (sleeping && !thirdPerson) {
                // EntityRenderer.orientCamera dormido: la vista queda fija mirando a lo largo de la cama (hacia los pies), 0,12 sobre los ojos; no se puede girar
                glTranslatef(0.0f, 0.3f, 0.0f);
                glRotatef((float)(bedDir * 90), 0.0f, 1.0f, 0.0f);
                glTranslatef(0.0f, -0.42f, 0.0f);
                glTranslatef(-rx, -ry, -rz);
            } else {
                if (healthState.dead) {   // muerto: la camara queda quieta donde moriste (sin balanceo, ni caida, ni seguir al cuerpo)
                    glRotatef(-player->pitch, 1.0f, 0.0f, 0.0f);
                    glRotatef(-player->yaw, 0.0f, 1.0f, 0.0f);
                    glTranslatef(-deathCamX, -deathCamY, -deathCamZ);
                } else {
                HandAnimations::applyWorldViewBobbing(partialTick);
                if (thirdPerson) {   // la camara se aleja detras de los ojos
                    tpCamDist = player->thirdPersonDistance(*chunkManager, rx, ry - player->getEyeDrop(partialTick), rz);
                    glTranslatef(0.0f, 0.0f, -tpCamDist);
                }
                glRotatef(-player->pitch, 1.0f, 0.0f, 0.0f);
                glRotatef(-player->yaw, 0.0f, 1.0f, 0.0f);
                glTranslatef(-rx, -(ry - player->getEyeDrop(partialTick)), -rz);
                }
            }
        } else {
            player->applyCamera(partialTick, bobRoll + hurtRoll);

            glMatrixMode(GL_MODELVIEW);
            glTranslatef(bobX, bobY, 0.0f);
        }

        float dirX, dirY, dirZ;
        player->getLookDirection(dirX, dirY, dirZ);

        const float eyeCastY = player->y - player->getEyeDrop(1.0f);   // agachado, los ojos bajan
        RaycastHit hit = Raycaster::cast(*chunkManager, player->x, eyeCastY, player->z,
                                          dirX, dirY, dirZ, 5.0f);

        int sheepTarget = -1;
        int boatTarget = -1;   // el bote apuntado
        int cartTarget = -1;   // la vagoneta apuntada (si esta mas cerca que el bloque y que la oveja)
        int paintTarget = -1;  // el cuadro apuntado
        bool remoteTarget = false;   // 1.2: the other player of a local multiplayer game (PvP)
        if (!uiBlocking) {
            float blockDist = 1.0e9f;
            if (hit.hit) {
                const float hx = hit.hitX - player->x, hy = hit.hitY - eyeCastY, hz = hit.hitZ - player->z;
                blockDist = sqrtf(hx * hx + hy * hy + hz * hz);
            }
            float sheepDist = 0.0f;
            sheepTarget = SheepManager::pick(player->x, eyeCastY, player->z, dirX, dirY, dirZ, 3.0f, sheepDist);
            if (sheepTarget >= 0 && sheepDist >= blockDist) sheepTarget = -1;
            float cartDist = 0.0f;
            cartTarget = MinecartManager::pick(player->x, eyeCastY, player->z, dirX, dirY, dirZ, 3.0f, cartDist);
            if (cartTarget >= 0 && (cartDist >= blockDist || (sheepTarget >= 0 && cartDist >= sheepDist))) cartTarget = -1;
            else if (cartTarget >= 0) sheepTarget = -1;
            float boatDist = 0.0f;
            boatTarget = BoatManager::pick(player->x, eyeCastY, player->z, dirX, dirY, dirZ, 3.0f, boatDist);
            if (boatTarget >= 0 && (boatDist >= blockDist || (sheepTarget >= 0 && boatDist >= sheepDist) || (cartTarget >= 0 && boatDist >= cartDist))) boatTarget = -1;
            else if (boatTarget >= 0) { sheepTarget = -1; cartTarget = -1; }
            float paintDist = 0.0f;
            paintTarget = PaintingManager::pick(player->x, eyeCastY, player->z, dirX, dirY, dirZ, 3.0f, paintDist);
            if (paintTarget >= 0 && (paintDist >= blockDist || (sheepTarget >= 0 && paintDist >= sheepDist) || (cartTarget >= 0 && paintDist >= cartDist) || (boatTarget >= 0 && paintDist >= boatDist))) paintTarget = -1;
            else if (paintTarget >= 0) { sheepTarget = -1; cartTarget = -1; boatTarget = -1; }
            float remoteDist = 0.0f;   // 1.2: the other player, if nearer than everything above (reach 3, as the mobs)
            if (Mp::pickRemote(player->x, eyeCastY, player->z, dirX, dirY, dirZ, 3.0f, remoteDist) && remoteDist < blockDist &&
                (sheepTarget < 0 || remoteDist < sheepDist) && (cartTarget < 0 || remoteDist < cartDist) && (boatTarget < 0 || remoteDist < boatDist) &&
                (paintTarget < 0 || remoteDist < paintDist)) {
                remoteTarget = true;
                sheepTarget = -1; cartTarget = -1; boatTarget = -1; paintTarget = -1;
            }
        }

        // 1.1.1: MCPE Touch: the touch zone's breaking and taps become presses of the break and place keys, on two bits no button uses.
        // A tap (Pocket Edition's BAI_BUILD | BAI_ATTACK) hits a mob or a painting in the crosshair, and otherwise places / uses (carts and
        // boats: ride / use, as the place key)
        const u32 MCPE_BREAK = 1u << 30, MCPE_PLACE = 1u << 29;
        if (!uiBlocking && Options::get().mcpeTouch) {
            const McpeTouch::State& mt = McpeTouch::s();
            if (mt.breakDown) keys_down |= MCPE_BREAK;
            if (mt.breakHeld) keys_held |= MCPE_BREAK;
            if (mt.tap) keys_down |= (sheepTarget >= 0 || paintTarget >= 0 || remoteTarget) ? MCPE_BREAK : MCPE_PLACE;
        }

        // PlayerController.clickBlock -> World.onBlockHit: al hacer clic sobre un bloque, el fuego que hay delante de esa cara se apaga
        if (!uiBlocking && hit.hit && (keys_down & (Controls::key(Controls::BREAK) | MCPE_BREAK))) {
            int xdx, xdy, xdz;
            getFaceOffset(hit.face, xdx, xdy, xdz);
            chunkManager->extinguishFire(hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi + xdx, hit.blockYi + xdy,
                                         hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi + xdz);
        }

        u32 breakKey = Controls::key(Controls::BREAK) | MCPE_BREAK;
        u32 placeKey = Controls::key(Controls::PLACE) | MCPE_PLACE;

        bool breakHeld = !uiBlocking && ((keys_held & breakKey) != 0) && sheepTarget < 0 && cartTarget < 0 && boatTarget < 0 && paintTarget < 0 && !remoteTarget;   // apuntando a una oveja o una vagoneta no se pica el bloque de atrás
	if (!uiBlocking && (keys_down & breakKey)) {
            HandAnimations::onAttackPressed(hit.hit || sheepTarget >= 0 || cartTarget >= 0 || boatTarget >= 0 || paintTarget >= 0 || remoteTarget);
            if (remoteTarget) {
                // 1.2: PvP (EntityPlayer.attackTargetEntityWithCurrentItem against an EntityPlayer): the damage of the held item, applied by the
                // other console (its invulnerability, armor and knock-back); the tool wears as on any entity
                const BlockType held = inventory->isSlotEmpty(selectedSlot) ? BlockType::AIR : inventory->getSlotType(selectedSlot);
                Mp::hitRemote(getDamageVsEntity(held), player->x, player->z);
                if (isTool(held) && !isHoeTool(held)) {
                    if (!pseudoCreativeOn()) inventory->reduceDurability(selectedSlot, isSword(held) ? 1 : 2);
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (paintTarget >= 0) {
                // EntityPainting.attackEntityFrom: cualquier golpe lo suelta como objeto; la herramienta se gasta como al golpear a cualquier entidad
                const BlockType held = inventory->isSlotEmpty(selectedSlot) ? BlockType::AIR : inventory->getSlotType(selectedSlot);
                PaintingManager::attack(paintTarget);
                if (isTool(held) && !isHoeTool(held)) {
                    if (!pseudoCreativeOn()) inventory->reduceDurability(selectedSlot, isSword(held) ? 1 : 2);
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (sheepTarget >= 0) {
                // EntityPlayer.attackTargetEntityWithCurrentItem: daño según lo que lleva en la mano; ItemSword gasta 1 de durabilidad por golpe y las demás herramientas 2
                const BlockType held = inventory->isSlotEmpty(selectedSlot) ? BlockType::AIR : inventory->getSlotType(selectedSlot);
                if (Mp::isGuest()) Mp::hitMob(sheepTarget, getDamageVsEntity(held), player->x, player->z);   // 1.2: the host's mob
                else SheepManager::attack(sheepTarget, getDamageVsEntity(held), player->x, player->z);
                if (isTool(held) && !isHoeTool(held)) {   // la azada (ItemHoe) no gasta al golpear
                    if (!pseudoCreativeOn()) inventory->reduceDurability(selectedSlot, isSword(held) ? 1 : 2);
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (boatTarget >= 0) {
                // EntityBoat.attackEntityFrom: igual que la vagoneta (+10 por punto de dano, se rompe al pasar de 40)
                const BlockType held = inventory->isSlotEmpty(selectedSlot) ? BlockType::AIR : inventory->getSlotType(selectedSlot);
                BoatManager::attack(boatTarget, getDamageVsEntity(held));
                if (isTool(held) && !isHoeTool(held)) {   // la azada (ItemHoe) no gasta al golpear
                    if (!pseudoCreativeOn()) inventory->reduceDurability(selectedSlot, isSword(held) ? 1 : 2);
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (cartTarget >= 0) {
                // EntityMinecart.attackEntityFrom: cada golpe suma 10 por punto de daño; al pasar de 40 se rompe
                const BlockType held = inventory->isSlotEmpty(selectedSlot) ? BlockType::AIR : inventory->getSlotType(selectedSlot);
                MinecartManager::attack(cartTarget, getDamageVsEntity(held));
                if (isTool(held) && !isHoeTool(held)) {   // la azada (ItemHoe) no gasta al golpear
                    if (!pseudoCreativeOn()) inventory->reduceDurability(selectedSlot, isSword(held) ? 1 : 2);
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (hit.hit) {
                // Block.onBlockClicked: la puerta, la trampilla y el pastel responden tambien al clic izquierdo (BlockDoor y BlockTrapDoor llaman a blockActivated)
                const BlockType ct = hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi);
                if (ct == BlockType::REDSTONE_ORE) {   // BlockRedstoneOre.onBlockClicked: se enciende al golpearla
                    Redstone::lightOre(*chunkManager, hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi, hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi);
                }
                if (isDoorBlock(ct) || ct == BlockType::TRAPDOOR || ct == BlockType::CAKE_BLOCK || ct == BlockType::LEVER || ct == BlockType::BUTTON) {   // BlockLever y BlockButton.onBlockClicked
                    const int cgx = hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi;
                    const int cgz = hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi;
                    if (ct == BlockType::CAKE_BLOCK) {
                        if (healthState.health < Health::MAX_HEALTH && !healthState.dead) {
                            Health::heal(healthState, 3);
                            Partial::eatCake(*chunkManager, cgx, hit.blockYi, cgz);
                        }
                    } else {
                        Partial::activate(*chunkManager, cgx, hit.blockYi, cgz);
                    }
                }
            }
        }

        if (!breakHeld || !hit.hit) {
            miningChunk = nullptr;
            miningDamage = 0.0f; miningHitWait = 0;
        }

        // EntityMinecart.interact: la vagoneta normal te sube, la de cofre abre su cofre y la de horno acepta carbon (y se empuja lejos de ti)
        if (!uiBlocking && (keys_down & placeKey) && cartTarget >= 0) {
            const bool coal = !inventory->isSlotEmpty(selectedSlot) && inventory->getSlotType(selectedSlot) == BlockType::COAL;
            const int r = MinecartManager::interact(cartTarget, coal, player->x, player->z);
            if (r & MinecartManager::INTERACT_MOUNTED) player->setSneak(false);
            if (r & MinecartManager::INTERACT_COAL_USED) {
                if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
            }
            if ((r & MinecartManager::INTERACT_CHEST) && !chestOpen) openCartChest(MinecartManager::chestUid(cartTarget));
        }

        // EntityBoat.interact: el bote te sube
        if (!uiBlocking && (keys_down & placeKey) && boatTarget >= 0 && !MinecartManager::isRiding() && !BoatManager::isRiding() && !AnimalManager::isRiding()) {
            if (BoatManager::interact(boatTarget)) player->setSneak(false);
        }

        // ItemBoat.onItemRightClick: un rayo de 5 bloques (que tambien se detiene en el agua) y el bote aparece donde cae
        bool boatPlaced = false;
        if (!uiBlocking && (keys_down & placeKey) && sheepTarget < 0 && cartTarget < 0 && boatTarget < 0 && paintTarget < 0 && !inventory->isSlotEmpty(selectedSlot) && inventory->getSlotType(selectedSlot) == BlockType::BOAT) {
            if (BoatManager::spawnFromRay(*chunkManager, player->x, eyeCastY, player->z, dirX, dirY, dirZ)) {
                if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                HandAnimations::onBlockPlaced(inventory->isSlotEmpty(selectedSlot));
                if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                boatPlaced = true;
            }
        }

        // ItemBow.onItemRightClick: gasta una flecha del inventario y la dispara; ItemSnowball / ItemEgg: se gasta el objeto y se lanza. Un bloque que se activa (mesa, cofre, horno...) gana el clic
        if (!uiBlocking && (keys_down & placeKey) && !healthState.dead && cartTarget < 0 && boatTarget < 0 && !boatPlaced && !inventory->isSlotEmpty(selectedSlot) &&
            (inventory->getSlotType(selectedSlot) == BlockType::BOW || inventory->getSlotType(selectedSlot) == BlockType::SNOWBALL || inventory->getSlotType(selectedSlot) == BlockType::EGG || inventory->getSlotType(selectedSlot) == BlockType::FISHING_ROD)) {
            const BlockType heldP = inventory->getSlotType(selectedSlot);
            bool blockUsed = false;
            if (hit.hit) {
                const BlockType ht = hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi);
                blockUsed = ht == BlockType::CRAFTING_TABLE || ht == BlockType::CHEST || isDispenserBlock(ht) || ht == BlockType::NOTE_BLOCK || ht == BlockType::JUKEBOX || isFurnaceBlock(ht) ||
                            ht == BlockType::REDSTONE_ORE || Partial::isInteractive(ht);
            }
            if (!blockUsed) {
                bool fired = false;
                if (heldP == BlockType::BOW) {
                    int arrowSlot = -1;
                    for (int q = 0; q < Inventory::TOTAL_SIZE; q++) {   // InventoryPlayer.consumeInventoryItem: la primera flecha, empezando por la barra
                        if (!inventory->isSlotEmpty(q) && inventory->getSlotType(q) == BlockType::ARROW) { arrowSlot = q; break; }
                    }
                    if ((arrowSlot >= 0 || pseudoCreativeOn()) && Projectiles::shoot(Projectiles::ARROW, player->x, eyeCastY, player->z, player->yaw, player->pitch)) {
                        if (arrowSlot >= 0 && !pseudoCreativeOn()) inventory->removeOneFromSlot(arrowSlot);   // b1.8 ItemBow: creative needs no arrow
                        fired = true;
                    }
                } else if (heldP == BlockType::FISHING_ROD) {
                    // ItemFishingRod.onItemRightClick: con anzuelo, lo recoge (y gasta la cana segun lo que paso); sin anzuelo, lo lanza
                    if (FishingHook::active()) {
                        const FishingHook::Catch c = FishingHook::reel(player->x, eyeCastY, player->z);
                        if (c.damage > 0) if (!pseudoCreativeOn()) inventory->reduceDurability(selectedSlot, c.damage);
                        if (c.fish) {
                            for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                                if (droppedItems[i].isActive()) continue;
                                droppedItems[i].spawn(c.x, c.y + 0.3f, c.z, BlockType::FISH_RAW, true, c.vx, c.vy, c.vz, -1);
                                break;
                            }
                        }
                    } else {
                        FishingHook::cast(player->x, eyeCastY, player->z, player->yaw, player->pitch);
                    }
                    fired = true;
                } else if (Projectiles::shoot(heldP == BlockType::SNOWBALL ? Projectiles::SNOWBALL : Projectiles::EGG, player->x, eyeCastY, player->z, player->yaw, player->pitch)) {
                    if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                    fired = true;
                }
                if (fired) {
                    if (heldP != BlockType::BOW) HandAnimations::onBlockPlaced(inventory->isSlotEmpty(selectedSlot));   // el arco no balancea la mano
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                    boatPlaced = true;   // el clic ya se uso: no sigue a colocar bloques
                }
            }
        }

        // EntitySheep.interact: tijeras en la mano sobre una oveja con lana = esquilarla (2 a 4 lanas, gasta 1 de durabilidad). Apuntando a una oveja no se coloca nada.
        if (!uiBlocking && (keys_down & placeKey) && sheepTarget >= 0 && Mp::isGuest()) {   // 1.2: the host does it on its mob
            if (!AnimalManager::isRiding() && !MinecartManager::isRiding() && !BoatManager::isRiding() && SheepManager::mount(sheepTarget)) player->setSneak(false);   // a saddled pig: rides its puppet
            else Mp::useMob(sheepTarget, inventory->isSlotEmpty(selectedSlot) ? 0 : (int)inventory->getSlotType(selectedSlot), selectedSlot);
        }
        if (!uiBlocking && (keys_down & placeKey) && sheepTarget >= 0 && !Mp::isGuest()) {
            const BlockType held = inventory->isSlotEmpty(selectedSlot) ? BlockType::AIR : inventory->getSlotType(selectedSlot);
            // EntityPig.interact: un cerdo con silla te sube; si no, ItemSaddle.saddleEntity: la silla en la mano ensilla al cerdo (gasta 1)
            if (!AnimalManager::isRiding() && SheepManager::mount(sheepTarget)) {
                player->setSneak(false);
            } else if (held == BlockType::SADDLE && SheepManager::saddle(sheepTarget)) {
                if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
            }
            if (held == BlockType::SHEARS && SheepManager::shear(sheepTarget)) {
                if (!pseudoCreativeOn()) inventory->reduceDurability(selectedSlot, 1);
                if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
            }
            // ItemDye.saddleEntity: un tinte sobre una oveja con lana de otro color le cambia el color (gasta 1)
            { const int dd = dyeDamage(held); if (dd >= 0 && SheepManager::dye(sheepTarget, 15 - dd)) { if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot); if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); } } }
            // EntityCow.interact: un balde vacio sobre una vaca se llena de leche
            if (held == BlockType::BUCKET && SheepManager::milk(sheepTarget)) {
                inventory->setSlotDirect(selectedSlot, BlockType::MILK_BUCKET, 1);
                if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
            }
            // EntityWolf.interact: un hueso intenta domar al lobo salvaje; carne de cerdo cura al domado; cualquier otra cosa sienta o para al domado
            if (SheepManager::interact(sheepTarget, held) == 1) {
                if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
            }
        }

        // ItemFood.onItemRightClick: cura segun el alimento (cerdo crudo 3, cocido 8, pan 5, sopa 10, galleta 1); se come aunque la vida este llena (sin hambre en la Beta)
        if (!uiBlocking && (keys_down & placeKey) && sheepTarget < 0 && cartTarget < 0 && boatTarget < 0 && paintTarget < 0 && !healthState.dead && !inventory->isSlotEmpty(selectedSlot)) {
            const BlockType foodT = inventory->getSlotType(selectedSlot);
            int foodHeal = 0;
            switch (foodT) {
                case BlockType::PORK_RAW: foodHeal = 3; break;
                case BlockType::PORK_COOKED: foodHeal = 8; break;
                case BlockType::BREAD: foodHeal = 5; break;
                case BlockType::MUSHROOM_STEW: foodHeal = 10; break;
                case BlockType::COOKIE: foodHeal = 1; break;
                case BlockType::APPLE: foodHeal = 4; break;
                case BlockType::GOLDEN_APPLE: foodHeal = 42; break;
                case BlockType::FISH_RAW: foodHeal = 2; break;
                case BlockType::FISH_COOKED: foodHeal = 5; break;
                default: break;
            }
            if (foodHeal > 0) {
                Health::heal(healthState, foodHeal);
                if (foodT == BlockType::MUSHROOM_STEW) { if (!pseudoCreativeOn()) inventory->setSlotDirect(selectedSlot, BlockType::BOWL, 1); }   // ItemSoup: devuelve el tazon vacio
                else if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
            }
        }

        if (!uiBlocking && (keys_down & placeKey) && sheepTarget < 0 && cartTarget < 0 && boatTarget < 0 && paintTarget < 0 && hit.hit && hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi) == BlockType::REDSTONE_ORE) {
            // BlockRedstoneOre.blockActivated: se enciende y el clic sigue (se puede poner un bloque encima)
            Redstone::lightOre(*chunkManager, hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi, hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi);
        }

        if (!uiBlocking && (keys_down & placeKey) && sheepTarget < 0 && cartTarget < 0 && boatTarget < 0 && paintTarget < 0 && !boatPlaced) {
            if (hit.hit && hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi) == BlockType::CRAFTING_TABLE) {
                craftingOpen = true;
                inventoryOpen = false;
                craftingSelectedRecipe = -1;
                CraftingScreen::resetPage();
                craftingUsingTable = true; // nuevo — ver más abajo

                CraftingScreen::showTop(craftingSelectedRecipe, craftingUsingTable);
                CraftingScreen::show(*inventory, craftingSelectedRecipe, craftingUsingTable);
            } else if (hit.hit && hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi) == BlockType::CHEST) {
                if (!chestOpen) {
                    openChest(hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi,
                              hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi);
                }
            } else if (hit.hit && isDispenserBlock(hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi))) {
                if (!chestOpen) {
                    openDispenser(hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi,
                                  hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi);
                }
            } else if (hit.hit && hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi) == BlockType::NOTE_BLOCK) {   // BlockNote.blockActivated: sube la nota y suena
                const int ngx = hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, ngz = hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi;
                NoteBlocks::changePitch(ngx, hit.blockYi, ngz);
                NoteBlocks::trigger(*chunkManager, ngx, hit.blockYi, ngz);
            } else if (hit.hit && hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi) == BlockType::JUKEBOX &&
                       (Partial::jukeboxRecord(*chunkManager, hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi, hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi) != BlockType::AIR ||
                        (!inventory->isSlotEmpty(selectedSlot) && isRecord(inventory->getSlotType(selectedSlot))))) {
                // ItemRecord.onItemUse / BlockJukeBox.blockActivated: con un disco en la mano lo mete; si ya tiene uno, lo saca (el disco suena con Music::playRecord)
                const int jgx = hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, jgz = hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi;
                const BlockType inside = Partial::jukeboxEject(*chunkManager, jgx, hit.blockYi, jgz);
                if (inside != BlockType::AIR) {
                    spillStack(inside, 1, -1, hit.chunk->gridToWorldX(hit.blockXi), hit.chunk->gridToWorldY(hit.blockYi) + 0.9f, hit.chunk->gridToWorldZ(hit.blockZi));
                } else if (Partial::jukeboxInsert(*chunkManager, jgx, hit.blockYi, jgz, inventory->getSlotType(selectedSlot))) {
                    if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                    HandAnimations::onBlockPlaced(inventory->isSlotEmpty(selectedSlot));
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (hit.hit && isFurnaceBlock(hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi))) {
                if (!furnaceOpen) {
                    BlockType fType = hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi);
                    int fgx = hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi;
                    int fgy = hit.blockYi;
                    int fgz = hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi;

                    openFurnace = Furnace::findOrCreate(fgx, fgy, fgz);
                    if (openFurnace) {
                        furnaceOpen = true;
                        if (Mp::isGuest()) Mp::furnaceOpened(fgx, fgy, fgz);   // 1.2: the host's contents and progress
                        furnaceLitOpen = furnaceIsLit(fType);
                        furnaceSelectedSlot = Furnace::SLOT_INGREDIENT;
                        furnaceLastLeftSlot = Furnace::SLOT_INGREDIENT;
                        craftingOpen = false;
                        inventoryOpen = true; // la pantalla de abajo reutiliza el inventario
                        inventorySelectedSlot = -1;

                        CraftingScreen::showFurnaceTop(furnaceLitOpen, openFurnace, furnaceSelectedSlot);
                        InventoryScreen::show(*inventory, selectedSlot, -1);
                    }
                }
            } else if (hit.hit && Partial::isInteractive(hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi))) {
                // Block.blockActivated: abrir o cerrar la puerta de madera o la trampilla. El clic se gasta aunque no haga nada (puerta de hierro, cama)
                const int pgx = hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi;
                const int pgz = hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi;
                if (hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi) == BlockType::CAKE_BLOCK) {
                    // BlockCake.eatCakeSlice: solo si falta vida; cura 3 (1 corazon y medio) y quita una porcion
                    if (healthState.health < Health::MAX_HEALTH && !healthState.dead) {
                        Health::heal(healthState, 3);
                        Partial::eatCake(*chunkManager, pgx, hit.blockYi, pgz);
                    }
                } else if (hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi) == BlockType::BED_BLOCK) {
                    useBed(pgx, hit.blockYi, pgz);   // BlockBed.blockActivated: dormir (de noche) o, en el Nether, explotar
                } else {
                    Partial::activate(*chunkManager, pgx, hit.blockYi, pgz);
                }
                HandAnimations::onBlockPlaced(false);   // swingItem: el brazo golpea al abrir o cerrar
            } else if (hit.hit && !inventory->isSlotEmpty(selectedSlot) && isPistonBase(inventory->getSlotType(selectedSlot))) {
                // ItemPiston: la direccion sale de donde esta el jugador (BlockPistonBase.func_31039_c)
                if (Pistons::useItem(*chunkManager, inventory->getSlotType(selectedSlot),
                                     hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi,
                                     hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi, hit.face, player->yaw,
                                     player->x, player->y, player->z)) {
                    if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                    HandAnimations::onBlockPlaced(inventory->isSlotEmpty(selectedSlot));
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (hit.hit && !inventory->isSlotEmpty(selectedSlot) && isMinecartItem(inventory->getSlotType(selectedSlot))) {
                // ItemMinecart.onItemUse: solo sobre un riel
                const BlockType heldC = inventory->getSlotType(selectedSlot);
                const int ctype = (heldC == BlockType::MINECART) ? 0 : (heldC == BlockType::MINECART_CHEST ? 1 : 2);
                if (MinecartManager::spawn(*chunkManager, hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi,
                                           hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi, ctype)) {
                    if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                    HandAnimations::onBlockPlaced(inventory->isSlotEmpty(selectedSlot));
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (hit.hit && !inventory->isSlotEmpty(selectedSlot) &&
                       (inventory->getSlotType(selectedSlot) == BlockType::REDSTONE || isRailBlock(inventory->getSlotType(selectedSlot)) || inventory->getSlotType(selectedSlot) == BlockType::LEVER ||
                        inventory->getSlotType(selectedSlot) == BlockType::BUTTON || isPlateBlock(inventory->getSlotType(selectedSlot)) ||
                        inventory->getSlotType(selectedSlot) == BlockType::TORCH_REDSTONE_ON || inventory->getSlotType(selectedSlot) == BlockType::REPEATER_ITEM)) {
                // polvo, palanca, boton, placas, antorcha de redstone y repetidor: Redstone::useItem
                if (Redstone::useItem(*chunkManager, inventory->getSlotType(selectedSlot),
                                      hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi,
                                      hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi, hit.face, player->yaw)) {
                    if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                    HandAnimations::onBlockPlaced(inventory->isSlotEmpty(selectedSlot));
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (hit.hit && !inventory->isSlotEmpty(selectedSlot) &&
                       (inventory->getSlotType(selectedSlot) == BlockType::DOOR_WOOD_ITEM || inventory->getSlotType(selectedSlot) == BlockType::DOOR_IRON_ITEM ||
                        inventory->getSlotType(selectedSlot) == BlockType::BED_ITEM || inventory->getSlotType(selectedSlot) == BlockType::TRAPDOOR ||
                        inventory->getSlotType(selectedSlot) == BlockType::SIGN_ITEM || inventory->getSlotType(selectedSlot) == BlockType::CAKE_ITEM ||
                        isStructureBlock(inventory->getSlotType(selectedSlot)))) {
                // ItemDoor, ItemBed, la trampilla, losas, escaleras, escalera de mano y valla: se ponen con su propia logica (orientacion, apoyo)
                bool structureBlocked = false;   // losas, escaleras y vallas no se ponen donde estan el jugador o una oveja (la escalera de mano no estorba)
                const BlockType heldS = inventory->getSlotType(selectedSlot);
                if (isStructureBlock(heldS) && heldS != BlockType::LADDER) {
                    const BlockType clickedS = hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi);
                    const bool mergeS = isSlabBlock(heldS) && hit.face == BlockFace::TOP && clickedS == heldS;
                    if (!mergeS) {
                        int sdx, sdy, sdz;
                        getFaceOffset(hit.face, sdx, sdy, sdz);
                        if (clickedS == BlockType::SNOW_LAYER) { sdx = sdy = sdz = 0; }
                        const float swx = hit.chunk->gridToWorldX(hit.blockXi + sdx), swy = hit.chunk->gridToWorldY(hit.blockYi + sdy), swz = hit.chunk->gridToWorldZ(hit.blockZi + sdz);
                        structureBlocked = player->wouldOverlapBlock(swx, swy, swz) || SheepManager::overlapsBlock(swx, swy, swz);
                    }
                }
                if (!structureBlocked && Partial::useItem(*chunkManager, inventory->getSlotType(selectedSlot),
                                     hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi,
                                     hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi, hit.face, player->yaw)) {
                    if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                    HandAnimations::onBlockPlaced(inventory->isSlotEmpty(selectedSlot));
                    if (SignManager::runPendingEdit()) GameplayHotbar::invalidate();   // cartel recien puesto: pide el texto con el teclado; luego render() recrea el fondo de abajo
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (hit.hit && !inventory->isSlotEmpty(selectedSlot) && inventory->getSlotType(selectedSlot) == BlockType::FLINT_AND_STEEL) {
                // ItemFlintAndSteel.onItemUse: fuego en la celda de la cara apuntada si ahí hay aire; gasta 1 siempre
                int fdx, fdy, fdz;
                getFaceOffset(hit.face, fdx, fdy, fdz);
                chunkManager->ignite(hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi + fdx, hit.blockYi + fdy,
                                     hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi + fdz);
                if (!pseudoCreativeOn()) inventory->reduceDurability(selectedSlot, 1);
                HandAnimations::onBlockPlaced(inventory->isSlotEmpty(selectedSlot));
                if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
            } else if (hit.hit && !inventory->isSlotEmpty(selectedSlot) && isHoeTool(inventory->getSlotType(selectedSlot))) {
                // ItemHoe.onItemUse: tierra o cesped libre arriba -> tierra de cultivo; gasta 1 y el brazo golpea solo si funciono
                if (Partial::useHoe(*chunkManager, hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi,
                                    hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi, hit.face)) {
                    if (!pseudoCreativeOn()) inventory->reduceDurability(selectedSlot, 1);
                    HandAnimations::onBlockPlaced(inventory->isSlotEmpty(selectedSlot));
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (hit.hit && !inventory->isSlotEmpty(selectedSlot) && inventory->getSlotType(selectedSlot) == BlockType::SEEDS) {
                // ItemSeeds.onItemUse: solo por la cara de arriba de tierra de cultivo con aire encima; gasta una semilla
                if (Partial::useSeeds(*chunkManager, hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi,
                                      hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi, hit.face)) {
                    if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                    HandAnimations::onBlockPlaced(inventory->isSlotEmpty(selectedSlot));
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (hit.hit && !inventory->isSlotEmpty(selectedSlot) && inventory->getSlotType(selectedSlot) == BlockType::BONE_MEAL) {
                // ItemDye.onItemUse con polvo de hueso: cultivo (crece) o pasto (esparce hierba y flores)
                if (Partial::useBoneMeal(*chunkManager, hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi,
                                         hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi)) {
                    if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                    HandAnimations::onBlockPlaced(inventory->isSlotEmpty(selectedSlot));
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (hit.hit && !inventory->isSlotEmpty(selectedSlot) && inventory->getSlotType(selectedSlot) == BlockType::PAINTING) {
                // ItemPainting.onItemUse: en una pared (no arriba ni abajo) cuelga un cuadro con un motivo al azar entre los que caben
                int pdir = -1;
                if (hit.face == BlockFace::NORTH) pdir = 0; else if (hit.face == BlockFace::WEST) pdir = 1; else if (hit.face == BlockFace::SOUTH) pdir = 2; else if (hit.face == BlockFace::EAST) pdir = 3;
                if (pdir >= 0 && PaintingManager::place(*chunkManager, hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi,
                                                        hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi, pdir)) {
                    if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
                    HandAnimations::onBlockPlaced(inventory->isSlotEmpty(selectedSlot));
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            } else if (!inventory->isSlotEmpty(selectedSlot) && isBucket(inventory->getSlotType(selectedSlot))) {
                // ItemBucket.onItemRightClick: rayo de 5 bloques; el balde vacío detecta las fuentes de líquido y el lleno las ignora
                BlockType bucket = inventory->getSlotType(selectedSlot);
                RaycastHit bhit = Raycaster::cast(*chunkManager, player->x, player->y, player->z,
                                                  dirX, dirY, dirZ, 5.0f, bucket == BlockType::BUCKET);
                if (bhit.hit) {
                    int bgx = bhit.chunk->getChunkX() * WorldConfig::SIZE_X + bhit.blockXi;
                    int bgy = bhit.blockYi;
                    int bgz = bhit.chunk->getChunkZ() * WorldConfig::SIZE_Z + bhit.blockZi;
                    bool changed = false;
                    if (bucket == BlockType::BUCKET) {
                        BlockType filled = chunkManager->bucketTakeSource(bgx, bgy, bgz);
                        if (filled != BlockType::AIR) {
                            inventory->setSlotDirect(selectedSlot, filled, 1);
                            changed = true;
                        }
                    } else {
                        int bdx, bdy, bdz;
                        getFaceOffset(bhit.face, bdx, bdy, bdz);
                        BlockType flowing = (bucket == BlockType::WATER_BUCKET) ? BlockType::WATER_FLOW : BlockType::LAVA_FLOW;
                        if (chunkManager->bucketPlaceSource(bgx + bdx, bgy + bdy, bgz + bdz, flowing)) {
                            if (!pseudoCreativeOn()) inventory->setSlotDirect(selectedSlot, BlockType::BUCKET, 1);   // b1.8 ItemBucket: in creative the full bucket stays full
                            changed = true;
                        }
                    }
                    if (changed) {
                        if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                    }
                }
            } else if (!inventory->isSlotEmpty(selectedSlot) && hit.hit) {
                BlockType typeToPlace = inventory->getSlotType(selectedSlot);
                if (isPlaceable(typeToPlace)) {
                int dx, dy, dz;
                getFaceOffset(hit.face, dx, dy, dz);
		if (hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi) == BlockType::SNOW_LAYER) { dx = dy = dz = 0; }

                float targetWorldX = hit.chunk->gridToWorldX(hit.blockXi + dx);
                float targetWorldY = hit.chunk->gridToWorldY(hit.blockYi + dy);
                float targetWorldZ = hit.chunk->gridToWorldZ(hit.blockZi + dz);

                bool cactusRuleOk = true;
                if (typeToPlace == BlockType::CACTUS) {
                    float belowX = targetWorldX;
                    float belowY = targetWorldY - 1.0f;
                    float belowZ = targetWorldZ;
                    BlockType belowType = chunkManager->getBlockTypeAt(belowX, belowY, belowZ);
                    bool belowOk = (belowType == BlockType::SAND || belowType == BlockType::CACTUS);

                    bool sidesOk = true;
                    float checkOffsets[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
                    for (int i = 0; i < 4 && sidesOk; i++) {
                        float checkX = targetWorldX + checkOffsets[i][0];
                        float checkZ = targetWorldZ + checkOffsets[i][1];
                        BlockType sideType = chunkManager->getBlockTypeAt(checkX, targetWorldY, checkZ);
                        if (isMaterialSolid(sideType)) sidesOk = false; // BlockCactus.canBlockStay: cuenta el material sólido, no solo el aire
                    }

                    cactusRuleOk = belowOk && sidesOk;
                }

                // la antorcha no tiene caja de colisión (getCollisionBoundingBoxFromPool == null): se puede poner donde estás parado
                if (cactusRuleOk && (isTorchBlock(typeToPlace) || (!player->wouldOverlapBlock(targetWorldX, targetWorldY, targetWorldZ) && !SheepManager::overlapsBlock(targetWorldX, targetWorldY, targetWorldZ)))) {
                    BlockType typeToPlace = inventory->getSlotType(selectedSlot);
                    BlockType placedType = typeToPlace;
                    if (typeToPlace == BlockType::SUGAR_CANE_ITEM) placedType = BlockType::SUGAR_CANE;   // el objeto pone el bloque
                    // BlockPumpkin.onBlockPlacedBy: la cara tallada mira hacia el jugador
                    Chunk::s_placeMeta = (typeToPlace == BlockType::PUMPKIN || typeToPlace == BlockType::JACK_O_LANTERN) ? furnaceFrontDirFromYaw(player->yaw) : (isLeavesBlock(typeToPlace) ? 8 : -1);   // ItemLeaves.getPlacedBlockMetadata: damage | 8 (la hoja puesta se revisa y cae si no hay tronco)
                    if (typeToPlace == BlockType::DISPENSER) placedType = makeDispenserBlock(furnaceFrontDirFromYaw(player->yaw));   // BlockDispenser.onBlockPlacedBy: el frente mira al jugador
                    if (typeToPlace == BlockType::FURNACE) {
                        // TEMPORAL: con la consola abierta (X) se coloca encendido, para probar la textura
                        placedType = makeFurnaceBlock(furnaceFrontDirFromYaw(player->yaw), false);
                    }
                    const bool placedOk = hit.chunk->placeBlockAt(hit.blockXi, hit.blockYi, hit.blockZi, hit.face, placedType, chunkManager);
                    Chunk::s_placeMeta = -1;
                    if (placedOk) {
                        Sound::blockPlace(placedType, hit.chunk->gridToWorldX(hit.blockXi), hit.chunk->gridToWorldY(hit.blockYi), hit.chunk->gridToWorldZ(hit.blockZi));
                        if (!pseudoCreativeOn()) inventory->removeOneFromSlot(selectedSlot);
			HandAnimations::onBlockPlaced(inventory->isSlotEmpty(selectedSlot));
                        if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                    }
                    }
                }
            }
	}

        float lookDirX, lookDirY, lookDirZ;
        player->getLookDirection(lookDirX, lookDirY, lookDirZ);

        // Pausa (Minecraft.isGamePaused): sin avanzar frameCounter nunca llega el tick de 20 Hz (mobs, tiempo, clima, liquidos, redstone,
        // particulas, mano...) y la hora no corre. Se sigue dibujando la misma escena; al volver todo sigue donde quedo, sin ticks atrasados.
        // 1.1: the 3D frame is drawn every 2 vblank periods (30 fps, Options -> frame rate) or every 3 (20 fps, as 1.0.x). The world logic stays
        // at 20 Hz and the drawing interpolates between ticks with partialTick. While the logic is catching up, no 3D frame (but never fewer than
        // 10 per second).
        const int renderInterval = renderIntervalNow;
        bool shouldRender = framesSinceRender >= renderInterval && !catchUp;
        if (framesSinceRender >= 6) shouldRender = true;
        if (shouldRender) framesSinceRender = 0;

        if (!paused || Mp::active()) gameTimeTicks = (gameTimeTicks + (u32)elapsedFrames) % CYCLE_TICKS;
        {   // 1.2: the guest follows the host's clock
            u32 ht;
            if (Mp::hostTime(ht)) {
                ht %= CYCLE_TICKS;
                const int d = (int)ht - (int)gameTimeTicks;
                if (d > 10 || d < -10) gameTimeTicks = ht;
            }
        }
        int skylightStep = computeSkylightSubtract(gameTimeTicks);
        if (skylightStep != lastSkylightStep) {
            lastSkylightStep = skylightStep;
            chunkManager->setSkylightSubtract(skylightStep);
        }

        int skyR, skyG, skyB;
        if (currentDimension == -1) {
            // WorldProviderHell.func_4096_a: el fondo y la niebla del Nether son siempre (0.2, 0.03, 0.03), sin ciclo de día y noche
            skyR = NETHER_SKY_R; skyG = NETHER_SKY_G; skyB = NETHER_SKY_B;
        } else {
            float nightFactor = computeNightFactor(gameTimeTicks);
            // EntityRenderer.updateFogColor: con lluvia el cielo se vuelve gris (mezcla hacia un gris oscuro) y con tormenta oscurece mas; el rayo lo ilumina
            const float rn = Weather::rain(partialTick), th = Weather::thunder(partialTick);
            float br = (1.0f - nightFactor) * (1.0f - rn * 0.45f) * (1.0f - th * 0.4f);
            float fl = Weather::flash(partialTick);
            skyR = (int)(20 * br + 11 * fl); skyG = (int)(20 * br + 11 * fl); skyB = (int)(31 * br + 0 * fl);
            if (skyR > 31) skyR = 31; if (skyG > 31) skyG = 31; if (skyB > 31) skyB = 31;
            if (rn > 0.0f) { skyB = skyB * 3 / 4 + (int)(skyG * 1 / 4); skyG = skyG * 9 / 10; }
        }
        glClearColor(skyR, skyG, skyB, (inventoryOpen && !furnaceOpen && !chestOpen && !craftingOpen && InventoryTop::shown()) ? 0 : 31);   // 1.2: the 3D engine reads it on every displayed frame: transparent behind the inventory player
        glFogColor(skyR, skyG, skyB, 31);

	// 1.1: a pumpkin in the helmet slot (SlotArmor): the block on the head in third person, the blur in first person (GuiIngame)
	const bool pumpkinOnHead = !inventory->isSlotEmpty(Inventory::ARMOR_BASE) && inventory->getSlotType(Inventory::ARMOR_BASE) == BlockType::PUMPKIN;
	bool pumpkinBlurDrawn = false;
	// 1.2: inventory open: the top screen shows only the player (MCPE ArmorScreen) over the dirt; the world is not drawn meanwhile
	if (!inventoryOpen || furnaceOpen || chestOpen || craftingOpen) InventoryTop::hide();   // the FPS & Coords layer may set the same mode later
	const bool invModelTop = shouldRender && inventoryOpen && !furnaceOpen && !chestOpen && !craftingOpen && InventoryTop::shown();
	if (invModelTop) {
            InventoryTop::setLabel(invTopLabel(*inventory, inventorySelectedSlot, selectedSlot));
            glClearColor(0, 0, 0, 0);   // alpha 0: the bitmap behind shows where the player is not
            glDisable(GL_FOG);
            signed char armorMats[4];
            for (int a = 0; a < 4; a++) {
                const int as = Inventory::ARMOR_BASE + a;
                armorMats[a] = (!inventory->isSlotEmpty(as) && isArmor(inventory->getSlotType(as))) ? (signed char)armorMaterial(inventory->getSlotType(as)) : (signed char)-1;
            }
            if (pumpkinOnHead) armorMats[0] = SteveModel::PUMPKIN_HEAD;
            SteveModel::drawGui(128.0f, InventoryTop::MODEL_FEET_Y, InventoryTop::MODEL_SCALE, (float)s_invModelFrames * (1.0f / 60.0f),
                                inventory->isSlotEmpty(selectedSlot) ? BlockType::AIR : inventory->getSlotType(selectedSlot), armorMats);
            glFlush(0);
            InventoryTop::frameQueued();
	} else if (shouldRender) {
            // La mano va PRIMERO — así nunca se pierde aunque el terreno
            // sature el presupuesto de polígonos del frame (la GPU descarta
            // en silencio lo que venga DESPUÉS del límite, no lo que ya se mandó).
            {
                HandAnimations::RenderInput hr;
                hr.partialTicks = partialTick;
                hr.pitch = player->pitch;
                hr.yaw = player->yaw;
                hr.posX = player->x; hr.posZ = player->z; hr.dimension = currentDimension;
                hr.eyeLight = HandAnimations::lightLevelAt(*chunkManager, player->x, player->y, player->z);
                // getEntityBrightness: pies + 1.8 * 0.66 = ojos - 0.432
                hr.bodyLight = HandAnimations::lightLevelAt(*chunkManager, player->x, player->y - 0.432f, player->z);
                if (!healthState.dead && !thirdPerson && !sleeping) HandAnimations::render(hr);
            }

            HealthHud::draw(healthState, healthState.armorPoints, hudHeadInWater);   // barra de armadura sobre los corazones
            ChatLog::drawBackgrounds();   // 1.2: the half-transparent strips behind the multiplayer chat lines (their text is on the 2D layer)

            // GuiIngame.renderPumpkinBlur (in front of the hand, under the HUD). 1.1.1: sent before the world, like the hand and the HUD,
            // so it is never among the polygons the GPU drops when the terrain fills its memory (it flickered). It writes depth
            // (PumpkinBlur.cpp), so the world's translucent polygons sent after it stay behind it.
            if (pumpkinOnHead && !thirdPerson) {
                PumpkinBlur::request();
                pumpkinBlurDrawn = PumpkinBlur::draw();
            }

	    if (!healthState.dead && !sleeping) {
            HealthHud::pushOverlayProjection();   // 1.1: in front of the hand and of the pumpkin blur, as the GUI
            glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(9));
            glMatrixMode(GL_MODELVIEW);
            glPushMatrix();
            glLoadIdentity();
            glTranslatef(0.0f, 0.0f, -0.15f); // muy cerca de la cámara

            glColor3b(255, 255, 255);
            glBindTexture(0, 0); // sin textura, color plano

            const float halfLen = 0.006f;
            const float halfThick = 0.0006f;

            glBegin(GL_QUADS);
                // Línea horizontal
                glVertex3v16(floattov16(-halfLen), floattov16(-halfThick), floattov16(0));
                glVertex3v16(floattov16( halfLen), floattov16(-halfThick), floattov16(0));
                glVertex3v16(floattov16( halfLen), floattov16( halfThick), floattov16(0));
                glVertex3v16(floattov16(-halfLen), floattov16( halfThick), floattov16(0));

                // Línea vertical
                glVertex3v16(floattov16(-halfThick), floattov16(-halfLen), floattov16(0));
                glVertex3v16(floattov16( halfThick), floattov16(-halfLen), floattov16(0));
                glVertex3v16(floattov16( halfThick), floattov16( halfLen), floattov16(0));
                glVertex3v16(floattov16(-halfThick), floattov16( halfLen), floattov16(0));
            glEnd();
        glPopMatrix(1);
        HealthHud::popOverlayProjection();
        glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG);
            }

            // 1.1: fog option (on / off). The fog stays at the chunk mode's distance: following the adaptive draw distance made it swing
            if (Options::get().fog) glEnable(GL_FOG); else glDisable(GL_FOG);
            // 1.1: the player in third person goes BEFORE the terrain, like the hand: the GPU drops what comes after its vertex limit, and with
            // many chunks (dsi, stretched LOD walls) Steve used to vanish. Its burning flames stay at the end (low priority).
            float steveX = 0.0f, steveFeetY = 0.0f, steveZ = 0.0f;
            if (thirdPerson) {   // el jugador (ModelBiped); muerto, la caja mide 0,2 y los ojos quedan a 0,1 del suelo
                float rx, ry, rz;
                player->getRenderPosition(partialTick, rx, ry, rz);
                const float feetY = ry - (sleeping ? 0.2f : (healthState.dead ? 0.1f : 1.62f));   // dormido la caja mide 0,2 y los ojos quedan a 0,2 de los pies
                steveX = rx; steveFeetY = feetY; steveZ = rz;
                const bool emptyHeld = inventory->isSlotEmpty(selectedSlot);
                signed char armorMats[4];
                for (int a = 0; a < 4; a++) {
                    const int as = Inventory::ARMOR_BASE + a;
                    armorMats[a] = (!inventory->isSlotEmpty(as) && isArmor(inventory->getSlotType(as))) ? (signed char)armorMaterial(inventory->getSlotType(as)) : (signed char)-1;
                }
                if (pumpkinOnHead) armorMats[0] = SteveModel::PUMPKIN_HEAD;   // 1.1: RenderPlayer.renderSpecials
                SteveModel::draw(rx, feetY, rz, player->yaw, player->pitch, partialTick, HandAnimations::getSwingProgress(partialTick),
                                 HandAnimations::lightLevelAt(*chunkManager, rx, ry - 0.432f, rz),
                                 healthState.hurtTime > 0 || healthState.deathTime > 0, healthState.deathTime, player->isSneaking(),
                                 emptyHeld ? BlockType::AIR : inventory->getSlotType(selectedSlot),
                                 MinecartManager::isRiding() || BoatManager::isRiding() || AnimalManager::isRiding(),
                                 sleeping ? bedDir : -1, armorMats);
            }
            for (int ri = 0, rn = Mp::remoteCount(); ri < rn; ri++) {   // 1.2: the other player(s) of a local multiplayer game (drawn with this console's skin, as cracked Minecraft); 1.3: up to 3
                Mp::Remote rp;
                int rkey = 1;
                if (Mp::remoteAt(ri, rp, rkey, true) && !rp.dead) {   // 1.2: smoothed (a lost or late frame does not make it jump)
                    const float rFeet = rp.y - (rp.sleepDir >= 0 ? 0.2f : 1.62f);   // in a bed its eyes are 0.2 above the "feet" (as this player's own model)
                    SteveModel::useSlot(rkey);
                    SteveModel::draw(rp.x, rFeet, rp.z, rp.yaw, rp.pitch, partialTick, rp.swing,
                                     HandAnimations::lightLevelAt(*chunkManager, rp.x, rp.y - (rp.sleepDir >= 0 ? 0.0f : 0.432f), rp.z), rp.hurt, 0, rp.sneaking,
                                     (BlockType)rp.held, rp.riding, rp.sleepDir, rp.armor);
                    SteveModel::useSlot(0);
                    // the name above the head (RenderPlayer.renderName: 0.5 above the 1.8 high box; a sneaking player's is lower and fainter; lying in a bed, above the bed)
                    NameTag::draw(rp.name, rp.x, rFeet + (rp.sleepDir >= 0 ? 0.9f : rp.sneaking ? 2.05f : 2.3f), rp.z, player->yaw, player->pitch, rp.sneaking);
                }
            }

            // 1.1: the mobs, minecarts and boats also go BEFORE the terrain: with many chunks (dsi, max, stretched LOD walls) the GPU's vertex
            // limit was reached by the terrain and they flickered or vanished. MobCull stops drawing them past a share of the limit, so the
            // terrain (nearest chunks first) always keeps most of it; what it loses is the farthest chunks, in the fog.
            MobCull::set(player->x, player->y, player->z, lookDirX, lookDirY, lookDirZ, WorldConfig::renderDistance() + 2.0f);   // mobs off screen are not drawn
            SheepManager::setCamera(player->yaw, player->pitch);
            SheepManager::draw(*chunkManager, partialTick);
            MinecartManager::draw(*chunkManager, partialTick);
            BoatManager::draw(*chunkManager, partialTick);
            // 1.1.2: the dropped items too go BEFORE the terrain (after it, a terrain that filled the GPU made them vanish), under the
            // same share of the GPU as the mobs (MobCull::VERT_CAP / POLY_CAP)
            for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                if (GFX_VERTEX_RAM_USAGE > MobCull::VERT_CAP || GFX_POLYGON_RAM_USAGE > MobCull::POLY_CAP) break;
                droppedItems[i].draw(player->x, player->y, player->z, player->yaw, partialTick);
            }
            Mp::drawItems(player->x, player->y, player->z, player->yaw, partialTick);   // 1.2: guest: the host's items
            {   // 1.2: the view cones start at the real camera: in third person it is up to 4 blocks behind the player, and the chunks under
                // and beside the player (flying, looking down) were culled as if seen from the player (holes near, far terrain drawn).
                // One block more of margin for the view bobbing and the eye height.
                const float back = tpCamDist + 1.0f;
                Chunk::setCullCamera(player->x - lookDirX * back, player->y - lookDirY * back, player->z - lookDirZ * back);
            }
            { PROF(Prof::DRAW_ALL); chunkManager->drawAll(player->x, player->y, player->z, lookDirX, lookDirY, lookDirZ); }
            const u32 entsStartTicks = Prof::now();   // lo que se dibuja despues del terreno (mobs, objetos, particulas, clima, HUD...)

            if (breakHeld && hit.hit && miningChunk != nullptr && miningDamage > 0.0f) { // sin grietas en la bedrock (su fuerza es 0)
                float progress = miningDamage < 1.0f ? miningDamage : 0.999f;
                drawBreakingOverlay(miningChunk, miningXi, miningYi, miningZi, progress);
            }

            FallingBlocks::draw(player->x, player->y, player->z, partialTick);
            Pistons::draw(player->x, player->y, player->z, partialTick);   // bloques que se estan moviendo

            if (currentDimension == 0) Spawners::draw(*chunkManager, partialTick);
            PaintingManager::draw(*chunkManager, player->x, player->y, player->z);
            SignManager::draw(*chunkManager, player->x, player->y, player->z);
            TntManager::draw(*chunkManager, player->x, player->y, player->z, partialTick);
            Particles::draw(*chunkManager, player->x, player->y, player->z, player->yaw, player->pitch);
            if (currentDimension == 0) Clouds::draw(partialTick, player->x, player->y, player->z, computeSkyBrightness(gameTimeTicks), Weather::rain(partialTick), Weather::thunder(partialTick), WorldConfig::viewRadius() >= 3);
            if (currentDimension == 0 && WorldConfig::viewRadius() >= 2) Sky::draw(player->x, player->y, player->z, computeCelestialAngle(gameTimeTicks), Weather::rain(partialTick), skyR, skyG, skyB);   // sol, luna y resplandor: solo en ds y dsi
            if (currentDimension == 0) Weather::draw(partialTick, player->x, player->y, player->z, player->yaw, computeSkyBrightness(gameTimeTicks));
            Projectiles::draw(*chunkManager, partialTick, player->yaw, player->pitch);   // flechas (modelo 3D), bolas de nieve y huevos
            if (FishingHook::active()) {   // el anzuelo y su linea
                float frx, fry, frz;
                player->getRenderPosition(partialTick, frx, fry, frz);
                FishingHook::draw(*chunkManager, partialTick, player->yaw, player->pitch, frx, fry, frz, player->yaw, player->pitch, HandAnimations::getSwingProgress(partialTick), thirdPerson);
            }

            if (hit.hit && sheepTarget < 0 && cartTarget < 0 && boatTarget < 0 && paintTarget < 0 && !sleeping) {
                hit.chunk->drawOutlineAt(hit.blockXi, hit.blockYi, hit.blockZi);
            }

            if (healthState.fire > 0 && !thirdPerson && !sleeping) drawFireOverlay(gameTimeTicks);   // ItemRenderer.renderOverlays: isBurning
            // 1.1: Render.renderEntityOnFire on the player in third person (0.6 x 1.8), drawn last so it is the first thing dropped
            if (healthState.fire > 0 && thirdPerson && !sleeping) HostileModel::drawFire(steveX, steveFeetY, steveZ, 0.6f, 1.8f);
            if (healthState.dead) drawDeathOverlay();
            if (sleepTimer > 0) drawSleepOverlay(Sleeping::overlayAmount(sleepTimer, partialTick) * (thirdPerson ? 0.4f : 1.0f));   // GuiIngame: el velo oscuro al dormir y al despertar (en tercera persona mas claro, para ver al jugador tendido)
            if (timeInPortal > 0.0f) drawPortalOverlay(timeInPortal);

            Prof::add(Prof::ENTS, Prof::now() - entsStartTicks);
            // 1.1: with the pumpkin blur the translucent polygons go in the order they were sent, so the blur covers the world's (water, clouds,
            // particles) instead of being sorted among them by Y
            glFlush(pumpkinBlurDrawn ? GL_TRANS_MANUALSORT : 0);
            if (s_reveal3D == 1) s_reveal3D = 2;   // 1.1: the first image after loading is queued: show 3D at the next vblank
        }

        // 1.1: FPS & Coords (debug menu): the F3 text in the top-left corner (y as on the debug screen: the feet block)
        InfoOverlay::frame(Options::get().fpsCoords, shouldRender, player->x, player->y - 0.12f, player->z);

	// --- Diagnóstico de límites de la GPU (visible con el toggle de consola, tecla X) ---
        static int gfxOverflowCount = 0;
        static int gfxUnderflowCount = 0;
        if (GFX_CONTROL & GL_POLY_OVERFLOW)   gfxOverflowCount++;
        if (GFX_CONTROL & GL_COLOR_UNDERFLOW) gfxUnderflowCount++;
        GFX_CONTROL |= GL_POLY_OVERFLOW | GL_COLOR_UNDERFLOW; // se limpian escribiendo 1
	static int rdLinesMin = 46;
        int rdLines = (*(vu32*)0x04000320) & 0x3F; // GFX_RDLINES_COUNT: margen mínimo del frame anterior
        if (rdLines < rdLinesMin) rdLinesMin = rdLines;
        

	if (canaryBeforeSlot != 0xDEADBEEF || canaryAfterSlot != 0xCAFEBABE ||
            canaryBeforeInventoryPtr != 0xFEEDFACE || canaryAfterInventoryPtr != 0xBAADF00D) {
            consoleDemoInit();
            iprintf("CANARY BROKEN!\n");
            iprintf("before slot: %x\n", canaryBeforeSlot);
            iprintf("after slot: %x\n", canaryAfterSlot);
            iprintf("before inv: %x\n", canaryBeforeInventoryPtr);
            iprintf("after inv: %x\n", canaryAfterInventoryPtr);
            iprintf("selectedSlot: %d\n", selectedSlot);
            swiWaitForVBlank();
            swiWaitForVBlank();
            swiWaitForVBlank();
        }

	if (diagInitialized) {
                if (selectedSlot != prevSelectedSlotDiag && !selectedSlotChangedByTouch) {
                    // Blindaje: algo cambió selectedSlot sin pasar por
                    // un toque real de la hotbar. En vez de investigar
                    // la causa exacta (no es obvia), lo revertimos acá
                    // mismo, en silencio, sin frenar el frame — nada
                    // que no sea un toque real de la hotbar puede
                    // hacer que el slot cambie de verdad.
                    selectedSlot = prevSelectedSlotDiag;
                }

                for (int i = 0; i < Inventory::TOTAL_SIZE; i++) {
                    if (!inventory->isSlotEmpty(i) && hasDurability(inventory->getSlotType(i))) {
                        int curDur = inventory->getSlotDurability(i);
                        int prevDur = prevDurabilityDiag[i];
                        if (prevDur > 3 && curDur == 1) {
                            consoleDemoInit();
                            iprintf("DIAG: durability slot %d\n", i);
                            iprintf("  dropped from %d to %d\n", prevDur, curDur);
                            iprintf("  mining active: %d\n", (miningChunk != nullptr));
                            swiWaitForVBlank();
                        }
                    }
                }
            }

            selectedSlotChangedByTouch = false;

            for (int i = 0; i < Inventory::TOTAL_SIZE; i++) {
                prevDurabilityDiag[i] = inventory->isSlotEmpty(i) ? 0 : inventory->getSlotDurability(i);
            }
            prevSelectedSlotDiag = selectedSlot; // <-- esta línea faltaba
            diagInitialized = true;

        Prof::add(Prof::FRAME, Prof::now() - frameStartTicks);
        Governor::onFrameEnd(Prof::now() - frameStartTicks);
        Prof::setContext((int)floorf(player->x), (int)floorf(player->y), (int)floorf(player->z), currentDimension);
        Prof::endFrame();
        if (Options::get().spikeLog) {   // 1.1: one status line per second for spikes.txt (instead of screenshots of the debug screen)
            const u32 nowT = Prof::now();
            if (s_statStart == 0) s_statStart = nowT;
            const u32 el = nowT - s_statStart;
            if (el >= 33513982u) {
                s_statSeconds++;
                const unsigned fps10 = (unsigned)((u64)s_statDraws * 335139820ull / el), tps10 = (unsigned)((u64)s_statTicks * 335139820ull / el);
                char gen[48], st[48], line[200];
                Prof::genText(gen, sizeof(gen));
                Chunk::structText(st, sizeof(st));
                int lodFb, dlFails, lodFbMs10;
                Chunk::drawStats(lodFb, dlFails, lodFbMs10);
                snprintf(line, sizeof(line), "s=%lu fps=%u.%u tps=%u.%u P=%d V=%d det=%d ram=%luK dl=%dK lf=%d/%d.%ums af=%d | %s | %s | %s | x=%d y=%d z=%d",
                         (unsigned long)s_statSeconds, fps10 / 10, fps10 % 10, tps10 / 10, tps10 % 10, s_statPolyPeak, s_statVertPeak,
                         (int)Chunk::detailDistance(), Prof::freeRamKB(), Chunk::getDisplayListBytes() / 1024, lodFb, lodFbMs10 / 10, lodFbMs10 % 10, dlFails, gen, st,
                         Options::get().renderQuality == 1 ? "intelligent" : "max", (int)floorf(player->x), (int)floorf(player->y), (int)floorf(player->z));
                Prof::statLine(line);
                s_statDraws = s_statTicks = 0; s_statPolyPeak = s_statVertPeak = 0; s_statStart = nowT;
            }
        }
        static int profPrintCounter = 0;
        if (consoleVisible && !paused && ++profPrintCounter >= 30) {   // never over the pause menu
            profPrintCounter = 0;
            if (Options::get().debugCoordsOnly) {
                iprintf("\x1b[2J");   // solo coordenadas: sin rendimiento ni memoria
            } else {
                Prof::print();
                iprintf("GPU unf %d ovf %d rdl %d\n", gfxUnderflowCount, gfxOverflowCount, rdLinesMin);
                {   // drawn frames and logic ticks per second since the last print (> 4 s apart: the console was closed, no average)
                    const u32 nowT = Prof::now(), el = nowT - s_dbgWindowStart;
                    s_dbgWindowStart = nowT;
                    if (el > 0 && el < 33513982u * 4) {
                        const unsigned fps10 = (unsigned)((u64)s_dbgDraws * 335139820ull / el), tps10 = (unsigned)((u64)s_dbgTicks * 335139820ull / el);
                        iprintf("FPS %u.%u TPS %u.%u P%d V%d\n", fps10 / 10, fps10 % 10, tps10 / 10, tps10 % 10, s_dbgPolyPeak, s_dbgVertPeak);
                    } else {
                        iprintf("FPS -- TPS -- P%d V%d\n", s_dbgPolyPeak, s_dbgVertPeak);
                    }
                    s_dbgDraws = s_dbgTicks = 0;
                    s_dbgPolyPeak = s_dbgVertPeak = 0;
                    int vramFree, vramBlk;
                    Texture::vramStats(vramFree, vramBlk);
                    iprintf("VRAM free %dK blk %dK\n", vramFree, vramBlk);
                }
                int dlKB0 = Chunk::getDisplayListBytes() / 1024;
                if (dlKB0 > dlMaxKB) dlMaxKB = dlKB0;
                iprintf("DL %dK max %dK liq %d det %d\n", dlKB0, dlMaxKB, Liquid::pendingCount(), (int)Chunk::detailDistance());
                Prof::printGenLine();
                Chunk::printStructLine();   // 1.1: replaces "Chunks NxK=K" (pool size, fixed per mode): generation cost per chunk   // liq: scheduled liquid/fire ticks waiting (queue of 640)
                iprintf("HP %d dmg %s\n", healthState.health, pseudoCreativeOn() ? "OFF creative" : (Options::get().noDamage ? "OFF" : "ON"));   // 1.1: one line (it wrapped)
            }
            rdLinesMin = 46;
            { // coordenadas: en el Nether 1 bloque equivale a 8 de la superficie (la ultima linea sin salto para no desplazar la consola)
                const int cx = (int)floorf(player->x), cz = (int)floorf(player->z);
                iprintf("XYZ %d %d %d\n", cx, (int)floorf(player->y - 1.62f + 1.5f), cz);
                if (currentDimension == -1) iprintf("Overworld: %d %d\n", cx * 8, cz * 8);
                else iprintf("Nether: %d %d\n", (int)floorf(player->x / 8.0f), (int)floorf(player->z / 8.0f));
                if (Mp::active()) { char mpl[48]; Mp::debugLine(mpl, sizeof(mpl)); iprintf("%s\n", mpl); }   // 1.2
                iprintf("Seed %u  terrain gen %d", chunkManager->getSeed(), WorldConfig::terrainGen());   // la ultima linea, sin salto; gen 0 = original, 1 = sin mesetas
            }
        }

        {
            // 1.1: wait for the next vblank only when the game is on time: if this iteration already overran the vblank period, or a 20 Hz tick
            // will still be late after this iteration's tick, go on at once (the pacing at the start of the loop counts the real time).
            const u32 work = Prof::now() - frameStartTicks;
            const bool skipWait = (work >= FRAME_TICKS || frameCounter >= 6) && s_reveal3D != 2 && !InventoryTop::revealPending();
            if (shouldRender) {
                // After glFlush the geometry engine holds this frame's lists until the vblank: the RAM counters are its real totals (max 2048 / 6144)
                s_dbgDraws++; s_statDraws++;
                const int polys = GFX_POLYGON_RAM_USAGE, verts = GFX_VERTEX_RAM_USAGE;
                if (polys > s_statPolyPeak) s_statPolyPeak = polys;
                if (verts > s_statVertPeak) s_statVertPeak = verts;
                {   // 1.1: render option max / intelligent. Intelligent follows the time between drawn images (the real frame rate), not the
                    // work of one iteration (at 20 fps while generating, every iteration that draws is long and the detail fell to the minimum)
                    static u32 s_lastDrawT = 0;
                    const u32 nowT = Prof::now();
                    const u32 interval = s_lastDrawT ? nowT - s_lastDrawT : 0;
                    s_lastDrawT = nowT;
                    Chunk::adaptDetail(polys, verts, interval, Options::get().renderQuality == 1);
                    // 1.2: the fog follows the far edge / draw distance (in whole half blocks, so it is not rewritten every frame)
                    const float fogWant = Chunk::fogDistance(), fogNow = Renderer::fogDistance();
                    if (fogWant > fogNow + 0.5f || fogWant < fogNow - 0.5f) Renderer::setFogDistance(fogWant);
                }
                if (polys > s_dbgPolyPeak) s_dbgPolyPeak = polys;
                if (verts > s_dbgVertPeak) s_dbgVertPeak = verts;
            }
            if (!skipWait) {
                swiWaitForVBlank();
                if (s_reveal3D == 2) { videoSetMode(MODE_0_3D); s_reveal3D = 0; }   // 1.1: in the vblank, so the first 3D frame is the new image
                InventoryTop::onVBlank();             // 1.2: same for the inventory's player
                if (!paused || Mp::active()) TextureAnim::onVBlank(); // al empezar el VBlank el 3D no dibuja: se puede escribir en la VRAM de texturas (en pausa, fuego y portal quietos)
                MapTexture::onVBlank();               // 1.1: the held map's texture (allocated / refreshed only while a map is in the hand)
                PumpkinBlur::onVBlank();              // 1.1: the pumpkin blur's texture (only while a pumpkin is worn in first person)
            } else if ((!paused || Mp::active()) && TextureAnim::overdue()) {
                // 1.2: catching up (generation, a new dimension): no vblank wait, so fire and portal stood still until the world was ready.
                // When the vblank is here or less than ~2.5 ms away (line 170+), the frame step is done in it; the 3D engine starts the
                // next image only at line ~215, so lines 192..201 are as safe as right after swiWaitForVBlank.
                while (REG_VCOUNT >= 170 && REG_VCOUNT < 192) {}
                const int vc = REG_VCOUNT;
                if (vc >= 192 && vc < 202) TextureAnim::catchUp();
            }
        }

        if (frameCounter >= 3) {
            PROF(Prof::LOGIC);
            frameCounter -= 3;   // 1.1: what is left over stays (real-time pacing: a late tick runs in the next iteration)
            s_dbgTicks++; s_statTicks++;

            u32 keysForPhysics = uiBlocking ? 0 : Controls::gameHeld(keys_held);
            if (!uiBlocking && controlMode == 1 && touchJumpHeld) keysForPhysics |= KEY_A;   // xyba: la zona tactil tambien salta (ademas del boton que se asigne)
            // EntityPlayerSP.onLivingUpdate: dentro de un portal el contador sube 0,0125 por tick (80 ticks = 4 s); al llegar a 1 se viaja.
            // Fuera del portal baja de a 0,05. La bandera la fija el tick anterior (Entity.setInPortal).
            {
                bool travelNow = false;
                const bool mpPair = Mp::isGuest() || Mp::guestPresent();   // 1.2 phase 6: two players travel together
                if (inPortalFlag) {
                    timeInPortal += 0.0125f;
                    if (timeInPortal >= 1.0f) {
                        timeInPortal = 1.0f;
                        if (mpPair) mpPortalReady = true;   // waits in the portal (invulnerable) for the other player
                        else { timeUntilPortal = 10; travelNow = true; }
                    }
                    inPortalFlag = false;
                } else {
                    mpPortalReady = false;   // walked out: cancelled
                    if (timeInPortal > 0.0f) timeInPortal -= 0.05f;
                    if (timeInPortal < 0.0f) timeInPortal = 0.0f;
                }
                if (timeUntilPortal > 0) --timeUntilPortal;
                if (mpPortalReady && !healthState.dead) {
                    Mp::Partner pt;
                    const bool hasPt = Mp::partner(pt);
                    const bool sameDim = hasPt && pt.dim == currentDimension;
                    if (Mp::isHost()) {
                        bool together = sameDim && !pt.dead && pt.portalReady;
                        bool alone = !sameDim || (currentDimension == -1 && pt.dead);   // out of the Nether while the guest is dead there
                        if (Mp::multi()) {   // 1.3: every living guest here waits in a portal; alone when none is alive here (out of the Nether: the dead stay)
                            const Mp::Others o = Mp::othersIn(currentDimension);
                            together = o.alive > 0 && o.ready == o.alive;
                            alone = o.alive == 0 && (currentDimension == -1 || o.dead == 0);
                        }
                        if (together || alone) {
                            if (together) Mp::sendTravel(currentDimension == -1 ? 0 : -1);
                            timeUntilPortal = 10; travelNow = true;
                        }
                    } else if (hasPt && (pt.dim != currentDimension ||
                                         (currentDimension == -1 && pt.dead && (!Mp::multi() || Mp::othersIn(-1).alive == 0)))) {   // 1.3: and nobody else alive there
                        // the guest goes alone: to where the host already is, or out of the Nether while the host is dead there
                        mpFollowHost = pt.dim != currentDimension && !pt.dead;
                        timeUntilPortal = 10; travelNow = true;
                    }
                }
                if (travelNow) { mpPortalReady = false; changeDimension(); continue; }
            }

            // EntityPlayer.onUpdate + World.tick: dormido el contador sube hasta 100; sin cama o de dia te levantas; con todos dormidos del todo la noche pasa.
            // Al despertar el contador sigue hasta 110 (el velo se va)
            if (sleeping) {
                if (sleepTimer < Sleeping::FULL_ASLEEP) ++sleepTimer;
                if (typeAtCell(bedGx, bedGy, bedGz) != BlockType::BED_BLOCK) {
                    wakeUp(true, false);                                           // isInBed: la cama ya no esta
                } else if (computeSkylightSubtract(gameTimeTicks) < 4) {
                    wakeUp(false, true);                                           // isDaytime: amanecio
                } else if (sleepTimer >= Sleeping::FULL_ASLEEP && !Mp::isGuest() && Mp::allAsleep()) {   // 1.2: with a guest, both asleep; the guest wakes with the host's day
                    int offX, offZ;
                    Partial::bedOffset(bedDir, offX, offZ);
                    // World.tick: performSleepSpawning only with hostile mobs on (difficultySetting >= 1): no nightmares in peaceful
                    if (Options::get().difficulty >= 1 && HostileManager::sleepSpawn(*chunkManager, player->x, player->z, bedGx - 4, bedGy - 1, bedGz - 4, offX, offZ)) {
                        wakeUp(true, false);                                       // performSleepSpawning: aparecio un monstruo, te despiertas y la noche sigue
                    } else {
                        gameTimeTicks = 0;                                         // setWorldTime(siguiente multiplo de 24000): amanece
                        wakeUp(false, true);                                       // wakeUpAllPlayers
                        Weather::clearAfterSleep();                                // wakeUpAllPlayers -> clearWeather: se acaba la lluvia
                    }
                }
            } else if (sleepTimer > 0) {
                if (++sleepTimer >= Sleeping::FADE_END) sleepTimer = 0;
            }

            { PROFSTEP("t player"); if (!MinecartManager::isRiding() && !BoatManager::isRiding() && !AnimalManager::isRiding() && !sleeping) {
                const float tox = player->x, toz = player->z;
                player->physicsTick(keysForPhysics, *chunkManager, autoJumpEnabled);
                if (!Mp::tetherAllows(tox, toz, player->x, player->z)) player->pullBackXZ(tox, toz);   // 1.2: the players stay within Mp::TETHER blocks
            } }   // en una vagoneta el jugador va sentado y en la cama tendido: no se mueve solo
            Sound::init();
            healthState.isPlayer = true; healthState.difficulty = Options::get().difficulty;   // el daño depende de la dificultad
            Sound::setListener(player->x, player->y, player->z, player->yaw);
            // Entity.moveEntity -> Block.onEntityWalking: la distancia caminada (x 0,6) pasa de 1 en 1 y el bloque bajo los pies (0,2 mas abajo) lo pisa; la tierra de cultivo vuelve a tierra 1 de cada 4
            if (!sleeping && !healthState.dead && !MinecartManager::isRiding() && !BoatManager::isRiding() && !AnimalManager::isRiding()) {
                const float tdx = player->x - tramplePrevX, tdz = player->z - tramplePrevZ;
                if (tramplePrevValid && tdx * tdx + tdz * tdz < 4.0f && !(player->isOnGround() && player->isSneaking())) {
                    trampleWalked += sqrtf(tdx * tdx + tdz * tdz) * 0.6f;
                    if (trampleWalked > (float)trampleNextStep) {
                        ++trampleNextStep;
                        const int tgx = (int)floorf(player->x + 4.0f), tgz = (int)floorf(player->z + 4.0f);
                        const int tgy = (int)floorf(player->y - 1.62f - 0.2f + 1.5f);
                        const BlockType underFoot = typeAtCell(tgx, tgy, tgz);
                        if (player->isOnGround()) Sound::footstep(underFoot);
                        if (underFoot == BlockType::FARMLAND && (rand() & 3) == 0) Partial::trample(*chunkManager, tgx, tgy, tgz);
                    }
                }
                tramplePrevX = player->x; tramplePrevZ = player->z; tramplePrevValid = true;
            } else {
                tramplePrevValid = false;
            }
            if (!Mp::isGuest()) {   // 1.2: the host runs the world; the guest gets what it changes as block events
            { PROFSTEP("t liquids"); Chunk::s_naturalEdit = true; chunkManager->tickLiquids(); Chunk::s_naturalEdit = false; } // agua y lava (y los ticks al azar): 1.2.2 cambios naturales
            { PROFSTEP("t redstone"); Redstone::tick(*chunkManager); } // redstone: ticks programados y placas de presion
            { PROFSTEP("t pistons"); Pistons::tick(*chunkManager); }  // bloques empujados por pistones
            }
            if (player->isOnGround() && !player->isSneaking() && (player->getTickMoveX() != 0.0f || player->getTickMoveZ() != 0.0f)) {
                // Entity.moveEntity -> BlockRedstoneOre.onEntityWalking: la mena que se pisa se enciende
                const int ogx = (int)floorf(player->x + 4.0f), ogz = (int)floorf(player->z + 4.0f);
                const int ogy = (int)floorf(player->y - 1.62f + 1.5f - 0.2f);
                Redstone::lightOre(*chunkManager, ogx, ogy, ogz);
            }
            { PROFSTEP("t falling"); Chunk::s_naturalEdit = true; FallingBlocks::update(*chunkManager); Chunk::s_naturalEdit = false; } // arena y grava cayendo (1.2.2: natural)
            { PROFSTEP("t tnt"); TntManager::tick(*chunkManager); }       // TNT encendido: cae, parpadea y explota
            {   // flechas, bolas de nieve y huevos en vuelo; la flecha clavada del jugador se recoge al pisarla
                // el jugador tambien es blanco de sus flechas (a los 5 ticks de vuelo) y de las del dispensador; dormido la caja mide 0,2
                ArrowHurtCtx arrowCtx = { &healthState, &player };
                Projectiles::PlayerTarget arrowTarget;
                arrowTarget.valid = !healthState.dead;
                arrowTarget.hurt = &arrowHurtsPlayer;
                arrowTarget.ctx = &arrowCtx;
                {
                    const float hw = sleeping ? 0.1f : 0.3f, feet = sleeping ? player->y - 0.2f : player->y - 1.62f, top = sleeping ? player->y : player->y + 0.18f;
                    arrowTarget.box[0] = player->x - hw; arrowTarget.box[1] = feet; arrowTarget.box[2] = player->z - hw;
                    arrowTarget.box[3] = player->x + hw; arrowTarget.box[4] = top;  arrowTarget.box[5] = player->z + hw;
                }
                if (!worldSpawnSet) { worldSpawnX = player->x; worldSpawnZ = player->z; worldSpawnSet = true; }
                AnimItems::tick(player->x, player->z, player->yaw, worldSpawnX, worldSpawnZ, computeCelestialAngle(gameTimeTicks));
                // clima: lluvia/nieve/tormenta (solo en la superficie); el rayo daña al jugador a menos de 3 bloques (EntityLightningBolt -> onStruckByLightning: 5 de daño y fuego)
                Clouds::tick();
                { PROFSTEP("t weather"); Chunk::s_naturalEdit = true; Weather::tick(*chunkManager, player->x, player->y, player->z, currentDimension == 0); Chunk::s_naturalEdit = false; }   // 1.2.2: snow and ice are natural changes   // 1.2: on the guest it shows the host's weather (Weather::setRemote)
                { PROFSTEP("t particles"); Particles::tick(*chunkManager, player->x, player->y, player->z); }
                healthState.isPlayer = true; healthState.difficulty = Options::get().difficulty;
                HostileManager::setPeaceful(Options::get().difficulty == 0 || Mp::isGuest());   // pacifico: sin monstruos (1.2: the guest has none of its own; the host's come with phase 5)
                if (Options::get().difficulty == 0 && !healthState.dead && healthState.health < Health::MAX_HEALTH) {   // EntityPlayer: en pacifico regenera 1 de vida por segundo
                    static int peacefulTimer = 0;
                    if (++peacefulTimer >= 20) { peacefulTimer = 0; Health::heal(healthState, 1); }
                }
                if (currentDimension == 0 && !healthState.dead && !Mp::isGuest()) { PROFSTEP("t spawners"); Spawners::tick(*chunkManager, player->x, player->y, player->z); }   // generadores de monstruos de las mazmorras
                {
                    float sx, sy, sz;
                    while (Weather::popStrike(sx, sy, sz)) {
                        const float ddx = player->x - sx, ddz = player->z - sz;
                        Sound::thunder(sx, sy, sz);
                        if (!Mp::isGuest()) SheepManager::lightning(sx, sy, sz);   // ovejas, animales (el cerdo se vuelve zombi cerdo) y hostiles cercanos
                        if (!healthState.dead && ddx * ddx + ddz * ddz < 9.0f && player->y > sy - 3.0f) {
                            if (Health::attack(healthState, 5)) Sound::playerHurt();
                            if (healthState.fire <= 0) healthState.fire = 300;
                        }
                    }
                }
                // ItemMap.onUpdate: el mapa de la mano se asigna (primera vez) y explora el terreno de alrededor
                // 1.1: the minimap of the touch zone (when it is on, the map item stays blank: it is neither created nor explored)
                {   // 1.2: the other players' arrows on the maps (coloured by player slot; nobody in single player)
                    Maps::OtherPlayer mo[Maps::MAX_OTHERS];
                    int mn = 0;
                    if (Mp::active()) {
                        const int rc = Mp::remoteCount();
                        for (int ri = 0; ri < rc && mn < Maps::MAX_OTHERS; ri++) {
                            Mp::Remote rp;
                            int rkey;
                            if (!Mp::remoteAt(ri, rp, rkey, false) || rp.dead) continue;
                            mo[mn].x = rp.x; mo[mn].z = rp.z; mo[mn].yawDS = rp.yaw; mo[mn].slot = (u8)rp.slot; mn++;
                        }
                    }
                    Maps::setPlayers(Mp::active() ? Mp::localSlot() : 0, mo, mn);
                }
                Minimap::tick(*chunkManager, player->x, player->z, player->yaw, currentDimension, HotbarIcons::screenIfShown());
                if (!Options::get().minimap && !inventory->isSlotEmpty(selectedSlot) && inventory->getSlotType(selectedSlot) == BlockType::MAP && !healthState.dead) {
                    int mapId = inventory->getSlotDurability(selectedSlot);
                    if (mapId <= 0) {
                        mapId = Maps::create((int)floorf(player->x), (int)floorf(player->z), currentDimension);
                        if (mapId > 0) inventory->setSlotDurability(selectedSlot, mapId);
                    }
                    if (mapId > 0) Maps::tick(*chunkManager, mapId, player->x, player->z, currentDimension);
                }
                AnimItems::setInventoryAnimated(Options::get().clockCompassInvUpdate);
                if (AnimItems::takeChanged() && Options::get().clockCompassInvUpdate && !uiBlocking && !consoleVisible) {   // la brujula o el reloj de la barra cambiaron de cuadro: se vuelve a dibujar
                    bool animInBar = false;
                    for (int q = 0; q < Inventory::HOTBAR_SIZE; q++)
                        if (!inventory->isSlotEmpty(q) && (inventory->getSlotType(q) == BlockType::COMPASS || inventory->getSlotType(q) == BlockType::CLOCK)) animInBar = true;
                    if (animInBar) HotbarIcons::render(*inventory, selectedSlot, true);   // only the compass/clock slots are redrawn
                }
                FishingHook::tick(*chunkManager, player->x, player->y - player->getEyeDrop(1.0f), player->z,
                                  !inventory->isSlotEmpty(selectedSlot) && inventory->getSlotType(selectedSlot) == BlockType::FISHING_ROD, !healthState.dead);
                const int pickedArrows = Projectiles::tick(*chunkManager, player->x, player->y, player->z, !healthState.dead && inventory->canAccept(BlockType::ARROW), &arrowTarget);
                if (pickedArrows > 0) {
                    bool usedNewSlot = false;
                    inventory->addItem(BlockType::ARROW, pickedArrows, usedNewSlot);
                    if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
            }
            NoteBlocks::setListener(player->x, player->y, player->z);
            NoteBlocks::tickSound();               // corta las notas que ya duraron lo suyo
            {   // lo que expulsa un dispensador sale como objeto suelto
                Dispenser::Drop dd;
                while (Dispenser::popDrop(dd)) {
                    for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                        if (!droppedItems[i].isActive()) {
                            droppedItems[i].spawn(dd.x, dd.y, dd.z, dd.type, true, dd.vx, dd.vy, dd.vz, dd.durability);
                            droppedItems[i].setPickupDelay(0);   // 1.1: BlockDispenser.dispenseItem keeps EntityItem's default delay (0)
                            break;
                        }
                    }
                }
            }

            // Vida (Health.h): un tick del jugador con lo que tiene alrededor
            {
                const float px = player->x, py = player->y, pz = player->z;
                const float eyeY = py + 0.12f;   // EntityPlayer.getEyeHeight
                Health::Env env;
                env.inWater = player->wasInWater();
                env.inLava = player->wasInLava();
                env.headInWater = chunkManager->isInsideOfMaterial(px, eyeY, pz, false);
                env.insideBlock = chunkManager->insideOpaqueBlock(px, eyeY, pz, sleeping ? 0.2f : 0.6f);   // sleepInBedAt: setSize(0.2, 0.2). Con la almohada contra una pared, el cuerpo de 0,6 asomaba 0,2 dentro del bloque y asfixiaba
                env.burningBox = chunkManager->fireInBox(px - 0.299f, py - 1.619f, pz - 0.299f, px + 0.299f, py + 0.179f, pz + 0.299f)
                              || chunkManager->lavaInBox(px - 0.299f, py - 1.619f, pz - 0.299f, px + 0.299f, py + 0.179f, pz + 0.299f);
                // el cactus de la Beta tiene la caja 1/16 más chica: se lo toca aunque se quede a unos centímetros
                env.cactus = chunkManager->typeInBox(BlockType::CACTUS, px - 0.45f, py - 1.77f, pz - 0.45f, px + 0.45f, py + 0.17f, pz + 0.45f);
                env.fallLanded = player->takeFallDistance();
                // 1.1.2: Entity.isWet: in water, or rained on at floor(posX, posY, posZ) (the player's posY is the eyes)
                env.wet = env.inWater || (currentDimension == 0 && Weather::canRainAtWorld(player->x, player->y, player->z));
                healthState.enabled = !pseudoCreativeOn() && !Options::get().noDamage && !mpPortalReady;   // 1.2: invulnerable while waiting in a portal   // el toggle de daño solo vale en pacifico; pseudo-creative: sin daño
                healthState.armorPoints = inventory->getTotalArmorValue();   // la armadura puesta reduce el daño (EntityPlayer.damageEntity)
                static bool wasInWater = false;
                if (env.inWater && !wasInWater) Sound::splash(player->x, player->y - 1.0f, player->z, 0.8f);
                wasInWater = env.inWater;
                if (env.headInWater && (gameTimeTicks % 12) == 0)   // burbujas de aire frente a la cara
                    Particles::spawn(Particles::BUBBLE, player->x + ((rand() & 255) / 255.0f - 0.5f) * 0.4f - sinf(player->yaw * 0.0174532925f) * 0.4f, player->y - 0.2f, player->z + ((rand() & 255) / 255.0f - 0.5f) * 0.4f - cosf(player->yaw * 0.0174532925f) * 0.4f, 0.0f, 0.0f, 0.0f);
                const int hpBeforeTick = healthState.health;
                Health::tick(healthState, env);
                if (healthState.health < hpBeforeTick) Sound::playerHurt();   // caida, fuego, lava, ahogo, cactus...
                hudHeadInWater = env.headInWater;
            }

            // EntityPlayer.onDeath: suelta todo el inventario (cada pila al azar, como dropPlayerItemWithRandomChoice), queda caído en el suelo
            // y la pantalla de abajo pasa a Game Over
            if (healthState.dead && !deathHandled) {
                deathHandled = true;
                paused = false; pauseView = 0;
                if (furnaceOpen || chestOpen) closeFurnaceMenu();
                inventoryOpen = false;
                craftingOpen = false;
                consoleVisible = false;
                if (debugMenuOpen) { debugMenuOpen = false; HotbarIcons::setSuppressed(false); }
                videoSetMode(MODE_0_3D);

                // 1.1.1: Keep Inventory (debug option): nothing is dropped, the inventory and the armor stay for the respawn
                for (int s = 0; s < Inventory::SLOT_COUNT && !Options::get().keepInventory; s++) {   // tambien la armadura puesta
                    if (inventory->isSlotEmpty(s)) continue;
                    const BlockType t = inventory->getSlotType(s);
                    const bool tool = hasDurability(t);
                    const int durability = tool ? inventory->getSlotDurability(s) : -1;
                    const int amount = tool ? 1 : inventory->getSlotCount(s);
                    const float angle = (float)(rand() % 6283) / 1000.0f;
                    const float force = (float)(rand() % 500) / 1000.0f;
                    for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                        if (!droppedItems[i].isActive()) {
                            droppedItems[i].spawn(player->x, player->y - 0.18f, player->z, t, true,
                                                  -sinf(angle) * force, 0.2f, cosf(angle) * force, durability, amount);
                            inventory->removeFromSlot(s, amount);
                            break;
                        }
                    }
                }
                deathCamX = player->x; deathCamY = player->y; deathCamZ = player->z;
                player->setDead();
                GameOverScreen::show();
            }

            // Ovejas: movimiento, aparición y desaparición (SheepManager); lo que sueltan al morir pasa a ser ítems en el suelo
            SheepManager::setHeld(inventory->isSlotEmpty(selectedSlot) ? BlockType::AIR : inventory->getSlotType(selectedSlot));
            if (Mp::isGuest()) { PROFSTEP("t mobs"); MobSync::puppetTick(); AnimalManager::checkRider(); }   // 1.2: the host's mobs (puppets set from its snapshots)
            else {
                if (Mp::isHost()) {   // 1.2: the guest is a second target for the hostiles; the mobs it hit take the damage here
                    for (int k = 0; k < 3; k++) {   // 1.3: every guest of a multi game (the 2-player mode: k = 0)
                        Mp::Remote gr;
                        const bool gv = Mp::guestAt(k, gr) && !gr.dead;
                        HostileManager::setGuestAt(k, gv, gr.x, gr.y, gr.z);
                    }
                    int mi, md; float mfx, mfz;
                    while (Mp::popMobHit(mi, md, mfx, mfz)) SheepManager::attack(mi, md, mfx, mfz);
                    int ui, uh, us;
                    while (Mp::popMobUse(ui, uh, us)) {   // the guest's saddle, shears, dye, bucket or wolf item on one of the mobs
                        const BlockType uh2 = (BlockType)uh;
                        int bits = 0;
                        if (uh2 == BlockType::SADDLE && SheepManager::saddle(ui)) bits |= 1;
                        if (uh2 == BlockType::SHEARS && SheepManager::shear(ui)) bits |= 2;
                        { const int dd = dyeDamage(uh2); if (dd >= 0 && SheepManager::dye(ui, 15 - dd)) bits |= 4; }
                        if (uh2 == BlockType::BUCKET && SheepManager::milk(ui)) bits |= 8;
                        if (SheepManager::interact(ui, uh2) == 1) bits |= 16;
                        if (bits) Mp::mobUseResult(us, uh, bits);
                    }
                }
                for (int k = 0; k < 3; k++) {   // 1.2: the pig the guest of a local game rides (-1 otherwise); 1.3: each guest
                    const int gr = Mp::guestRideAt(k);
                    AnimalManager::setGuestRidingAt(k, gr >= SheepManager::ANIMAL_BASE && gr < SheepManager::HOSTILE_BASE ? gr - SheepManager::ANIMAL_BASE : -1);
                }
                {   // 1.2: with the host dead, the mobs spawn and despawn around its living guest
                    float mcx = player->x, mcy = player->y, mcz = player->z;
                    if (Mp::isHost() && healthState.dead) { Mp::Remote mr; if (Mp::remote(mr) && !mr.dead) { mcx = mr.x; mcy = mr.y; mcz = mr.z; } }
                    PROFSTEP(SheepManager::profLabel()); SheepManager::tick(*chunkManager, mcx, mcy, mcz, !healthState.dead);
                }
                if (Mp::isHost()) {
                    HostileManager::PlayerHit gh;
                    while (HostileManager::popGuestHit(gh)) Mp::sendMobHitToGuestAt(gh.guest, gh.amount, gh.srcX, gh.srcZ, gh.explosion, gh.kx, gh.ky, gh.kz);
                }
            }
            if (!healthState.dead && !AnimalManager::isRiding()) {   // empuje mutuo con todos los mobs (Entity.applyEntityCollision): no se amontonan en el mismo punto
                float pvx, pvz;
                SheepManager::pushWithPlayer(player->x, player->y, player->z, pvx, pvz);
                if (pvx != 0.0f || pvz != 0.0f) player->addVelocity(pvx, 0.0f, pvz);
            }
            // Golpes de los hostiles (puño del zombie, flecha, explosion): vida, invulnerabilidad y empuje del jugador (EntityLiving.attackEntityFrom + knockBack)
            {   // 1.2: hits from the other player (PvP): not scaled by the difficulty, which only scales mobs' damage in Beta
                Mp::Hit mh;
                while (Mp::popHit(mh)) {   // 1.2: from the other player (PvP) or, on the guest, from the host's mobs
                    if (pseudoCreativeOn() || Options::get().noDamage) continue;
                    const bool newHit = !((float)healthState.heartsLife > (float)Health::HEARTS_HALVES_LIFE / 2.0f);
                    const int diff = healthState.difficulty;
                    if (!mh.mob) healthState.difficulty = 2;   // PvP: not scaled
                    if (Health::attack(healthState, mh.damage)) {
                        if (!mh.explosion) Sound::playerHurt();
                        if (newHit && !mh.explosion) player->knockBack(mh.fromX, mh.fromZ);
                        if (mh.explosion) player->addVelocity(mh.kx, mh.ky, mh.kz);
                    }
                    healthState.difficulty = diff;
                }
            }
            {
                HostileManager::PlayerHit ph;
                while (HostileManager::popPlayerHit(ph)) {
                    const bool newHit = !((float)healthState.heartsLife > (float)Health::HEARTS_HALVES_LIFE / 2.0f);
                    if (Health::attack(healthState, ph.amount)) {
                        if (!ph.explosion) Sound::playerHurt();
                        if (newHit) player->knockBack(ph.srcX, ph.srcZ);
                        if (ph.explosion) player->addVelocity(ph.kx, ph.ky, ph.kz);
                    }
                }
            }
            // InventoryPlayer.damageArmor: cada golpe recibido desgasta las piezas puestas
            for (int w = 0; w < healthState.armorWearCount; w++) inventory->damageArmor(healthState.armorWear[w]);
            healthState.armorWearCount = 0;
            // EntityPlayer.attackEntityFrom: cualquier dano despierta a quien duerme (isSleeping -> wakeUpPlayer(true, true, false))
            if (sleeping && healthState.health < sleepLastHealth) wakeUp(true, false);
            sleepLastHealth = healthState.health;
            // Vagonetas: fisica sobre los rieles; el jugador que va dentro se coloca donde le toca (agacharse = bajarse); lo que sueltan pasa a ser items
            { PROFSTEP("t carts"); MinecartManager::tick(*chunkManager, player->x, player->y, player->z); }
            {
                float rx, ry, rz;
                if (MinecartManager::takeForcedDismount(rx, ry, rz)) {
                    player->teleportTo(rx, ry, rz);
                } else if (MinecartManager::isRiding()) {
                    if (player->isSneaking()) {
                        if (MinecartManager::dismount(rx, ry, rz)) { player->setSneak(false); player->teleportTo(rx, ry, rz); }
                    } else if (MinecartManager::riderEye(rx, ry, rz)) {
                        player->rideTo(rx, ry, rz);
                    }
                }
                MinecartManager::Drop cartDrop;
                while (MinecartManager::popDrop(cartDrop)) spillStack(cartDrop.type, cartDrop.count, cartDrop.durability, cartDrop.x, cartDrop.y, cartDrop.z);
            }
            // Cerdos con silla: el cerdo va a lo suyo (en la Beta no se dirige); agacharse = bajarse; si muere o el jugador muere, te baja
            {
                float rx, ry, rz;
                if (AnimalManager::takeForcedDismount(rx, ry, rz)) {
                    player->teleportTo(rx, ry, rz);
                } else if (AnimalManager::isRiding()) {
                    if (player->isSneaking() || healthState.dead) {
                        if (AnimalManager::dismount(rx, ry, rz)) { player->setSneak(false); player->teleportTo(rx, ry, rz); }
                    } else if (AnimalManager::riderEye(rx, ry, rz)) {
                        player->rideTo(rx, ry, rz);
                    }
                }
            }
            // Botes: flotan; el jinete los empuja con las teclas (EntityBoat: motion += motionDelJinete * 0,2); agacharse = bajarse
            {
                float rx, ry, rz;
                float inX = 0.0f, inZ = 0.0f;
                if (BoatManager::isRiding() && !uiBlocking) {
                    const float yr = player->yaw * (3.14159265f / 180.0f);
                    float fi = 0.0f, si = 0.0f;
                    { const u32 gh = Controls::gameHeld(keys_held);
                    if (gh & KEY_UP)    fi += 1.0f;
                    if (gh & KEY_DOWN)  fi -= 1.0f;
                    if (gh & KEY_LEFT)  si -= 1.0f;
                    if (gh & KEY_RIGHT) si += 1.0f; }
                    const float mg = sqrtf(fi * fi + si * si);
                    if (mg > 1.0f) { fi /= mg; si /= mg; }
                    inX = -sinf(yr) * fi + cosf(yr) * si;
                    inZ = -cosf(yr) * fi - sinf(yr) * si;
                }
                BoatManager::tick(*chunkManager, inX, inZ);
                PaintingManager::tick(*chunkManager);
                { PaintingManager::Drop pd; while (PaintingManager::popDrop(pd)) spillStack(pd.type, pd.count, pd.durability, pd.x, pd.y, pd.z); }
                if (BoatManager::takeForcedDismount(rx, ry, rz)) {
                    player->teleportTo(rx, ry, rz);
                } else if (BoatManager::isRiding()) {
                    if (player->isSneaking()) {
                        if (BoatManager::dismount(rx, ry, rz)) { player->setSneak(false); player->teleportTo(rx, ry, rz); }
                    } else if (BoatManager::riderEye(rx, ry, rz)) {
                        player->rideTo(rx, ry, rz);
                    }
                }
                BoatManager::Drop boatDrop;
                while (BoatManager::popDrop(boatDrop)) spillStack(boatDrop.type, boatDrop.count, boatDrop.durability, boatDrop.x, boatDrop.y, boatDrop.z);
            }
            {
                SheepManager::Drop sheepDrop;
                while (SheepManager::popDrop(sheepDrop)) {
                    for (int n = 0; n < sheepDrop.count; n++) {
                        for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                            if (droppedItems[i].isActive()) continue;
                            float vx = (float)(rand() % 200 - 100) / 1000.0f, vy = 0.2f, vz = (float)(rand() % 200 - 100) / 1000.0f, yOff = 0.3f;
                            if (sheepDrop.shear) {   // al esquilar: sale a 1 de altura y con un poco más de empuje
                                yOff = 1.0f;
                                vy += (float)(rand() % 50) / 1000.0f;
                                vx += (float)((rand() % 1000) - (rand() % 1000)) / 10000.0f;
                                vz += (float)((rand() % 1000) - (rand() % 1000)) / 10000.0f;
                            }
                            droppedItems[i].spawn(sheepDrop.x, sheepDrop.y + yOff, sheepDrop.z, sheepDrop.type, true, vx, vy, vz, -1);
                            droppedItems[i].setPickupDelay(10);   // 1.1: Entity.entityDropItem uses 10 ticks (the 40 of a player throw made mob drops slow to pick up)
                            break;
                        }
                    }
                }
            }

            // Entity.doBlockCollisions -> BlockPortal.onEntityCollidedWithBlock -> Entity.setInPortal
            if (chunkManager->portalInBox(player->x - 0.299f, player->y - 1.619f, player->z - 0.299f,
                                          player->x + 0.299f, player->y + 0.179f, player->z + 0.299f)) {
                if (timeUntilPortal > 0) timeUntilPortal = 10; else inPortalFlag = true;
            }

	    {
                HandAnimations::TickInput hin;
                bool emptySlot = inventory->isSlotEmpty(selectedSlot);
                hin.heldType = emptySlot ? BlockType::AIR : inventory->getSlotType(selectedSlot);
                hin.heldDurability = emptySlot ? 0 : inventory->getSlotDurability(selectedSlot);
                hin.heldSlot = selectedSlot;
                hin.attackHeld = !uiBlocking && ((keys_held & breakKey) != 0);
                hin.targetingBlock = hit.hit;
                hin.velX = player->getVelX();
                hin.velY = player->getVelY();
                hin.velZ = player->getVelZ();
                hin.movedX = player->getTickMoveX();
                hin.movedZ = player->getTickMoveZ();
                hin.onGround = player->isOnGround();
                hin.sneaking = player->isSneaking();
                HandAnimations::tick(hin);
                {   // Montado (bote, vagoneta o cerdo) no camina: la Beta mueve al jinete con updateRiderPosition despues de onUpdate, asi que su
                    // limbSwing no ve desplazamiento y brazos y piernas quedan quietos en la pose de sentado (ModelBiped.isRiding)
                    const bool ridingNow = BoatManager::isRiding() || MinecartManager::isRiding() || AnimalManager::isRiding();
                    SteveModel::tick(player->yaw, ridingNow ? 0.0f : player->getTickMoveX(), ridingNow ? 0.0f : player->getTickMoveZ(),
                                     HandAnimations::getSwingProgress(1.0f), player->isSneaking());
                }
                {   // 1.2: the other player's walking animation (its own SteveModel slot); 1.3: each of them
                    static bool remoteSeen[4] = {};
                    bool seenNow[4] = {};
                    for (int ri = 0, rn = Mp::remoteCount(); ri < rn; ri++) {
                        Mp::Remote rp;
                        int rkey = 1;
                        if (!Mp::remoteAt(ri, rp, rkey, false)) continue;
                        float mdx, mdz;
                        Mp::remoteMovedAt(ri, mdx, mdz);
                        const int k = rkey & 3;
                        SteveModel::useSlot(k);
                        if (!remoteSeen[k]) SteveModel::reset(rp.yaw);
                        if (rp.sleepDir >= 0 || rp.riding) mdx = mdz = 0.0f;   // still limbs in a bed or sitting (as this player's own model)
                        SteveModel::tick(rp.yaw, mdx, mdz, 0.0f, rp.sneaking);
                        SteveModel::useSlot(0);
                        seenNow[k] = true;
                    }
                    for (int k = 0; k < 4; k++) remoteSeen[k] = seenNow[k];
                }
            }

            if (!Mp::isGuest()) { PROFSTEP("t furnaces"); Furnace::tickAll(*chunkManager); }   // 1.2: the guest's come from the host
            if (furnaceOpen && openFurnace && openFurnace->dirty) {
                furnaceLitOpen = openFurnace->burnTime > 0;
                CraftingScreen::showFurnaceTop(furnaceLitOpen, openFurnace, furnaceSelectedSlot);
                if (Mp::isGuest()) openFurnace->dirty = false;   // nothing ticks it here
            } else if (furnaceOpen && openFurnace && CraftingScreen::furnaceAnimStale(openFurnace)) {
                CraftingScreen::updateFurnaceAnim(openFurnace);   // solo llama y flecha, sin redibujar la pantalla
            }

            if (Mp::active()) {   // 1.2: items picked up from the host, mirrors' animation, containers broken by the guest
                Mp::tickItems();
                int gt, gc, gd;
                bool gotSome = false;
                while (Mp::popGive(gt, gc, gd)) {
                    const BlockType t = (BlockType)gt;
                    if (hasDurability(t)) {
                        if (!inventory->addToolWithDurability(t, gd)) { for (int i = 0; i < MAX_DROPPED_ITEMS; i++) if (!droppedItems[i].isActive()) { droppedItems[i].spawn(player->x, player->y - 1.0f, player->z, t, true, 0, 0, 0, gd); break; } }
                    } else {
                        bool usedNewSlot;
                        const int left = inventory->addItem(t, gc, usedNewSlot);
                        if (left > 0) for (int i = 0; i < MAX_DROPPED_ITEMS; i++)   // did not fit: back to the ground (forwarded to the host)
                            if (!droppedItems[i].isActive()) { droppedItems[i].spawn(player->x, player->y - 1.0f, player->z, t, true, 0, 0, 0, -1, left); break; }
                    }
                    gotSome = true;
                }
                if (gotSome) {
                    if (inventoryOpen) InventoryScreen::show(*inventory, selectedSlot, inventorySelectedSlot);
                    else if (craftingOpen) CraftingScreen::show(*inventory, craftingSelectedRecipe, craftingUsingTable);
                    else if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                }
                int bgx, bgy, bgz;
                while (Mp::popContainerBreak(bgx, bgy, bgz)) spillContainerAt(bgx, bgy, bgz);
            }
            { PROFSTEP("t items");
            for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                droppedItems[i].update(*chunkManager);

                // con el inventario lleno el ítem se queda en el suelo, en vez de perderse
                if (!healthState.dead && droppedItems[i].canBePickedUp(player->x, player->y - 1.62f, player->z) &&
                    inventory->canAccept(droppedItems[i].getType())) {
                    droppedItems[i].startPickupAnimation(player->x, player->y - 1.0f, player->z);
                }

                if (droppedItems[i].consumePickupComplete()) {
                    BlockType pickedType = droppedItems[i].getType();
                    int pickedCount = droppedItems[i].getCount();

                    bool added;
                    if (hasDurability(pickedType)) {
                        added = inventory->addToolWithDurability(pickedType, droppedItems[i].getDurability());
                    } else {
                        bool usedNewSlot;
                        int remaining = inventory->addItem(pickedType, pickedCount, usedNewSlot);
                        added = (remaining < pickedCount);
                        if (remaining > 0) { // no entró toda la pila: el resto vuelve al suelo, junto al jugador
                            droppedItems[i].spawn(player->x, player->y - 1.0f, player->z, pickedType, true,
                                                  0.0f, 0.0f, 0.0f, -1, remaining);
                        }
                    }

                    if (added) {
                        if (inventoryOpen) InventoryScreen::show(*inventory, selectedSlot, inventorySelectedSlot);
                        else if (craftingOpen) CraftingScreen::show(*inventory, craftingSelectedRecipe, craftingUsingTable);
                        else if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                    }
                }
            }
            }

	    // 1.1: Beta 1.7.3's EntityItem never merges with other items on the ground (each drop stays its own entity, drawn as 1-4 copies
	    // only when it is a stack, as RenderItem does). The merging of 1.0.x was removed; the entity cap was raised instead.

	    PendingDrop pd;
            while (PendingDrops::pop(pd)) {
                for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                    if (!droppedItems[i].isActive()) {
                        droppedItems[i].spawn(pd.x, pd.y, pd.z, pd.type);
                        break;
                    }
                }
            }

            if (breakHeld && hit.hit) {
                bool sameTarget = (miningChunk == hit.chunk &&
                                      miningChunkX == hit.chunk->getChunkX() &&
                                      miningChunkZ == hit.chunk->getChunkZ() &&
                                      miningXi == hit.blockXi &&
                                      miningYi == hit.blockYi &&
                                      miningZi == hit.blockZi);

                // PlayerControllerSP.sendBlockRemoving: tras romper un bloque hay una pausa de 5 ticks; al cambiar de bloque solo se fija el nuevo
                // objetivo (sin sumar daño ese tick); con el mismo bloque se suma la fuerza de este tick. clickBlock: si un golpe alcanza (fuerza >= 1:
                // plantas, antorchas...) el bloque se rompe en el acto, sin pausa.
                bool breakNow = false;
                bool clickInstant = false;
                if (miningHitWait > 0) {
                    --miningHitWait;
                } else if (!sameTarget) {
                    miningChunk = hit.chunk;
                    miningChunkX = hit.chunk->getChunkX();
                    miningChunkZ = hit.chunk->getChunkZ();
                    miningXi = hit.blockXi;
                    miningYi = hit.blockYi;
                    miningZi = hit.blockZi;
                    miningDamage = 0.0f;

                    BlockType targetType = hit.chunk->getBlockType(hit.blockXi, hit.blockYi, hit.blockZi);
                    BlockType equippedType = inventory->isSlotEmpty(selectedSlot) ? BlockType::AIR : inventory->getSlotType(selectedSlot);
                    if (targetType == BlockType::NOTE_BLOCK) {   // BlockNote.onBlockClicked: un golpe la hace sonar
                        NoteBlocks::trigger(*chunkManager, hit.chunk->getChunkX() * WorldConfig::SIZE_X + hit.blockXi, hit.blockYi, hit.chunk->getChunkZ() * WorldConfig::SIZE_Z + hit.blockZi);
                    }
                    if (getBlockStrength(targetType, equippedType, player->isOnGround(), hudHeadInWater) >= 1.0f) {
                        breakNow = true;
                        clickInstant = true;
                    }
                    // 1.1 pseudo-creative: any other block breaks on the next tick (one tick slower than tall grass, so a tap does not
                    // break it by accident); the 5-tick pause after a break stays (PlayerControllerCreative.blockHitDelay)
                } else {
                    BlockType targetType = miningChunk->getBlockType(miningXi, miningYi, miningZi);
                    BlockType equippedType = inventory->isSlotEmpty(selectedSlot) ? BlockType::AIR : inventory->getSlotType(selectedSlot);
                    if (targetType != BlockType::AIR) {
                        miningDamage += pseudoCreativeOn() ? 1.0f : getBlockStrength(targetType, equippedType, player->isOnGround(), hudHeadInWater);
                        {   // addBlockHitEffects: una particula sobre la cara apuntada cada 4 pasos
                            static int s_hitFx = 0;
                            if (++s_hitFx >= 4) {
                                s_hitFx = 0;
                                int hdx, hdy, hdz;
                                getFaceOffset(hit.face, hdx, hdy, hdz);
                                Particles::blockHit(targetType, miningChunk->gridToWorldX(miningXi), miningChunk->gridToWorldY(miningYi), miningChunk->gridToWorldZ(miningZi), hdx, hdy, hdz);
                            }
                        }
                        if (miningDamage >= 1.0f) breakNow = true;
                    }
                }

                if (breakNow) {
                    BlockType brokenType = miningChunk->getBlockType(miningXi, miningYi, miningZi);
                    bool tntIgnite = false;
                    const int brokenGx = miningChunk->getChunkX() * WorldConfig::SIZE_X + miningXi;
                    const int brokenGz = miningChunk->getChunkZ() * WorldConfig::SIZE_Z + miningZi;
                    Sound::blockBreak(brokenType, miningChunk->gridToWorldX(miningXi), miningChunk->gridToWorldY(miningYi), miningChunk->gridToWorldZ(miningZi));
                    Particles::blockBreak(brokenType, miningChunk->gridToWorldX(miningXi), miningChunk->gridToWorldY(miningYi), miningChunk->gridToWorldZ(miningZi));
                    if (brokenType == BlockType::NOTE_BLOCK) NoteBlocks::remove(brokenGx, miningYi, brokenGz);
                    if (brokenType == BlockType::JUKEBOX) {   // BlockJukeBox.onBlockRemoval: el disco sale suelto
                        const BlockType rec = Partial::jukeboxEject(*chunkManager, brokenGx, miningYi, brokenGz);
                        if (rec != BlockType::AIR) spillStack(rec, 1, -1, miningChunk->gridToWorldX(miningXi), miningChunk->gridToWorldY(miningYi) + 0.5f, miningChunk->gridToWorldZ(miningZi));
                    }
                    if (Mp::isGuest() && (isDispenserBlock(brokenType) || brokenType == BlockType::CHEST || isFurnaceBlock(brokenType))) {
                        Mp::containerBroken(brokenGx, miningYi, brokenGz);   // 1.2: the host spills what it holds (the copy here may be old)
                    } else if (isDispenserBlock(brokenType)) {   // BlockDispenser.onBlockRemoval: el contenido sale como objetos sueltos
                        ChestData* dd = ChestStore::find(brokenGx, miningYi, brokenGz);
                        if (dd) {
                            const float dbx = miningChunk->gridToWorldX(miningXi), dby = miningChunk->gridToWorldY(miningYi), dbz = miningChunk->gridToWorldZ(miningZi);
                            for (int s = 0; s < Dispenser::SLOTS; s++) {
                                if (dd->slot[s].count == 0) continue;
                                spillStack((BlockType)dd->slot[s].type, dd->slot[s].count, dd->slot[s].durability, dbx, dby, dbz);
                            }
                            ChestStore::remove(brokenGx, miningYi, brokenGz);
                        }
                    }
		    if (brokenType == BlockType::CHEST && !Mp::isGuest()) {
                        int cgx = miningChunk->getChunkX() * WorldConfig::SIZE_X + miningXi;
                        int cgz = miningChunk->getChunkZ() * WorldConfig::SIZE_Z + miningZi;
                        ChestData* cd = ChestStore::find(cgx, miningYi, cgz);
                        if (cd) {
                            float cbx = miningChunk->gridToWorldX(miningXi);
                            float cby = miningChunk->gridToWorldY(miningYi);
                            float cbz = miningChunk->gridToWorldZ(miningZi);
                            for (int s = 0; s < ChestStore::SLOTS; s++) {
                                if (cd->slot[s].count == 0) continue;
                                spillStack((BlockType)cd->slot[s].type, cd->slot[s].count, cd->slot[s].durability, cbx, cby, cbz);
                            }
                            ChestStore::remove(cgx, miningYi, cgz);
                        }
                    }
		    if (isFurnaceBlock(brokenType) && !Mp::isGuest()) {   // 1.2: the guest's goes through Mp::containerBroken
                        int fgx = miningChunk->getChunkX() * WorldConfig::SIZE_X + miningXi;
                        int fgz = miningChunk->getChunkZ() * WorldConfig::SIZE_Z + miningZi;
                        FurnaceData* fd = Furnace::find(fgx, miningYi, fgz);
                        if (fd) {
                            float bx = miningChunk->gridToWorldX(miningXi);
                            float by = miningChunk->gridToWorldY(miningYi);
                            float bz = miningChunk->gridToWorldZ(miningZi);

                            for (int s = 0; s < 3; s++) {
                                FurnaceSlot& fs = fd->slot[s];
                                if (fs.empty || fs.count <= 0) continue;

                                bool tool = hasDurability(fs.type);
                                int left = fs.count;

                                // Primero como ítems sueltos (la lista es de 16, así que no siempre alcanza)
                                while (left > 0) {
                                    int freeIdx = -1;
                                    for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                                        if (!droppedItems[i].isActive()) { freeIdx = i; break; }
                                    }
                                    if (freeIdx == -1) break;

                                    int chunk = tool ? 1 : (10 + rand() % 21); // pilas de 10 a 30, como el original
                                    if (chunk > left) chunk = left;
                                    if (tool) droppedItems[freeIdx].spawn(bx, by, bz, fs.type, true, 0.0f, 0.1f, 0.0f, fs.durability);
                                    else      droppedItems[freeIdx].spawn(bx, by, bz, fs.type, false, 0.0f, 0.0f, 0.0f, -1, chunk);
                                    left -= chunk;
                                }

                                // Lo que no entró va directo al inventario; si tampoco hay lugar, se pierde
                                if (tool) {
                                    while (left > 0 && inventory->addToolWithDurability(fs.type, fs.durability)) left--;
                                } else if (left > 0) {
                                    bool usedNewSlot;
                                    left = inventory->addItem(fs.type, left, usedNewSlot);
                                }
                            }

                            Furnace::remove(fgx, miningYi, fgz);
                        }
                    }

                    bool equippedIsPickaxe = !inventory->isSlotEmpty(selectedSlot) &&
                                               isPickaxe(inventory->getSlotType(selectedSlot));

                    bool shouldDrop = (brokenType != BlockType::OAK_LEAVES &&
                                        brokenType != BlockType::BIRCH_LEAVES &&
                                        brokenType != BlockType::SPRUCE_LEAVES &&
                                        brokenType != BlockType::TALLGRASS &&
                                        brokenType != BlockType::SNOW_LAYER &&
                                        brokenType != BlockType::DEAD_BUSH &&
                                        brokenType != BlockType::GLASS);

                    if (brokenType == BlockType::STONE && !equippedIsPickaxe) {
                        shouldDrop = false;
                    }

                    BlockType equippedNow = inventory->isSlotEmpty(selectedSlot) ? BlockType::AIR : inventory->getSlotType(selectedSlot);
                    if (requiresPickaxe(brokenType) && pickaxeTier(equippedNow) < minPickaxeTier(brokenType)) {
                        shouldDrop = false;
                    }
                    if (brokenType == BlockType::MOB_SPAWNER || brokenType == BlockType::BOOKSHELF || brokenType == BlockType::ICE) shouldDrop = false;   // quantityDropped = 0 (estanteria, hielo)
                    if (brokenType == BlockType::SNOW_BLOCK && !canHarvestBlock(brokenType, equippedNow)) shouldDrop = false;   // el bloque de nieve solo suelta con pala   // BlockMobSpawner.quantityDropped = 0
                    if (brokenType == BlockType::TNT && equippedNow == BlockType::FLINT_AND_STEEL) { shouldDrop = false; tntIgnite = true; }   // BlockTNT.onBlockClicked: con el mechero el golpe lo enciende
                    // la mitad de arriba de la puerta y el pie de la cama no sueltan nada: lo suelta la otra mitad
                    if (isPartialBlock(brokenType) && !Partial::dropsOnMining(brokenType, miningChunk->getLiquidMeta(miningXi, miningYi, miningZi))) shouldDrop = false;
                    if (isLeavesBlock(brokenType) && equippedNow == BlockType::SHEARS) shouldDrop = true; // BlockLeaves.harvestBlock: con tijeras suelta la hoja
                    if (brokenType == BlockType::SNOW_LAYER && canHarvestBlock(brokenType, equippedNow)) shouldDrop = true;   // BlockSnow.harvestBlock: con pala suelta una bola de nieve

                    const bool noDrops = pseudoCreativeOn();   // 1.1 pseudo-creative: the block itself drops nothing (as in creative; chest contents still spill)
                    if (brokenType == BlockType::CROPS && !noDrops) {   // BlockCrops.dropBlockAsItemWithChance: el trigo (maduro) y hasta 3 semillas
                        int cropWheat, cropSeeds;
                        Partial::cropDrops(miningChunk->getLiquidMeta(miningXi, miningYi, miningZi), cropWheat, cropSeeds);
                        for (int q = 0; q < cropWheat + cropSeeds; q++) {
                            for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                                if (!droppedItems[i].isActive()) {
                                    droppedItems[i].spawn(miningChunk->gridToWorldX(miningXi), miningChunk->gridToWorldY(miningYi),
                                                          miningChunk->gridToWorldZ(miningZi), q < cropWheat ? BlockType::WHEAT : BlockType::SEEDS);
                                    break;
                                }
                            }
                        }
                    }
                    BlockType dropType = getDropType(brokenType);
                    if (brokenType == BlockType::TALLGRASS && (rand() % 8) == 0) { shouldDrop = true; dropType = BlockType::SEEDS; }   // BlockTallGrass.idDropped: 1 de 8 suelta semillas
                    if (brokenType == BlockType::SNOW_LAYER) dropType = BlockType::SNOWBALL;
                    if (isLeavesBlock(brokenType)) {   // BlockLeaves.quantityDropped: 1 de 20 suelta su retoño (con tijeras, la hoja)
                        if (equippedNow == BlockType::SHEARS) dropType = brokenType;
                        else if (rand() % 20 == 0) { shouldDrop = true; dropType = Trees::saplingOfLeaves(brokenType); }
                        else shouldDrop = false;
                    }
                    if (brokenType == BlockType::GRAVEL && (rand() % 10) == 0) dropType = BlockType::FLINT; // BlockGravel.idDropped
                    if (brokenType == BlockType::STONE) {
                        dropType = BlockType::COBBLESTONE;
                    }

                    if (noDrops) shouldDrop = false;
                    if (brokenType == BlockType::GLOWSTONE && shouldDrop) {
                        int dustCount = 2 + (rand() % 3); // BlockGlowStone.quantityDropped: 2 + nextInt(3)
                        for (int c = 0; c < dustCount; c++) {
                            for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                                if (!droppedItems[i].isActive()) {
                                    droppedItems[i].spawn(miningChunk->gridToWorldX(miningXi), miningChunk->gridToWorldY(miningYi),
                                                          miningChunk->gridToWorldZ(miningZi), BlockType::GLOWSTONE_DUST);
                                    break;
                                }
                            }
                        }
                    } else if ((brokenType == BlockType::REDSTONE_ORE || brokenType == BlockType::REDSTONE_ORE_LIT || brokenType == BlockType::LAPIS_ORE || brokenType == BlockType::CLAY || brokenType == BlockType::SNOW_BLOCK) && shouldDrop) {
                        // BlockRedstoneOre.quantityDropped: 4 + nextInt(2); BlockOreLapis: 4 + nextInt(5); BlockClay: 4
                        int oreCount = (brokenType == BlockType::CLAY || brokenType == BlockType::SNOW_BLOCK) ? 4 : (brokenType == BlockType::REDSTONE_ORE || brokenType == BlockType::REDSTONE_ORE_LIT) ? 4 + (rand() % 2) : 4 + (rand() % 5);
                        for (int c = 0; c < oreCount; c++) {
                            for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                                if (!droppedItems[i].isActive()) {
                                    droppedItems[i].spawn(miningChunk->gridToWorldX(miningXi), miningChunk->gridToWorldY(miningYi),
                                                          miningChunk->gridToWorldZ(miningZi), dropType);
                                    break;
                                }
                            }
                        }
                    } else if (brokenType == BlockType::COAL_ORE && equippedIsPickaxe && !noDrops) {
                        const int coalCount = 1;   // BlockOre.quantityDropped: one coal per ore (the 1-3 was a leftover debug drop)
                        for (int c = 0; c < coalCount; c++) {
                            for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                                if (!droppedItems[i].isActive()) {
                                    float dropX = miningChunk->gridToWorldX(miningXi);
                                    float dropY = miningChunk->gridToWorldY(miningYi);
                                    float dropZ = miningChunk->gridToWorldZ(miningZi);
                                    droppedItems[i].spawn(dropX, dropY, dropZ, BlockType::COAL);
                                    break;
                                }
                            }
                        }
                    } else if (brokenType != BlockType::COAL_ORE && shouldDrop) {
                        float dropX = miningChunk->gridToWorldX(miningXi);
                        float dropY = miningChunk->gridToWorldY(miningYi);
                        float dropZ = miningChunk->gridToWorldZ(miningZi);
                        const int dropQty = isDoubleSlabBlock(brokenType) ? 2 : 1;   // BlockStep.quantityDropped: la losa doble suelta 2
                        for (int q = 0; q < dropQty; q++) {
                            for (int i = 0; i < MAX_DROPPED_ITEMS; i++) {
                                if (!droppedItems[i].isActive()) {
                                    droppedItems[i].spawn(dropX, dropY, dropZ, dropType);
                                    break;
                                }
                            }
                        }
                    }

                    if (!inventory->isSlotEmpty(selectedSlot) && isTool(inventory->getSlotType(selectedSlot)) && !isHoeTool(inventory->getSlotType(selectedSlot)) &&
                        inventory->getSlotType(selectedSlot) != BlockType::FLINT_AND_STEEL && // el mechero no se gasta al picar
                        (inventory->getSlotType(selectedSlot) != BlockType::SHEARS || isLeavesBlock(brokenType))) { // las tijeras solo al romper hojas
                        if (!pseudoCreativeOn()) inventory->reduceDurability(selectedSlot, isSword(inventory->getSlotType(selectedSlot)) ? 2 : 1);
                        if (consoleVisible) { consoleDemoInit(); } else { HotbarIcons::render(*inventory, selectedSlot); }
                    }

                    miningChunk->breakBlockAt(miningXi, miningYi, miningZi, chunkManager);
                    if (brokenType == BlockType::ICE && miningYi > 0 && !noDrops) {   // BlockIce.harvestBlock: si debajo hay suelo o liquido, queda agua (creative: no harvest)
                        const BlockType belowIce = miningChunk->getBlockType(miningXi, miningYi - 1, miningZi);
                        if (isMaterialSolid(belowIce) || isLiquidBlock(belowIce)) chunkManager->setBlockGlobal(brokenGx, miningYi, brokenGz, BlockType::WATER);
                    }
                    if (tntIgnite) TntManager::primeCell(brokenGx, miningYi, brokenGz);
                    miningChunk = nullptr;
                    miningDamage = 0.0f;
                    miningHitWait = clickInstant ? 0 : 5;
                    
                }
            }
        }

        if (saveRequested && !healthState.dead) {
            saveRequested = false;
            Prof::flushSpikes(); // muerto no se guarda: el mundo debe poder volver a antes de morir
            chunkManager->saveModifiedChunks();
            bool saveOk = chunkManager->saveFailures == 0;   // 1.2: shown in the pause menu

            static WorldMetadata meta;
            meta.seed = chunkManager->getSeed();
            float savX = player->x, savY = player->y, savZ = player->z;
            if (sleeping) computeWakeSpot(savX, savY, savZ);   // EntityPlayer.readEntityFromNBT: al cargar un mundo guardado durmiendo, te levantas junto a la cama
            meta.playerX = savX;
            meta.playerY = savY;
            meta.playerZ = savZ;
            meta.playerYaw = player->yaw;
            meta.playerPitch = player->pitch;
            meta.gameTimeTicks = gameTimeTicks;
            meta.spawnX = worldSpawnX; meta.spawnZ = worldSpawnZ; meta.spawnSet = worldSpawnSet ? 1 : 0;
            meta.terrainGen = WorldConfig::terrainGen();

            for (int i = 0; i < Inventory::TOTAL_SIZE; i++) {
                if (inventory->isSlotEmpty(i)) {
                    meta.hotbarType[i] = 0;
                    meta.hotbarCount[i] = 0;
                    meta.hotbarDurability[i] = 0; // nuevo
                } else {
                    meta.hotbarType[i] = (int)inventory->getSlotType(i);
                    meta.hotbarCount[i] = inventory->getSlotCount(i);
                    meta.hotbarDurability[i] = inventory->getSlotDurability(i); // nuevo
                }
            }
            for (int i = 0; i < Inventory::ARMOR_SLOTS; i++) {
                const int a = Inventory::ARMOR_BASE + i;
                meta.armorType[i] = inventory->isSlotEmpty(a) ? 0 : (int)inventory->getSlotType(a);
                meta.armorDurability[i] = inventory->isSlotEmpty(a) ? 0 : inventory->getSlotDurability(a);
            }

            char metaPath[80];
            WorldSave::getBaseFilePath("meta.dat", metaPath);
            meta.lastPlayed = (unsigned int)time(nullptr);   // 1.1: the date shown on the world list
            const int chunkFails = chunkManager->saveFailures;   // 1.2: what failed, shown in the pause menu
            int metaErr = 0;
            const bool metaWritten = WorldSave::saveMetadata(meta, metaPath);
            if (!metaWritten) { saveOk = false; metaErr = errno; }

            { // dimensión actual: dim.dat vive en la carpeta del mundo, no en la de la dimensión
                char dimPath[80];
                WorldSave::getBaseFilePath("dim.dat", dimPath);
                FILE* dimFile = fopen(dimPath, "wb");
                if (dimFile) { int d = currentDimension; fwrite(&d, sizeof(int), 1, dimFile); fclose(dimFile); }
            }

            { // cama de reaparicion: bed.dat (flag, gx, gy, gz), también en la carpeta del mundo
                char bedPath[80];
                WorldSave::getBaseFilePath("bed.dat", bedPath);
                FILE* bedFile = fopen(bedPath, "wb");
                if (bedFile) { int v[4] = { bedSpawnSet ? 1 : 0, bedSpawnGx, bedSpawnGy, bedSpawnGz }; fwrite(v, sizeof(int), 4, bedFile); fclose(bedFile); }
            }

            { // vida del jugador: health.dat, también en la carpeta del mundo
                char healthPath[80];
                WorldSave::getBaseFilePath("health.dat", healthPath);
                FILE* healthFile = fopen(healthPath, "wb");
                if (healthFile) { int h = healthState.health; fwrite(&h, sizeof(int), 1, healthFile); fclose(healthFile); }
            }

            char furnPath[80];
            WorldSave::getActiveFilePath("furnaces.dat", furnPath);
            Furnace::saveToFile(furnPath);
            char chestPath[80];
            WorldSave::getActiveFilePath("chests.dat", chestPath);
            ChestStore::saveToFile(chestPath);
{ char cartPath[80]; WorldSave::getActiveFilePath("carts.dat", cartPath); MinecartManager::saveToFile(cartPath); }
{ char boatPath[80]; WorldSave::getActiveFilePath("boats.dat", boatPath); BoatManager::saveToFile(boatPath); Maps::flush(); Weather::save(); }
{ char paintPath[80]; WorldSave::getActiveFilePath("paintings.dat", paintPath); PaintingManager::saveToFile(paintPath); }
{ char signPath[80]; WorldSave::getActiveFilePath("signs.dat", signPath); SignManager::saveToFile(signPath); }
{ char wolfPath[80]; WorldSave::getActiveFilePath("wolves.dat", wolfPath); HostileManager::saveWolves(wolfPath); }
{ char notePath[80]; WorldSave::getActiveFilePath("notes.dat", notePath); NoteBlocks::saveToFile(notePath); }
{ char mmPath[80]; WorldSave::getActiveFilePath("minimap.dat", mmPath); Minimap::save(mmPath); }

            WorldSave::commitSession();
            Mp::saveGuestData();   // 1.2: the guest's inventory (players/<name>.dat), after the folder got its final name
            {   // 1.2: read meta.dat back: a card that moved in its slot fails here even when the writes seemed to work
                static WorldMetadata check;
                WorldSave::getBaseFilePath("meta.dat", metaPath);   // after commitSession: a new world's folder was just renamed
                const bool readBack = WorldSave::loadMetadata(check, metaPath);
                if (!readBack) saveOk = false;
                if (!saveOk) {   // 1.2: which step failed (chunk files, meta.dat write with errno, meta.dat read back) and where
                    static char why[96];
                    snprintf(why, sizeof(why), "Save failed! chunks %d meta %s%d read %s", chunkFails, metaWritten ? "ok" : "X",
                             metaErr, readBack ? "ok" : "X");
                    PauseScreen::setSaveEnabled(true);   // 1.2: it can be tried again
                    pauseSaved = false;
                    if (paused && pauseView == 1) PauseScreen::setStatus(why, 0xFF5555);
                }
            }
#ifdef MC_EMULATOR
            (void)saveOk;   // emulator edition: worlds are not saved (Save game is greyed, so this is not reached)
            if (paused && pauseView == 1) PauseScreen::setStatus("No saving in the emulator edition", 0xA0A0A0);
#else
            if (saveOk) pauseSaved = paused;   // 1.2: Save stays greyed and Quit does not ask, until the menu is closed
            if (saveOk && paused && pauseView == 1) PauseScreen::setStatus("Game saved", 0xFFFFFF);
#endif
        }
        saveRequested = false;
    }

    return 0;
}