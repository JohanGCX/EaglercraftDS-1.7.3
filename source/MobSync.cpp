#include "MobSync.h"
#include "SheepManager.h"
#include "AnimalManager.h"
#include "HostileManager.h"
#include "SheepData.h"
#include "AnimalData.h"
#include "HostileData.h"
#include "HostileAI.h"
#include <math.h>
#include <string.h>

// Per kind, a and b: sheep fleece colour / sheared; pig saddled; chicken on the ground; creeper fuse (0..30) / charged; slime size /
// squish (+100, in hundredths); ghast attack counter; wolf sitting 1 | angry 2 | tamed 4 / head tilt (0..255); squid tentacles (x 80) /
// body pitch (256 steps).

namespace {
    using namespace MobSync;
    const int SHEEP_N = SheepManager::MAX_SHEEP, ANIMAL_BASE = SheepManager::ANIMAL_BASE, HOSTILE_BASE = SheepManager::HOSTILE_BASE;

    struct Target { bool has; float x, y, z, yaw, body, pitch; u8 a, b; };
    Target s_t[TOTAL];

    float wrap180(float a) { while (a >= 180.0f) a -= 360.0f; while (a < -180.0f) a += 360.0f; return a; }
    u8 angle8(float deg) { return (u8)(int)floorf(wrap180(deg) * (256.0f / 360.0f)); }
    float angleOf(u8 v) { return wrap180((float)(s8)v * (360.0f / 256.0f)); }

    // The fields every mob struct shares (Sheep, Animal, Mob)
    template <class E> void viewCommon(const E& e, View& v, float bx, float bz) {
        v.x = (s16)((e.x - bx) * 32.0); v.y = (s16)(e.y * 32.0); v.z = (s16)((e.z - bz) * 32.0);
        v.yaw = angle8(e.yaw); v.body = angle8(e.bodyYaw);
        float p = e.pitch; if (p > 127.0f) p = 127.0f; if (p < -127.0f) p = -127.0f;
        v.pitch = (s8)p;
        v.hurt = (u8)((e.hs.hurtTime > 15 ? 15 : e.hs.hurtTime) | (e.fire > 0 ? 0x80 : 0));
        v.death = (u8)(e.hs.deathTime > 255 ? 255 : e.hs.deathTime);
        v.a = v.b = 0;
    }

    template <class E> bool inRange(const E& e, float bx, float bz, float r) {
        const double dx = e.x - bx, dz = e.z - bz;
        return dx > -r && dx < r && dz > -r && dz < r;
    }

    template <class E> void setCommon(E& e, const View& v, const Target& t, bool fresh) {
        if (fresh) {
            e.x = e.prevX = t.x; e.y = e.prevY = t.y; e.z = e.prevZ = t.z;
            e.yaw = e.prevYaw = t.yaw; e.bodyYaw = e.prevBodyYaw = t.body; e.pitch = e.prevPitch = t.pitch;
        }
        e.active = true;
        e.hs.hurtTime = v.hurt & 15;
        e.fire = (v.hurt & 0x80) ? 20 : 0;
        e.hs.deathTime = v.death;
        e.hs.dead = v.death > 0;
        if (v.death > 0) e.hs.health = 0;
        else if (e.hs.health <= 0) e.hs.health = 1;
    }

    // 20 Hz: halfway to the last position the host sent, and the legs swing with what was walked (EntityLiving.onUpdate)
    template <class E> void stepCommon(E& e, const Target& t) {
        e.prevX = e.x; e.prevY = e.y; e.prevZ = e.z;
        e.prevYaw = e.yaw; e.prevBodyYaw = e.bodyYaw; e.prevPitch = e.pitch;
        const double dx = t.x - e.x, dy = t.y - e.y, dz = t.z - e.z;
        if (dx * dx + dy * dy + dz * dz > 16.0) { e.x = e.prevX = t.x; e.y = e.prevY = t.y; e.z = e.prevZ = t.z; }   // a jump: no sliding
        else { e.x += dx * 0.5; e.y += dy * 0.5; e.z += dz * 0.5; }
        e.yaw += wrap180(t.yaw - e.yaw) * 0.5f;
        e.bodyYaw += wrap180(t.body - e.bodyYaw) * 0.5f;
        e.pitch += (t.pitch - e.pitch) * 0.5f;
        const double mx = e.x - e.prevX, mz = e.z - e.prevZ;
        float f = (float)sqrt(mx * mx + mz * mz) * 4.0f;
        if (f > 1.0f) f = 1.0f;
        e.prevLimbSwingAmount = e.limbSwingAmount;
        e.limbSwingAmount += (f - e.limbSwingAmount) * 0.4f;
        e.limbSwing += e.limbSwingAmount;
        e.ticksExisted++;
    }
}

