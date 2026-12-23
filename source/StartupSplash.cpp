#include "StartupSplash.h"
#include <nds.h>
#include "ScreenImage.h"

namespace {
    const int LOGO_FRAMES = 60;   // 1 segundo por logo, cambio de golpe

    // 1.1: the logos come from NitroFS (graphics/nitro); presentMain8 copies the whole image right after a vblank: no black bars
    void showLogo(const char* name, bool hold) {
        if (!ScreenImage::load(ScreenImage::TOP, name)) return;   // no NitroFS: no logo
        ScreenImage::presentMain8(ScreenImage::TOP);
        if (hold) for (int f = 0; f < LOGO_FRAMES; f++) swiWaitForVBlank();
    }
}

void StartupSplash::show() {
    // pantalla de abajo: sin capas, solo el color de fondo (blanco)
#ifndef MC_EMULATOR
    videoSetModeSub(MODE_0_2D);
    setBackdropColorSub(RGB15(31, 31, 31));
#endif   // emulator edition: the bottom screen keeps the text console, which shows the boot steps

    showLogo("eagteklogo", true);
    showLogo("mojanglogo", true);
    // sin restaurar nada: el logo de Mojang y la pantalla blanca siguen ahi mientras se inicia libfat y se cargan las texturas
}

void StartupSplash::finish() {
    // 1.1: nothing to do. Before, this switched the bottom screen to black and to the text console for a few frames until the main
    // menu was drawn (the black flash between the Mojang logo and the title). SubScreenMenu::init now replaces the white screen directly
    // (its palette also replaces the white backdrop); the console was initialised at boot and is re-initialised whenever it is shown.
}
