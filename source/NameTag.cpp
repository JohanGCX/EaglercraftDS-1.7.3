#include "NameTag.h"
#include "Texture.h"
#include <nds.h>
#include <string.h>

namespace {
    // The font atlas: cells of 4 x 6 texels in a 128 x 32 texture (index = character - 32), as SignManager uses it
    const float PIXEL = 0.035f;          // a font pixel, in blocks (Beta: 1/37.5 of a block per GUI pixel, its letters are 8 high)
    const float ADVANCE = 5.0f * PIXEL;  // 4 pixels of glyph + 1 of space
}

void NameTag::draw(const char* name, float x, float y, float z, float camYaw, float camPitch, bool sneaking) {
    const int n = name ? (int)strlen(name) : 0;
    if (n == 0) return;
    const float width = (float)n * ADVANCE - PIXEL;
    const int fixed = 4096;   // v16: 1 block
    const s16 bx0 = (s16)(-(width * 0.5f + PIXEL) * fixed), bx1 = (s16)((width * 0.5f + PIXEL) * fixed);
    const s16 by0 = (s16)(-PIXEL * fixed), by1 = (s16)(7.0f * PIXEL * fixed);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glTranslatef(x, y, z);
    glRotatef(camYaw, 0.0f, 1.0f, 0.0f);     // against the camera's turn (as the ghast fireball sprite): the label faces the player
    glRotatef(camPitch, 1.0f, 0.0f, 0.0f);

    // the box: flat colour, translucent (Beta: black at 25 %); sneaking players' labels are fainter (RenderPlayer, isSneaking)
    glBindTexture(0, 0);
    glPolyFmt(POLY_ALPHA(sneaking ? 5 : 9) | POLY_CULL_NONE | POLY_ID(47));
    glColor3b(0, 0, 0);
    glBegin(GL_QUADS);
        glVertex3v16(bx0, by0, 0); glVertex3v16(bx1, by0, 0); glVertex3v16(bx1, by1, 0); glVertex3v16(bx0, by1, 0);
    glEnd();

    // the letters, a little in front of the box
    glBindTexture(0, Texture::signFontTextureID);
    glPolyFmt(POLY_ALPHA(sneaking ? 20 : 31) | POLY_CULL_NONE | POLY_ID(48));
    glColor3b(255, 255, 255);
    const s16 zf = (s16)(0.01f * fixed);
    float cx = -width * 0.5f;
    glBegin(GL_QUADS);
    for (int c = 0; c < n; c++, cx += ADVANCE) {
        const int idx = (unsigned char)name[c] - 32;
        if (idx <= 0 || idx >= 96) continue;
        const int u0 = (idx & 31) * 4, v0 = (idx >> 5) * 6;
        const s16 x0 = (s16)(cx * fixed), x1 = (s16)((cx + 4.0f * PIXEL) * fixed);
        const s16 y0 = (s16)(6.0f * PIXEL * fixed), y1 = 0;   // the atlas row 0 is the top of the glyph
        GFX_TEX_COORD = TEXTURE_PACK(u0 * 16, v0 * 16);             glVertex3v16(x0, y0, zf);
        GFX_TEX_COORD = TEXTURE_PACK(u0 * 16, (v0 + 6) * 16);       glVertex3v16(x0, y1, zf);
        GFX_TEX_COORD = TEXTURE_PACK((u0 + 4) * 16, (v0 + 6) * 16); glVertex3v16(x1, y1, zf);
        GFX_TEX_COORD = TEXTURE_PACK((u0 + 4) * 16, v0 * 16);       glVertex3v16(x1, y0, zf);
    }
    glEnd();
    glPopMatrix(1);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG);
}
