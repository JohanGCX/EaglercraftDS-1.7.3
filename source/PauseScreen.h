#ifndef PAUSESCREEN_H
#define PAUSESCREEN_H

#include <nds.h>

// Pause menu, bottom screen (1.1: GuiIngameMenu of the Beta drawn with BetaGui). The row of Achievements / Statistics is Save game here.
// El juego no se congela mientras esta abierto; solo se bloquean los controles.
namespace PauseScreen {
    enum Button { BTN_NONE = 0, BTN_BACK, BTN_OPTIONS, BTN_SAVE, BTN_QUIT };

    void show();                         // draws the menu (the D-pad selection starts empty)
    Button update(u32 keysDown);         // touch or D-pad + A; the click sound is played here
    // 1.2: a line in the Beta font at the top left ("Saving...", "Game saved", "Save failed..."), redrawn at once; nullptr clears it.
    // show() clears it too (a new visit to the menu).
    void setStatus(const char* text, u32 rgb);

    // 1.2: Save game greyed out (and not selectable) after a save that worked, until the menu is opened again; on again after a failure.
    // Takes effect at the next draw (show / setStatus).
    void setSaveEnabled(bool on);

    // 1.2: "Quit without saving?" (GuiYesNo layout), shown by Quit to title when the game was not saved from this pause menu
    enum Confirm { CONFIRM_NONE = 0, CONFIRM_QUIT, CONFIRM_CANCEL };
    void showConfirm();
    Confirm updateConfirm(u32 keysDown);   // touch or D-pad + A (click sound here); B = cancel
}

#endif
