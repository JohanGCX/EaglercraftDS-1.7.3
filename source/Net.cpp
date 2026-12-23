#include "Net.h"
#include <dswifi9.h>
#include <string.h>
#include <stdio.h>
#include <new>

namespace {

// Game id in the beacon: "MCD" + the protocol version (hosts of other programs are never listed)
const u32 GAME_ID_BASE = 0x4D434400;
const int MAX_LISTED = 8;
const u8 MAGIC = 0xC5;
const int TIMEOUT_FRAMES = 120;   // 2 s without a frame from the other side

bool s_started = false, s_hosting = false, s_scanning = false, s_joining = false;
int s_apIndex[MAX_LISTED];        // scanList position -> DSWiFi access point index
int s_listed = 0;

// ---- frame layout (CMD and REPLY) ----
struct __attribute__((packed)) FrameHeader {
    u8 magic, stateLen, msgCount;
    u16 seq;          // frame sequence (loss statistics)
    u16 ackMsg;       // last reliable message id delivered in order from the other side
    u16 firstMsg;     // id of the first reliable message in this frame (the next ones follow: +1, +2...)
    u32 bulkAck;      // guest: bytes of the bulk stream received in order (host: 0)
};
const int FRAME_SIZE = Net::CMD_SIZE;   // CMD and REPLY have the same size
const int PAYLOAD = FRAME_SIZE - (int)sizeof(FrameHeader);

// received frames, copied by the handler (interrupt) and read by update()
struct RxSlot { u8 data[FRAME_SIZE]; u16 len; };
volatile RxSlot s_rx[4];
volatile u32 s_rxHead = 0, s_rxTail = 0;

void pushRx(int base, int len) {
    const u32 t = s_rxTail;
    if (t - s_rxHead >= 4) return;   // full: the frame is dropped (the next one carries the same unacknowledged messages)
    if (len > FRAME_SIZE) len = FRAME_SIZE;
    volatile RxSlot& r = s_rx[t & 3];
    Wifi_RxRawReadPacket(base, len, (void*)r.data);
    r.len = (u16)len;
    s_rxTail = t + 1;
}

// ---- bulk stream (host -> guest, DATA frames): chunk data. The guest acknowledges in its REPLY header how many bytes it has in order.
const u8 BULK_MAGIC = 0xB7;
const int BULK_PIECE = 480;               // data bytes per DATA frame
const int BULK_RING = 4096;               // host: bytes queued and not acknowledged yet
const int BULK_WINDOW = 4 * BULK_PIECE;   // host: bytes sent ahead of the acknowledgement
const int BULK_IN = 2048;                 // guest: bytes received in order, not read by the game yet
const int BULK_RX_SLOTS = 4;
struct __attribute__((packed)) BulkHeader { u8 magic, pad; u16 len; u32 offset; };
const int BULK_FRAME = (int)sizeof(BulkHeader) + BULK_PIECE;
struct BulkRx { u8 data[BULK_FRAME]; u16 len; };
struct BulkHost { u8 ring[BULK_RING]; u8 frame[BULK_FRAME]; };
const u8 SNAP_MAGIC = 0xB8;                // host -> guest DATA frame with no acknowledgement: the latest snapshot wins
struct BulkGuest { BulkRx rx[BULK_RX_SLOTS]; u8 in[BULK_IN]; u8 snap[BULK_FRAME]; u16 snapLen; bool snapNew; };
BulkHost* s_bh = nullptr;
BulkGuest* volatile s_bg = nullptr;
u32 s_bulkWrite = 0, s_bulkAcked = 0, s_bulkSend = 0;   // host: stream offsets
int s_bulkInterval = 2, s_bulkTimer = 0, s_bulkStall = 0;
u32 s_bulkResent = 0;
volatile u32 s_brxHead = 0, s_brxTail = 0;              // guest: DATA frames copied by the handler
u32 s_bulkRxOff = 0;                                    // guest: bytes received in order
int s_inStart = 0, s_inLen = 0;                         // guest: unread bytes in BulkGuest::in

void pushRxMulti(int aid, int base, int len);   // 1.3, below

void fromHostHandler(Wifi_MPPacketType type, int base, int len) {
    if (type == WIFI_MPTYPE_CMD) { pushRx(base, len); return; }
    BulkGuest* g = s_bg;
    if (type != WIFI_MPTYPE_DATA || !g) return;
    const u32 t = s_brxTail;
    if (t - s_brxHead >= (u32)BULK_RX_SLOTS) return;   // full: not acknowledged, the host sends it again
    if (len > BULK_FRAME) len = BULK_FRAME;
    BulkRx& r = g->rx[t % BULK_RX_SLOTS];
    Wifi_RxRawReadPacket(base, len, r.data);
    r.len = (u16)len;
    s_brxTail = t + 1;
}

bool s_multi = false;   // 1.3: a game of up to 4 players (DSi host), see the multi section below
int s_mySlot = 0;       // 1.3: guest of a multi game: its slot (1..3), from the host's WELCOME
void readDown(const u8* d, int len);   // 1.3, below

void fromGuestHandler(Wifi_MPPacketType type, int aid, int base, int len) {
    if (type != WIFI_MPTYPE_REPLY) return;
    if (s_multi) pushRxMulti(aid, base, len);
    else pushRx(base, len);
}

// ---- reliable messages: an outgoing queue (unacknowledged first) and an incoming queue (delivered in order) ----
const int OUT_SLOTS = 32, IN_SLOTS = 16;
struct Msg { u8 len; u8 data[Net::MSG_MAX]; };
Msg s_out[OUT_SLOTS];
u16 s_outBase = 1;     // id of s_out[s_outFirst] (the oldest not acknowledged)
int s_outFirst = 0, s_outCount = 0;
u16 s_nextOut = 1;     // id the next queued message gets
Msg s_in[IN_SLOTS];
int s_inFirst = 0, s_inCount = 0;
u16 s_lastDelivered = 0;   // last id received in order

// ---- link state ----
u16 s_txSeq = 0, s_rxLastSeq = 0;
u32 s_rxFrames = 0, s_rxLost = 0, s_resent = 0;
int s_quietFrames = 0;          // frames since the last frame from the other side
bool s_peerSeen = false;
u8 s_state[Net::STATE_MAX]; int s_stateLen = 0;
u8 s_peerState[Net::STATE_MAX]; int s_peerStateLen = 0;
u16 s_lastSentFirst = 0; int s_lastSentCount = 0;
u32 s_peerBulkAck = 0;

// handshake
enum : u8 { HS_HELLO = 0xF0, HS_WELCOME = 0xF1, HS_REFUSE = 0xF2 };
enum : u8 { REFUSE_NAME = 1, REFUSE_FULL = 2 };
char s_myName[17] = "", s_guestName[17] = "";
bool s_accepted = false;        // host: the guest was accepted / guest: the host accepted us
Net::JoinState s_joinFail = Net::JOIN_NONE;
int s_kickTimer = 0;            // host: frames until the refused guest is kicked (time for the refusal to arrive)

void resetLink() {
    s_rxHead = s_rxTail = 0;
    s_outBase = 1; s_outFirst = 0; s_outCount = 0; s_nextOut = 1;
    s_inFirst = 0; s_inCount = 0; s_lastDelivered = 0;
    s_txSeq = 0; s_rxLastSeq = 0; s_rxFrames = s_rxLost = s_resent = 0;
    s_quietFrames = 0; s_peerSeen = false;
    s_stateLen = s_peerStateLen = 0;
    s_lastSentFirst = 0; s_lastSentCount = 0;
    s_accepted = false; s_guestName[0] = 0; s_kickTimer = 0;
    s_bulkWrite = s_bulkAcked = s_bulkSend = 0; s_bulkTimer = 0; s_bulkStall = 0; s_bulkResent = 0; s_bulkInterval = 2;
    s_brxHead = s_brxTail = 0; s_bulkRxOff = 0; s_inStart = s_inLen = 0;
    s_peerBulkAck = 0;
}

void freeBulk() {
    delete s_bh; s_bh = nullptr;
    BulkGuest* g = s_bg;
    s_bg = nullptr;
    delete g;
}

bool queueOut(const void* msg, int len) {
    if (len <= 0 || len > Net::MSG_MAX || s_outCount >= OUT_SLOTS) return false;
    Msg& m = s_out[(s_outFirst + s_outCount) % OUT_SLOTS];
    m.len = (u8)len;
    memcpy(m.data, msg, len);
    s_outCount++;
    s_nextOut++;
    return true;
}

void acknowledge(u16 ack) {   // drop what the other side has delivered
    while (s_outCount > 0 && (s16)(ack - s_outBase) >= 0) {
        s_outFirst = (s_outFirst + 1) % OUT_SLOTS;
        s_outCount--;
        s_outBase++;
    }
}

void deliver(const u8* data, int len);

void readMultiCmd(const u8* f, int len);   // 1.3, below

void readFrame(const u8* f, int len) {
    if (s_multi && !s_hosting) { readMultiCmd(f, len); return; }
    if (len < (int)sizeof(FrameHeader)) return;
    FrameHeader h;
    memcpy(&h, f, sizeof(h));
    if (h.magic != MAGIC) return;
    s_rxFrames++;
    if (s_peerSeen && (u16)(h.seq - s_rxLastSeq) > 1 && (u16)(h.seq - s_rxLastSeq) < 1000) s_rxLost += (u16)(h.seq - s_rxLastSeq) - 1;
    s_rxLastSeq = h.seq;
    s_peerSeen = true;
    s_quietFrames = 0;
    acknowledge(h.ackMsg);
    s_peerBulkAck = h.bulkAck;
    int p = sizeof(FrameHeader);
    if (h.stateLen && h.stateLen <= Net::STATE_MAX && p + h.stateLen <= len) {
        memcpy(s_peerState, f + p, h.stateLen);
        s_peerStateLen = h.stateLen;
    }
    p += h.stateLen;
    u16 id = h.firstMsg;
    for (int k = 0; k < h.msgCount && p < len; k++, id++) {
        const int ml = f[p++];
        if (ml <= 0 || p + ml > len) break;
        if (id == (u16)(s_lastDelivered + 1)) {   // the next one in order: delivered; anything else (old or ahead) is dropped
            deliver(f + p, ml);
        }
        p += ml;
    }
}

void sendFrame() {
    u8 f[FRAME_SIZE];
    FrameHeader h;
    h.magic = MAGIC;
    h.seq = ++s_txSeq;
    h.ackMsg = s_lastDelivered;
    h.firstMsg = s_outBase;
    h.stateLen = (u8)s_stateLen;
    h.msgCount = 0;
    h.bulkAck = s_hosting ? 0 : s_bulkRxOff;
    int p = sizeof(FrameHeader);
    memcpy(f + p, s_state, s_stateLen);
    p += s_stateLen;
    for (int k = 0; k < s_outCount; k++) {   // the oldest unacknowledged first, as many as fit
        const Msg& m = s_out[(s_outFirst + k) % OUT_SLOTS];
        if (p + 1 + m.len > FRAME_SIZE) break;
        f[p++] = m.len;
        memcpy(f + p, m.data, m.len);
        p += m.len;
        h.msgCount++;
    }
    if (h.msgCount && h.firstMsg == s_lastSentFirst) s_resent += h.msgCount < s_lastSentCount ? h.msgCount : s_lastSentCount;
    s_lastSentFirst = h.firstMsg; s_lastSentCount = h.msgCount;
    memcpy(f, &h, sizeof(h));
    if (s_hosting) Wifi_MultiplayerHostCmdTxFrame(f, p);
    else Wifi_MultiplayerClientReplyTxFrame(f, p);
}

void deliver(const u8* data, int len) {
    s_lastDelivered++;
    // handshake messages are handled here; the others go to the game
    if (len >= 1 && data[0] == HS_HELLO && s_hosting) {
        // [HELLO][version][name...]
        char name[17];
        const int n = len - 2 > 16 ? 16 : (len - 2 < 0 ? 0 : len - 2);
        memcpy(name, data + 2, n);
        name[n] = 0;
        u8 reply[2] = { HS_WELCOME, 0 };
        if (strcmp(name, s_myName) == 0) { reply[0] = HS_REFUSE; reply[1] = REFUSE_NAME; }
        else if (s_accepted) { reply[0] = HS_REFUSE; reply[1] = REFUSE_FULL; }
        queueOut(reply, 2);
        if (reply[0] == HS_WELCOME) { s_accepted = true; snprintf(s_guestName, sizeof(s_guestName), "%s", name); }
        else s_kickTimer = 60;
        return;
    }
    if (len >= 1 && (data[0] == HS_WELCOME || data[0] == HS_REFUSE) && !s_hosting) {
        if (data[0] == HS_WELCOME) { s_accepted = true; s_mySlot = len >= 2 ? data[1] : 0; }
        else s_joinFail = (len >= 2 && data[1] == REFUSE_NAME) ? Net::JOIN_REFUSED_NAME : Net::JOIN_REFUSED_FULL;
        return;
    }
    if (s_inCount >= IN_SLOTS) { s_lastDelivered--; return; }   // the game is not reading: not acknowledged, it comes again
    Msg& m = s_in[(s_inFirst + s_inCount) % IN_SLOTS];
    m.len = (u8)len;
    memcpy(m.data, data, len);
    s_inCount++;
}

// Guest: the DATA frames that arrived, in order, into BulkGuest::in
void readBulkFrames() {
    BulkGuest* g = s_bg;
    if (!g) return;
    while (s_brxHead != s_brxTail) {
        BulkRx& r = g->rx[s_brxHead % BULK_RX_SLOTS];
        if (r.len >= (int)sizeof(BulkHeader)) {
            BulkHeader h;
            memcpy(&h, r.data, sizeof(h));
            const int n = h.len;
            if (r.data[0] == 0xB9 && s_multi) {   // 1.3: this guest's downlink (acknowledgement, messages, bulk bytes)
                readDown(r.data, r.len);
            } else if (r.data[0] == SNAP_MAGIC) {   // a snapshot (items, mobs): kept until read, replaced by the next one
                memcpy(g->snap, r.data, r.len);
                g->snapLen = r.len;
                g->snapNew = true;
            } else if (h.magic == BULK_MAGIC && n > 0 && (int)sizeof(BulkHeader) + n <= r.len && h.offset == s_bulkRxOff && s_inLen + n <= BULK_IN) {
                for (int i = 0; i < n; i++) g->in[(s_inStart + s_inLen + i) % BULK_IN] = r.data[sizeof(BulkHeader) + i];
                s_inLen += n;
                s_bulkRxOff += n;
            }   // anything else (a resend of what we have, a piece after a lost one, no room): dropped, the host sends it again
        }
        const int ime = enterCriticalSection();
        s_brxHead = s_brxHead + 1;
        leaveCriticalSection(ime);
    }
}

// Host: one DATA frame every s_bulkInterval iterations, go-back-N on the acknowledged offset
void sendBulk() {
    if (!s_bh || !s_accepted) return;
    const u32 ack = s_peerBulkAck;
    if ((s32)(ack - s_bulkAcked) > 0 && (s32)(ack - s_bulkWrite) <= 0) { s_bulkAcked = ack; s_bulkStall = 0; }
    else if (s_bulkSend != s_bulkAcked) s_bulkStall++;
    if ((s32)(s_bulkSend - s_bulkAcked) < 0) s_bulkSend = s_bulkAcked;
    if (s_bulkWrite == s_bulkAcked) return;
    if (++s_bulkTimer < s_bulkInterval) return;
    if (s_bulkSend == s_bulkWrite || s_bulkSend - s_bulkAcked >= (u32)BULK_WINDOW) {
        if (s_bulkStall < 10) return;   // wait for the acknowledgement (RTT ~2 frames); after 10 frames without one, send again from it
        s_bulkSend = s_bulkAcked;
        s_bulkStall = 0;
        s_bulkResent++;
    }
    s_bulkTimer = 0;
    u32 n = s_bulkWrite - s_bulkSend;
    if (n > (u32)BULK_PIECE) n = BULK_PIECE;
    BulkHeader h;
    h.magic = BULK_MAGIC; h.pad = 0; h.len = (u16)n; h.offset = s_bulkSend;
    memcpy(s_bh->frame, &h, sizeof(h));
    for (u32 i = 0; i < n; i++) s_bh->frame[sizeof(h) + i] = s_bh->ring[(s_bulkSend + i) % BULK_RING];
    Wifi_ConnectedClient c[1];
    if (Wifi_MultiplayerGetClients(1, c) <= 0) return;
    if (Wifi_MultiplayerHostToClientDataTxFrame(c[0].association_id, s_bh->frame, sizeof(h) + n) >= 0) s_bulkSend += n;
}


// =====================================================================================================================================
// 1.3: MULTI MODE, up to 3 guests (4 players), only when the host is a DSi (main.cpp decides). The 2-player mode above is untouched.
//  - CMD (host -> all, 128 B every iteration): the latest state of every player: [magic][seq][count] then count x ([slot << 6 | len]
//    [state]); slot 0 = the host, 1..3 = the guests (the host relays each guest's REPLY state). 4 x (1 + 30) + 3 = 127 bytes.
//  - REPLY (guest -> host): the same frame as the 2-player mode (state, reliable messages, acknowledgements, bulk offset).
//  - DOWN (host -> one guest, a DATA frame, at most one per guest per iteration): [header] acknowledgement of that guest's messages,
//    the host's reliable messages for it (oldest unacknowledged first) and, every s_bulkInterval iterations, bulk stream bytes.
//    Snapshots stay separate DATA frames (SNAP_MAGIC).
//  - Budget from tools/nifitest v4 (3 clients, melonDS DS and DSi, real hardware worse): at most 2 frames with bulk bytes per iteration
//    in total, the rest of the downlink frames are small.
// =====================================================================================================================================
const u8 MULTI_CMD_MAGIC = 0xC6, DOWN_MAGIC = 0xB9;
const int MULTI_MAX = 3;
const int DOWN_MSG_BYTES = 200;   // reliable messages per DOWN frame (the rest of the frame is bulk)
const int MAX_BULK_FRAMES = 2;    // DOWN frames carrying bulk bytes per iteration, all guests together
struct __attribute__((packed)) DownHeader { u8 magic, msgCount; u16 seq; u16 ackMsg; u16 firstMsg; u16 bulkLen; u32 bulkOff; };
const int DOWN_MAX = BULK_FRAME;  // a DOWN frame fits the guest's DATA slots (BulkRx)

struct GuestLink {
    bool used, accepted, peerSeen;
    int aid, kickTimer, quietFrames;
    char name[17];
    Msg out[OUT_SLOTS]; u16 outBase; int outFirst, outCount;
    u16 lastDelivered, rxLastSeq, downSeq;
    u32 rxFrames, rxLost, resent;
    u8 state[Net::STATE_MAX]; int stateLen;
    u32 peerBulkAck;
    u8 ring[BULK_RING]; u32 bWrite, bAcked, bSend; int bTimer, bStall; u32 bResent;
    u16 ackSent; int downIdle;
    int bInterval;   // bulk bytes every bInterval iterations (1 while that guest is on its loading screen)
};
GuestLink* s_gl = nullptr;   // [MULTI_MAX] while hosting a multi game
u32 s_guestSession[MULTI_MAX] = {};   // bumped each time a guest is accepted in that link (a new player, even without a gap)
int s_maxGuests = 1;
struct GMsg { u8 g, len; u8 data[Net::MSG_MAX]; };
const int GIN_SLOTS = 32;
GMsg s_gin[GIN_SLOTS]; int s_ginFirst = 0, s_ginCount = 0;
struct RxSlotA { u8 data[FRAME_SIZE]; u16 len; s16 aid; };
volatile RxSlotA s_rxa[8];
volatile u32 s_rxaHead = 0, s_rxaTail = 0;
u8 s_cmdSeq = 0;
int s_bulkRotate = 0;
int s_curGuest = 0;   // multi host: the guest the 2-player functions (send, receive, peerState, bulk...) work on (Net::selectGuest)

// multi host: the next message of guest g (taken out of the shared queue)
int takeFrom(int g, void* out, int max) {
    for (int i = 0; i < s_ginCount; i++) {
        const int at = (s_ginFirst + i) % GIN_SLOTS;
        if (s_gin[at].g != g) continue;
        const int n = s_gin[at].len < max ? s_gin[at].len : max;
        memcpy(out, s_gin[at].data, n);
        for (int j = i; j > 0; j--) s_gin[(s_ginFirst + j) % GIN_SLOTS] = s_gin[(s_ginFirst + j - 1) % GIN_SLOTS];   // close the gap
        s_ginFirst = (s_ginFirst + 1) % GIN_SLOTS;
        s_ginCount--;
        return n;
    }
    return 0;
}
// guest of a multi game
u8 s_others[4][Net::STATE_MAX]; int s_otherLen[4] = {};
u8 s_cmdLastSeq = 0;

void pushRxMulti(int aid, int base, int len) {
    const u32 t = s_rxaTail;
    if (t - s_rxaHead >= 8) return;
    if (len > FRAME_SIZE) len = FRAME_SIZE;
    volatile RxSlotA& r = s_rxa[t & 7];
    Wifi_RxRawReadPacket(base, len, (void*)r.data);
    r.len = (u16)len;
    r.aid = (s16)aid;
    s_rxaTail = t + 1;
}

void resetGuestLink(GuestLink& g) {
    g.used = g.accepted = g.peerSeen = false;
    g.aid = 0; g.kickTimer = 0; g.quietFrames = 0;
    g.name[0] = 0;
    g.outBase = 1; g.outFirst = 0; g.outCount = 0;
    g.lastDelivered = 0; g.rxLastSeq = 0; g.downSeq = 0;
    g.rxFrames = g.rxLost = g.resent = 0;
    g.stateLen = 0;
    g.peerBulkAck = 0;
    g.bWrite = g.bAcked = g.bSend = 0; g.bTimer = 0; g.bStall = 0; g.bResent = 0;
    g.ackSent = 0; g.downIdle = 0;
    g.bInterval = 2;
}

bool queueOutTo(GuestLink& g, const void* msg, int len) {
    if (len <= 0 || len > Net::MSG_MAX || g.outCount >= OUT_SLOTS) return false;
    Msg& m = g.out[(g.outFirst + g.outCount) % OUT_SLOTS];
    m.len = (u8)len;
    memcpy(m.data, msg, len);
    g.outCount++;
    return true;
}

void acknowledgeTo(GuestLink& g, u16 ack) {
    while (g.outCount > 0 && (s16)(ack - g.outBase) >= 0) {
        g.outFirst = (g.outFirst + 1) % OUT_SLOTS;
        g.outCount--;
        g.outBase++;
    }
}

// host: a message from guest gi, in order
void deliverFrom(int gi, const u8* data, int len) {
    GuestLink& g = s_gl[gi];
    g.lastDelivered++;
    if (len >= 1 && data[0] == HS_HELLO) {   // [HELLO][version][name...]
        char name[17];
        const int n = len - 2 > 16 ? 16 : (len - 2 < 0 ? 0 : len - 2);
        memcpy(name, data + 2, n);
        name[n] = 0;
        bool taken = strcmp(name, s_myName) == 0;
        for (int k = 0; k < s_maxGuests; k++) if (k != gi && s_gl[k].accepted && strcmp(s_gl[k].name, name) == 0) taken = true;
        u8 reply[2] = { HS_WELCOME, (u8)(gi + 1) };   // the guest's slot (1..3)
        if (taken) { reply[0] = HS_REFUSE; reply[1] = REFUSE_NAME; }
        queueOutTo(g, reply, 2);
        if (!taken) { g.accepted = true; snprintf(g.name, sizeof(g.name), "%s", name); s_guestSession[gi]++; }
        else g.kickTimer = 60;
        return;
    }
    if (!g.accepted) return;
    if (s_ginCount >= GIN_SLOTS) { g.lastDelivered--; return; }   // the game is not reading: comes again
    GMsg& m = s_gin[(s_ginFirst + s_ginCount) % GIN_SLOTS];
    m.g = (u8)gi; m.len = (u8)len;
    memcpy(m.data, data, len);
    s_ginCount++;
}

// host: a REPLY from guest gi (the 2-player frame layout)
void readReplyFrom(int gi, const u8* f, int len) {
    GuestLink& g = s_gl[gi];
    if (len < (int)sizeof(FrameHeader)) return;
    FrameHeader h;
    memcpy(&h, f, sizeof(h));
    if (h.magic != MAGIC) return;
    g.rxFrames++;
    if (g.peerSeen && (u16)(h.seq - g.rxLastSeq) > 1 && (u16)(h.seq - g.rxLastSeq) < 1000) g.rxLost += (u16)(h.seq - g.rxLastSeq) - 1;
    g.rxLastSeq = h.seq;
    g.peerSeen = true;
    g.quietFrames = 0;
    acknowledgeTo(g, h.ackMsg);
    g.peerBulkAck = h.bulkAck;
    int p = sizeof(FrameHeader);
    if (h.stateLen && h.stateLen <= Net::STATE_MAX && p + h.stateLen <= len) { memcpy(g.state, f + p, h.stateLen); g.stateLen = h.stateLen; }
    p += h.stateLen;
    u16 id = h.firstMsg;
    for (int k = 0; k < h.msgCount && p < len; k++, id++) {
        const int ml = f[p++];
        if (ml <= 0 || p + ml > len) break;
        if (id == (u16)(g.lastDelivered + 1)) deliverFrom(gi, f + p, ml);
        p += ml;
    }
}

int guestByAid(int aid) {
    for (int k = 0; k < s_maxGuests; k++) if (s_gl[k].used && s_gl[k].aid == aid) return k;
    return -1;
}

// host: the guests DSWiFi has, matched to the links (new ones get a free link, gone ones are freed), and the timeouts
void syncGuests() {
    Wifi_ConnectedClient c[MULTI_MAX];
    const int n = Wifi_MultiplayerGetClients(s_maxGuests, c);
    for (int k = 0; k < s_maxGuests; k++) {
        GuestLink& g = s_gl[k];
        if (!g.used) continue;
        bool there = false;
        for (int i = 0; i < n; i++) if (c[i].association_id == g.aid) there = true;
        if (g.kickTimer > 0 && --g.kickTimer == 0) { Wifi_MultiplayerKickClientByAID(g.aid); there = false; }
        if (++g.quietFrames > TIMEOUT_FRAMES && g.peerSeen) { if (there) Wifi_MultiplayerKickClientByAID(g.aid); there = false; }
        if (!there) resetGuestLink(g);
    }
    for (int i = 0; i < n; i++) {
        if (guestByAid(c[i].association_id) >= 0) continue;
        for (int k = 0; k < s_maxGuests; k++) {
            if (s_gl[k].used) continue;
            resetGuestLink(s_gl[k]);
            s_gl[k].used = true;
            s_gl[k].aid = c[i].association_id;
            break;
        }
    }
}

void sendMultiCmd() {
    u8 f[FRAME_SIZE];
    int p = 3;
    int count = 0;
    if (s_stateLen > 0 && p + 1 + s_stateLen <= FRAME_SIZE) { f[p++] = (u8)(s_stateLen & 63); memcpy(f + p, s_state, s_stateLen); p += s_stateLen; count++; }
    for (int k = 0; k < s_maxGuests; k++) {
        const GuestLink& g = s_gl[k];
        if (!g.accepted || g.stateLen <= 0 || p + 1 + g.stateLen > FRAME_SIZE) continue;
        f[p++] = (u8)(((k + 1) << 6) | (g.stateLen & 63));
        memcpy(f + p, g.state, g.stateLen);
        p += g.stateLen;
        count++;
    }
    f[0] = MULTI_CMD_MAGIC; f[1] = ++s_cmdSeq; f[2] = (u8)count;
    Wifi_MultiplayerHostCmdTxFrame(f, p);
}

// host: the DOWN frame of guest k (if it has something to say), with bulk bytes when 'bulkOk'
void sendDown(int k, bool& bulkUsed, bool bulkOk) {
    GuestLink& g = s_gl[k];
    u8 f[DOWN_MAX];
    DownHeader h;
    h.magic = DOWN_MAGIC; h.msgCount = 0; h.seq = ++g.downSeq; h.ackMsg = g.lastDelivered; h.firstMsg = g.outBase;
    h.bulkLen = 0; h.bulkOff = 0;
    int p = sizeof(DownHeader);
    for (int i = 0; i < g.outCount; i++) {
        const Msg& m = g.out[(g.outFirst + i) % OUT_SLOTS];
        if (p - (int)sizeof(DownHeader) + 1 + m.len > DOWN_MSG_BYTES) break;
        f[p++] = m.len;
        memcpy(f + p, m.data, m.len);
        p += m.len;
        h.msgCount++;
    }
    // bulk: the same go-back-N as the 2-player stream, per guest
    bulkUsed = false;
    if (g.accepted) {
        const u32 ack = g.peerBulkAck;
        if ((s32)(ack - g.bAcked) > 0 && (s32)(ack - g.bWrite) <= 0) { g.bAcked = ack; g.bStall = 0; }
        else if (g.bSend != g.bAcked) g.bStall++;
        if ((s32)(g.bSend - g.bAcked) < 0) g.bSend = g.bAcked;
        if (bulkOk && g.bWrite != g.bAcked && ++g.bTimer >= g.bInterval) {
            bool go = true;
            if (g.bSend == g.bWrite || g.bSend - g.bAcked >= (u32)BULK_WINDOW) {
                if (g.bStall < 10) go = false;
                else { g.bSend = g.bAcked; g.bStall = 0; g.bResent++; }
            }
            if (go) {
                u32 n = g.bWrite - g.bSend;
                const u32 room = (u32)(DOWN_MAX - p);
                if (n > room) n = room;
                if (n > 0) {
                    h.bulkLen = (u16)n; h.bulkOff = g.bSend;
                    for (u32 i = 0; i < n; i++) f[p + i] = g.ring[(g.bSend + i) % BULK_RING];
                    p += n;
                    g.bTimer = 0;
                    bulkUsed = true;
                }
            }
        }
    }
    // nothing new: a frame now and then anyway (the acknowledgement of the guest's messages, keepalive of the downlink)
    const bool ackChanged = h.ackMsg != g.ackSent;
    if (h.msgCount == 0 && h.bulkLen == 0 && !ackChanged && ++g.downIdle < 6) return;
    g.downIdle = 0;
    memcpy(f, &h, sizeof(h));
    if (Wifi_MultiplayerHostToClientDataTxFrame(g.aid, f, p) >= 0) {
        g.ackSent = h.ackMsg;
        if (h.bulkLen) g.bSend += h.bulkLen;
    }
}

void multiHostUpdate() {
    while (s_rxaHead != s_rxaTail) {
        u8 f[FRAME_SIZE];
        int len, aid;
        {
            const int ime = enterCriticalSection();
            const volatile RxSlotA& r = s_rxa[s_rxaHead & 7];
            len = r.len; aid = r.aid;
            for (int i = 0; i < len; i++) f[i] = r.data[i];
            s_rxaHead = s_rxaHead + 1;
            leaveCriticalSection(ime);
        }
        const int gi = guestByAid(aid);
        if (gi >= 0) readReplyFrom(gi, f, len);
    }
    syncGuests();
    sendMultiCmd();
    int bulkFrames = 0;
    for (int i = 0; i < s_maxGuests; i++) {
        const int k = (s_bulkRotate + i) % s_maxGuests;   // who gets the bulk turns first rotates
        if (!s_gl[k].used || !s_gl[k].peerSeen) continue;
        bool used = false;
        sendDown(k, used, bulkFrames < MAX_BULK_FRAMES);
        if (used) bulkFrames++;
    }
    s_bulkRotate = (s_bulkRotate + 1) % s_maxGuests;
}

// guest: the host's CMD of a multi game: every player's state
void readMultiCmd(const u8* f, int len) {
    if (len < 3 || f[0] != MULTI_CMD_MAGIC) return;
    s_rxFrames++;
    if (s_peerSeen && (u8)(f[1] - s_cmdLastSeq) > 1 && (u8)(f[1] - s_cmdLastSeq) < 200) s_rxLost += (u8)(f[1] - s_cmdLastSeq) - 1;
    s_cmdLastSeq = f[1];
    s_peerSeen = true;
    s_quietFrames = 0;
    int seen = 0;
    int p = 3;
    for (int k = 0; k < f[2] && p < len; k++) {
        const int slot = f[p] >> 6, n = f[p] & 63;
        p++;
        if (n > Net::STATE_MAX || p + n > len) break;
        memcpy(s_others[slot], f + p, n);
        s_otherLen[slot] = n;
        seen |= 1 << slot;
        if (slot == 0) { memcpy(s_peerState, f + p, n); s_peerStateLen = n; }
        p += n;
    }
    for (int s = 1; s < 4; s++) if (!(seen & (1 << s))) s_otherLen[s] = 0;   // a guest that left
}

// guest: its DOWN frame
void readDown(const u8* d, int len) {
    if (len < (int)sizeof(DownHeader)) return;
    DownHeader h;
    memcpy(&h, d, sizeof(h));
    acknowledge(h.ackMsg);
    int p = sizeof(DownHeader);
    u16 id = h.firstMsg;
    for (int k = 0; k < h.msgCount && p < len; k++, id++) {
        const int ml = d[p++];
        if (ml <= 0 || p + ml > len) return;
        if (id == (u16)(s_lastDelivered + 1)) deliver(d + p, ml);
        p += ml;
    }
    BulkGuest* g = s_bg;
    const int n = h.bulkLen;
    if (g && n > 0 && p + n <= len && h.bulkOff == s_bulkRxOff && s_inLen + n <= BULK_IN) {
        for (int i = 0; i < n; i++) g->in[(s_inStart + s_inLen + i) % BULK_IN] = d[p + i];
        s_inLen += n;
        s_bulkRxOff += n;
    }
}

bool waitModeReady() {   // a mode change takes a few frames
    for (int f = 0; f < 120; f++) {
        if (Wifi_LibraryModeReady()) return true;
        swiWaitForVBlank();
    }
    return Wifi_LibraryModeReady();
}

}  // namespace

