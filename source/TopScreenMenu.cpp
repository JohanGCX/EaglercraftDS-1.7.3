#include "TopScreenMenu.h"
#include <nds.h>
#include "ScreenImage.h"   // 1.1: topgenericbg and mclogomenu (logo, index 0 transparent) come from NitroFS
#include "MenuPanorama.h"
#include "Renderer.h"
#include "Texture.h"
#include "BetaGui.h"
#include "SteveModel.h"

static int bgId = -1;
static bool s_panorama = false;      // el panorama está en pantalla
static bool s_panoramaFailed = false; // no hubo VRAM: se queda el logo estático hasta la próxima vez que se entre al menú
static float s_ticks = 0.0f;         // tiempo del panorama en ticks de juego (20 por segundo); sigue donde quedó al volver al menú
static bool s_player = false;        // 1.2: Skins menu: no logo, the player in front of the panorama
static int s_logoBg = -1;            // the 8-bit BG3 layer of the title image while the panorama is up

static const char* logoName() { return s_player ? "mclogomenu_nologo" : "mclogomenu"; }

static void drawPlayer() {   // 1.2: centred between the title text (rows 2..10) and the copyright line (rows 181..189): about 127 px high, top ~32
    if (s_player) SteveModel::drawGui(128.0f, 159.0f, 72.0f, s_ticks * (1.0f / 20.0f), BlockType::AIR, nullptr);
}

void TopScreenMenu::init() {
    if (s_panorama) return; // el panorama sigue en pantalla (menú, opciones, selección de mundo): no se vuelve al logo estático

    BetaGui::fillBackground(ScreenImage::backBuffer(), BetaGui::BG_DIRT);   // 1.1: the Beta menu dirt (was the topgenericbg image)
    bgId = ScreenImage::presentMain16();   // whole image at the next vblank (no black bars)
}

static bool startPanorama() {
    Texture::unloadEntityTextures();   // sin esto, el panorama (32 KB seguidos) ya no cabe en la VRAM
    if (!MenuPanorama::load()) return false;

    // 3D en la capa 0 y el logo (8 bits, índice 0 transparente) en la capa 3, por delante. The logo is decoded first and copied right
    // after a vblank, together with the mode change.
    ScreenImage::load(ScreenImage::TOP, logoName());
    const u8* logo = ScreenImage::pixels(ScreenImage::TOP);
    const u16* logoPal = ScreenImage::palette(ScreenImage::TOP);
    DC_FlushRange(logo, ScreenImage::W * ScreenImage::H);
    DC_FlushRange(logoPal, 512);
    // 1.1: the first panorama frame is drawn and swapped in while the 2D background is still on screen, so the 3D layer already holds a
    // picture when it is switched on (before, its first frame showed an empty polygon list: black bars between the logos and the title)
    MenuPanorama::draw(s_ticks);
    drawPlayer();
    glFlush(0);
    swiWaitForVBlank();   // swap at the start of this vblank; the mode change and the logo copy below happen inside it
    videoSetMode(MODE_5_3D | DISPLAY_BG3_ACTIVE);
    vramSetBankB(VRAM_B_MAIN_BG_0x06000000);
    int id = bgInit(3, BgType_Bmp8, BgSize_B8_256x256, 0, 0);
    bgSetPriority(id, 0);
    REG_BG0CNT = BG_PRIORITY(1);

    dmaCopy(logo, bgGetGfxPtr(id), ScreenImage::W * ScreenImage::H);
    dmaCopy(logoPal, BG_PALETTE, 512);
    s_logoBg = id;
    return true;
}

// 1.1: at boot the Mojang logo stays on the top screen while the panorama is prepared (textures, first frame); the screen then switches
// straight to the panorama. Before, the dark topgenericbg was shown in between, which looked like a black pause after the logo.
void TopScreenMenu::initFromSplash() {
    if (!s_panorama && !s_panoramaFailed) {
        if (startPanorama()) { s_panorama = true; return; }
        s_panoramaFailed = true;
    }
    init();
}

void TopScreenMenu::tick() {
    if (!s_panorama) {
        // 1.1: a failed start (the file could not be read, no memory or VRAM at that moment) is tried again every 2 seconds instead of
        // leaving the static background for good
        static int s_retryWait = 0;
        if (s_panoramaFailed) { if (++s_retryWait < 120) return; s_retryWait = 0; s_panoramaFailed = false; }
        if (!startPanorama()) { s_panoramaFailed = true; return; }
        s_panorama = true;
    }

    MenuPanorama::draw(s_ticks);
    drawPlayer();
    glFlush(0);
    s_ticks += 1.0f / 3.0f;   // 60 cuadros por segundo -> 20 ticks por segundo, como el original
}

void TopScreenMenu::setPlayerShown(bool on) {
    if (s_player == on) return;
    s_player = on;
    if (!s_panorama || s_logoBg < 0) return;   // the panorama starts later with the right image
    // the other title image: decoded first, then copied inside a vblank (the 3D layer behind keeps turning)
    ScreenImage::load(ScreenImage::TOP, logoName());
    const u8* logo = ScreenImage::pixels(ScreenImage::TOP);
    const u16* logoPal = ScreenImage::palette(ScreenImage::TOP);
    DC_FlushRange(logo, ScreenImage::W * ScreenImage::H);
    DC_FlushRange(logoPal, 512);
    swiWaitForVBlank();
    dmaCopy(logo, bgGetGfxPtr(s_logoBg), ScreenImage::W * ScreenImage::H);
    dmaCopy(logoPal, BG_PALETTE, 512);
}

void TopScreenMenu::suspend() {
    s_panoramaFailed = false;
    if (!s_panorama) { Texture::reloadEntityTextures(); return; }

    s_panorama = false;
    s_logoBg = -1;
    init();                      // 1.1: the 2D background first, so the 3D layer is hidden before its textures go away (no black bars)
    MenuPanorama::unload();
    Texture::reloadEntityTextures();
    Renderer renderer;           // sin datos propios: sirve para repetir lo que main.cpp hizo al arrancar
    renderer.setupProjection();  // el juego espera su proyección y su formato de polígono de siempre
}