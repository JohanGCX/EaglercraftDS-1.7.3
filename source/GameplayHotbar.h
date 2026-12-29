#ifndef GAMEPLAYHOTBAR_H
#define GAMEPLAYHOTBAR_H

#include <nds/ndstypes.h>

// Zonas tactiles de la pantalla de abajo en juego (ingamesubscreen.png)
class GameplayHotbar {
public:
    static u16* compose();  // 1.1: clean background in the RAM back buffer (returned); draw on it, then present()
    static bool lastLoadOk();   // 1.1: false if the last compose() could not read ingamesubscreen (no memory): the background is black
    static void present();  // copies the back buffer to the bottom screen right after a vblank

    static bool isButton1Touched(int touchX, int touchY); // crafteo
    static bool isButton2Touched(int touchX, int touchY); // inventario
    static bool isButton3Touched(int touchX, int touchY); // agacharse (sin implementar)
    static bool isButton4Touched(int touchX, int touchY); // tirar
    static bool isThrowTouched(int touchX, int touchY);   // = boton 4
    static bool isInventoryThrowTouched(int touchX, int touchY); // boton de tirar de la pantalla de inventario (posicion de siempre)
    static bool isTouchZone(int touchX, int touchY);      // unica zona que mueve la camara (modo normal) o salta (modo xyba)
    static bool isMiniButton1Touched(int touchX, int touchY); // pausa
    static bool isMiniButton2Touched(int touchX, int touchY); // tercera persona (pendiente)
    static bool isMiniButton3Touched(int touchX, int touchY); // debug screen

    static int getBgId() { return bgId; }
    static void invalidate() { bgId = -1; }
private:
    static int bgId;
};

#endif
