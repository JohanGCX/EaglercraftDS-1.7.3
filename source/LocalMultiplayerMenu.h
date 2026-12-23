#ifndef LOCALMULTIPLAYERMENU_H
#define LOCALMULTIPLAYERMENU_H

#include <nds.h>

// 1.2: the Local Multiplayer screen (bottom screen, BetaGui), after GuiMultiplayer of the Beta: "Username:" and its box, then Host Game,
// Join Game and Cancel. The username (3 to 16 characters, A-Z a-z 0-9 _, as Minecraft names) is saved in /mcdsefiles/username.txt;
// the first time it comes from the console's user name. Host and Join stay disabled while the name is not valid.
namespace LocalMultiplayerMenu {
    enum Action { NONE, BACK, HOST, JOIN };
    void open();
    Action update(u32 keysDown);
    const char* username();           // the saved username (loaded on first use)
    bool validUsername(const char* s);
    // 1.3: "Players: 2..4" next to Host Game, only on a DSi (a DS always hosts 2 players): how many guests Host Game accepts (1..3)
    int maxGuests();
}

#endif