bool Net::start() {
    if (s_started) return true;
    s_started = Wifi_InitDefault(INIT_ONLY | WIFI_LOCAL_ONLY);
    return s_started;
}

bool Net::started() { return s_started; }

bool Net::hostBegin(const char* username, const char* worldName, int maxGuests) {
    if (!start()) return false;
    stop();
    resetLink();
    s_maxGuests = maxGuests < 1 ? 1 : (maxGuests > MULTI_MAX ? MULTI_MAX : maxGuests);
    s_multi = s_maxGuests > 1;   // 1.3: 3-4 players (the caller only asks on a DSi)
    if (s_multi) {
        s_gl = new (std::nothrow) GuestLink[MULTI_MAX];
        if (!s_gl) { s_multi = false; s_maxGuests = 1; return false; }
        for (int k = 0; k < MULTI_MAX; k++) resetGuestLink(s_gl[k]);
        s_ginFirst = s_ginCount = 0; s_rxaHead = s_rxaTail = 0; s_bulkRotate = 0;
    } else {
        s_bh = new (std::nothrow) BulkHost;
        if (!s_bh) return false;
    }
    snprintf(s_myName, sizeof(s_myName), "%s", username);
    Wifi_MultiplayerHostMode(s_maxGuests, CMD_SIZE, REPLY_SIZE);   // 2-player mode: one guest
    Wifi_MultiplayerFromClientSetPacketHandler(fromGuestHandler);
    if (!waitModeReady()) return false;
    char name[DSWIFI_BEACON_NAME_SIZE];
    memset(name, 0, sizeof(name));
    const int n = (int)strnlen(username, 16);
    memcpy(name, username, n);
    Wifi_MultiplayerHostName(name, (u8)n);   // ASCII (usernames are A-Z a-z 0-9 _), not the firmware's UTF-16
    char ssid[33];
    snprintf(ssid, sizeof(ssid), "%s", worldName && worldName[0] ? worldName : "World");
    Wifi_SetChannel(6);
    Wifi_MultiplayerAllowNewClients(true);
    Wifi_BeaconStart(ssid, GAME_ID_BASE | PROTOCOL_VERSION | (s_multi ? MULTI_FLAG : 0));   // 1.3: bit 7 = a multi game
    s_hosting = true;
    return true;
}

