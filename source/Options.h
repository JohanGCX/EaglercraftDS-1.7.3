#ifndef OPTIONS_H
#define OPTIONS_H

// Opciones del juego, las que se cambian desde el botón Options del menú. Se guardan en /mcdsefiles/options.dat.
namespace Options {
    struct Data {
        bool debugLargeChest;   // al crear un mundo nuevo, generar dos cofres grandes con todos los bloques y objetos
        unsigned char chunkMode;   // 0 = fast (3x3), 1 = ds (5x5), 2 = dsi (7x7, solo en DSi)
        unsigned char seedMode;    // seed de los mundos nuevos con el recuadro vacio: 0 = random, 1 = custom (customSeed)
        bool customSeedSet;        // false = "custom default seed" vacia
        unsigned int customSeed;
        unsigned char controlMode; // 0 = normal (la touch zone mueve la camara), 1 = botones (XYBA mueven la camara, la touch zone salta)
        bool autoJump;             // salto automatico al chocar con un bloque
        bool clockCompassInvUpdate;   // la brujula y el reloj se animan tambien en la barra, el inventario y el crafteo (false: solo en la mano)
        bool particles;            // particulas (humo, llamas, bloques al romper, lluvia...): on / off
        bool sound;                // sonidos: on / off
        unsigned char difficulty;  // 0 = peaceful (sin monstruos ni daño, regenera vida), 1 = easy, 2 = normal, 3 = hard
        bool spikeLog;             // anotar los cuadros lentos en /mcdsefiles/spikes.txt (false por defecto)
        bool debugCoordsOnly;      // la debug screen muestra solo las coordenadas (false: rendimiento y coordenadas)
        bool debugScreenOptions;   // en la debug screen: B = dia/noche, Y = lluvia, X = daño on/off (false por defecto)
        unsigned char renderQuality;   // 1.1: 0 = max (full blocks up to the fog; flat far "LOD" tops only if the GPU runs out of polygons),
                                       // 1 = intelligent (the full-detail distance also shrinks when frames get slow). 1.0.x: 0 high, 1 balanced, 2 fast
        bool inventoryMap;         // el jugador siempre lleva un mapa en la casilla 9 de la barra (como la Legacy Edition)
        bool oldMobSpawnLimit;     // debug: los limites de mobs de antes (el doble de mobs); false = la mitad (por defecto)
        unsigned char terrainChoice;   // 1.2 (was oldTerrainGenerator, byte 24): the generator of NEW worlds: 0 = Standard (current), 1 = Retro
                                       // (version 0, the old "Old Terrain: ON"), 2 = Instant (reserved), 3 = Superflat. Saved worlds keep their own
        unsigned char musicVolume; // 0..5 = 25%, 50%, 75%, 100%, 150%, 200% (default 3). Above 100% the samples are amplified in software
        unsigned char musicWait;   // espera antes de cada pista: 0 = fast (5-15 s), 1 = normal (5-10 min), 2 = long (10-20 min, como la Beta). Por defecto 1
        unsigned char lookSensitivity;   // 1.1: camera speed for the touch zone and the xyba look buttons, in 10 % steps: 1..20 = 10..200 %, 10 = 100 % (the speed of 1.0.2, like Java's default). options.dat byte 29
        unsigned char guiScale;    // 1.1: hearts/armor/bubbles icon size: 0 = 9 px, 1 = 18 px (default, 1.0.x size), 2 = 12 px, 3 = 15 px. Byte 30
        bool fog;                  // 1.1: distance fog on / off. options.dat byte 32, default on
        bool fps60;                // 1.1: debug option, 3D drawn every vblank (60 fps when there is time). options.dat byte 34, default off
        bool minimap;              // 1.1: the map around the player in the touch zone (Minimap.cpp); the map item then stays blank. Byte 36, default on
        bool noDamage;             // 1.1: debug menu "No Damage" (any difficulty; forced while pseudo-creative). Byte 37, default off
        bool fpsCoords;            // 1.1: debug menu "FPS & Coords": the F3 text on the top screen (InfoOverlay). Byte 38, default off
        bool pseudoCreative;       // 1.1: debug option "pseudo-creative": flying, no damage, nothing used up, quick breaking without drops. Byte 35, default off
        unsigned char lodWalls;    // 1.1: walls of the far terrain (LOD): 0 = one texture per block (default), 1 = stretched, 2 = off (max: no far
                                   // terrain at all, full chunks only; intelligent: LOD tops without walls). Byte 33
        bool frameRate30;          // 1.1: 3D drawn at 30 fps (every 2 vblanks) instead of 20 (every 3); the logic stays at 20 Hz. options.dat byte 31, default on
        bool music;                // musica de fondo (Music.cpp, /mcdsefiles/music/*.mus): on / off. Al final de la struct: el inicializador de Options.cpp es posicional
        bool keepInventory;        // 1.1.1: debug option / debug menu "Keep Inventory": on death nothing is dropped and the inventory stays. Byte 39, default off
        bool mcpeTouch;            // 1.1.1: Controls "Touch: MCPE": the touch zone works as in Pocket Edition (drag looks, hold breaks, tap places).
                                   // 1.1.2: both modes (in xyba the touch zone then turns the camera instead of jumping). Byte 40, default off
        bool viewBobbing;          // 1.2: Video Settings "View Bobbing" (GameSettings.viewBobbing): the camera and the hand sway while walking. Byte 41, default on
        bool lrJump;               // 1.2: Debug Options "L+R Jump" (experimental): L and R held together jump (and neither breaks nor places). Byte 42, default off
    };

    Data& get();
    void load();   // lee el archivo; si no existe o no es válido, quedan los valores por defecto
    bool save();
    // 1.2: local multiplayer (Multiplayer.cpp): the chunk mode is fixed while a game is shared (greyed in Video Settings; the host keeps a
    // window of the same size around its guest). Render and LOD walls only change this console's drawing: each player keeps its own.
    // endPreset brings the player's own chunk mode back; save() keeps writing it meanwhile.
    void beginPreset(unsigned char chunkMode);
    void endPreset();
    bool presetActive();
    // 1.2: the guest of a local multiplayer game: No Damage and Pseudo-Creative start off and stay off unless the host gives it OP; Keep
    // Inventory is the host's (a world rule). The player's own values come back with endGuestRules; save() keeps writing those meanwhile.
    void beginGuestRules();
    void endGuestRules();
    void setGuestOp(bool op);
    void setGuestKeepInventory(bool on);
    bool guestActive();   // greys Keep Inventory
    bool guestLocked();   // a guest without OP: greys No Damage, Pseudo-Creative, Rain and Time
}

#endif