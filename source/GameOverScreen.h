#ifndef GAMEOVERSCREEN_H
#define GAMEOVERSCREEN_H

#include <nds.h>

// Pantalla de abajo al morir (1.1: GuiGameOver of the Beta drawn with BetaGui): Respawn and Title menu
class GameOverScreen {
public:
    enum Action { NONE = 0, RESPAWN, TITLE };
    static void show();
    static Action update(u32 keysDown);   // touch or D-pad + A; the click sound is played here
    // 1.2: local multiplayer, dead in the Nether after Respawn: "Waiting for the other player..." and Respawn greyed (redraws on change)
    static void setWaiting(bool waiting);
};

#endif
