#ifndef MOBPROF_H
#define MOBPROF_H

#include "Profiler.h"

// 1.1: where the mob tick goes. The A*, the line-of-sight rays and the collision moves add their time here; SheepManager::tick prints
// the totals of one tick in the label of its profiler step ("t mobs ...", shown on the debug screen and in spikes.txt) and clears them.
// MOB_PROF 1 turns the measuring on again (it was used to tune the mobs for 1.1; off it costs nothing and the step is "t mobs")
#ifndef MOB_PROF
#define MOB_PROF 0
#endif

namespace MobProf {
    struct Counters { u32 path, pathN, ray, rayN, move, moveN, hAi, hN, hSpawn; u32 q[4]; };   // hAi: hostile AI loop, hN: hostiles run, hSpawn: spawning + projectiles + explosions
    inline Counters& c() { static Counters x = {}; return x; }
#if MOB_PROF
    struct Scope {
        u32* ticks; u32* calls; u32 start;
        Scope(u32& t, u32& n) : ticks(&t), calls(&n), start(Prof::now()) {}
        ~Scope() { *ticks += Prof::now() - start; ++*calls; }
    };
#else
    struct Scope { Scope(u32&, u32&) {} };
#endif
}

#endif
