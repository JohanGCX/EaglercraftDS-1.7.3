#ifndef NEWWORLDMENU_H
#define NEWWORLDMENU_H

// 1.1: port of GuiCreateWorld on the bottom screen (BetaGui): World Name (starts as "New World", max 32), "Will be saved in: worldN",
// the seed (any text, max 32) and Create New World / Cancel. Touching a field (or A on it) opens the console keyboard. START creates, B cancels.
class NewWorldMenu {
public:
    enum Result { RES_NONE = 0, RES_CREATE = 1, RES_CANCEL = 2 };

    static const int MAX_NAME_LEN = 32;   // GuiCreateWorld: textboxWorldName.setMaxStringLength(32)
    static const int MAX_SEED_LEN = 32;   // GuiTextField's default

    static void open();                            // fields reset, draws the screen
    static Result update(unsigned int keysDown);   // once per frame

    static const char* getName();                  // the name as typed (Create is disabled while it is empty)
    // GuiCreateWorld.actionPerformed: a number is the seed, any other text its String.hashCode; false (random seed) when the field is empty
    // or the result is 0. The world seed is 32 bits: a number is taken modulo 2^32.
    static bool getSeed(unsigned int& outSeed);
};

#endif
