#ifndef PUMPKINBLUR_H
#define PUMPKINBLUR_H

// 1.1: GuiIngame.renderPumpkinBlur, the view through a pumpkin worn on the head (first person only). misc/pumpkinblur.png is black with a
// soft alpha; the DS has a texture format with 5-bit alpha per texel (A5I3), so the blur is kept. The texture (16 KB at 128 x 128, or 4 KB at
// 64 x 64 if VRAM is short) is allocated in the vblank the first time it is needed and freed once the pumpkin is taken off. Without VRAM
// for either size nothing is drawn.
namespace PumpkinBlur {
    void request();     // main.cpp, every drawn frame while a pumpkin is worn in first person
    void onVBlank();    // main.cpp, right after swiWaitForVBlank (next to MapTexture::onVBlank)
    bool draw();        // full-screen quad; false if the texture is not ready. The frame must then use glFlush(GL_TRANS_MANUALSORT)
    void release();     // Texture::unloadEntityTextures (menu), and when the pumpkin is no longer requested
}

#endif
