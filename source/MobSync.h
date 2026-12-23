#ifndef MOBSYNC_H
#define MOBSYNC_H

#include <nds.h>

// 1.2: local multiplayer, phase 5: the host's mobs on the guest. The host simulates every mob (sheep, animals, hostiles); 10 times per
// second Multiplayer.cpp sends their state in a snapshot (exportViews). The guest runs no mob AI: its managers' arrays hold puppets set
// from the snapshots (importViews) and moved smoothly towards them 20 times per second (puppetTick), so the usual drawing, picking and
// collision code works on them unchanged. A mob's index is the same on both consoles (SheepManager's global index).
namespace MobSync {
    struct __attribute__((packed)) View {
        u8 idx, kind;          // SheepManager global index; 200 sheep, 0..2 animals (KIND_*), 100 + H_* hostiles
        s16 x, y, z;           // 1/32 block: x and z from the snapshot's base, y absolute (the feet)
        u8 yaw, body;          // 256 steps per turn
        s8 pitch;
        u8 hurt;               // hurtTime (low 4 bits), 0x80 = burning
        u8 death;              // deathTime
        u8 a, b;               // per kind (see MobSync.cpp)
    };
    const int TOTAL = 24;      // 2 sheep + 6 animals + 16 hostiles

    int exportViews(View* out, int max, float baseX, float baseZ, float range);   // host
    void importViews(const View* v, int n, float baseX, float baseZ);             // guest (mobs not listed disappear)
    void puppetTick();                                                             // guest, 20 Hz
    void clear();                                                                  // guest: no puppets
}

#endif