bool Net::hosting() { return s_hosting; }

void Net::scanBegin() {
    if (!start()) return;
    stop();
    resetLink();
    Wifi_MultiplayerClientMode(REPLY_SIZE);
    if (!waitModeReady()) return;
    Wifi_MultiplayerFromHostSetPacketHandler(fromHostHandler);
    Wifi_ScanMode();
    s_scanning = true;
    s_listed = 0;
}

int Net::scanList(HostInfo* out, int max) {
    if (!s_scanning) return 0;
    const int count = Wifi_GetNumAP();
    s_listed = 0;
    for (int i = 0; i < count && s_listed < max && s_listed < MAX_LISTED; i++) {
        Wifi_AccessPoint ap;
        if (Wifi_GetAPData(i, &ap) != WIFI_RETURN_OK) continue;
        if ((ap.nintendo.game_id & 0xFFFFFF00u) != GAME_ID_BASE) continue;   // another game or program
        HostInfo& h = out[s_listed];
        const int n = ap.nintendo.name_len < 16 ? ap.nintendo.name_len : 16;
        memcpy(h.name, ap.nintendo.name, n);
        h.name[n] = 0;
        for (int k = 0; k < n; k++) if ((u8)h.name[k] < 32 || (u8)h.name[k] > 126) h.name[k] = '?';
        snprintf(h.world, sizeof(h.world), "%.32s", ap.ssid);
        h.players = ap.nintendo.players_current;
        h.maxPlayers = ap.nintendo.players_max;
        h.open = ap.nintendo.allows_connections != 0;
        h.versionOk = (ap.nintendo.game_id & 0x7F) == PROTOCOL_VERSION;
        h.multi = (ap.nintendo.game_id & MULTI_FLAG) != 0;
        h.rssi = ap.rssi;
        s_apIndex[s_listed++] = i;
    }
    return s_listed;
}

