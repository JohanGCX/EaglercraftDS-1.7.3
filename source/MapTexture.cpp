#include "MapTexture.h"
#include "Maps.h"
#include "Texture.h"
#include <nds.h>
#include <new>

namespace {
    int s_tex = 0, s_size = 0;
    bool s_failed = false;          // no VRAM: not tried again until release
    int s_wanted = 0, s_wantFrames = 0;
    int s_id = 0;                   // the map whose pixels are in the texture
    unsigned s_version = 0;
    u8* s_small = nullptr;          // 64 x 64 texels for the small texture

    // The map palette: value = colour * 4 + shade (Maps::colorOf). Unexplored values (colour 0) take the parchment's fill, which is what shows
    // through the nearly transparent pixels of the Beta's map texture
    void buildPalette(u16* pal) {
        for (int v = 0; v < 256; v++) {
            int r = 214, g = 190, b = 150;   // MapBg.h fill
            Maps::colorOf((u8)v, r, g, b);
            pal[v] = RGB15(r >> 3, g >> 3, b >> 3);
        }
    }

    const u8* texelsOf(const u8* px) {   // 128 x 128, or every second pixel at 64 x 64 (as the old 64 grid)
        if (s_size == 128) return px;
        for (int j = 0; j < 64; j++)
            for (int i = 0; i < 64; i++) s_small[i + j * 64] = px[(2 * i + 1) + (2 * j + 1) * 128];
        return s_small;
    }

    bool allocate(const u8* px) {
        int freeKB, largestKB;
        Texture::vramStats(freeKB, largestKB);
        s_size = largestKB >= 17 ? 128 : (largestKB >= 5 ? 64 : 0);
        if (s_size == 64) s_small = new (std::nothrow) u8[64 * 64];
        if (s_size == 0 || (s_size == 64 && !s_small)) return false;
        glGenTextures(1, &s_tex);
        glBindTexture(0, s_tex);
        const u8* t = texelsOf(px);
        DC_FlushRange(t, s_size * s_size);
        const int ts = s_size == 128 ? TEXTURE_SIZE_128 : TEXTURE_SIZE_64;
        if (!glTexImage2D(0, 0, GL_RGB256, ts, ts, 0, TEXGEN_TEXCOORD, (u8*)t)) {
            glDeleteTextures(1, &s_tex);
            s_tex = 0;
            return false;
        }
        u16 pal[256];
        buildPalette(pal);
        DC_FlushRange(pal, sizeof(pal));
        glColorTableEXT(0, 0, 256, 0, 0, pal);
        return true;
    }

    void upload(const u8* px) {   // texels in place: the texture banks (A and D) are LCD for a moment, as in TextureAnim
        u8* dst = (u8*)glGetTexturePointer(s_tex);
        if ((u32)dst < 0x06800000u || (u32)dst >= 0x06880000u) return;
        const u8* t = texelsOf(px);
        DC_FlushRange(t, s_size * s_size);
        vramSetBankA(VRAM_A_LCD);
        vramSetBankD(VRAM_D_LCD);
        dmaCopyWords(3, t, dst, s_size * s_size);
        vramSetBankA(VRAM_A_TEXTURE);
        vramSetBankD(VRAM_D_TEXTURE);
    }
}

void MapTexture::request(int mapId) {
    s_wanted = mapId;
    s_wantFrames = 6;
}

void MapTexture::onVBlank() {
    if (s_wantFrames <= 0) return;
    s_wantFrames--;
    if (s_wanted <= 0) return;
    const u8* px = Maps::pixels(s_wanted);
    if (!px) return;
    const unsigned v = Maps::version(s_wanted);
    if (!s_tex) {
        if (s_failed) return;
        if (!allocate(px)) { s_failed = true; return; }
    } else if (s_wanted == s_id && v == s_version) {
        return;
    } else {
        upload(px);
    }
    s_id = s_wanted;
    s_version = v;
}

int MapTexture::textureFor(int mapId, int& size) {
    size = s_size;
    return (s_tex && mapId == s_id) ? s_tex : 0;   // a change made since the last upload shows at the next vblank
}

void MapTexture::release() {
    if (s_tex) glDeleteTextures(1, &s_tex);
    delete[] s_small;
    s_small = nullptr;
    s_tex = 0; s_size = 0; s_id = 0; s_version = 0;
    s_failed = false;
    s_wantFrames = 0;
}
