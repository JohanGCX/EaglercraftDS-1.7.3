#include "PumpkinBlur.h"
#include "PumpkinBlurData.h"
#include "Texture.h"
#include <nds.h>
#include <new>

namespace {
    int s_tex = 0, s_size = 0;
    bool s_failed = false;     // no VRAM: not tried again until release
    int s_wantFrames = 0;      // frames left before an unrequested texture is freed

    // A5I3 texel = alpha (5 bits) << 3 | palette index (always 0, black). At 128 the 64 x 64 source is scaled up bilinearly.
    void buildTexels(u8* out, int size) {
        const int N = PUMPKIN_BLUR_SIZE;
        if (size == N) {
            for (int i = 0; i < N * N; i++) out[i] = (u8)(PUMPKIN_BLUR_ALPHA[i] << 3);
            return;
        }
        // size = 2 N: source coordinate in 1/256 = (y + 0.5) / 2 - 0.5 = 128 y - 64, clamped to the image (no division per texel)
        for (int y = 0; y < size; y++) {
            int sy = 128 * y - 64;
            if (sy < 0) sy = 0;
            if (sy > (N - 1) * 256) sy = (N - 1) * 256;
            const int y0 = sy >> 8, y1 = y0 + 1 < N ? y0 + 1 : y0, fy = sy & 255;
            for (int x = 0; x < size; x++) {
                int sx = 128 * x - 64;
                if (sx < 0) sx = 0;
                if (sx > (N - 1) * 256) sx = (N - 1) * 256;
                const int x0 = sx >> 8, x1 = x0 + 1 < N ? x0 + 1 : x0, fx = sx & 255;
                const int a = PUMPKIN_BLUR_ALPHA[x0 + y0 * N] * (256 - fx) + PUMPKIN_BLUR_ALPHA[x1 + y0 * N] * fx;
                const int b = PUMPKIN_BLUR_ALPHA[x0 + y1 * N] * (256 - fx) + PUMPKIN_BLUR_ALPHA[x1 + y1 * N] * fx;
                const int v = (a * (256 - fy) + b * fy + 32768) >> 16;
                out[x + y * size] = (u8)(v << 3);
            }
        }
    }

    bool allocate() {
        int freeKB, largestKB;
        Texture::vramStats(freeKB, largestKB);
        s_size = largestKB >= 17 ? 128 : (largestKB >= 5 ? 64 : 0);
        if (s_size == 0) return false;
        u8* texels = new (std::nothrow) u8[s_size * s_size];
        if (!texels) { s_size = 0; return false; }
        buildTexels(texels, s_size);
        DC_FlushRange(texels, s_size * s_size);
        glGenTextures(1, &s_tex);
        glBindTexture(0, s_tex);
        const int ts = s_size == 128 ? TEXTURE_SIZE_128 : TEXTURE_SIZE_64;
        const bool ok = glTexImage2D(0, 0, GL_RGB8_A5, ts, ts, 0, TEXGEN_TEXCOORD, texels) != 0;
        delete[] texels;
        if (!ok) {
            glDeleteTextures(1, &s_tex);
            s_tex = 0; s_size = 0;
            return false;
        }
        static const u16 pal[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };   // black
        DC_FlushRange(pal, sizeof(pal));
        glColorTableEXT(0, 0, 8, 0, 0, pal);
        return true;
    }
}

void PumpkinBlur::request() {
    s_wantFrames = 90;   // ~1.5 s without a request (pumpkin off, third person, a 2D screen up top) frees it
}

void PumpkinBlur::onVBlank() {
    if (s_wantFrames <= 0) {
        if (s_tex || s_failed) release();   // the pumpkin was taken off (or third person for a while): give the VRAM back
        return;
    }
    s_wantFrames--;
    if (s_tex || s_failed) return;
    if (!allocate()) s_failed = true;
}

bool PumpkinBlur::draw() {
    if (!s_tex) return false;
    // Identity matrices: the vertices are already in clip space. The quad covers the screen at depth -0.97: in front of the hand (squashed to
    // -1..-0.75, HandAnimations) and behind the HUD and the crosshair (HealthHud::pushOverlayProjection, about -0.98 and -0.99), as the
    // original draws it under the rest of the GUI. 1.1.1: main.cpp sends it before the world (so the GPU never drops it); bit 11 makes its
    // translucent pixels write depth, so the world's translucent polygons (water, clouds, particles), sent after it and farther away, do
    // not cover it. Its clear pixels (alpha 0) are not drawn at all, so the eye holes show everything.
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(50) | (1 << 11));   // no fog; bit 11: translucent pixels set the depth
    glBindTexture(0, s_tex);
    glColor3b(255, 255, 255);
    const int t = inttot16(s_size);
    const v16 z = floattov16(-0.97f);
    glBegin(GL_QUADS);
        GFX_TEX_COORD = TEXTURE_PACK(0, t); glVertex3v16(inttov16(-1), inttov16(-1), z);
        GFX_TEX_COORD = TEXTURE_PACK(t, t); glVertex3v16(inttov16( 1), inttov16(-1), z);
        GFX_TEX_COORD = TEXTURE_PACK(t, 0); glVertex3v16(inttov16( 1), inttov16( 1), z);
        GFX_TEX_COORD = TEXTURE_PACK(0, 0); glVertex3v16(inttov16(-1), inttov16( 1), z);
    glEnd();

    glPopMatrix(1);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix(1);
    glMatrixMode(GL_MODELVIEW);
    glBindTexture(0, Texture::textureID);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG);   // the base format of Renderer::setupProjection
    return true;
}

void PumpkinBlur::release() {
    if (s_tex) glDeleteTextures(1, &s_tex);
    s_tex = 0; s_size = 0;
    s_failed = false;
    s_wantFrames = 0;
}