bool Net::joinBegin(int index, const char* username) {
    if (!s_scanning || index < 0 || index >= s_listed) return false;
    Wifi_AccessPoint ap;
    if (Wifi_GetAPData(s_apIndex[index], &ap) != WIFI_RETURN_OK) return false;
    BulkGuest* g = new (std::nothrow) BulkGuest;
    if (!g) return false;
    if (Wifi_ConnectOpenAP(&ap) != 0) { delete g; return false; }
    resetLink();
    s_multi = (ap.nintendo.game_id & MULTI_FLAG) != 0;   // 1.3: the host's CMD and DOWN frames of a multi game
    s_mySlot = 0;
    for (int k = 0; k < 4; k++) s_otherLen[k] = 0;
    s_bg = g;
    snprintf(s_myName, sizeof(s_myName), "%s", username);
    s_joinFail = JOIN_NONE;
    s_joining = true;
    // HELLO goes in the first REPLY frames once associated (queued now, sent by update)
    u8 hello[2 + 16];
    hello[0] = HS_HELLO;
    hello[1] = PROTOCOL_VERSION;
    const int n = (int)strnlen(username, 16);
    memcpy(hello + 2, username, n);
    queueOut(hello, 2 + n);
    return true;
}

Net::JoinState Net::joinState() {
    if (!s_joining) return JOIN_NONE;
    if (s_joinFail != JOIN_NONE) return s_joinFail;
    const int st = Wifi_AssocStatus();
    if (st == ASSOCSTATUS_CANNOTCONNECT) return JOIN_FAILED;
    if (st != ASSOCSTATUS_ASSOCIATED) return s_accepted ? JOIN_LOST : JOIN_CONNECTING;
    if (s_peerSeen && s_quietFrames > TIMEOUT_FRAMES) return JOIN_LOST;
    if (!s_peerSeen && s_quietFrames > 2 * TIMEOUT_FRAMES) return JOIN_FAILED;   // associated, but the host never answered
    return s_accepted ? JOIN_ACCEPTED : JOIN_HANDSHAKE;
}

