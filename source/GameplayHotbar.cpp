#include "GameplayHotbar.h"
#include <nds.h>
#include "ScreenImage.h"
#include "InventoryScreen.h"
#include "CraftingScreen.h"

int GameplayHotbar::bgId = -1;

// 1.1: ingamesubscreen.png comes from NitroFS. compose() leaves the clean background in the RAM back buffer (HotbarIcons draws the slots
// on it) and present() copies it whole right after a vblank: no flicker.
static bool s_loadOk = false;
u16* GameplayHotbar::compose() {
    s_loadOk = ScreenImage::load(ScreenImage::SUB, "ingamesubscreen");
    return ScreenImage::compose16(ScreenImage::SUB);
}

bool GameplayHotbar::lastLoadOk() { return s_loadOk; }

void GameplayHotbar::present() {
    bgId = ScreenImage::presentSub16();
}

static bool isInButtonRow(int touchX, int touchY, int buttonIndex) {
    int left = buttonIndex * 64;
    int right = left + 63;
    return touchX >= left && touchX <= right && touchY >= 162 && touchY <= 191;
}

bool GameplayHotbar::isButton1Touched(int touchX, int touchY) {
    return isInButtonRow(touchX, touchY, 0);
}

bool GameplayHotbar::isButton2Touched(int touchX, int touchY) {
    return isInButtonRow(touchX, touchY, 1);
}

bool GameplayHotbar::isButton3Touched(int touchX, int touchY) {
    return isInButtonRow(touchX, touchY, 2);
}

bool GameplayHotbar::isButton4Touched(int touchX, int touchY) {
    return isInButtonRow(touchX, touchY, 3);
}

bool GameplayHotbar::isThrowTouched(int touchX, int touchY) {
    return isButton4Touched(touchX, touchY);
}

// Con el inventario abierto, Throw es el mismo boton 4 de la fila de abajo que en la barra (antes estaba en una fila extra encima, que ya no existe)
bool GameplayHotbar::isInventoryThrowTouched(int touchX, int touchY) {
    return isButton4Touched(touchX, touchY);
}

// Touch zone y minibuttons medidos sobre ingamesubscreen.png
bool GameplayHotbar::isTouchZone(int touchX, int touchY) {
    return touchX >= 4 && touchX <= 187 && touchY >= 36 && touchY <= 157;
}

bool GameplayHotbar::isMiniButton1Touched(int touchX, int touchY) {
    return touchX >= 210 && touchX <= 233 && touchY >= 46 && touchY <= 67;
}

bool GameplayHotbar::isMiniButton2Touched(int touchX, int touchY) {
    return touchX >= 210 && touchX <= 233 && touchY >= 84 && touchY <= 105;
}

bool GameplayHotbar::isMiniButton3Touched(int touchX, int touchY) {
    return touchX >= 210 && touchX <= 233 && touchY >= 122 && touchY <= 143;
}