int MobSync::exportViews(View* out, int max, float bx, float bz, float r) {
    int n = 0;
    Sheep* sh = SheepManager::sheepArray();
    for (int i = 0; i < SHEEP_N && n < max; i++) {
        const Sheep& s = sh[i];
        if (!s.active || !inRange(s, bx, bz, r)) continue;
        View& v = out[n++];
        viewCommon(s, v, bx, bz);
        v.idx = (u8)i; v.kind = 200;
        v.a = (u8)s.fleeceColor; v.b = s.sheared ? 1 : 0;
    }
    Animal* an = AnimalManager::animalArray();
    for (int i = 0; i < AnimalManager::MAX_ANIMALS && n < max; i++) {
        const Animal& a = an[i];
        if (!a.active || !inRange(a, bx, bz, r)) continue;
        View& v = out[n++];
        viewCommon(a, v, bx, bz);
        v.idx = (u8)(ANIMAL_BASE + i); v.kind = (u8)a.kind;
        v.a = a.kind == KIND_PIG ? (a.saddled ? 1 : 0) : (a.onGround ? 1 : 0);
    }
    Mob* mb = HostileManager::mobArray();
    for (int i = 0; i < HostileManager::MAX_MOBS && n < max; i++) {
        const Mob& m = mb[i];
        if (!m.active || !inRange(m, bx, bz, r)) continue;
        View& v = out[n++];
        viewCommon(m, v, bx, bz);
        v.idx = (u8)(HOSTILE_BASE + i); v.kind = (u8)(100 + m.hkind);
        switch (m.hkind) {
        case H_CREEPER: v.a = (u8)(m.ignite < 0 ? 0 : m.ignite > 255 ? 255 : m.ignite); v.b = m.powered ? 1 : 0; break;
        case H_SLIME: { v.a = (u8)m.slimeSize; int q = (int)(m.squish * 100.0f) + 100; v.b = (u8)(q < 0 ? 0 : q > 255 ? 255 : q); break; }
        case H_GHAST: v.a = (u8)(m.attackCounter < 0 ? 0 : m.attackCounter > 255 ? 255 : m.attackCounter); break;
        case H_WOLF: { v.a = (u8)((m.sitting ? 1 : 0) | (m.angry ? 2 : 0) | (m.tamed ? 4 : 0)); int q = (int)(m.interest * 255.0f); v.b = (u8)(q < 0 ? 0 : q > 255 ? 255 : q); break; }
        case H_SQUID: { int q = (int)(m.sqTent * 80.0f); v.a = (u8)(q < 0 ? 0 : q > 255 ? 255 : q); v.b = angle8(m.sqPitch); break; }
        default: break;
        }
    }
    return n;
}

