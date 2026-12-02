#ifndef MINIMAP_H
#define MINIMAP_H

#include <nds.h>

class ChunkManager;

// 1.1: a map of the area around the player in the touch zone of the bottom screen (Options::minimap, Game Settings). The colours, height shading
// and water depth are the held map's (ItemMap.func_28011_a, Maps.cpp), at 1 block per map pixel shown 2 x 2: 92 x 61 blocks, the player fixed in
// the middle (the map's arrow, north up) and the terrain scrolling. Explored pixels are kept in a 128 x 64 ring (8 KB) that moves with the player
// and is saved with the world (minimap.dat, per dimension). While it is on, the map item stays blank (no exploration, no texture).
namespace Minimap {
    bool enabled();
    void reset();                      // new world or dimension: empty
    void load(const char* path);       // after reset, for a saved world
    void save(const char* path);
    // 20 Hz: explores one column phase around the player and keeps the screen up to date. fb = the bottom screen's bitmap while the hotbar
    // is shown (only the cells that changed are written), nullptr otherwise (HotbarIcons draws everything with drawAll when it comes back).
    void tick(const ChunkManager& cm, float px, float pz, float yawDS, int dimension, u16* fb);
    void drawAll(u16* fb);             // the whole touch zone into a 256-wide 16-bit bitmap
}

#endif
