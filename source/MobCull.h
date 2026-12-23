#ifndef MOBCULL_H
#define MOBCULL_H

#include <math.h>
#include <nds.h>

// Mob performance helpers shared by SheepManager, AnimalManager and HostileManager (header only, no new globals in other headers).
//  - Draw culling: main.cpp calls MobCull::set() once per rendered frame with the eye position and the look direction; the managers skip mobs that are
//    beyond the render distance or outside the camera cone, before computing their light or touching the GPU.
//  - Far AI throttling: mobs farther than FAR_DIST from the player only run their AI every other 20 Hz tick (alternating by slot index), so the cost of
//    distant mobs is halved. On a skipped tick the interpolation state is frozen so they do not jitter.
namespace MobCull {
    struct State { float x, y, z, lx, ly, lz, maxDist2; bool valid; };
    inline State& state() { static State s = { 0, 0, 0, 0, 0, -1, 0, false }; return s; }

    // (x, y, z): the eye; (lx, ly, lz): look direction (unit vector); maxDist: render distance in blocks
    inline void set(float x, float y, float z, float lx, float ly, float lz, float maxDist) {
        State& s = state();
        s.x = x; s.y = y; s.z = z; s.lx = lx; s.ly = ly; s.lz = lz; s.maxDist2 = maxDist * maxDist; s.valid = true;
    }

    // Is a sphere of radius r centred at (x, y, z) possibly on screen? Conservative: a cone of about 60 degrees around the view axis
    // (the DS field of view is 70 vertical, ~87 horizontal, ~100 on the diagonal) plus the radius as margin.
    // 1.1: the mobs are drawn before the terrain (main.cpp); once they (with the hand, the HUD and the player) fill this much of the GPU's
    // vertex and polygon memory (6144 / 2048 per frame), the rest are not drawn, so the terrain keeps at least half of it
    const int VERT_CAP = 3000, POLY_CAP = 1000;
    inline bool visible(float x, float y, float z, float r) {
        const State& s = state();
        if (!s.valid) return true;
        if (GFX_VERTEX_RAM_USAGE > VERT_CAP || GFX_POLYGON_RAM_USAGE > POLY_CAP) return false;
        const float dx = x - s.x, dy = y - s.y, dz = z - s.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > s.maxDist2 + 2.0f * r * sqrtf(s.maxDist2) + r * r) return false;   // beyond the render distance (plus the radius)
        if (d2 <= r * r * 4.0f) return true;                                            // touching the camera
        const float dot = dx * s.lx + dy * s.ly + dz * s.lz;
        if (dot < -r) return false;                                                     // behind the camera
        const float d = sqrtf(d2);
        return dot >= d * 0.5f - r * 1.5f;                                              // inside the cone (cos 60 = 0.5)
    }

    const double FAR_DIST2 = 16.0 * 16.0;   // beyond this (horizontal) distance the AI runs every other tick

    inline unsigned& tickCounter() { static unsigned t = 0; return t; }
    inline void nextTick() { ++tickCounter(); }

    // true if this mob should skip its AI on this tick
    // 1.2: the second player of a local multiplayer game, when the host keeps a window around it (ChunkManager::setGuestCenter): mobs
    // spawn around either player (alternating), despawn only far from both, and run at full rate near either one
    // 1.3: one anchor per guest (up to 3, multi games); second() = the first one
    struct Anchor { bool on; double x, y, z; };
    const int ANCHORS = 3;
    inline Anchor& anchorAt(int k) { static Anchor a[ANCHORS] = {}; return a[k >= 0 && k < ANCHORS ? k : 0]; }
    inline Anchor& second() { return anchorAt(0); }
    // The spawn centre of this attempt: the player (px, py, pz) and the anchors that are on, in turn
    inline void spawnCentre(float& px, float& py, float& pz) {
        static int turn = 0;
        int on[ANCHORS], n = 0;
        for (int k = 0; k < ANCHORS; k++) if (anchorAt(k).on) on[n++] = k;
        turn = (turn + 1) % (n + 1);
        if (turn == 0) return;   // the player's turn
        const Anchor& a = anchorAt(on[turn - 1]);
        px = (float)a.x; py = (float)a.y; pz = (float)a.z;
    }
    // Despawning: far (far(cx, cz) true, by chunk) from every anchor that is on (the player is tested by the caller)
    template <class F>
    inline bool farFromAnchors(F far) {
        for (int k = 0; k < ANCHORS; k++) {
            const Anchor& a = anchorAt(k);
            if (!a.on) continue;
            if (!far((int)floor((a.x + 4.0) / 8.0), (int)floor((a.z + 4.0) / 8.0))) return false;
        }
        return true;
    }

    inline bool skipFar(double mx, double mz, double px, double pz, int slot) {
        const double dx = mx - px, dz = mz - pz;
        if (dx * dx + dz * dz <= FAR_DIST2) return false;
        for (int k = 0; k < ANCHORS; k++) {
            const Anchor& a = anchorAt(k);
            if (a.on) { const double ax = mx - a.x, az = mz - a.z; if (ax * ax + az * az <= FAR_DIST2) return false; }
        }
        return ((tickCounter() + (unsigned)slot) & 1u) != 0;
    }

    // A skipped tick: the drawing interpolates from prev to current, so prev is set to current (no jitter, no repeated step)
    template <class T>
    inline void freeze(T& a) {
        a.prevX = a.x; a.prevY = a.y; a.prevZ = a.z;
        a.prevYaw = a.yaw; a.prevPitch = a.pitch; a.prevBodyYaw = a.bodyYaw;
        a.prevLimbSwingAmount = a.limbSwingAmount;
    }
}

#endif