void MobSync::importViews(const View* views, int n, float bx, float bz) {
    bool seen[TOTAL] = {};
    Sheep* sh = SheepManager::sheepArray();
    Animal* an = AnimalManager::animalArray();
    Mob* mb = HostileManager::mobArray();
    for (int k = 0; k < n; k++) {
        const View& v = views[k];
        if (v.idx >= TOTAL) continue;
        Target& t = s_t[v.idx];
        t.x = bx + v.x / 32.0f; t.y = v.y / 32.0f; t.z = bz + v.z / 32.0f;
        t.yaw = angleOf(v.yaw); t.body = angleOf(v.body); t.pitch = (float)v.pitch;
        t.a = v.a; t.b = v.b;
        seen[v.idx] = true;
        if (v.idx < SHEEP_N) {
            if (v.kind != 200) continue;
            Sheep& s = sh[v.idx];
            const bool fresh = !s.active || !t.has;
            if (!s.active) s = Sheep();
            setCommon(s, v, t, fresh);
            s.fleeceColor = v.a & 15; s.sheared = v.b != 0;
        } else if (v.idx < HOSTILE_BASE) {
            if (v.kind > KIND_CHICKEN) continue;
            Animal& a = an[v.idx - ANIMAL_BASE];
            bool fresh = !a.active || !t.has || a.kind != v.kind;
            if (fresh) {   // AnimalManager's setup of each kind
                a = Animal();
                a.kind = v.kind;
                if (v.kind == KIND_COW) { a.width = 0.9; a.height = 1.3; }
                else if (v.kind == KIND_PIG) { a.width = 0.9; a.height = 0.9; }
                else { a.width = 0.3; a.height = 0.4; a.hs.health = a.hs.prevHealth = 4; }
            }
            setCommon(a, v, t, fresh);
            if (v.kind == KIND_PIG) a.saddled = v.a != 0; else a.onGround = v.a != 0;
        } else {
            if (v.kind < 100 || v.kind >= 100 + H_KIND_COUNT) continue;
            Mob& m = mb[v.idx - HOSTILE_BASE];
            const int hk = v.kind - 100;
            const int size = hk == H_SLIME ? (v.a ? v.a : 1) : 1;
            const bool fresh = !m.active || !t.has || m.hkind != hk || (hk == H_SLIME && m.slimeSize != size);
            if (fresh) HostileAI::setup(m, hk, size);
            setCommon(m, v, t, fresh);
            if (hk == H_CREEPER) m.powered = v.b != 0;
            if (hk == H_WOLF) { m.sitting = (v.a & 1) != 0; m.angry = (v.a & 2) != 0; m.tamed = (v.a & 4) != 0; }
        }
        t.has = true;
    }
    for (int i = 0; i < TOTAL; i++) {
        if (seen[i]) continue;
        s_t[i].has = false;
        if (i < SHEEP_N) sh[i].active = false;
        else if (i < HOSTILE_BASE) an[i - ANIMAL_BASE].active = false;
        else mb[i - HOSTILE_BASE].active = false;
    }
}

void MobSync::puppetTick() {
    Sheep* sh = SheepManager::sheepArray();
    for (int i = 0; i < SHEEP_N; i++) if (sh[i].active && s_t[i].has) stepCommon(sh[i], s_t[i]);
    Animal* an = AnimalManager::animalArray();
    for (int i = 0; i < AnimalManager::MAX_ANIMALS; i++) {
        Animal& a = an[i];
        const Target& t = s_t[ANIMAL_BASE + i];
        if (!a.active || !t.has) continue;
        stepCommon(a, t);
        if (a.kind == KIND_CHICKEN) {   // EntityChicken.onLivingUpdate: the wings flap while it is in the air
            a.wingPrevPhase = a.wingPhase;
            a.wingPrevDest = a.wingDest;
            a.wingDest += (a.onGround ? -1.0f : 4.0f) * 0.3f;
            if (a.wingDest < 0.0f) a.wingDest = 0.0f;
            if (a.wingDest > 1.0f) a.wingDest = 1.0f;
            if (!a.onGround && a.wingSpeed < 1.0f) a.wingSpeed = 1.0f;
            a.wingSpeed *= 0.9f;
            a.wingPhase += a.wingSpeed * 2.0f;
        }
    }
    Mob* mb = HostileManager::mobArray();
    for (int i = 0; i < HostileManager::MAX_MOBS; i++) {
        Mob& m = mb[i];
        const Target& t = s_t[HOSTILE_BASE + i];
        if (!m.active || !t.has) continue;
        stepCommon(m, t);
        m.prevSquish = m.squish; m.prevAttackCounter = m.attackCounter; m.prevInterest = m.interest;
        m.sqPrevPitch = m.sqPitch; m.sqPrevRoll = m.sqRoll; m.sqPrevTent = m.sqTent;
        m.lastIgnite = m.ignite;
        switch (m.hkind) {
        case H_CREEPER: m.ignite = t.a; break;
        case H_SLIME: m.squish = ((int)t.b - 100) / 100.0f; break;
        case H_GHAST: m.attackCounter = t.a; break;
        case H_WOLF: m.interest = t.b / 255.0f; break;
        case H_SQUID: m.sqTent = t.a / 80.0f; m.sqPitch = angleOf(t.b); break;
        default: break;
        }
    }
}

void MobSync::clear() {
    for (int i = 0; i < TOTAL; i++) s_t[i].has = false;
}
