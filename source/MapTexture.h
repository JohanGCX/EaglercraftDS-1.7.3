#ifndef MAPTEXTURE_H
#define MAPTEXTURE_H

// 1.1: the held map as a texture (MapItemRenderer's 128 x 128 texture). Before, it was a grid of flat-colour strips capped at 900 quads: once a
// map had explored enough terrain it no longer fitted and dropped to a 32 x 32 grid (the map "lost resolution"), and it took up to half of the
// GPU's polygons. Now it is one quad. The texture (16 KB, or 4 KB at 64 x 64 if VRAM is short) is allocated the first time a map is held and
// refreshed in the vblank when the map changes. Without VRAM for either, the hand draws the old strips.
namespace MapTexture {
    void request(int mapId);                 // HandAnimations, every drawn frame with a map in the hand
    void onVBlank();                         // main.cpp, right after swiWaitForVBlank (next to TextureAnim::onVBlank)
    int textureFor(int mapId, int& size);    // the texture id (size 128 or 64) when it holds that map, else 0
    void release();                          // Texture::unloadEntityTextures (menu): frees the VRAM
}

#endif