void Net::stop() {
    if (!s_started) return;
    if (s_hosting || s_scanning || s_joining) Wifi_IdleMode();
    s_hosting = s_scanning = s_joining = false;
    s_listed = 0;
    resetLink();
    freeBulk();
    delete[] s_gl; s_gl = nullptr;   // 1.3
    s_multi = false; s_maxGuests = 1; s_mySlot = 0; s_curGuest = 0;
    s_ginFirst = s_ginCount = 0;
    for (int k = 0; k < 4; k++) s_otherLen[k] = 0;
}

void Net::update() {
    if (!s_hosting && !(s_joining && Wifi_AssocStatus() == ASSOCSTATUS_ASSOCIATED)) return;
    if (s_hosting && s_multi) { if (s_gl) multiHostUpdate(); return; }   // 1.3
    // read what arrived
    while (s_rxHead != s_rxTail) {
        u8 f[FRAME_SIZE];
        int len;
        {
            const int ime = enterCriticalSection();
            const volatile RxSlot& r = s_rx[s_rxHead & 3];
            len = r.len;
            for (int i = 0; i < len; i++) f[i] = r.data[i];
            s_rxHead = s_rxHead + 1;
            leaveCriticalSection(ime);
        }
        readFrame(f, len);
    }
    if (!s_hosting) readBulkFrames();
    s_quietFrames++;
    if (s_hosting) {
        const bool guestThere = Wifi_MultiplayerGetNumClients() > 0;
        if (s_kickTimer > 0 && --s_kickTimer == 0) {   // the refused guest got its answer: disconnect it
            Wifi_ConnectedClient c[1];
            if (Wifi_MultiplayerGetClients(1, c) > 0) Wifi_MultiplayerKickClientByAID(c[0].association_id);
        }
        if (!guestThere || (s_peerSeen && s_quietFrames > TIMEOUT_FRAMES)) {
            if (s_accepted || s_peerSeen) {   // the guest left or went silent: ready for a new one
                if (guestThere) {
                    Wifi_ConnectedClient c[1];
                    if (Wifi_MultiplayerGetClients(1, c) > 0) Wifi_MultiplayerKickClientByAID(c[0].association_id);
                }
                const bool hosting = s_hosting;
                char me[17];
                snprintf(me, sizeof(me), "%s", s_myName);
                resetLink();
                s_hosting = hosting;
                snprintf(s_myName, sizeof(s_myName), "%s", me);
            }
        }
    }
    sendFrame();
    if (s_hosting) sendBulk();
}

