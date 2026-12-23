#ifndef PORTAL_LINKS_H
#define PORTAL_LINKS_H

// 1.2: the portals the player has travelled through, per dimension (portals.dat in the world folder).
// Beta's Teleporter links two portals by searching 128 blocks around the arrival point. Here only the chunk window is loaded (16 to 40
// blocks), so a portal farther than that was never found and a new one was built beside the arrival point. The game remembers the
// portals it used (departure and arrival) and, when one lies within Beta's 128-block reach of the arrival point, centres the new chunk
// window on it, so the Teleporter search (still the loaded window) finds it as Beta would.
namespace PortalLinks {
    void load();                                                   // when a world is opened (missing file = none)
    void remember(int dim, float x, float y, float z);             // a portal used at this world position (eye y); saved at once
    void forget(int dim, float x, float y, float z);               // no portal there any more
    // The remembered portal nearest to (x, y, z) within 128 blocks on x and z (Teleporter.func_4106_b's reach); false if none
    bool nearest(int dim, float x, float y, float z, float& ox, float& oy, float& oz);
}

#endif
