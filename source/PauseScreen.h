#ifndef PAUSESCREEN_H
#define PAUSESCREEN_H

#include <nds.h>

// Pause menu, bottom screen (1.1: GuiIngameMenu of the Beta drawn with BetaGui). The row of Achievements / Statistics is Save game here.
// El juego no se congela mientras esta abierto; solo se bloquean los controles.
namespace PauseScreen {
    enum Button { BTN_NONE = 0, BTN_BACK, BTN_OPTIONS, BTN_SAVE, BTN_QUIT };

    void show();                         // draws the menu (the D-pad selection starts empty)
    Button update(u32 keysDown);         // touch or D-pad + A; the click sound is played here
}

#endif