bool Net::linked() {
    if (s_hosting && s_multi) return guestLinked(s_curGuest);   // 1.3: the selected guest
    if (s_hosting) return s_accepted && s_quietFrames <= TIMEOUT_FRAMES;
    return joinState() == JOIN_ACCEPTED;
}

const char* Net::myName() { return s_myName; }

const char* Net::guestName() { return s_multi && s_hosting ? guestNameOf(s_curGuest) : s_guestName; }

bool Net::send(const void* msg, int len) {
    if (s_multi && s_hosting) return sendTo(s_curGuest, msg, len);
    if (!linked()) return false;
    if (len >= 1 && ((const u8*)msg)[0] >= 0xF0) return false;   // 0xF0..0xFF: reserved for the handshake
    return queueOut(msg, len);
}

int Net::receive(void* out, int max) {
    if (s_multi && s_hosting) return takeFrom(s_curGuest, out, max);
    if (s_inCount == 0) return 0;
    const Msg& m = s_in[s_inFirst];
    const int n = m.len < max ? m.len : max;
    memcpy(out, m.data, n);
    s_inFirst = (s_inFirst + 1) % IN_SLOTS;
    s_inCount--;
    return n;
}

void Net::setState(const void* p, int len) {
    if (len > STATE_MAX) len = STATE_MAX;
    memcpy(s_state, p, len);
    s_stateLen = len;
}

