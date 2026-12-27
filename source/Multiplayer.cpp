#include "Multiplayer.h"
#include "Net.h"
#include "Chunk.h"
#include "ChunkManager.h"
#include "Options.h"
#include "WorldConfig.h"
#include "DroppedItem.h"
#include "ChestStore.h"
#include "Inventory.h"
#include "MobSync.h"
#include "WorldSave.h"
#include "Weather.h"
#include "Furnace.h"
#include <sys/stat.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <new>

namespace {

// ---- messages (first byte; 0xF0..0xFF belong to Net's handshake) ----
enum : u8 { M_WORLD = 1, M_BLOCKS = 2, M_CHECK = 3, M_BYE = 4, M_HIT = 5, M_DROP = 6, M_PICKUP = 7, M_GIVE = 8,
            M_CONT_REQ = 9, M_CONT_DATA = 10, M_CONT_CLOSE = 11, M_CONT_BREAK = 12, M_MOB_HIT = 13, M_INV = 14, M_INV_END = 15,
            M_BOLT = 16, M_FURN_REQ = 17, M_FURN = 18, M_MOB_USE = 19, M_MOB_RESULT = 20, M_OP = 21, M_OP_REQ = 22, M_RIDE = 23, M_TRAVEL = 24,
            M_PLAYERS = 25 };   // 1.3 multi games: [kind][slot 1..3][name...] (empty = nobody), host -> guests
struct __attribute__((packed)) MBolt { u8 kind; s8 dim; s32 gx; s16 gy; s32 gz; };
struct __attribute__((packed)) FState { u8 type[3], count[3]; s16 dur[3]; s16 burn, burnMax, cook; };
struct __attribute__((packed)) MFurn { u8 kind; s8 dim; s32 gx; s16 gy; s32 gz; FState st; };
struct __attribute__((packed)) MMobUse { u8 kind, idx, held, slot; };   // M_MOB_USE; M_MOB_RESULT: kind, slot, held, bits
// M_INV: [kind][first slot][n] then n x {type, count, durability s16}; M_INV_END: [kind][health]. Both directions (see PlayerData).
const int INV_SLOTS = 40, INV_HDR = 3, INV_MAX = (Net::MSG_MAX - INV_HDR) / 4;
struct __attribute__((packed)) MMobHit { u8 kind, idx, damage, pad; float fromX, fromZ; };
struct __attribute__((packed)) MDrop { u8 kind; s8 dim; u8 type, count; s16 durability; u8 delay, pad; float x, y, z, vx, vy, vz; };
struct __attribute__((packed)) MPickup { u8 kind, idx, type, pad; float x, z; };
struct __attribute__((packed)) MGive { u8 kind, type, count, pad; s16 durability; };
struct __attribute__((packed)) MCell { u8 kind; s8 dim; s32 gx; s16 gy; s32 gz; };   // M_CONT_REQ, M_CONT_BREAK
// M_CONT_DATA: MCell header (kind M_CONT_DATA), then [first slot][n], then n x {type, count, durability u16}
const int CONT_HDR = (int)sizeof(MCell) + 2, CONT_MAX = (Net::MSG_MAX - CONT_HDR) / 4;
// Snapshot (Net::sendSnapshot): [magic][seq][kind SNAP_ITEMS][n][baseX s32][baseZ s32] then n x {idx, type, count, x s16, y s16, z s16}
// with x, z in 1/32 block from (baseX, baseZ) and y in 1/32 block
const u8 SNAP_ITEMS = 1, SNAP_MOBS = 2;   // SNAP_MOBS: same header, then n x MobSync::View
const int SNAP_HDR = 12, SNAP_ITEM = 9;
const int MAX_ITEMS = 64;   // main.cpp's MAX_DROPPED_ITEMS
const int SNAPSHOT_EVERY = 6;   // iterations (10 per second)
const u8 STATE_KIND = 0x51;
const u8 REC_CHUNK = 0xC1;                 // bulk stream record: [REC_CHUNK][dim][cx s32][cz s32] then PackBits up to RAW bytes
const int REC_HDR = 10;
const int RAW = Chunk::RAW_BLOCKS + Chunk::RAW_META;   // 12288: the chunk file's content
const u8 TOKEN_ABORT = 0x7F;               // PackBits header: 0..126 = literal of h + 1 bytes, 0x80..0xFF = run of (h & 127) + 3, 0x7F = abort

struct __attribute__((packed)) PState { u8 kind; s8 dim; u8 flags; u8 held; float x, y, z; s16 yaw, pitch; u32 time; u8 swing, pad; u16 armor; u8 rain, thunder; };
enum : u8 { PF_SNEAK = 1, PF_LOADING = 2, PF_HURT = 4, PF_DEAD = 8, PF_ASLEEP = 16, PF_RIDING = 32, PF_KEEPINV = 64, PF_PORTAL = 128 };   // PF_KEEPINV: the host's Keep Inventory
const u8 PAD_RESPAWN_WAIT = 0x80;   // PState.pad: bits 0-2 bed direction + 1, bit 7 waiting to respawn (dead in the Nether)
const u8 PAD_DSI = 0x08, PAD_DSI_MODE = 0x10, PAD_WIDE = 0x20;   // this console is a DSi; (host) dsi chunk mode for both; (host) guest window
const u8 PAD_FAST_MODE = 0x40;                                  // (host) fast chunk mode for both (free game on a DS host)   // PState.pad: bed direction + 1, 0 = not in a bed
struct __attribute__((packed)) MHit { u8 kind, damage, flags, pad; float fromX, fromZ, kx, ky, kz; };   // flags: 1 mob, 2 explosion
const int HIT_QUEUE = 4;
Mp::Hit s_hits[HIT_QUEUE]; int s_hitCount = 0;
struct MobHit { int idx, damage; float fromX, fromZ; };
MobHit s_mobHits[4]; int s_mobHitCount = 0;
struct __attribute__((packed)) MWorld { u8 kind; s8 dim; u8 terrainGen; u8 spawnSet; u32 seed, time; float x, y, z, yaw, spawnX, spawnZ; };
struct __attribute__((packed)) MCheck { u8 kind; s8 dim; s32 cx, cz; u32 sum; };
// M_BLOCKS: [kind][dim][cx s32][cz s32][n] then n x {x << 4 | z, y, type, meta}
const int BLOCKS_HDR = 11, BLOCKS_MAX = (Net::MSG_MAX - BLOCKS_HDR) / 4;

const int DIRTY = 256, LOG = 64, GCHECKS = 48, HCHECKS = 32, SENDQ = 24, WIN = 400;

struct Cell { s32 gx, gz; s16 gy; u8 used, pad; };
struct LogE { s32 gx, gz; u8 gy, type, meta, pad; u32 frame; };
struct GCheck { s32 cx, cz; u32 frame; };
struct HCheck { s32 cx, cz; u32 sum; u8 used; };
struct CRef { s32 cx, cz; };

struct Watch { bool used; s32 gx, gz; s16 gy; ChestSlot slot[ChestStore::SLOTS]; };
struct Give { u8 type, count; s16 durability; };

struct Data {
    Cell dirty[DIRTY];
    // items
    DroppedItem mirror[MAX_ITEMS];      // guest: the host's items
    u32 pickupAsked[MAX_ITEMS];         // guest: frame of the last request for each
    Give gives[8]; int giveCount;       // guest
    // containers
    Watch watch[2];
    bool contRefresh;                   // guest
    s32 breaks[4][3]; int breakCount;   // host
    // guest
    LogE log[LOG]; int logHead; u32 logCount;
    GCheck gchecks[GCHECKS]; int gcheckNext;
    int decState, hdrLen, decPos, decRemain; u8 hdr[REC_HDR]; u8 runByte;
    s32 decCx, decCz; Chunk* decTarget; bool decValid;
    u32 lastBulkFrame;
    Mp::WorldInfo info; bool infoReady;
    // host
    HCheck hchecks[HCHECKS];
    CRef sendq[SENDQ]; int sendCount;
    bool encActive, encLive, encEof; s32 encCx, encCz; int encPos; FILE* encFile; int winStart, winLen; u8 win[WIN];
    u32 chunksSent;
    u8 snapSeq;
    // guest data (phase 5)
    Mp::PlayerData inv;       // host: the guest's latest; guest: what the host sent at join
    // furnace open by the guest (both consoles watch it)
    bool fwUsed; s32 fwX, fwZ; s16 fwY; FState fwLast;
    // mob interactions
    u8 mobUse[4][3]; int mobUseN;       // host: idx, held, slot
    u8 mobRes[4][3]; int mobResN;       // guest: slot, held, bits
    bool invValid, invReady;  // host: a complete copy arrived; guest: takeInventory has something
    u32 invHash;              // guest: what was sent last
};

DroppedItem* s_items = nullptr;
int s_itemCount = 0;

Mp::Role s_role = Mp::NONE;
Data* s_d = nullptr;
bool s_guestIn = false;          // host: a guest is linked
bool s_guestOp = false;          // host: it has OP
int s_worldReq = 0;              // host: a Rain or Time request from an OP guest
int s_guestRide = -1;            // host: the mob the guest rides
int s_travelDim = 99;            // guest: the host travelled there (99 = nothing pending)
bool s_wide = false, s_dsiMode = false, s_fastMode = false;   // host
bool s_free = false;                       // host: the players may go apart
bool s_waitUnlink = false;       // host: the guest said goodbye; its link has not timed out yet
bool s_applyingRemote = false;   // cells being set from the other console: not sent back
bool s_suppress = false; s32 s_supX = 0, s_supZ = 0; int s_supY = 0;
u32 s_frame = 0;
char s_peerName[17] = "";
PState s_peer; bool s_peerValid = false;
float s_lastTickX = 0.0f, s_lastTickZ = 0.0f; bool s_tickValid = false;
ChunkManager* s_cm = nullptr;
int s_dim = 0;

// 1.3: a multi host (3-4 players, Net::multi) keeps one context per guest; the host code below works on the selected one (the same
// statics as the 2-player mode), Mp::update runs it once per guest. Context 0 stays selected between updates.
const int MAXG = 3;
struct Ctx {
    Data* d;
    bool guestIn, guestOp, waitUnlink, peerValid, tickValid;
    int worldReq, guestRide;
    char peerName[17];
    PState peer;
    float lastTickX, lastTickZ;
    u8 namesVer;
};
Ctx s_ctx[MAXG];
int s_cur = 0;
bool s_multiHost = false;
u8 s_namesVer = 1;
char s_slotNames[4][17];   // guest of a multi game: the names of slots 1..3 (from M_PLAYERS); slot 0 = s_peerName
char s_joinQ[4][17];       // 1.2: names for the chat's "joined the game" (popJoined)
int s_joinN = 0;
void pushJoined(const char* name) { if (name && name[0] && s_joinN < 4) snprintf(s_joinQ[s_joinN++], sizeof(s_joinQ[0]), "%s", name); }

void saveCtx() {
    Ctx& c = s_ctx[s_cur];
    c.d = s_d; c.guestIn = s_guestIn; c.guestOp = s_guestOp; c.waitUnlink = s_waitUnlink; c.peerValid = s_peerValid; c.tickValid = s_tickValid;
    c.worldReq = s_worldReq; c.guestRide = s_guestRide;
    memcpy(c.peerName, s_peerName, sizeof(c.peerName));
    c.peer = s_peer; c.lastTickX = s_lastTickX; c.lastTickZ = s_lastTickZ;
}

void loadCtx(int g) {
    const Ctx& c = s_ctx[g];
    s_d = c.d; s_guestIn = c.guestIn; s_guestOp = c.guestOp; s_waitUnlink = c.waitUnlink; s_peerValid = c.peerValid; s_tickValid = c.tickValid;
    s_worldReq = c.worldReq; s_guestRide = c.guestRide;
    memcpy(s_peerName, c.peerName, sizeof(s_peerName));
    s_peer = c.peer; s_lastTickX = c.lastTickX; s_lastTickZ = c.lastTickZ;
    s_cur = g;
    Net::selectGuest(g);
}

void selectCtx(int g) {
    if (!s_multiHost || g == s_cur) return;
    saveCtx();
    loadCtx(g);
}

int ctxCount() { return s_multiHost ? Net::maxGuests() : 1; }

inline s32 floorDiv8(s32 v) { return v >> 3; }   // arithmetic shift = floor for 8 x 8 chunks
static_assert(WorldConfig::SIZE_X == 8 && WorldConfig::SIZE_Z == 8, "Multiplayer.cpp assumes 8 x 8 chunks");

void putS32(u8* p, s32 v) { memcpy(p, &v, 4); }
s32 getS32(const u8* p) { s32 v; memcpy(&v, p, 4); return v; }

// ---- changed cells waiting to be sent (open addressing; a cell is in at most once while waiting) ----
void queueSend(s32 cx, s32 cz);

void editHookOne(int gx, int gy, int gz);

void editHook(int gx, int gy, int gz) {
    if (!s_d || s_applyingRemote) return;
    const bool suppressed = s_suppress && gx == s_supX && gy == s_supY && gz == s_supZ;   // a guest's own change being applied here
    if (s_multiHost) {   // 1.3: the change goes to every guest, but not back to the one it came from
        // 1.2.1: a suppressed cell is skipped only for the guest that sent it (the context selected while its messages are handled).
        // Before, the early return above dropped it for every guest: a guest's block changes reached the host but not the other guests
        // (only their side effects did, or the whole chunk when a guest loaded it again).
        saveCtx();
        Data* keep = s_d;
        const int sender = suppressed ? s_cur : -1;
        for (int g = 0; g < ctxCount(); g++) {
            if (g == sender || !s_ctx[g].guestIn || !s_ctx[g].d) continue;
            s_d = s_ctx[g].d;
            editHookOne(gx, gy, gz);
        }
        s_d = keep;
        return;
    }
    if (suppressed) return;   // 2-player mode: the only guest made this change
    if (s_role == Mp::HOST && !s_guestIn) return;
    editHookOne(gx, gy, gz);
}

void editHookOne(int gx, int gy, int gz) {
    u32 h = ((u32)gx * 73856093u) ^ ((u32)gy * 19349663u) ^ ((u32)gz * 83492791u);
    for (int k = 0; k < 16; k++) {
        Cell& c = s_d->dirty[(h + k) & (DIRTY - 1)];
        if (c.used) { if (c.gx == gx && c.gz == gz && c.gy == gy) return; continue; }
        c.gx = gx; c.gz = gz; c.gy = (s16)gy; c.used = 1;
        return;
    }
    // table full here: the host sends the whole chunk instead; the guest's change stays local (very rare: 256 cells waiting)
    if (s_role == Mp::HOST) queueSend(floorDiv8(gx), floorDiv8(gz));
}

// ---- host: chunks to send whole ----
void queueSend(s32 cx, s32 cz) {
    for (int i = 0; i < s_d->sendCount; i++) if (s_d->sendq[i].cx == cx && s_d->sendq[i].cz == cz) return;
    if (s_d->encActive && s_d->encCx == cx && s_d->encCz == cz && s_d->encPos == 0) return;
    if (s_d->sendCount >= SENDQ) return;
    s_d->sendq[s_d->sendCount].cx = cx;
    s_d->sendq[s_d->sendCount].cz = cz;
    s_d->sendCount++;
}

void encClose() {
    if (s_d->encFile) { fclose(s_d->encFile); s_d->encFile = nullptr; }
    s_d->encActive = false;
}

bool encOpenFile() {
    if (!s_cm->chunkFileMayExist(s_d->encCx, s_d->encCz)) return false;
    char path[96];
    Chunk::getSaveFilenameFor(s_d->encCx, s_d->encCz, s_cm->getSeed(), path);
    s_d->encFile = fopen(path, "rb");
    s_d->winStart = 0; s_d->winLen = 0; s_d->encEof = false;
    return s_d->encFile != nullptr;
}

// the source byte i (0..RAW-1) of the chunk being sent
inline u8 encByte(const Chunk* c, int i) {
    if (c) return i < Chunk::RAW_BLOCKS ? c->rawBlocks()[i] : c->rawMeta()[i - Chunk::RAW_BLOCKS];
    const int k = i - s_d->winStart;
    return (k >= 0 && k < s_d->winLen) ? s_d->win[k] : 0;   // past the end of an old file (no metadata): 0
}

// PackBits tokens from encPos into out (at most cap bytes); returns the bytes written
int encodeSome(const Chunk* c, u8* out, int cap) {
    Data& d = *s_d;
    int w = 0;
    while (d.encPos < RAW && w + 129 <= cap) {
        const int p = d.encPos;
        if (!c && p + 130 > d.winStart + d.winLen && !d.encEof) {   // the file window must cover the token's look-ahead
            fseek(d.encFile, p, SEEK_SET);
            d.winStart = p;
            d.winLen = (int)fread(d.win, 1, WIN, d.encFile);
            if (d.winLen < WIN) d.encEof = true;
        }
        const u8 v = encByte(c, p);
        int run = 1;
        while (run < 130 && p + run < RAW && encByte(c, p + run) == v) run++;
        if (run >= 3) {
            out[w++] = (u8)(0x80 | (run - 3));
            out[w++] = v;
            d.encPos += run;
            continue;
        }
        int n = 0;
        while (n < 127 && p + n < RAW) {
            if (p + n + 2 < RAW && encByte(c, p + n) == encByte(c, p + n + 1) && encByte(c, p + n) == encByte(c, p + n + 2)) break;
            n++;
        }
        if (n == 0) n = 1;
        out[w++] = (u8)(n - 1);
        for (int k = 0; k < n; k++) out[w++] = encByte(c, p + k);
        d.encPos += n;
    }
    return w;
}

void hostEncode() {
    Data& d = *s_d;
    u8 out[300];
    for (int guard = 0; guard < 8; guard++) {
        if (!d.encActive) {
            if (d.sendCount == 0 || Net::bulkSpace() < REC_HDR + 300) return;
            d.encCx = d.sendq[0].cx; d.encCz = d.sendq[0].cz;
            for (int i = 1; i < d.sendCount; i++) d.sendq[i - 1] = d.sendq[i];
            d.sendCount--;
            d.encPos = 0;
            Chunk* c = s_cm->findChunkAnywhere(d.encCx, d.encCz);
            d.encLive = c && c->isGenerationComplete();
            if (!d.encLive && !encOpenFile()) continue;   // neither loaded nor saved: the guest's generated chunk is already right
            u8 h[REC_HDR];
            h[0] = REC_CHUNK; h[1] = (u8)(s8)s_dim;
            putS32(h + 2, d.encCx); putS32(h + 6, d.encCz);
            Net::bulkWrite(h, REC_HDR);
            d.encActive = true;
            d.chunksSent++;
        }
        if (Net::bulkSpace() < 300) return;
        const Chunk* src = nullptr;
        if (d.encLive) {
            Chunk* c = s_cm->findChunkAnywhere(d.encCx, d.encCz);
            if (c && c->isGenerationComplete()) src = c;
            else {   // it left the window (and the save queue) meanwhile: the rest comes from its file, if there is one
                d.encLive = false;
                if (!encOpenFile()) {
                    const u8 a = TOKEN_ABORT;
                    Net::bulkWrite(&a, 1);   // the guest drops the record and checks the chunk again later
                    encClose();
                    continue;
                }
            }
        }
        const int n = encodeSome(src, out, (int)sizeof(out));
        if (n > 0) Net::bulkWrite(out, n);
        if (d.encPos >= RAW) encClose();
        else return;   // one piece per iteration and chunk is plenty (the link sends at most 480 bytes per frame)
    }
}

// ---- guest: the bulk stream ----
void logEvent(s32 gx, int gy, s32 gz, u8 type, u8 meta) {
    LogE& e = s_d->log[s_d->logHead];
    e.gx = gx; e.gz = gz; e.gy = (u8)gy; e.type = type; e.meta = meta; e.frame = s_frame;
    s_d->logHead = (s_d->logHead + 1) % LOG;
    s_d->logCount++;
}

void applyQuiet(s32 gx, int gy, s32 gz, u8 type, u8 meta) {
    s_applyingRemote = true;
    Chunk::s_quietRemote = true;
    s_cm->applyCell(gx, gy, gz, (BlockType)type, meta, false);
    Chunk::s_quietRemote = false;
    s_applyingRemote = false;
}

void decodeFinished() {
    Data& d = *s_d;
    Chunk* t = d.decTarget;
    d.decTarget = nullptr;
    if (!t || !d.decValid) return;
    t->remoteDataApplied();
    s_cm->remoteChunkApplied(t);
    // host events for this chunk since its check was sent may be older or newer than the data: applied again, in order, the newest wins
    u32 since = 0;
    for (int i = 0; i < GCHECKS; i++)
        if (d.gchecks[i].cx == d.decCx && d.gchecks[i].cz == d.decCz && d.gchecks[i].frame > since) since = d.gchecks[i].frame;
    const int count = d.logCount < (u32)LOG ? (int)d.logCount : LOG;
    const int first = (d.logHead - count + LOG) % LOG;
    if (count == LOG && d.log[first].frame > since) t->netFlag = 0;   // the log may have lost some of them: check the chunk again
    for (int k = 0; k < count; k++) {
        const LogE& e = d.log[(first + k) % LOG];
        if (e.frame < since || floorDiv8(e.gx) != d.decCx || floorDiv8(e.gz) != d.decCz) continue;
        applyQuiet(e.gx, e.gy, e.gz, e.type, e.meta);
    }
}

inline void decPut(u8 b) {
    Data& d = *s_d;
    if (d.decTarget && d.decValid) {
        if (d.decPos < Chunk::RAW_BLOCKS) d.decTarget->rawBlocks()[d.decPos] = b;
        else d.decTarget->rawMeta()[d.decPos - Chunk::RAW_BLOCKS] = b;
    }
    d.decPos++;
}

void decodeBulk() {
    Data& d = *s_d;
    if (d.decTarget && s_cm->getChunkByChunkCoord(d.decCx, d.decCz) != d.decTarget) d.decValid = false;   // unloaded meanwhile
    u8 buf[256];
    int n;
    while ((n = Net::bulkRead(buf, sizeof(buf))) > 0) {
        d.lastBulkFrame = s_frame;
        for (int i = 0; i < n; i++) {
            const u8 b = buf[i];
            switch (d.decState) {
            case 0:   // record kind
                if (b == REC_CHUNK) { d.hdr[0] = b; d.hdrLen = 1; d.decState = 1; }
                break;
            case 1:   // record header
                d.hdr[d.hdrLen++] = b;
                if (d.hdrLen == REC_HDR) {
                    d.decCx = getS32(d.hdr + 2); d.decCz = getS32(d.hdr + 6);
                    d.decPos = 0;
                    Chunk* c = (s8)d.hdr[1] == s_dim ? s_cm->getChunkByChunkCoord(d.decCx, d.decCz) : nullptr;
                    d.decTarget = (c && c->isGenerationComplete()) ? c : nullptr;
                    d.decValid = d.decTarget != nullptr;
                    d.decState = 2;
                }
                break;
            case 2: {  // token header
                int len;
                if (b == TOKEN_ABORT) len = -1;
                else len = b < 0x80 ? b + 1 : (b & 0x7F) + 3;
                if (len < 0 || d.decPos + len > RAW) {   // aborted (or broken): the chunk is checked again when it is loaded next
                    if (d.decTarget) d.decTarget->netFlag = 0;
                    d.decTarget = nullptr;
                    d.decState = 0;
                    break;
                }
                d.decRemain = len;
                d.decState = b < 0x80 ? 3 : 4;
                break;
            }
            case 3:   // literal bytes
                decPut(b);
                if (--d.decRemain == 0) d.decState = 2;
                break;
            case 4:   // run byte
                for (int k = 0; k < d.decRemain; k++) decPut(b);
                d.decRemain = 0;
                d.decState = 2;
                break;
            }
            if (d.decState == 2 && d.decPos >= RAW) { decodeFinished(); d.decState = 0; }
        }
    }
}

// ---- messages ----
void sendDirty() {
    Data& d = *s_d;
    s32 gcx = 0, gcz = 0;
    const bool filter = s_role == Mp::HOST && s_peerValid && s_peer.dim == s_dim;
    if (filter) {
        gcx = floorDiv8((s32)floorf(s_peer.x + 4.0f));   // world -> global cell -> chunk
        gcz = floorDiv8((s32)floorf(s_peer.z + 4.0f));
    }
    for (int m = 0; m < 3 && Net::outPending() < 10; m++) {
        int first = -1;
        for (int i = 0; i < DIRTY; i++) if (d.dirty[i].used) { first = i; break; }
        if (first < 0) return;
        const s32 cx = floorDiv8(d.dirty[first].gx), cz = floorDiv8(d.dirty[first].gz);
        const s32 gr = WorldConfig::viewRadius();   // the guest's window (both use the same chunk mode): 2 in ds, 5 in dsi
        if (filter && (cx - gcx > gr || gcx - cx > gr || cz - gcz > gr || gcz - cz > gr)) {   // outside the guest's window: it checks the chunk on load
            for (int i = 0; i < DIRTY; i++) if (d.dirty[i].used && floorDiv8(d.dirty[i].gx) == cx && floorDiv8(d.dirty[i].gz) == cz) d.dirty[i].used = 0;
            m--;
            continue;
        }
        Chunk* c = s_cm->findChunkAnywhere(cx, cz);
        if (!c || !c->isGenerationComplete()) {
            for (int i = 0; i < DIRTY; i++) if (d.dirty[i].used && floorDiv8(d.dirty[i].gx) == cx && floorDiv8(d.dirty[i].gz) == cz) d.dirty[i].used = 0;
            if (s_role == Mp::HOST) queueSend(cx, cz);
            continue;
        }
        u8 msg[Net::MSG_MAX];
        msg[0] = M_BLOCKS; msg[1] = (u8)(s8)s_dim;
        putS32(msg + 2, cx); putS32(msg + 6, cz);
        int n = 0, taken[BLOCKS_MAX];
        for (int i = 0; i < DIRTY && n < BLOCKS_MAX; i++) {
            const Cell& e = d.dirty[i];
            if (!e.used || floorDiv8(e.gx) != cx || floorDiv8(e.gz) != cz) continue;
            const int xi = e.gx - cx * 8, zi = e.gz - cz * 8;
            u8* q = msg + BLOCKS_HDR + n * 4;
            q[0] = (u8)((xi << 4) | zi);
            q[1] = (u8)e.gy;
            q[2] = (u8)c->getBlockType(xi, e.gy, zi);
            q[3] = (u8)c->getLiquidMeta(xi, e.gy, zi);
            taken[n++] = i;
        }
        msg[10] = (u8)n;
        if (!Net::send(msg, BLOCKS_HDR + n * 4)) return;   // the queue is full: next iteration
        for (int k = 0; k < n; k++) d.dirty[taken[k]].used = 0;
    }
}

void handleBlocks(const u8* m, int len) {
    if (len < BLOCKS_HDR || (s8)m[1] != s_dim) return;
    const s32 cx = getS32(m + 2), cz = getS32(m + 6);
    int n = m[10];
    if (BLOCKS_HDR + n * 4 > len) n = (len - BLOCKS_HDR) / 4;
    for (int k = 0; k < n; k++) {
        const u8* q = m + BLOCKS_HDR + k * 4;
        const s32 gx = cx * 8 + (q[0] >> 4), gz = cz * 8 + (q[0] & 15);
        const int gy = q[1];
        if (s_role == Mp::GUEST) {
            logEvent(gx, gy, gz, q[2], q[3]);
            applyQuiet(gx, gy, gz, q[2], q[3]);
        } else {
            // a change made by the guest: a world change here (neighbours react; what they change goes back as events), not echoed itself
            s_suppress = true; s_supX = gx; s_supY = gy; s_supZ = gz;
            const bool ok = s_cm->applyCell(gx, gy, gz, (BlockType)q[2], q[3], true);
            s_suppress = false;
            if (!ok) queueSend(cx, cz);   // not loaded here: the guest gets the chunk back as it is (when it was saved)
        }
    }
}

void handleCheck(const u8* m, int len) {
    if (len < (int)sizeof(MCheck)) return;
    MCheck c;
    memcpy(&c, m, sizeof(c));
    if (c.dim != s_dim) return;
    for (int i = 0; i < HCHECKS; i++) {
        HCheck& h = s_d->hchecks[i];
        if (h.used) continue;
        h.cx = c.cx; h.cz = c.cz; h.sum = c.sum; h.used = 1;
        return;
    }
    queueSend(c.cx, c.cz);   // no room to wait: just send it
}

void hostChecks() {
    int sums = 0;   // a checksum is ~3000 words: a few per iteration (a guest joining sends 25 at once)
    for (int i = 0; i < HCHECKS && sums < 6; i++) {
        HCheck& h = s_d->hchecks[i];
        if (!h.used) continue;
        Chunk* c = s_cm->findChunkAnywhere(h.cx, h.cz);
        if (c && !c->isGenerationComplete()) continue;   // still generating or loading here: later
        h.used = 0;
        if (c) { sums++; if (c->checksum() != h.sum) queueSend(h.cx, h.cz); }
        else if (s_cm->chunkFileMayExist(h.cx, h.cz)) queueSend(h.cx, h.cz);   // saved and not loaded: the file decides (none = generated, same)
    }
}

void guestChecks() {
    Data& d = *s_d;
    int sent = 0;
    for (int i = 0; i < s_cm->slotCount() && sent < 4 && Net::outPending() < 12; i++) {
        Chunk* c = s_cm->chunkInSlot(i);
        if (!c || c->netFlag || !c->isGenerationComplete()) continue;
        MCheck m;
        m.kind = M_CHECK; m.dim = (s8)s_dim; m.cx = c->getChunkX(); m.cz = c->getChunkZ(); m.sum = c->checksum();
        if (!Net::send(&m, sizeof(m))) return;
        c->netFlag = 1;
        GCheck& g = d.gchecks[d.gcheckNext];
        g.cx = m.cx; g.cz = m.cz; g.frame = s_frame;
        d.gcheckNext = (d.gcheckNext + 1) % GCHECKS;
        sent++;
    }
}

void sendWorld(const Mp::Local& me, const float* at = nullptr) {   // at: x, y, z, yaw where the guest appears (default: the host's place)
    MWorld w;
    w.kind = M_WORLD; w.dim = (s8)me.dimension; w.terrainGen = (u8)me.terrainGen; w.spawnSet = me.spawnSet ? 1 : 0;
    w.seed = me.seed; w.time = me.time;
    w.x = me.x; w.y = me.y; w.z = me.z; w.yaw = me.yaw; w.spawnX = me.spawnX; w.spawnZ = me.spawnZ;
    if (at) { w.x = at[0]; w.y = at[1]; w.z = at[2]; w.yaw = at[3]; }
    Net::send(&w, sizeof(w));
}

void resetGuestData() {   // host: a guest came or went
    Data& d = *s_d;
    for (int i = 0; i < DIRTY; i++) d.dirty[i].used = 0;
    for (int i = 0; i < HCHECKS; i++) d.hchecks[i].used = 0;
    d.sendCount = 0;
    d.watch[0].used = d.watch[1].used = false;
    d.fwUsed = false;
    d.mobUseN = 0;
    d.breakCount = 0;
    encClose();
    s_peerValid = false;
    s_tickValid = false;
}

// phase 6: this console changed dimension (portal or respawn): nothing of the old one may reach the new one. The chunk decoder keeps
// parsing the stream (records carry their dimension) but drops the chunk it was writing (the old manager is gone; the pool reuses addresses).
void dimensionChanged() {
    Data& d = *s_d;
    d.decTarget = nullptr; d.decValid = false;
    for (int i = 0; i < DIRTY; i++) d.dirty[i].used = 0;
    for (int i = 0; i < HCHECKS; i++) d.hchecks[i].used = 0;
    d.sendCount = 0;
    d.watch[0].used = d.watch[1].used = false;
    d.fwUsed = false;
    d.breakCount = 0;
    d.mobUseN = d.mobResN = 0;
    d.logCount = 0;
    for (int i = 0; i < MAX_ITEMS; i++) d.mirror[i] = DroppedItem();
    if (s_role == Mp::HOST) encClose();
    if (s_role == Mp::GUEST) MobSync::clear();
}

// ---- items ----
void forwardDrops() {   // guest: everything dropped here goes to the host, which owns the world's items
    if (!s_items) return;
    for (int i = 0; i < s_itemCount && Net::outPending() < 12; i++) {
        DroppedItem& it = s_items[i];
        if (!it.isActive()) continue;
        MDrop m;
        m.kind = M_DROP; m.dim = (s8)s_dim; m.type = (u8)it.getType(); m.count = (u8)(it.getCount() > 255 ? 255 : it.getCount());
        m.durability = (s16)it.getDurability(); m.delay = (u8)(it.getPickupDelay() > 255 ? 255 : it.getPickupDelay()); m.pad = 0;
        m.x = it.getX(); m.y = it.getY(); m.z = it.getZ(); m.vx = it.getVelX(); m.vy = it.getVelY(); m.vz = it.getVelZ();
        if (!Net::send(&m, sizeof(m))) return;
        it.deactivate();
    }
}

void handleDrop(const u8* p, int len) {   // host
    if (len < (int)sizeof(MDrop) || !s_items) return;
    MDrop m;
    memcpy(&m, p, sizeof(m));
    if (m.dim != s_dim || m.count == 0) return;
    for (int i = 0; i < s_itemCount; i++) {
        if (s_items[i].isActive()) continue;
        s_items[i].spawn(m.x, m.y, m.z, (BlockType)m.type, true, m.vx, m.vy, m.vz, m.durability, m.count);
        s_items[i].setPickupDelay(m.delay);
        return;
    }
}

void handlePickup(const u8* p, int len) {   // host: the guest walked into item idx
    if (len < (int)sizeof(MPickup) || !s_items) return;
    MPickup m;
    memcpy(&m, p, sizeof(m));
    if (m.idx >= s_itemCount) return;
    DroppedItem& it = s_items[m.idx];
    // 1.2: pickupReady, not getPickupDelay() > 0: that is the delay itself (10 or 40 ticks, never 0), so every request was refused
    if (!it.isActive() || it.isPickingUp() || !it.pickupReady() || (u8)it.getType() != m.type) return;
    const float dx = it.getX() - m.x, dz = it.getZ() - m.z;
    if (dx * dx + dz * dz > 9.0f) return;   // it moved away meanwhile
    MGive g;
    g.kind = M_GIVE; g.type = m.type; g.count = (u8)(it.getCount() > 255 ? 255 : it.getCount()); g.pad = 0; g.durability = (s16)it.getDurability();
    if (Net::send(&g, sizeof(g))) it.deactivate();
}

void sendItemSnapshot() {   // host
    if (!s_items || !s_peerValid) return;
    u8 f[Net::SNAPSHOT_MAX];
    const s32 bx = (s32)floorf(s_peer.x), bz = (s32)floorf(s_peer.z);
    f[0] = 0; f[1] = ++s_d->snapSeq; f[2] = SNAP_ITEMS;
    putS32(f + 4, bx); putS32(f + 8, bz);
    int n = 0, p = SNAP_HDR;
    for (int i = 0; i < s_itemCount && p + SNAP_ITEM <= Net::SNAPSHOT_MAX; i++) {
        const DroppedItem& it = s_items[i];
        if (!it.isActive() || it.isPickingUp()) continue;
        const float rx = it.getX() - (float)bx, rz = it.getZ() - (float)bz;
        if (rx < -40.0f || rx > 40.0f || rz < -40.0f || rz > 40.0f) continue;
        const s16 qx = (s16)(rx * 32.0f), qy = (s16)(it.getY() * 32.0f), qz = (s16)(rz * 32.0f);
        f[p] = (u8)i; f[p + 1] = (u8)it.getType(); f[p + 2] = (u8)(it.getCount() > 255 ? 255 : it.getCount());
        memcpy(f + p + 3, &qx, 2); memcpy(f + p + 5, &qy, 2); memcpy(f + p + 7, &qz, 2);
        p += SNAP_ITEM;
        n++;
    }
    f[3] = (u8)n;
    Net::sendSnapshot(f, p);
}

void sendMobSnapshot() {   // host
    if (!s_peerValid) return;
    u8 f[Net::SNAPSHOT_MAX];
    const s32 bx = (s32)floorf(s_peer.x), bz = (s32)floorf(s_peer.z);
    f[0] = 0; f[1] = ++s_d->snapSeq; f[2] = SNAP_MOBS;
    putS32(f + 4, bx); putS32(f + 8, bz);
    MobSync::View v[MobSync::TOTAL];
    const int maxN = (Net::SNAPSHOT_MAX - SNAP_HDR) / (int)sizeof(MobSync::View);
    const int n = MobSync::exportViews(v, maxN < MobSync::TOTAL ? maxN : MobSync::TOTAL, (float)bx, (float)bz, 48.0f);
    f[3] = (u8)n;
    memcpy(f + SNAP_HDR, v, n * sizeof(MobSync::View));
    Net::sendSnapshot(f, SNAP_HDR + n * (int)sizeof(MobSync::View));
}

void readSnapshots() {   // guest
    u8 f[Net::SNAPSHOT_MAX];
    const int len = Net::snapshot(f, sizeof(f));
    if (len < SNAP_HDR) return;
    if (f[2] == SNAP_MOBS && s_peerValid && s_peer.dim == s_dim) {
        const int n = f[3];
        if (SNAP_HDR + n * (int)sizeof(MobSync::View) > len) return;
        static MobSync::View v[MobSync::TOTAL];
        const int k = n < MobSync::TOTAL ? n : MobSync::TOTAL;
        memcpy(v, f + SNAP_HDR, k * sizeof(MobSync::View));
        MobSync::importViews(v, k, (float)getS32(f + 4), (float)getS32(f + 8));
        return;
    }
    if (f[2] != SNAP_ITEMS) return;
    const s32 bx = getS32(f + 4), bz = getS32(f + 8);
    bool seen[MAX_ITEMS] = {};
    const int n = f[3];
    for (int k = 0, p = SNAP_HDR; k < n && p + SNAP_ITEM <= len; k++, p += SNAP_ITEM) {
        const int idx = f[p];
        if (idx >= MAX_ITEMS) continue;
        s16 qx, qy, qz;
        memcpy(&qx, f + p + 3, 2); memcpy(&qy, f + p + 5, 2); memcpy(&qz, f + p + 7, 2);
        DroppedItem& m = s_d->mirror[idx];
        const BlockType t = (BlockType)f[p + 1];
        m.mirrorSet(t, f[p + 2], (float)bx + qx / 32.0f, qy / 32.0f, (float)bz + qz / 32.0f, !m.isActive() || m.getType() != t);
        seen[idx] = true;
    }
    for (int i = 0; i < MAX_ITEMS; i++) if (!seen[i]) s_d->mirror[i].deactivate();
}

void guestPickups(const Mp::Local& me) {
    if (me.dead) return;
    const float feet = me.y - 1.62f;
    for (int i = 0; i < MAX_ITEMS; i++) {
        DroppedItem& m = s_d->mirror[i];
        if (!m.isActive() || !m.canBePickedUp(me.x, feet, me.z)) continue;
        if (me.inv && !me.inv->canAccept(m.getType())) continue;   // full: it stays on the ground, as in Beta
        if (s_d->pickupAsked[i] && s_frame - s_d->pickupAsked[i] < 20) continue;
        MPickup p;
        p.kind = M_PICKUP; p.idx = (u8)i; p.type = (u8)m.getType(); p.pad = 0; p.x = m.getX(); p.z = m.getZ();
        if (Net::send(&p, sizeof(p))) s_d->pickupAsked[i] = s_frame;
    }
}

// ---- guest data (players/<name>.dat on the host) ----
const Inventory* s_inv = nullptr;   // guest: the inventory (from Local)
int s_health = 20;                  // guest

void sendInventory(const Mp::PlayerData& d) {
    for (int first = 0; first < INV_SLOTS; first += INV_MAX) {
        const int n = INV_SLOTS - first < INV_MAX ? INV_SLOTS - first : INV_MAX;
        u8 msg[Net::MSG_MAX];
        msg[0] = M_INV; msg[1] = (u8)first; msg[2] = (u8)n;
        for (int k = 0; k < n; k++) {
            u8* q = msg + INV_HDR + k * 4;
            q[0] = d.type[first + k]; q[1] = d.count[first + k]; memcpy(q + 2, &d.durability[first + k], 2);
        }
        Net::send(msg, INV_HDR + n * 4);
    }
    const u8 end[2] = { M_INV_END, (u8)(d.health < 0 ? 0 : d.health > 255 ? 255 : d.health) };
    Net::send(end, 2);
}

bool readInventory(Mp::PlayerData& d) {   // guest's own
    if (!s_inv) return false;
    for (int i = 0; i < INV_SLOTS; i++) {
        const bool empty = s_inv->isSlotEmpty(i);
        d.type[i] = empty ? 0 : (u8)s_inv->getSlotType(i);
        d.count[i] = empty ? 0 : (u8)s_inv->getSlotCount(i);
        d.durability[i] = empty ? 0 : (s16)s_inv->getSlotDurability(i);
    }
    d.health = s_health;
    return true;
}

u32 hashInventory(const Mp::PlayerData& d) {
    u32 h = 2166136261u;
    const u8* p = (const u8*)&d;
    for (unsigned i = 0; i < sizeof(d); i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

struct __attribute__((packed)) GuestPos { u8 valid; s8 dim; float x, y, z, yaw; };

void guestDataPath(char* out, int n) {   // <world>/players/<name>.dat (the name is A-Z a-z 0-9 _ only)
    char base[96];
    WorldSave::getBaseFilePath("players", base);
    snprintf(out, n, "%s/%s.dat", base, s_peerName);
}

void writeGuestFile() {   // host
    if (!s_d || !s_d->invValid || !s_peerName[0]) return;
    char dir[96], path[128];
    WorldSave::getBaseFilePath("players", dir);
    mkdir(dir, 0777);
    guestDataPath(path, sizeof(path));
    FILE* f = fopen(path, "wb");
    if (!f) return;
    const u32 magic = 0x594C504D, version = 1;   // "MPLY"
    fwrite(&magic, 4, 1, f); fwrite(&version, 4, 1, f);
    fwrite(&s_d->inv, sizeof(Mp::PlayerData), 1, f);
    const u8 op = s_guestOp ? 1 : 0;   // appended later: older files end before it (no OP)
    fwrite(&op, 1, 1, f);
    // appended later still: where the guest was (a free game puts it back there); not kept when it left dead
    GuestPos p;
    p.valid = s_peerValid && !(s_peer.flags & PF_DEAD) ? 1 : 0;
    p.dim = s_peerValid ? s_peer.dim : 0;
    p.x = s_peer.x; p.y = s_peer.y; p.z = s_peer.z; p.yaw = s_peer.yaw / 64.0f;
    fwrite(&p, sizeof(p), 1, f);
    fclose(f);
}

bool readGuestPos(GuestPos& p) {   // host: where the joining guest was the last time (false: never saved, older file, or it left dead)
    char path[128];
    guestDataPath(path, sizeof(path));
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    u32 magic = 0, version = 0;
    Mp::PlayerData d;
    u8 op = 0;
    const bool ok = fread(&magic, 4, 1, f) == 1 && fread(&version, 4, 1, f) == 1 && magic == 0x594C504D && version == 1 &&
                    fread(&d, sizeof(d), 1, f) == 1 && fread(&op, 1, 1, f) == 1 && fread(&p, sizeof(p), 1, f) == 1;
    fclose(f);
    return ok && p.valid == 1 && fabsf(p.x) < 1.0e6f && fabsf(p.z) < 1.0e6f && p.y > -20.0f && p.y < 200.0f;
}

void sendOp() { const u8 m[2] = { M_OP, (u8)(s_guestOp ? 1 : 0) }; Net::send(m, 2); }

void sendGuestFile() {   // host, when a guest joins: its saved inventory, if it played here before
    char path[128];
    guestDataPath(path, sizeof(path));
    FILE* f = fopen(path, "rb");
    if (!f) return;
    u32 magic = 0, version = 0;
    Mp::PlayerData d;
    const bool ok = fread(&magic, 4, 1, f) == 1 && fread(&version, 4, 1, f) == 1 && magic == 0x594C504D && version == 1 &&
                    fread(&d, sizeof(d), 1, f) == 1;
    u8 op = 0;
    if (ok && fread(&op, 1, 1, f) == 1 && op == 1) { s_guestOp = true; sendOp(); }
    fclose(f);
    if (!ok) return;
    s_d->inv = d;
    s_d->invValid = true;
    sendInventory(d);
}

void handleInv(const u8* m, int len) {
    if (len < INV_HDR) return;
    const int first = m[1], n = m[2];
    if (first + n > INV_SLOTS || INV_HDR + n * 4 > len) return;
    for (int k = 0; k < n; k++) {
        const u8* q = m + INV_HDR + k * 4;
        s_d->inv.type[first + k] = q[0]; s_d->inv.count[first + k] = q[1]; memcpy(&s_d->inv.durability[first + k], q + 2, 2);
    }
}

// ---- furnaces ----
FState furnState(const FurnaceData& f) {
    FState st;
    memset(&st, 0, sizeof(st));
    for (int k = 0; k < 3; k++) {
        const FurnaceSlot& sl = f.slot[k];
        if (sl.empty || sl.count <= 0) continue;
        st.type[k] = (u8)sl.type; st.count[k] = (u8)(sl.count > 255 ? 255 : sl.count); st.dur[k] = (s16)sl.durability;
    }
    st.burn = (s16)f.burnTime; st.burnMax = (s16)f.burnTimeMax; st.cook = (s16)f.cookTime;
    return st;
}

void applyFurnState(FurnaceData& f, const FState& st, bool slotsOnly) {
    for (int k = 0; k < 3; k++) {
        FurnaceSlot& sl = f.slot[k];
        sl.empty = st.count[k] == 0;
        sl.type = (BlockType)st.type[k]; sl.count = st.count[k]; sl.durability = st.dur[k];
    }
    if (!slotsOnly) { f.burnTime = st.burn; f.burnTimeMax = st.burnMax; f.cookTime = st.cook; }
    f.dirty = true;
}

bool sameSlots(const FState& a, const FState& b) {
    return memcmp(a.type, b.type, 3) == 0 && memcmp(a.count, b.count, 3) == 0 && memcmp(a.dur, b.dur, sizeof(a.dur)) == 0;
}

void sendFurn(const FState& st) {
    MFurn m;
    m.kind = M_FURN; m.dim = (s8)s_dim; m.gx = s_d->fwX; m.gy = s_d->fwY; m.gz = s_d->fwZ; m.st = st;
    Net::send(&m, sizeof(m));
}

void pollFurnace() {
    Data& d = *s_d;
    if (!d.fwUsed) return;
    FurnaceData* f = Furnace::find(d.fwX, d.fwY, d.fwZ);
    if (!f) return;
    const FState st = furnState(*f);
    if (s_role == Mp::HOST) {   // everything, a few times per second (the flame and the arrow move every tick)
        if (s_frame % 4 == 0 && memcmp(&st, &d.fwLast, sizeof(st)) != 0) { sendFurn(st); d.fwLast = st; }
    } else if (!sameSlots(st, d.fwLast)) {   // guest: only what it moved
        sendFurn(st);
        memcpy(d.fwLast.type, st.type, 3); memcpy(d.fwLast.count, st.count, 3); memcpy(d.fwLast.dur, st.dur, sizeof(st.dur));
    }
}

void handleFurn(const u8* m, int len) {
    if (len < (int)sizeof(MFurn)) return;
    MFurn f;
    memcpy(&f, m, sizeof(f));
    if (f.dim != s_dim) return;
    FurnaceData* fd = Furnace::findOrCreate(f.gx, f.gy, f.gz);
    if (!fd) return;
    const bool here = s_d->fwUsed && s_d->fwX == f.gx && s_d->fwY == f.gy && s_d->fwZ == f.gz;
    if (s_role == Mp::GUEST) { applyFurnState(*fd, f.st, false); if (here) s_d->fwLast = f.st; }
    else { applyFurnState(*fd, f.st, true); if (here) s_d->fwLast = furnState(*fd); }
}

void handleFurnReq(const u8* m, int len) {   // host
    if (len < (int)sizeof(MCell)) return;
    MCell c;
    memcpy(&c, m, sizeof(c));
    if (c.dim != s_dim) return;
    Data& d = *s_d;
    d.fwUsed = true; d.fwX = c.gx; d.fwY = c.gy; d.fwZ = c.gz;
    FurnaceData* f = Furnace::find(c.gx, c.gy, c.gz);
    FState st;
    if (f) st = furnState(*f); else memset(&st, 0, sizeof(st));
    sendFurn(st);
    d.fwLast = st;
}

// ---- containers ----
void putCell(MCell& c, u8 kind, s32 gx, int gy, s32 gz) { c.kind = kind; c.dim = (s8)s_dim; c.gx = gx; c.gy = (s16)gy; c.gz = gz; }

void sendSlots(s32 gx, int gy, s32 gz, const ChestSlot* slots, int first, int n) {
    while (n > 0) {
        const int k = n < CONT_MAX ? n : CONT_MAX;
        u8 msg[Net::MSG_MAX];
        MCell c;
        putCell(c, M_CONT_DATA, gx, gy, gz);
        memcpy(msg, &c, sizeof(c));
        msg[sizeof(c)] = (u8)first; msg[sizeof(c) + 1] = (u8)k;
        for (int j = 0; j < k; j++) {
            const ChestSlot& sl = slots[first + j];
            u8* q = msg + CONT_HDR + j * 4;
            q[0] = sl.type; q[1] = sl.count; memcpy(q + 2, &sl.durability, 2);
        }
        Net::send(msg, CONT_HDR + k * 4);   // a full queue loses it; the next change of the slot resends it
        first += k; n -= k;
    }
}

Watch* findWatch(s32 gx, int gy, s32 gz) {
    for (int i = 0; i < 2; i++) { Watch& w = s_d->watch[i]; if (w.used && w.gx == gx && w.gy == gy && w.gz == gz) return &w; }
    return nullptr;
}

Watch* addWatch(s32 gx, int gy, s32 gz) {
    Watch* w = findWatch(gx, gy, gz);
    if (w) return w;
    for (int i = 0; i < 2; i++) if (!s_d->watch[i].used) { w = &s_d->watch[i]; break; }
    if (!w) w = &s_d->watch[1];
    memset(w, 0, sizeof(Watch));
    w->used = true; w->gx = gx; w->gy = (s16)gy; w->gz = gz;
    return w;
}

void pollWatches() {   // both: a slot of the open container that changed here goes to the other console
    for (int i = 0; i < 2; i++) {
        Watch& w = s_d->watch[i];
        if (!w.used) continue;
        ChestData* d = ChestStore::find(w.gx, w.gy, w.gz);
        if (!d) continue;
        int k = 0;
        while (k < ChestStore::SLOTS) {
            if (memcmp(&d->slot[k], &w.slot[k], sizeof(ChestSlot)) == 0) { k++; continue; }
            int e = k;
            while (e < ChestStore::SLOTS && memcmp(&d->slot[e], &w.slot[e], sizeof(ChestSlot)) != 0) e++;
            sendSlots(w.gx, w.gy, w.gz, d->slot, k, e - k);
            memcpy(&w.slot[k], &d->slot[k], (e - k) * sizeof(ChestSlot));
            k = e;
        }
    }
}

void handleContData(const u8* m, int len) {
    if (len < CONT_HDR) return;
    MCell c;
    memcpy(&c, m, sizeof(c));
    if (c.dim != s_dim) return;
    const int first = m[sizeof(c)], n = m[sizeof(c) + 1];
    if (first + n > ChestStore::SLOTS || CONT_HDR + n * 4 > len) return;
    ChestData* d = ChestStore::findOrCreate(c.gx, c.gy, c.gz);
    if (!d) return;
    Watch* w = findWatch(c.gx, c.gy, c.gz);
    for (int j = 0; j < n; j++) {
        const u8* q = m + CONT_HDR + j * 4;
        ChestSlot& sl = d->slot[first + j];
        sl.type = q[0]; sl.count = q[1]; memcpy(&sl.durability, q + 2, 2);
        if (w) w->slot[first + j] = sl;   // not sent back
    }
    if (s_role == Mp::GUEST) s_d->contRefresh = true;
}

void handleContReq(const u8* m, int len) {   // host: the guest opened this container
    if (len < (int)sizeof(MCell)) return;
    MCell c;
    memcpy(&c, m, sizeof(c));
    if (c.dim != s_dim) return;
    Watch* w = addWatch(c.gx, c.gy, c.gz);
    ChestData* d = ChestStore::find(c.gx, c.gy, c.gz);
    static ChestSlot empty[ChestStore::SLOTS];
    const ChestSlot* slots = d ? d->slot : empty;
    memcpy(w->slot, slots, sizeof(w->slot));
    sendSlots(c.gx, c.gy, c.gz, slots, 0, ChestStore::SLOTS);
}

bool begin(Mp::Role r) {
    Mp::end();
    s_d = new (std::nothrow) Data();   // value-initialized: zeros, and the DroppedItem mirrors get their defaults
    if (!s_d) return false;
    // 1.3: a multi host: one context (and Data) per guest
    s_multiHost = r == Mp::HOST && Net::multi();
    s_cur = 0;
    for (int g = 0; g < MAXG; g++) { memset(&s_ctx[g], 0, sizeof(Ctx)); s_ctx[g].guestRide = -1; }
    s_ctx[0].d = s_d;
    if (s_multiHost) {
        for (int g = 1; g < Net::maxGuests(); g++) {
            s_ctx[g].d = new (std::nothrow) Data();
            if (!s_ctx[g].d) { for (int k = 1; k < g; k++) delete s_ctx[k].d; delete s_d; s_d = nullptr; s_multiHost = false; return false; }
        }
        Net::selectGuest(0);
    }
    for (int k = 0; k < 4; k++) s_slotNames[k][0] = 0;
    s_joinN = 0;
    s_namesVer = 1;
    s_role = r;
    s_guestIn = false;
    s_waitUnlink = false;
    s_hitCount = 0;
    s_mobHitCount = 0;
    if (r == Mp::GUEST) MobSync::clear();
    Weather::setRemote(r == Mp::GUEST);
    if (r == Mp::GUEST) Options::beginGuestRules();
    s_guestOp = false; s_worldReq = 0; s_travelDim = 99;
    s_wide = false; s_dsiMode = false; s_fastMode = false;
    s_free = r == Mp::HOST;   // 1.2: always free (the "Together" mode with a tether was dropped)
    // the host's pool gets room for a window around the guest (a DS: in the fast mode); 1.3: one per guest in a multi game
    ChunkManager::s_guestWindows = s_multiHost ? Net::maxGuests() : (s_free ? 1 : 0);
    s_peerValid = false;
    s_tickValid = false;
    s_frame = 0;
    Chunk::s_editHook = editHook;
    ChunkManager::s_noSaves = r == Mp::GUEST;
    Options::beginPreset(s_free && !isDSiMode() ? 0 : 1);   // ds window (5 x 5 chunks), fast (3 x 3) for a free game on a DS; render and LOD walls stay each player's own
    return true;
}

float wrapDeg(float a) {
    while (a >= 180.0f) a -= 360.0f;
    while (a < -180.0f) a += 360.0f;
    return a;
}

}  // namespace

Mp::Role Mp::role() { return s_role; }
bool Mp::active() { return s_role != NONE; }
bool Mp::isHost() { return s_role == HOST; }
bool Mp::isGuest() { return s_role == GUEST; }
bool Mp::guestPresent() {
    if (s_multiHost) { saveCtx(); for (int g = 0; g < ctxCount(); g++) if (s_ctx[g].guestIn) return true; return false; }   // 1.3: anyone
    return s_role == HOST && s_guestIn;
}

bool Mp::multi() { return s_role != NONE && Net::multi(); }

void Mp::beginHost() {
    begin(HOST);
}

bool Mp::hostFree() { return s_role == HOST && s_free; }

void Mp::beginGuest(const char* hostName) {
    if (begin(GUEST)) snprintf(s_peerName, sizeof(s_peerName), "%s", hostName ? hostName : "");
}

void Mp::end() {
    if (s_role == NONE) return;
    if (s_multiHost) {   // 1.3: goodbye to every guest, then the contexts go
        bool any = false;
        for (int g = 0; g < ctxCount(); g++) { selectCtx(g); if (Net::linked()) { const u8 bye = M_BYE; Net::send(&bye, 1); any = true; } }
        for (int f = 0; any && f < 40; f++) {
            bool pending = false;
            for (int g = 0; g < ctxCount(); g++) { selectCtx(g); if (Net::outPending() > 0) pending = true; }
            if (!pending) break;
            Net::update(); swiWaitForVBlank();
        }
        selectCtx(0);
        for (int g = 1; g < MAXG; g++) {
            if (s_ctx[g].d) { if (s_ctx[g].d->encFile) fclose(s_ctx[g].d->encFile); delete s_ctx[g].d; s_ctx[g].d = nullptr; }
        }
        s_multiHost = false;
    } else if (Net::linked()) {   // tell the other console, and give the link a few frames to deliver it
        if (s_role == GUEST && s_d) { Mp::PlayerData d; if (readInventory(d)) sendInventory(d); }   // the host keeps it in players/<name>.dat
        const u8 bye = M_BYE;
        if (Net::send(&bye, 1))
            for (int f = 0; f < 40 && Net::outPending() > 0; f++) { Net::update(); swiWaitForVBlank(); }
    }
    if (s_d && s_d->encFile) fclose(s_d->encFile);
    delete s_d;
    s_d = nullptr;
    s_role = NONE;
    s_guestIn = false;
    s_peerValid = false;
    Chunk::s_editHook = nullptr;
    Chunk::s_quietRemote = false;
    ChunkManager::s_noSaves = false;
    Weather::setRemote(false);
    ChunkManager::s_guestWindows = 0;
    s_wide = false; s_dsiMode = false; s_fastMode = false; s_free = false;
    Options::endGuestRules();
    Options::endPreset();
}

bool Mp::pollJoin(WorldInfo& out) {
    if (s_role != GUEST || !s_d) return false;
    if (!s_d->infoReady) {
        u8 m[Net::MSG_MAX];
        const int n = Net::receive(m, sizeof(m));
        if (n >= (int)sizeof(MWorld) && m[0] == M_WORLD) {
            MWorld w;
            memcpy(&w, m, sizeof(w));
            WorldInfo& i = s_d->info;
            i.seed = w.seed; i.time = w.time; i.x = w.x; i.y = w.y; i.z = w.z; i.yaw = w.yaw;
            i.spawnX = w.spawnX; i.spawnZ = w.spawnZ; i.dimension = w.dim; i.terrainGen = w.terrainGen; i.spawnSet = w.spawnSet;
            s_d->infoReady = true;
        }
    }
    if (!s_d->infoReady) return false;
    out = s_d->info;
    return true;
}

namespace {
Mp::Event updateBody(const Mp::Local& me);
int s_bolts[4][3]; int s_boltN = 0;   // 1.3 multi host: this iteration's lightning, sent to every guest
MHit s_relay[4]; int s_relayTo[4]; int s_relayN = 0;   // 1.3 multi host: PvP hits between guests, passed on
}

Mp::Event Mp::update(const Local& me) {
    if (s_role == NONE || !s_d) return EV_NONE;
    s_frame++;
    s_cm = me.cm;
    if (s_multiHost) {   // 1.3: the host code once per guest
        if (me.dimension != s_dim) {
            saveCtx();
            Data* keep = s_d;
            for (int g = 0; g < ctxCount(); g++) if (s_ctx[g].d) { s_d = s_ctx[g].d; dimensionChanged(); }
            s_d = keep;
        }
        s_dim = me.dimension;
        s_boltN = 0;
        int bx, by, bz;
        while (Weather::popBoltSpawn(bx, by, bz)) if (s_boltN < 4) { s_bolts[s_boltN][0] = bx; s_bolts[s_boltN][1] = by; s_bolts[s_boltN][2] = bz; s_boltN++; }
        Event ev = EV_NONE;
        for (int g = 0; g < ctxCount(); g++) {
            selectCtx(g);
            const Event e = updateBody(me);
            if (e == EV_GUEST_JOINED || e == EV_GUEST_LEFT) s_namesVer++;
            if (ev == EV_NONE) ev = e;
        }
        // PvP between guests: the hits go on to their target
        for (int k = 0; k < s_relayN; k++) {
            if (s_relayTo[k] >= ctxCount()) continue;
            selectCtx(s_relayTo[k]);
            if (s_guestIn) Net::send(&s_relay[k], sizeof(MHit));
        }
        s_relayN = 0;
        // the names of every guest to every guest (when someone came or went)
        saveCtx();
        for (int g = 0; g < ctxCount(); g++) {
            if (!s_ctx[g].guestIn || s_ctx[g].namesVer == s_namesVer) continue;
            selectCtx(g);
            bool ok = true;
            for (int k = 0; k < ctxCount() && ok; k++) {
                u8 m[3 + 16];
                const int n = s_ctx[k].guestIn && k != g ? (int)strnlen(s_ctx[k].peerName, 16) : 0;
                m[0] = M_PLAYERS; m[1] = (u8)(k + 1); m[2] = (u8)n;
                memcpy(m + 3, s_ctx[k].peerName, n);
                ok = Net::send(m, 3 + n);
            }
            saveCtx();
            if (ok) s_ctx[g].namesVer = s_namesVer;
        }
        selectCtx(0);
        return ev;
    }
    if (me.dimension != s_dim) dimensionChanged();
    s_dim = me.dimension;
    return updateBody(me);
}

namespace {
Mp::Event updateBody(const Mp::Local& me) {
    using namespace Mp;
    Event ev = EV_NONE;

    if (s_role == HOST) {
        const bool linked = Net::linked();
        if (s_waitUnlink) {
            if (linked) return EV_NONE;
            s_waitUnlink = false;
        }
        if (linked && !s_guestIn) {
            s_guestIn = true;
            s_guestOp = false; s_worldReq = 0; s_guestRide = -1;
            resetGuestData();
            snprintf(s_peerName, sizeof(s_peerName), "%s", Net::guestName());
            {   // the guest comes back where it was (same dimension); nothing saved (or it left dead): next to the host
                GuestPos gp;
                if (s_free && readGuestPos(gp) && gp.dim == me.dimension) { const float at[4] = { gp.x, gp.y, gp.z, gp.yaw }; sendWorld(me, at); }
                else sendWorld(me);
            }
            s_d->invValid = false;
            sendGuestFile();
            pushJoined(s_peerName);   // 1.2: the chat line
            ev = EV_GUEST_JOINED;
        } else if (!linked && s_guestIn) {
            s_guestIn = false;
            writeGuestFile();   // what the guest had when it left
            resetGuestData();
            return EV_GUEST_LEFT;
        }
        if (!s_guestIn) return ev;
    } else {
        const Net::JoinState st = Net::joinState();
        if (st != Net::JOIN_ACCEPTED) return EV_LOST;
    }

    // the other side's state
    {
        PState p;
        if (Net::peerState(&p, sizeof(p)) == (int)sizeof(p) && p.kind == STATE_KIND) { s_peer = p; s_peerValid = true; }
    }
    // messages
    u8 m[Net::MSG_MAX];
    int n;
    while ((n = Net::receive(m, sizeof(m))) > 0) {
        if (m[0] == M_BLOCKS) handleBlocks(m, n);
        else if (m[0] == M_HIT && n >= (int)sizeof(MHit)) {
            MHit h;
            memcpy(&h, m, sizeof(h));
            if (s_multiHost && h.pad >= 1 && h.pad <= 3) {   // 1.3: for another guest: passed on after this pass
                if (s_relayN < 4) { s_relay[s_relayN] = h; s_relay[s_relayN].pad = 0; s_relayTo[s_relayN] = h.pad - 1; s_relayN++; }
            } else if (s_hitCount < HIT_QUEUE) {
                Mp::Hit& o = s_hits[s_hitCount++];
                o.damage = h.damage; o.fromX = h.fromX; o.fromZ = h.fromZ; o.mob = (h.flags & 1) != 0; o.explosion = (h.flags & 2) != 0;
                o.kx = h.kx; o.ky = h.ky; o.kz = h.kz;
            }
        }
        else if (m[0] == M_MOB_HIT && s_role == HOST && n >= (int)sizeof(MMobHit)) {
            MMobHit h;
            memcpy(&h, m, sizeof(h));
            if (s_mobHitCount < 4) { MobHit& o = s_mobHits[s_mobHitCount++]; o.idx = h.idx; o.damage = h.damage; o.fromX = h.fromX; o.fromZ = h.fromZ; }
        }
        else if (m[0] == M_CHECK && s_role == HOST) handleCheck(m, n);
        else if (m[0] == M_DROP && s_role == HOST) handleDrop(m, n);
        else if (m[0] == M_PICKUP && s_role == HOST) handlePickup(m, n);
        else if (m[0] == M_GIVE && s_role == GUEST && n >= (int)sizeof(MGive)) {
            MGive g;
            memcpy(&g, m, sizeof(g));
            if (s_d->giveCount < 8) { Give& v = s_d->gives[s_d->giveCount++]; v.type = g.type; v.count = g.count; v.durability = g.durability; }
        }
        else if (m[0] == M_CONT_REQ && s_role == HOST) handleContReq(m, n);
        else if (m[0] == M_INV) handleInv(m, n);
        else if (m[0] == M_FURN_REQ && s_role == HOST) handleFurnReq(m, n);
        else if (m[0] == M_FURN) handleFurn(m, n);
        else if (m[0] == M_BOLT && s_role == GUEST && n >= (int)sizeof(MBolt)) {
            MBolt b;
            memcpy(&b, m, sizeof(b));
            if (b.dim == s_dim) Weather::remoteBolt(b.gx, b.gy, b.gz);
        }
        else if (m[0] == M_TRAVEL && s_role == GUEST && n >= 2) s_travelDim = (s8)m[1];
        else if (m[0] == M_PLAYERS && s_role == GUEST && n >= 3 && m[1] >= 1 && m[1] <= 3) {   // 1.3: the other guests' names
            const int k = m[2] > 16 ? 16 : m[2];
            if (3 + k <= n) {
                char nm[17];
                memcpy(nm, m + 3, k); nm[k] = 0;
                if (nm[0] && strcmp(nm, s_slotNames[m[1]]) != 0 && strcmp(nm, Net::myName()) != 0) pushJoined(nm);   // 1.2: a guest came in (main.cpp ignores the first seconds)
                memcpy(s_slotNames[m[1]], nm, k + 1);
            }
        }
        else if (m[0] == M_RIDE && s_role == HOST && n >= 2) s_guestRide = m[1] == 255 ? -1 : m[1];
        else if (m[0] == M_OP && s_role == GUEST && n >= 2) Options::setGuestOp(m[1] == 1);
        else if (m[0] == M_OP_REQ && s_role == HOST && n >= 2) { if (s_guestOp && (m[1] == REQ_RAIN || m[1] == REQ_TIME)) s_worldReq = m[1]; }
        else if (m[0] == M_MOB_USE && s_role == HOST && n >= 4) {
            if (s_d->mobUseN < 4) { u8* q = s_d->mobUse[s_d->mobUseN++]; q[0] = m[1]; q[1] = m[2]; q[2] = m[3]; }
        }
        else if (m[0] == M_MOB_RESULT && s_role == GUEST && n >= 4) {
            if (s_d->mobResN < 4) { u8* q = s_d->mobRes[s_d->mobResN++]; q[0] = m[1]; q[1] = m[2]; q[2] = m[3]; }
        }
        else if (m[0] == M_INV_END && n >= 2) {
            s_d->inv.health = m[1];
            if (s_role == HOST) s_d->invValid = true; else s_d->invReady = true;
        }
        else if (m[0] == M_CONT_DATA) handleContData(m, n);
        else if (m[0] == M_CONT_CLOSE && s_role == HOST) { s_d->watch[0].used = s_d->watch[1].used = false; s_d->fwUsed = false; }
        else if (m[0] == M_CONT_BREAK && s_role == HOST && n >= (int)sizeof(MCell)) {
            MCell c;
            memcpy(&c, m, sizeof(c));
            if (c.dim == s_dim && s_d->breakCount < 4) { s32* b = s_d->breaks[s_d->breakCount++]; b[0] = c.gx; b[1] = c.gy; b[2] = c.gz; }
        }
        else if (m[0] == M_BYE) {
            if (s_role == GUEST) return EV_HOST_LEFT;
            s_guestIn = false;   // the link times out by itself; nothing more is sent meanwhile
            s_waitUnlink = true;
            writeGuestFile();
            resetGuestData();
            return EV_GUEST_LEFT;
        }
        // M_WORLD again (or anything unknown): ignored
    }

    pollWatches();
    pollFurnace();
    if (s_role == HOST) {
        int bx, by, bz;
        if (s_multiHost) for (int k = 0; k < s_boltN; k++) { MBolt b; b.kind = M_BOLT; b.dim = (s8)s_dim; b.gx = s_bolts[k][0]; b.gy = (s16)s_bolts[k][1]; b.gz = s_bolts[k][2]; Net::send(&b, sizeof(b)); }
        else while (Weather::popBoltSpawn(bx, by, bz)) { MBolt b; b.kind = M_BOLT; b.dim = (s8)s_dim; b.gx = bx; b.gy = (s16)by; b.gz = bz; Net::send(&b, sizeof(b)); }
        hostChecks();
        const u32 sf = s_frame + (s_multiHost ? (u32)(2 * s_cur) : 0u);   // 1.3: each guest's snapshots in other iterations
        if (sf % SNAPSHOT_EVERY == 0) sendItemSnapshot();
        else if (sf % SNAPSHOT_EVERY == SNAPSHOT_EVERY / 2) sendMobSnapshot();
        Net::setBulkInterval(s_peerValid && (s_peer.flags & PF_LOADING) ? 1 : 2);   // faster while the guest is on its loading screen
        hostEncode();
    } else {
        decodeBulk();
        guestChecks();
        if (s_peerValid) Options::setGuestKeepInventory((s_peer.flags & PF_KEEPINV) != 0);
        if (s_peerValid && s_peer.dim == s_dim) Weather::setRemoteLevels(s_peer.rain / 255.0f, s_peer.thunder / 255.0f);
        else Weather::setRemoteLevels(0.0f, 0.0f);
        forwardDrops();
        readSnapshots();
        guestPickups(me);
        s_inv = me.inv;
        s_health = me.dead ? 20 : me.health;
        if (s_frame % 120 == 60 && !me.loading) {   // every 2 seconds, when something changed: the host keeps the latest copy
            Mp::PlayerData d;
            if (readInventory(d)) {
                const u32 h = hashInventory(d);
                if (h != s_d->invHash && Net::outPending() < 8) { sendInventory(d); s_d->invHash = h; }
            }
        }
    }
    sendDirty();

    PState s;
    s.kind = STATE_KIND; s.dim = (s8)me.dimension; s.pad = 0;
    s.flags = (me.sneaking ? PF_SNEAK : 0) | (me.loading ? PF_LOADING : 0) | (me.hurt ? PF_HURT : 0) | (me.dead ? PF_DEAD : 0) | (me.asleep ? PF_ASLEEP : 0) | (me.riding ? PF_RIDING : 0) |
              (s_role == HOST && Options::get().keepInventory ? PF_KEEPINV : 0);
    s.pad = (u8)((me.sleepDir >= 0 && me.sleepDir < 4 ? me.sleepDir + 1 : 0) | (me.respawnWait ? PAD_RESPAWN_WAIT : 0));
    if (me.portalReady) s.flags |= PF_PORTAL;
    if (isDSiMode()) s.pad |= PAD_DSI;
    if (s_role == HOST && s_wide) s.pad |= PAD_WIDE;
    if (s_role == HOST && s_dsiMode) s.pad |= PAD_DSI_MODE;
    if (s_role == HOST && s_fastMode) s.pad |= PAD_FAST_MODE;
    s.rain = s_role == HOST ? (u8)(Weather::rawRain() * 255.0f) : 0;
    s.thunder = s_role == HOST ? (u8)(Weather::rawThunder() * 255.0f) : 0;
    s.held = me.held;
    s.swing = (u8)(me.swing <= 0.0f ? 0 : me.swing >= 1.0f ? 255 : (int)(me.swing * 255.0f));
    s.armor = 0;
    for (int k = 0; k < 4; k++) s.armor |= (u16)((me.armor[k] < 0 ? 15 : me.armor[k] & 15) << (k * 4));
    s.x = me.x; s.y = me.y; s.z = me.z;
    s.yaw = (s16)(wrapDeg(me.yaw) * 64.0f);
    s.pitch = (s16)(me.pitch * 64.0f);
    s.time = s_role == HOST ? me.time : 0;
    Net::setState(&s, sizeof(s));
    return ev;
}
}  // namespace

bool Mp::guestSynced() {
    if (s_role != GUEST || !s_d || !s_cm) return true;
    for (int i = 0; i < s_cm->slotCount(); i++) {
        Chunk* c = s_cm->chunkInSlot(i);
        if (c && c->isGenerationComplete() && !c->netFlag) return false;
    }
    // the host answers a check within a few frames; a second without chunk data and nothing half decoded = synced
    return s_d->decState == 0 && s_frame - s_d->lastBulkFrame > 60 && s_frame > 60;
}

namespace {
void fillRemote(const PState& p, const char* name, Mp::Remote& out) {
    out.x = p.x; out.y = p.y; out.z = p.z;
    out.yaw = p.yaw / 64.0f; out.pitch = p.pitch / 64.0f;
    out.sneaking = (p.flags & PF_SNEAK) != 0;
    out.hurt = (p.flags & PF_HURT) != 0;
    out.dead = (p.flags & PF_DEAD) != 0;
    out.riding = (p.flags & PF_RIDING) != 0;
    { const int sd = p.pad & 7; out.sleepDir = sd >= 1 && sd <= 4 ? sd - 1 : -1; }
    out.held = p.held;
    out.swing = p.swing / 255.0f;
    for (int k = 0; k < 4; k++) { const int a = (p.armor >> (k * 4)) & 15; out.armor[k] = a == 15 ? (signed char)-1 : (signed char)a; }
    out.name = name;
}

// 1.3: the other players drawn here, as keys 1..3 (the SteveModel slot and smoothing index): a multi host -> its guests (key g + 1);
// a guest of a multi game -> the host (key 1... see below) and the other guests; the 2-player mode -> the other player (key 1)
struct RemoteRef { int key; int slot; PState p; const char* name; };   // slot: 0 = the host, 1..3 = the guests (PvP target)
int remoteList(RemoteRef* out) {
    int n = 0;
    if (s_role == Mp::NONE) return 0;
    if (s_multiHost) {
        saveCtx();
        for (int g = 0; g < ctxCount(); g++) {
            const Ctx& c = s_ctx[g];
            if (!c.guestIn || !c.peerValid || c.peer.dim != s_dim) continue;
            out[n].key = g + 1; out[n].slot = g + 1; out[n].p = c.peer; out[n].name = c.peerName; n++;
        }
        return n;
    }
    if (s_role == Mp::GUEST && Net::multi()) {
        const int me = Net::mySlot();
        int key = 1;
        for (int slot = 0; slot < 4; slot++) {
            if (slot == me) continue;
            PState p;
            if (Net::playerState(slot, &p, sizeof(p)) == (int)sizeof(p) && p.kind == STATE_KIND && p.dim == s_dim) {
                out[n].key = key; out[n].slot = slot; out[n].p = p; out[n].name = slot == 0 ? s_peerName : s_slotNames[slot]; n++;
            }
            key++;   // keys stay fixed per slot (1..3)
        }
        return n;
    }
    if (!s_peerValid || s_peer.dim != s_dim || (s_role == Mp::HOST && !s_guestIn)) return 0;
    out[0].key = 1; out[0].slot = s_role == Mp::HOST ? 1 : 0; out[0].p = s_peer; out[0].name = s_peerName;
    return 1;
}
float s_mvX[4], s_mvZ[4]; bool s_mvValid[4];
bool s_sm2Valid[4]; float s_sm2X[4], s_sm2Y[4], s_sm2Z[4], s_sm2Yaw[4], s_sm2Pitch[4];
}

int Mp::remoteCount() { RemoteRef r[4]; return remoteList(r); }

int Mp::localSlot() {
    if (s_role != GUEST) return 0;
    if (Net::multi()) { const int s = Net::mySlot(); return s > 0 ? s : 1; }
    return 1;   // the 2-player mode: the guest is player 2
}

bool Mp::popJoined(char* name, int cap) {
    if (s_joinN == 0) return false;
    snprintf(name, cap, "%s", s_joinQ[0]);
    for (int i = 1; i < s_joinN; i++) memcpy(s_joinQ[i - 1], s_joinQ[i], sizeof(s_joinQ[0]));
    s_joinN--;
    return true;
}

bool Mp::remoteAt(int i, Remote& out, int& key, bool smoothed) {
    RemoteRef r[4];
    const int n = remoteList(r);
    if (i < 0 || i >= n) return false;
    fillRemote(r[i].p, r[i].name, out);
    out.slot = r[i].slot;
    key = r[i].key;
    if (smoothed) {
        const int k = key & 3;
        const float dx = out.x - s_sm2X[k], dy = out.y - s_sm2Y[k], dz = out.z - s_sm2Z[k];
        if (!s_sm2Valid[k] || dx * dx + dy * dy + dz * dz > 16.0f) {
            s_sm2X[k] = out.x; s_sm2Y[k] = out.y; s_sm2Z[k] = out.z; s_sm2Yaw[k] = out.yaw; s_sm2Pitch[k] = out.pitch; s_sm2Valid[k] = true;
        } else {
            s_sm2X[k] += dx * 0.5f; s_sm2Y[k] += dy * 0.5f; s_sm2Z[k] += dz * 0.5f;
            s_sm2Yaw[k] += wrapDeg(out.yaw - s_sm2Yaw[k]) * 0.5f;
            s_sm2Pitch[k] += (out.pitch - s_sm2Pitch[k]) * 0.5f;
        }
        out.x = s_sm2X[k]; out.y = s_sm2Y[k]; out.z = s_sm2Z[k]; out.yaw = s_sm2Yaw[k]; out.pitch = s_sm2Pitch[k];
    }
    return true;
}

void Mp::remoteMovedAt(int i, float& dx, float& dz) {
    dx = dz = 0.0f;
    RemoteRef r[4];
    const int n = remoteList(r);
    if (i < 0 || i >= n) return;
    const int k = r[i].key & 3;
    if (s_mvValid[k]) { dx = r[i].p.x - s_mvX[k]; dz = r[i].p.z - s_mvZ[k]; }
    if (dx * dx + dz * dz > 4.0f) dx = dz = 0.0f;   // a teleport, not a step
    s_mvX[k] = r[i].p.x; s_mvZ[k] = r[i].p.z; s_mvValid[k] = true;
}

bool Mp::remote(Remote& out) {
    if (s_role == NONE || !s_peerValid || s_peer.dim != s_dim) return false;
    if (s_role == HOST && !s_guestIn) return false;
    out.x = s_peer.x; out.y = s_peer.y; out.z = s_peer.z;
    out.yaw = s_peer.yaw / 64.0f; out.pitch = s_peer.pitch / 64.0f;
    out.sneaking = (s_peer.flags & PF_SNEAK) != 0;
    out.hurt = (s_peer.flags & PF_HURT) != 0;
    out.dead = (s_peer.flags & PF_DEAD) != 0;
    out.riding = (s_peer.flags & PF_RIDING) != 0;
    { const int sd = s_peer.pad & 7; out.sleepDir = sd >= 1 && sd <= 4 ? sd - 1 : -1; }
    out.held = s_peer.held;
    out.swing = s_peer.swing / 255.0f;
    for (int k = 0; k < 4; k++) { const int a = (s_peer.armor >> (k * 4)) & 15; out.armor[k] = a == 15 ? (signed char)-1 : (signed char)a; }
    out.name = s_peerName;
    return true;
}

void Mp::remoteMoved(float& dx, float& dz) {
    dx = dz = 0.0f;
    if (!s_peerValid) { s_tickValid = false; return; }
    if (s_tickValid) { dx = s_peer.x - s_lastTickX; dz = s_peer.z - s_lastTickZ; }
    if (dx * dx + dz * dz > 4.0f) dx = dz = 0.0f;   // a teleport, not a step
    s_lastTickX = s_peer.x; s_lastTickZ = s_peer.z; s_tickValid = true;
}

bool Mp::tetherAllows(float ox, float oz, float nx, float nz) {
    if (s_multiHost) return true;   // 1.3: a multi host goes where it wants (its guests have windows of their own, or stay near it)
    Remote r;
    if (wide() || !remote(r) || r.dead) return true;   // a dead player holds nobody back (the host's chunk window follows the guest meanwhile)
    const float dn = (nx - r.x) * (nx - r.x) + (nz - r.z) * (nz - r.z);
    if (dn <= TETHER * TETHER) return true;
    const float dold = (ox - r.x) * (ox - r.x) + (oz - r.z) * (oz - r.z);
    return dn <= dold;   // already too far (the other one walked away): only moving back is allowed
}

namespace { int s_pickSlot = 0; }   // 1.3: the player pickRemote found (hitRemote's target)

bool pickOne(const Mp::Remote& r, float ox, float oy, float oz, float dx, float dy, float dz, float maxDist, float& dist);

bool Mp::pickRemote(float ox, float oy, float oz, float dx, float dy, float dz, float maxDist, float& dist) {
    RemoteRef refs[4];
    const int n = remoteList(refs);
    bool found = false;
    for (int i = 0; i < n; i++) {
        Remote r;
        fillRemote(refs[i].p, refs[i].name, r);
        if (r.dead) continue;
        float d;
        if (pickOne(r, ox, oy, oz, dx, dy, dz, found ? dist : maxDist, d) && (!found || d < dist)) { dist = d; s_pickSlot = refs[i].slot; found = true; }
    }
    return found;
}

bool pickOne(const Mp::Remote& r, float ox, float oy, float oz, float dx, float dy, float dz, float maxDist, float& dist) {
    // the player's box: 0.6 wide, 1.8 high from the feet (eyes 1.62 above them), a little bigger to aim at (Entity.getCollisionBorderSize 0.1)
    const float feet = r.y - 1.62f;
    const float mn[3] = { r.x - 0.4f, feet - 0.1f, r.z - 0.4f }, mx[3] = { r.x + 0.4f, feet + 1.9f, r.z + 0.4f };
    const float o[3] = { ox, oy, oz }, d[3] = { dx, dy, dz };
    float t0 = 0.0f, t1 = maxDist;
    for (int a = 0; a < 3; a++) {
        if (d[a] > -1e-6f && d[a] < 1e-6f) { if (o[a] < mn[a] || o[a] > mx[a]) return false; continue; }
        float ta = (mn[a] - o[a]) / d[a], tb = (mx[a] - o[a]) / d[a];
        if (ta > tb) { const float t = ta; ta = tb; tb = t; }
        if (ta > t0) t0 = ta;
        if (tb < t1) t1 = tb;
        if (t0 > t1) return false;
    }
    dist = t0;
    return true;
}

static void sendHit(int damage, float fromX, float fromZ, u8 flags, float kx, float ky, float kz, int target = 0) {
    MHit h;
    h.kind = M_HIT; h.damage = (u8)(damage < 0 ? 0 : damage > 255 ? 255 : damage); h.flags = flags;
    h.pad = (u8)target;   // 1.3: a guest's hit on another guest (slot 1..3): the host passes it on; 0 = for whoever receives it
    h.fromX = fromX; h.fromZ = fromZ; h.kx = kx; h.ky = ky; h.kz = kz;
    Net::send(&h, sizeof(h));
}

void Mp::hitRemote(int damage, float fromX, float fromZ) {
    if (s_multiHost) {   // 1.3: the guest pickRemote found
        const int g = s_pickSlot - 1;
        if (g < 0 || g >= ctxCount()) return;
        selectCtx(g);
        if (s_guestIn) sendHit(damage, fromX, fromZ, 0, 0.0f, 0.0f, 0.0f);
        selectCtx(0);
        return;
    }
    if (s_role == GUEST && Net::multi() && s_pickSlot != 0) { sendHit(damage, fromX, fromZ, 0, 0.0f, 0.0f, 0.0f, s_pickSlot); return; }   // through the host
    sendHit(damage, fromX, fromZ, 0, 0.0f, 0.0f, 0.0f);
}

void Mp::sendMobHitToGuest(int damage, float fromX, float fromZ, bool explosion, float kx, float ky, float kz) {
    if (s_role == HOST && s_guestIn) sendHit(damage, fromX, fromZ, (u8)(1 | (explosion ? 2 : 0)), kx, ky, kz);
}

void Mp::sendMobHitToGuestAt(int k, int damage, float fromX, float fromZ, bool explosion, float kx, float ky, float kz) {
    if (!s_multiHost) { if (k == 0) sendMobHitToGuest(damage, fromX, fromZ, explosion, kx, ky, kz); return; }
    if (k < 0 || k >= ctxCount()) return;
    selectCtx(k);
    sendMobHitToGuest(damage, fromX, fromZ, explosion, kx, ky, kz);
    selectCtx(0);
}

bool Mp::guestAt(int k, Remote& out) {
    if (!s_multiHost) return k == 0 && s_role == HOST && remote(out);
    if (k < 0 || k >= ctxCount()) return false;
    saveCtx();
    const Ctx& c = s_ctx[k];
    if (!c.guestIn || !c.peerValid || c.peer.dim != s_dim) return false;
    fillRemote(c.peer, c.peerName, out);
    return true;
}

bool Mp::popHit(Hit& out) {
    if (s_hitCount == 0) return false;
    out = s_hits[0];
    for (int i = 1; i < s_hitCount; i++) s_hits[i - 1] = s_hits[i];
    s_hitCount--;
    return true;
}

void Mp::hitMob(int index, int damage, float fromX, float fromZ) {
    MMobHit h;
    h.kind = M_MOB_HIT; h.idx = (u8)index; h.damage = (u8)(damage < 0 ? 0 : damage > 255 ? 255 : damage); h.pad = 0; h.fromX = fromX; h.fromZ = fromZ;
    Net::send(&h, sizeof(h));
}

bool Mp::popMobHit(int& index, int& damage, float& fromX, float& fromZ) {
    if (s_mobHitCount == 0) return false;
    index = s_mobHits[0].idx; damage = s_mobHits[0].damage; fromX = s_mobHits[0].fromX; fromZ = s_mobHits[0].fromZ;
    for (int i = 1; i < s_mobHitCount; i++) s_mobHits[i - 1] = s_mobHits[i];
    s_mobHitCount--;
    return true;
}

bool Mp::hostTime(u32& t) {
    if (s_role != GUEST || !s_peerValid) return false;
    t = s_peer.time;
    return true;
}

void Mp::debugLine(char* out, int n) {
    if (s_role == NONE) { out[0] = 0; return; }
    u32 rx, lost, resent;
    Net::stats(rx, lost, resent);
    if (s_role == HOST)
        snprintf(out, n, "MP host %s rx%lu lost%lu re%lu ch%lu q%d", s_guestIn ? "linked" : "alone", (unsigned long)rx, (unsigned long)lost,
                 (unsigned long)resent, (unsigned long)(s_d ? s_d->chunksSent : 0), s_d ? s_d->sendCount : 0);
    else
        snprintf(out, n, "MP guest rx%lu lost%lu re%lu", (unsigned long)rx, (unsigned long)lost, (unsigned long)resent);
}

void Mp::setDroppedItems(DroppedItem* items, int count) { s_items = items; s_itemCount = count < MAX_ITEMS ? count : MAX_ITEMS; }

void Mp::tickItems() {
    if (s_role != GUEST || !s_d) return;
    for (int i = 0; i < MAX_ITEMS; i++) s_d->mirror[i].mirrorTick();
}

void Mp::drawItems(float px, float py, float pz, float yaw, float partialTick) {
    if (s_role != GUEST || !s_d) return;
    for (int i = 0; i < MAX_ITEMS; i++) s_d->mirror[i].draw(px, py, pz, yaw, partialTick);
}

bool Mp::popGive(int& type, int& count, int& durability) {
    if (!s_d || s_d->giveCount == 0) return false;
    const Give g = s_d->gives[0];
    for (int i = 1; i < s_d->giveCount; i++) s_d->gives[i - 1] = s_d->gives[i];
    s_d->giveCount--;
    type = g.type; count = g.count; durability = g.durability;
    return true;
}

void Mp::containerOpened(const int (*cells)[3], int n) {
    if (s_role != GUEST || !s_d) return;
    s_d->watch[0].used = s_d->watch[1].used = false;
    for (int i = 0; i < n && i < 2; i++) {
        Watch* w = addWatch(cells[i][0], cells[i][1], cells[i][2]);
        ChestData* d = ChestStore::find(cells[i][0], cells[i][1], cells[i][2]);
        if (d) memcpy(w->slot, d->slot, sizeof(w->slot));   // what is shown now; the host's contents replace it
        MCell c;
        putCell(c, M_CONT_REQ, cells[i][0], cells[i][1], cells[i][2]);
        Net::send(&c, sizeof(c));
    }
}

void Mp::containerClosed() {
    if (s_role != GUEST || !s_d) return;
    pollWatches();   // the last changes first
    pollFurnace();
    s_d->watch[0].used = s_d->watch[1].used = false;
    s_d->fwUsed = false;
    const u8 k = M_CONT_CLOSE;
    Net::send(&k, 1);
}

bool Mp::takeContainerRefresh() {
    if (!s_d || !s_d->contRefresh) return false;
    s_d->contRefresh = false;
    return true;
}

void Mp::containerBroken(int gx, int gy, int gz) {
    if (s_role != GUEST || !s_d) return;
    MCell c;
    putCell(c, M_CONT_BREAK, gx, gy, gz);
    Net::send(&c, sizeof(c));
    ChestStore::remove(gx, gy, gz);   // the host's copy is spilled there
    Furnace::remove(gx, gy, gz);
}

bool Mp::popContainerBreak(int& gx, int& gy, int& gz) {
    if (s_multiHost) {   // 1.3: any guest
        saveCtx();
        for (int g = 0; g < ctxCount(); g++) {
            Data* d = s_ctx[g].d;
            if (!d || d->breakCount == 0) continue;
            gx = d->breaks[0][0]; gy = d->breaks[0][1]; gz = d->breaks[0][2];
            for (int i = 1; i < d->breakCount; i++) for (int k = 0; k < 3; k++) d->breaks[i - 1][k] = d->breaks[i][k];
            d->breakCount--;
            return true;
        }
        return false;
    }
    if (!s_d || s_d->breakCount == 0) return false;
    gx = s_d->breaks[0][0]; gy = s_d->breaks[0][1]; gz = s_d->breaks[0][2];
    for (int i = 1; i < s_d->breakCount; i++) for (int k = 0; k < 3; k++) s_d->breaks[i - 1][k] = s_d->breaks[i][k];
    s_d->breakCount--;
    return true;
}

bool Mp::takeInventory(PlayerData& out) {
    if (s_role != GUEST || !s_d || !s_d->invReady) return false;
    s_d->invReady = false;
    out = s_d->inv;
    return true;
}

void Mp::saveGuestData() {
    if (s_multiHost) {   // 1.3: every guest's file
        for (int g = 0; g < ctxCount(); g++) { selectCtx(g); if (s_guestIn) writeGuestFile(); }
        selectCtx(0);
        return;
    }
    if (s_role == HOST && s_guestIn) writeGuestFile();
}

bool Mp::allAsleep() {
    if (s_multiHost) {   // 1.3: every living guest in this dimension
        saveCtx();
        for (int g = 0; g < ctxCount(); g++) {
            const Ctx& c = s_ctx[g];
            if (!c.guestIn || !c.peerValid || c.peer.dim != s_dim || (c.peer.flags & PF_DEAD)) continue;
            if (!(c.peer.flags & PF_ASLEEP)) return false;
        }
        return true;
    }
    if (s_role != HOST || !s_guestIn || !s_peerValid || s_peer.dim != s_dim || (s_peer.flags & PF_DEAD)) return true;
    return (s_peer.flags & PF_ASLEEP) != 0;
}

Mp::Others Mp::othersIn(int dim) {
    Others o = { 0, 0, 0, 0 };
    if (s_role == NONE) return o;
    if (s_multiHost) {
        saveCtx();
        for (int g = 0; g < ctxCount(); g++) {
            const Ctx& c = s_ctx[g];
            if (!c.guestIn) continue;
            // a guest that is still joining (no state yet, or on its loading screen) counts as here and not ready: nobody leaves without it
            if (!c.peerValid || ((c.peer.flags & PF_LOADING) && !(c.peer.flags & PF_DEAD))) { o.alive++; continue; }
            if (c.peer.dim != dim) continue;
            if (c.peer.flags & PF_DEAD) { o.dead++; if (c.peer.pad & PAD_RESPAWN_WAIT) o.waiting++; }
            else { o.alive++; if (c.peer.flags & PF_PORTAL) o.ready++; }
        }
        return o;
    }
    if (s_role == GUEST && Net::multi()) {   // the host and the other guests
        const int me = Net::mySlot();
        for (int slot = 0; slot < 4; slot++) {
            if (slot == me) continue;
            PState p;
            if (Net::playerState(slot, &p, sizeof(p)) != (int)sizeof(p) || p.kind != STATE_KIND || p.dim != dim) continue;
            if (p.flags & PF_DEAD) { o.dead++; if (p.pad & PAD_RESPAWN_WAIT) o.waiting++; }
            else { o.alive++; if (p.flags & PF_PORTAL) o.ready++; }
        }
        return o;
    }
    Partner pt;
    if (partner(pt) && pt.dim == dim) {
        if (pt.dead) { o.dead++; if (pt.respawnWait) o.waiting++; }
        else { o.alive++; if (pt.portalReady) o.ready++; }
    }
    return o;
}

void Mp::furnaceOpened(int gx, int gy, int gz) {
    if (s_role != GUEST || !s_d) return;
    Data& d = *s_d;
    d.fwUsed = true; d.fwX = gx; d.fwY = (s16)gy; d.fwZ = gz;
    FurnaceData* f = Furnace::find(gx, gy, gz);
    if (f) d.fwLast = furnState(*f); else memset(&d.fwLast, 0, sizeof(d.fwLast));
    MCell c;
    putCell(c, M_FURN_REQ, gx, gy, gz);
    Net::send(&c, sizeof(c));
}

void Mp::useMob(int index, int heldType, int slot) {
    const u8 m[4] = { M_MOB_USE, (u8)index, (u8)heldType, (u8)slot };
    Net::send(m, 4);
}

namespace { int s_useFrom = 0; }   // 1.3: the guest whose mob use was popped last (mobUseResult answers it)

bool Mp::popMobUse(int& index, int& heldType, int& slot) {
    if (s_multiHost) {
        saveCtx();
        for (int g = 0; g < ctxCount(); g++) {
            Data* d = s_ctx[g].d;
            if (!d || d->mobUseN == 0) continue;
            index = d->mobUse[0][0]; heldType = d->mobUse[0][1]; slot = d->mobUse[0][2];
            for (int i = 1; i < d->mobUseN; i++) memcpy(d->mobUse[i - 1], d->mobUse[i], 3);
            d->mobUseN--;
            s_useFrom = g;
            return true;
        }
        return false;
    }
    if (!s_d || s_d->mobUseN == 0) return false;
    index = s_d->mobUse[0][0]; heldType = s_d->mobUse[0][1]; slot = s_d->mobUse[0][2];
    for (int i = 1; i < s_d->mobUseN; i++) memcpy(s_d->mobUse[i - 1], s_d->mobUse[i], 3);
    s_d->mobUseN--;
    return true;
}

void Mp::mobUseResult(int slot, int heldType, int bits) {
    const u8 m[4] = { M_MOB_RESULT, (u8)slot, (u8)heldType, (u8)bits };
    if (s_multiHost) { selectCtx(s_useFrom); Net::send(m, 4); selectCtx(0); return; }
    Net::send(m, 4);
}

bool Mp::popMobResult(int& slot, int& heldType, int& bits) {
    if (!s_d || s_d->mobResN == 0) return false;
    slot = s_d->mobRes[0][0]; heldType = s_d->mobRes[0][1]; bits = s_d->mobRes[0][2];
    for (int i = 1; i < s_d->mobResN; i++) memcpy(s_d->mobRes[i - 1], s_d->mobRes[i], 3);
    s_d->mobResN--;
    return true;
}

void Mp::setGuestOp(bool op) {
    if (s_role != HOST || !s_guestIn) return;
    s_guestOp = op;
    sendOp();
    writeGuestFile();
}

bool Mp::guestOp() { return s_role == HOST && s_guestIn && s_guestOp; }

const char* Mp::guestNameAt(int k) {
    if (!s_multiHost) return k == 0 && s_role == HOST && s_guestIn ? s_peerName : "";
    if (k < 0 || k >= ctxCount()) return "";
    saveCtx();
    return s_ctx[k].guestIn ? s_ctx[k].peerName : "";
}

bool Mp::guestPresentAt(int k) {
    if (!s_multiHost) return k == 0 && s_role == HOST && s_guestIn;
    if (k < 0 || k >= ctxCount()) return false;
    saveCtx();
    return s_ctx[k].guestIn;
}

bool Mp::guestOpAt(int k) {
    if (!s_multiHost) return k == 0 && guestOp();
    if (k < 0 || k >= ctxCount()) return false;
    saveCtx();
    return s_ctx[k].guestIn && s_ctx[k].guestOp;
}

void Mp::setGuestOpAt(int k, bool op) {
    if (!s_multiHost) { if (k == 0) setGuestOp(op); return; }
    if (k < 0 || k >= ctxCount()) return;
    selectCtx(k);
    setGuestOp(op);
    selectCtx(0);
}

int Mp::guestRideAt(int k) {
    if (!s_multiHost) return k == 0 ? guestRide() : -1;
    if (k < 0 || k >= ctxCount()) return -1;
    saveCtx();
    return s_ctx[k].guestIn ? s_ctx[k].guestRide : -1;
}

void Mp::requestWorld(WorldRequest r) {
    if (s_role != GUEST) return;
    const u8 m[2] = { M_OP_REQ, (u8)r };
    Net::send(m, 2);
}

Mp::WorldRequest Mp::popWorldRequest() {
    if (s_multiHost) {   // 1.3: any guest with OP
        saveCtx();
        for (int g = 0; g < ctxCount(); g++) {
            Ctx& c = s_ctx[g];
            const int r = c.worldReq;
            c.worldReq = 0;
            if (g == s_cur) s_worldReq = 0;
            if (r && c.guestIn && c.guestOp) return (WorldRequest)r;
        }
        return REQ_NONE;
    }
    const int r = s_worldReq;
    s_worldReq = 0;
    return s_role == HOST && s_guestOp ? (WorldRequest)r : REQ_NONE;
}

void Mp::rideMob(int index) {
    if (s_role != GUEST) return;
    const u8 m[2] = { M_RIDE, (u8)(index < 0 || index > 254 ? 255 : index) };
    Net::send(m, 2);
}

int Mp::guestRide() { return s_role == HOST && s_guestIn ? s_guestRide : -1; }

bool Mp::partner(Partner& out) {
    out.present = false;
    if (s_role == NONE || !s_peerValid || (s_role == HOST && !s_guestIn)) return false;
    out.present = true;
    out.dim = s_peer.dim;
    out.dead = (s_peer.flags & PF_DEAD) != 0;
    out.respawnWait = (s_peer.pad & PAD_RESPAWN_WAIT) != 0;
    out.portalReady = (s_peer.flags & PF_PORTAL) != 0;
    out.loading = (s_peer.flags & PF_LOADING) != 0;
    out.x = s_peer.x; out.y = s_peer.y; out.z = s_peer.z; out.yaw = s_peer.yaw / 64.0f;
    return true;
}

void Mp::sendTravel(int dim) {
    const u8 m[2] = { M_TRAVEL, (u8)(s8)dim };
    if (s_multiHost) {   // 1.3: every living guest that was here (they were all waiting in a portal)
        const int from = s_dim;
        for (int g = 0; g < ctxCount(); g++) {
            selectCtx(g);
            if (s_guestIn && s_peerValid && s_peer.dim == from && !(s_peer.flags & PF_DEAD)) Net::send(m, 2);
        }
        selectCtx(0);
        return;
    }
    if (s_role != HOST || !s_guestIn) return;
    Net::send(m, 2);
}

bool Mp::popTravel(int& dim) {
    if (s_role != GUEST || s_travelDim == 99) return false;
    dim = s_travelDim;
    s_travelDim = 99;
    return true;
}

void Mp::setWide(bool w) { if (s_role == HOST) s_wide = w; }
bool Mp::wide() {
    if (s_role == HOST) return s_wide;
    return s_role == GUEST && s_peerValid && (s_peer.pad & PAD_WIDE) != 0;
}
bool Mp::peerIsDSi() { return s_role != NONE && s_peerValid && (s_peer.pad & PAD_DSI) != 0; }
void Mp::setDsiMode(bool on) { if (s_role == HOST) s_dsiMode = on; }
bool Mp::hostDsiMode() { return s_role == GUEST && s_peerValid && (s_peer.pad & PAD_DSI_MODE) != 0; }
void Mp::setFastMode(bool on) { if (s_role == HOST) s_fastMode = on; }
bool Mp::hostFastMode() { return s_role == GUEST && s_peerValid && (s_peer.pad & PAD_FAST_MODE) != 0; }

namespace { bool s_smValid = false; float s_smX, s_smY, s_smZ, s_smYaw, s_smPitch; }

bool Mp::remoteSmoothed(Remote& out) {
    if (!remote(out)) { s_smValid = false; return false; }
    const float dx = out.x - s_smX, dy = out.y - s_smY, dz = out.z - s_smZ;
    if (!s_smValid || dx * dx + dy * dy + dz * dz > 16.0f) {
        s_smX = out.x; s_smY = out.y; s_smZ = out.z; s_smYaw = out.yaw; s_smPitch = out.pitch;
        s_smValid = true;
    } else {
        s_smX += dx * 0.5f; s_smY += dy * 0.5f; s_smZ += dz * 0.5f;
        s_smYaw += wrapDeg(out.yaw - s_smYaw) * 0.5f;
        s_smPitch += (out.pitch - s_smPitch) * 0.5f;
    }
    out.x = s_smX; out.y = s_smY; out.z = s_smZ; out.yaw = s_smYaw; out.pitch = s_smPitch;
    return true;
}
