#ifndef JOINMENU_H
#define JOINMENU_H

#include <nds.h>

// 1.2: Join Game (bottom screen, BetaGui): the hosts of this game nearby, refreshed while the screen is open, as the world list
// (host name, world, players). Touch or UP / DOWN to choose, Join (or A) to connect, Cancel (or B) to go back.
// JOINED: connected and accepted; main.cpp then waits on this screen for the host's world (Mp::pollJoin) and starts it.
namespace JoinMenu {
    enum Action { NONE, BACK, JOINED };
    void open();
    void openMessage(const char* msg);   // 1.2: back from a shared world that ended (Connection lost...): the message, then the list
    Action update(u32 keysDown, u32 keysHeld);
    const char* hostName();              // the host joined last
}

#endif