int Net::peerState(void* out, int max) {
    if (s_multi && s_hosting) return guestState(s_curGuest, out, max);
    const int n = s_peerStateLen < max ? s_peerStateLen : max;
    memcpy(out, s_peerState, n);
    return n;
}

void Net::stats(u32& rxFrames, u32& rxLost, u32& resent) {
    if (s_multi && s_hosting) { guestStats(s_curGuest, rxFrames, rxLost, resent); return; }
    rxFrames = s_rxFrames; rxLost = s_rxLost; resent = s_resent;
}

int Net::outPending() { return s_multi && s_hosting ? outPendingTo(s_curGuest) : s_outCount; }

int Net::bulkSpace() {
    if (s_multi && s_hosting) return bulkSpaceOf(s_curGuest);
    if (!s_bh || !s_hosting || !s_accepted) return 0;
    return BULK_RING - (int)(s_bulkWrite - s_bulkAcked);
}

bool Net::bulkWrite(const void* p, int len) {
    if (s_multi && s_hosting) return bulkWriteTo(s_curGuest, p, len);
    if (len <= 0 || len > bulkSpace()) return false;
    const u8* b = (const u8*)p;
    for (int i = 0; i < len; i++) s_bh->ring[(s_bulkWrite + i) % BULK_RING] = b[i];
    s_bulkWrite += len;
    return true;
}

u32 Net::bulkUnacked() { return s_multi && s_hosting ? bulkUnackedOf(s_curGuest) : s_bulkWrite - s_bulkAcked; }

void Net::setBulkInterval(int frames) {
    if (s_multi && s_hosting) { if (s_gl && s_curGuest < s_maxGuests) s_gl[s_curGuest].bInterval = frames < 1 ? 1 : frames; return; }
    s_bulkInterval = frames < 1 ? 1 : frames;
}

int Net::bulkRead(void* out, int max) {
    BulkGuest* g = s_bg;
    if (!g || s_inLen == 0) return 0;
    const int n = s_inLen < max ? s_inLen : max;
    u8* o = (u8*)out;
    for (int i = 0; i < n; i++) o[i] = g->in[(s_inStart + i) % BULK_IN];
    s_inStart = (s_inStart + n) % BULK_IN;
    s_inLen -= n;
    return n;
}

u32 Net::bulkResent() { return s_multi && s_hosting ? (s_gl ? s_gl[s_curGuest].bResent : 0) : s_bulkResent; }

bool Net::sendSnapshot(const void* p, int len) {
    if (s_multi && s_hosting) return sendSnapshotTo(s_curGuest, p, len);
    if (!s_bh || !s_hosting || !s_accepted || len < 1 || len > BULK_FRAME) return false;
    u8 f[BULK_FRAME];
    memcpy(f, p, len);
    f[0] = SNAP_MAGIC;
    Wifi_ConnectedClient c[1];
    if (Wifi_MultiplayerGetClients(1, c) <= 0) return false;
    return Wifi_MultiplayerHostToClientDataTxFrame(c[0].association_id, f, len) >= 0;
}

int Net::snapshot(void* out, int max) {
    BulkGuest* g = s_bg;
    if (!g || !g->snapNew) return 0;
    g->snapNew = false;
    const int n = g->snapLen < max ? g->snapLen : max;
    memcpy(out, g->snap, n);
    return n;
}

// ---- 1.3: multi mode ----
bool Net::multi() { return s_multi; }
int Net::maxGuests() { return s_maxGuests; }

bool Net::guestLinked(int g) {
    return s_multi && s_hosting && s_gl && g >= 0 && g < s_maxGuests && s_gl[g].used && s_gl[g].accepted &&
           s_gl[g].quietFrames <= TIMEOUT_FRAMES;
}

u32 Net::guestSession(int g) { return g >= 0 && g < MULTI_MAX ? s_guestSession[g] : 0; }

const char* Net::guestNameOf(int g) { return s_gl && g >= 0 && g < s_maxGuests ? s_gl[g].name : ""; }

bool Net::sendTo(int g, const void* msg, int len) {
    if (!guestLinked(g)) return false;
    if (len >= 1 && ((const u8*)msg)[0] >= 0xF0) return false;   // reserved for the handshake
    return queueOutTo(s_gl[g], msg, len);
}

int Net::receiveFrom(int& g, void* out, int max) {
    if (s_ginCount == 0) return 0;
    const GMsg& m = s_gin[s_ginFirst];
    g = m.g;
    const int n = m.len < max ? m.len : max;
    memcpy(out, m.data, n);
    s_ginFirst = (s_ginFirst + 1) % GIN_SLOTS;
    s_ginCount--;
    return n;
}

int Net::guestState(int g, void* out, int max) {
    if (!guestLinked(g)) return 0;
    const int n = s_gl[g].stateLen < max ? s_gl[g].stateLen : max;
    memcpy(out, s_gl[g].state, n);
    return n;
}

int Net::outPendingTo(int g) { return guestLinked(g) ? s_gl[g].outCount : 0; }

int Net::bulkSpaceOf(int g) {
    if (!guestLinked(g)) return 0;
    return BULK_RING - (int)(s_gl[g].bWrite - s_gl[g].bAcked);
}

bool Net::bulkWriteTo(int g, const void* p, int len) {
    if (len <= 0 || len > bulkSpaceOf(g)) return false;
    GuestLink& l = s_gl[g];
    const u8* b = (const u8*)p;
    for (int i = 0; i < len; i++) l.ring[(l.bWrite + i) % BULK_RING] = b[i];
    l.bWrite += len;
    return true;
}

u32 Net::bulkUnackedOf(int g) { return guestLinked(g) ? s_gl[g].bWrite - s_gl[g].bAcked : 0; }

bool Net::sendSnapshotTo(int g, const void* p, int len) {
    if (!guestLinked(g) || len < 1 || len > BULK_FRAME) return false;
    u8 f[BULK_FRAME];
    memcpy(f, p, len);
    f[0] = SNAP_MAGIC;
    return Wifi_MultiplayerHostToClientDataTxFrame(s_gl[g].aid, f, len) >= 0;
}

void Net::guestStats(int g, u32& rxFrames, u32& rxLost, u32& resent) {
    rxFrames = rxLost = resent = 0;
    if (!s_gl || g < 0 || g >= s_maxGuests) return;
    rxFrames = s_gl[g].rxFrames; rxLost = s_gl[g].rxLost; resent = s_gl[g].bResent;
}

int Net::mySlot() { return s_multi && !s_hosting ? s_mySlot : 0; }

int Net::playerState(int slot, void* out, int max) {
    if (!s_multi || s_hosting || slot < 0 || slot > 3) return 0;
    const int n = s_otherLen[slot] < max ? s_otherLen[slot] : max;
    memcpy(out, s_others[slot], n);
    return n;
}

void Net::selectGuest(int g) { s_curGuest = g >= 0 && g < MULTI_MAX ? g : 0; }
