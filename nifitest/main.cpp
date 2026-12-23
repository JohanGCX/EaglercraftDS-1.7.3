// NiFi test v4 (multiplayer for up to 4 players, ROADMAP-MULTIPLAYER.md): a small standalone .nds that measures what the DS local
// wireless can do with ONE host and UP TO THREE clients. One console hosts (X), the others join (Y); when the host sees everyone it
// starts the test with START (~1 minute) and writes /nifiresults4.txt on its SD card.
//
// It mirrors what the game does: CMD and REPLY of 128 bytes every frame (the game's reliable messages and player state), and from
// the host to each client DATA frames of 480 bytes (the chunk stream) and 488 bytes (the mob / item snapshots). Every line of the
// results is per client: what that client received and what the host received from it.
//
// v3 measured one client (DS Lite + DSi: CMD/REPLY ~60/s with 10-15 % of the REPLY lost on real hardware). v4 answers: how much of
// that is left for each client with 2 or 3 of them, and how fast the chunk stream gets to each one.
//
// Build: `make` in this folder from the Wonderful Toolchain Shell (BlocksDS), after building the game once (it uses the game's ARM7
// core, build/arm7/arm7.elf, which also boots in DSi mode). Test: up to four melonDS instances, or consoles.

#include <nds.h>
#include <dswifi9.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <fat.h>

static PrintConsole s_top, s_bottom;

static const u32 GAME_ID = 0x5344434D;     // "MCDS"
static const char* SSID = "MinecraftDS NiFi test 4";
static const int MAXC = 3;                 // clients (4 players)
static const int FRAME = 128;              // CMD and REPLY size, as in the game

static int freeRamKB() {
    struct mallinfo mi = mallinfo();
    return (int)(((u32)(getHeapLimit() - getHeapEnd()) + (u32)mi.fordblks) / 1024);
}

static inline u32 nowTicks() { return cpuGetTiming(); }   // timers 0 + 1 in cascade, 33514 ticks per ms
static u32 us(u32 ticks) { return (u32)((unsigned long long)ticks * 1000ull / 33514ull); }

// A test phase: DATA from the host. bulk: 'size' bytes 'perFrame' times every 'every' frames (0 = none), to every client
// (target 0) or only to client 'target' (1..3). snap: 'snapSize' bytes every 'snapEvery' frames to every client (0 = none).
struct PhaseCfg { u8 every, perFrame, target, snapEvery; u16 size, frames, snapSize, pad; };

enum : u8 { OP_IDLE = 0, OP_RUN = 1, OP_DONE = 2 };
struct CmdPkt { u8 magic, op, phase, pad; u32 seq; u32 time; PhaseCfg cfg; };
struct Counters {   // what a client counted in the current phase
    u32 rxBulk, rxBulkBytes, rxSnap, rxOoo, rxMaxSeq;
    u32 mpFrames, mpLost;   // CMD received, gaps in their seq
};
struct ReplyPkt { u8 magic, phaseAcked, dsi, pad; u32 seq; u32 echoTime; Counters c; };
static const u8 MAGIC = 0x4E;

enum : u8 { PK_BULK = 1, PK_SNAP = 2 };
struct PacketHeader { u8 type, phase; u16 size; u32 seq; };

// ---- client side (interrupt context in the handler: no printf, no malloc) ----
static volatile u8 s_curPhase = 0;
static volatile Counters s_cnt;
static volatile CmdPkt s_lastCmd;
static volatile bool s_haveCmd = false;
static volatile u32 s_cmdLastSeq = 0;

static void fromHostHandler(Wifi_MPPacketType type, int base, int len) {
    if (type == WIFI_MPTYPE_CMD) {
        if (len < (int)sizeof(CmdPkt)) return;
        CmdPkt c;
        Wifi_RxRawReadPacket(base, sizeof(c), &c);
        if (c.magic != MAGIC) return;
        s_cnt.mpFrames++;
        if (s_cmdLastSeq && c.seq > s_cmdLastSeq + 1) s_cnt.mpLost += c.seq - s_cmdLastSeq - 1;
        s_cmdLastSeq = c.seq;
        memcpy((void*)&s_lastCmd, &c, sizeof(c));
        s_haveCmd = true;
        return;
    }
    if (type != WIFI_MPTYPE_DATA || len < (int)sizeof(PacketHeader)) return;
    PacketHeader h;
    Wifi_RxRawReadPacket(base, sizeof(h), &h);
    if (h.phase != s_curPhase) return;
    if (h.type == PK_BULK) {
        s_cnt.rxBulk++;
        s_cnt.rxBulkBytes += (u32)len;
        if (h.seq < s_cnt.rxMaxSeq) s_cnt.rxOoo++; else s_cnt.rxMaxSeq = h.seq;
    } else if (h.type == PK_SNAP) {
        s_cnt.rxSnap++;
    }
}

// ---- host side: one record per client ----
struct Client {
    int aid;
    volatile u32 replyFrames, replyLost, lastSeq;
    volatile u32 rttN, rttSum, rttMax, lastEcho;
    volatile bool haveReply;
    ReplyPkt lastReply;
    u32 bulkSent, bulkFail, snapSent, snapFail, txSum, txMax, txCalls, bulkSeq;
};
static Client s_cl[MAXC];
static int s_nClients = 0;

static int slotOf(int aid) { for (int i = 0; i < s_nClients; i++) if (s_cl[i].aid == aid) return i; return -1; }

static void fromClientHandler(Wifi_MPPacketType type, int aid, int base, int len) {
    if (type != WIFI_MPTYPE_REPLY || len < (int)sizeof(ReplyPkt)) return;
    const int s = slotOf(aid);
    if (s < 0) return;
    ReplyPkt r;
    Wifi_RxRawReadPacket(base, sizeof(r), &r);
    if (r.magic != MAGIC) return;
    Client& c = s_cl[s];
    c.replyFrames++;
    if (c.lastSeq && r.seq > c.lastSeq + 1) c.replyLost += r.seq - c.lastSeq - 1;
    c.lastSeq = r.seq;
    if (r.echoTime && r.echoTime != c.lastEcho) {   // CMD -> REPLY round trip, once per new echo
        c.lastEcho = r.echoTime;
        const u32 rtt = nowTicks() - r.echoTime;
        c.rttN++; c.rttSum += rtt;
        if (rtt > c.rttMax) c.rttMax = rtt;
    }
    memcpy(&c.lastReply, &r, sizeof(r));
    c.haveReply = true;
}

static u8 s_buf[1600];
static u8 s_frameBuf[FRAME];
static u32 s_cmdSeq = 0;

static void sendCmd(u8 op, u8 phase, const PhaseCfg& cfg) {
    CmdPkt c;
    c.magic = MAGIC; c.op = op; c.phase = phase; c.pad = 0;
    c.seq = ++s_cmdSeq;
    c.time = nowTicks();
    c.cfg = cfg;
    memset(s_frameBuf, 0, sizeof(s_frameBuf));
    memcpy(s_frameBuf, &c, sizeof(c));
    Wifi_MultiplayerHostCmdTxFrame(s_frameBuf, FRAME);
}

static void sendTo(Client& c, u8 type, u8 phase, u16 size) {
    PacketHeader h = { type, phase, size, type == PK_BULK ? ++c.bulkSeq : 0 };
    memcpy(s_buf, &h, sizeof(h));
    for (int i = sizeof(h); i < size; i++) s_buf[i] = (u8)(i + h.seq);
    const u32 t0 = nowTicks();
    const int r = Wifi_MultiplayerHostToClientDataTxFrame(c.aid, s_buf, size);
    const u32 dt = nowTicks() - t0;
    c.txCalls++; c.txSum += dt;
    if (dt > c.txMax) c.txMax = dt;
    if (type == PK_BULK) { if (r < 0) c.bulkFail++; else c.bulkSent++; }
    else { if (r < 0) c.snapFail++; else c.snapSent++; }
}

static void hostFrame(const PhaseCfg& cfg, u8 phase, u32 f) {
    for (int i = 0; i < s_nClients; i++) {
        Client& c = s_cl[i];
        if (cfg.every && f % cfg.every == 0 && (cfg.target == 0 || cfg.target == i + 1))
            for (int k = 0; k < cfg.perFrame; k++) sendTo(c, PK_BULK, phase, cfg.size);
        // the snapshots of the clients are spread over the frames (the game alternates items and mobs)
        if (cfg.snapEvery && (f + (u32)i) % cfg.snapEvery == 0) sendTo(c, PK_SNAP, phase, cfg.snapSize);
    }
}

static void resetHost() {
    const int ime = enterCriticalSection();
    for (int i = 0; i < s_nClients; i++) {
        Client& c = s_cl[i];
        c.replyFrames = c.replyLost = 0;
        c.rttN = c.rttSum = c.rttMax = 0;
        c.bulkSent = c.bulkFail = c.snapSent = c.snapFail = c.txSum = c.txMax = c.txCalls = 0;
    }
    leaveCriticalSection(ime);
}

static bool replyOf(int i, ReplyPkt& r) {
    const int ime = enterCriticalSection();
    const bool ok = s_cl[i].haveReply;
    if (ok) memcpy(&r, &s_cl[i].lastReply, sizeof(r));
    leaveCriticalSection(ime);
    return ok;
}

// ---- results ----
static char s_log[16 * 1024];
static int s_logLen = 0;
static void logLine(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void logLine(const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    const int n = vsnprintf(s_log + s_logLen, sizeof(s_log) - s_logLen, fmt, a);
    va_end(a);
    if (n > 0) s_logLen += n;
    if (s_logLen > (int)sizeof(s_log) - 1) s_logLen = sizeof(s_log) - 1;
}

enum PhaseResult { PH_OK, PH_NO_ACK, PH_LOST };

static PhaseResult hostRunPhase(u8 id, const PhaseCfg& cfg, const char* label, ReplyPkt* theirs) {
    consoleSelect(&s_bottom);
    consoleClear();
    printf("AUTO TEST (host, %d clients)\n\nphase %d: %s\n", s_nClients, id, label);
    // 1. the order goes in every CMD; wait until every client acknowledges it
    bool acked = false;
    for (int f = 0; f < 240 && !acked; f++) {
        sendCmd(OP_RUN, id, cfg);
        swiWaitForVBlank();
        if (Wifi_MultiplayerGetNumClients() < s_nClients) return PH_LOST;
        acked = true;
        for (int i = 0; i < s_nClients; i++) { ReplyPkt r; if (!replyOf(i, r) || r.phaseAcked != id) acked = false; }
    }
    if (!acked) return PH_NO_ACK;
    resetHost();
    // 2. run
    for (u32 f = 0; f < cfg.frames; f++) {
        sendCmd(OP_RUN, id, cfg);
        hostFrame(cfg, id, f);
        swiWaitForVBlank();
        if (Wifi_MultiplayerGetNumClients() < s_nClients) return PH_LOST;
    }
    // 3. drain; the clients' counters come in their latest REPLY
    PhaseCfg idle = {};
    for (int f = 0; f < 30; f++) { sendCmd(OP_IDLE, id, idle); swiWaitForVBlank(); }
    for (int i = 0; i < s_nClients; i++) replyOf(i, theirs[i]);
    return PH_OK;
}

static void logPhase(const PhaseCfg& cfg, const ReplyPkt* theirs) {
    const u32 fr = cfg.frames ? cfg.frames : 1;
    for (int i = 0; i < s_nClients; i++) {
        const Client& c = s_cl[i];
        const Counters& t = theirs[i].c;
        logLine("  client %d (%s):", i + 1, theirs[i].dsi ? "DSi" : "DS");
        if (c.bulkSent || c.bulkFail) {
            const u32 lost = c.bulkSent > t.rxBulk ? c.bulkSent - t.rxBulk : 0;
            const u32 pm = c.bulkSent ? lost * 1000 / c.bulkSent : 0;
            logLine(" bulk sent %lu fail %lu recv %lu (%lu B/s) lost %lu.%lu%% ooo %lu |", (unsigned long)c.bulkSent,
                    (unsigned long)c.bulkFail, (unsigned long)t.rxBulk, (unsigned long)((unsigned long long)t.rxBulkBytes * 60ull / fr),
                    (unsigned long)(pm / 10), (unsigned long)(pm % 10), (unsigned long)t.rxOoo);
        }
        if (c.snapSent || c.snapFail)
            logLine(" snap sent %lu fail %lu recv %lu |", (unsigned long)c.snapSent, (unsigned long)c.snapFail, (unsigned long)t.rxSnap);
        logLine(" CMD %lu/s lost %lu | REPLY %lu/s lost %lu | rtt avg %lu us max %lu us", (unsigned long)(t.mpFrames * 60 / fr),
                (unsigned long)t.mpLost, (unsigned long)(c.replyFrames * 60 / fr), (unsigned long)c.replyLost,
                (unsigned long)(c.rttN ? us(c.rttSum / c.rttN) : 0), (unsigned long)us(c.rttMax));
        if (c.txCalls) logLine(" | send avg %lu us max %lu us", (unsigned long)us(c.txSum / c.txCalls), (unsigned long)us(c.txMax));
        logLine("\n");
    }
}

static void hostAutoTest(int ramBefore, int ramAfterInit, int ramAfterMode, const char* hostName) {
    s_logLen = 0;
    logLine("MinecraftDS NiFi test v4 results (multiplayer, up to 4 players)\n================================================\n");
    logLine("host '%s' (%s mode), %d client(s), channel 6, CMD and REPLY %d B every frame\n", hostName, isDSiMode() ? "DSi" : "DS",
            s_nClients, FRAME);
    logLine("host free RAM KB: %d at boot, %d after Wifi_InitDefault, %d in host mode\n", ramBefore, ramAfterInit, ramAfterMode);
    logLine("bulk = the chunk stream (DATA to one client), snap = the mob / item snapshots. 'fail' = TX queue full.\n"
            "CMD = frames each client got from the host, REPLY = frames the host got from each client.\n\n");
    PhaseCfg idle = {};
    for (int f = 0; f < 120; f++) { sendCmd(OP_IDLE, 0, idle); swiWaitForVBlank(); }

    struct Ph { PhaseCfg cfg; const char* label; };
    const Ph phases[] = {
        { { 0, 0, 0, 0,   0, 600,   0, 0 }, "IDLE 10 s (CMD / REPLY only)" },
        { { 2, 1, 0, 0, 480, 240,   0, 0 }, "BULK 480 B every 2 frames to each client (the game's normal rate)" },
        { { 1, 1, 0, 0, 480, 240,   0, 0 }, "BULK 480 B every frame to each client (the game's fast rate)" },
        { { 1, 1, 0, 6, 480, 240, 488, 0 }, "GAME LOAD: bulk every frame + a 488 B snapshot every 6 frames, each client" },
        { { 1, 1, 1, 6, 480, 240, 488, 0 }, "ONE EXPLORER: bulk every frame to client 1 only + snapshots to each" },
        { { 1, 2, 0, 0, 480, 240,   0, 0 }, "MAXIMUM: bulk 2 x 480 B every frame to each client" },
        { { 0, 0, 0, 0,   0, 300,   0, 0 }, "IDLE AGAIN 5 s (does everything still get through?)" },
    };
    bool lost = false;
    u8 id = 1;
    for (const Ph& p : phases) {
        ReplyPkt theirs[MAXC];
        memset(theirs, 0, sizeof(theirs));
        logLine("%s\n", p.label);
        const PhaseResult r = hostRunPhase(id++, p.cfg, p.label, theirs);
        if (r == PH_LOST) { lost = true; logLine("  *** a client was lost ***\n"); break; }
        if (r == PH_NO_ACK) { logLine("  no acknowledgement from every client\n\n"); continue; }
        logPhase(p.cfg, theirs);
        logLine("\n");
    }
    (void)lost;
    for (int f = 0; f < 60; f++) { sendCmd(OP_DONE, 0, idle); swiWaitForVBlank(); }

    consoleSelect(&s_bottom);
    consoleClear();
    bool saved = false;
    if (fatInitDefault()) {
        FILE* fp = fopen("/nifiresults4.txt", "wb");
        if (fp) { saved = fwrite(s_log, 1, s_logLen, fp) == (size_t)s_logLen; fclose(fp); }
    }
    printf("AUTO TEST finished\n\n%s\n\n", saved ? "Saved to /nifiresults4.txt" : "Could not write /nifiresults4.txt\n(no SD card?)");
    printf("START: back to the menu\n");
    while (true) { swiWaitForVBlank(); scanKeys(); if (keysDown() & KEY_START) break; }
}

static void clientAutoTest() {
    u8 acked = 0;
    u32 replySeq = 0;
    int noLink = 0;
    while (true) {
        swiWaitForVBlank();
        scanKeys();
        if (keysDown() & KEY_START) return;
        if (Wifi_AssocStatus() != ASSOCSTATUS_ASSOCIATED) { if (++noLink > 120) return; } else noLink = 0;

        CmdPkt cmd;
        memset(&cmd, 0, sizeof(cmd));
        bool have;
        {
            const int ime = enterCriticalSection();
            have = s_haveCmd;
            if (have) memcpy(&cmd, (const void*)&s_lastCmd, sizeof(cmd));
            leaveCriticalSection(ime);
        }
        if (have) {
            if (cmd.op == OP_DONE) {
                consoleSelect(&s_bottom);
                consoleClear();
                printf("AUTO TEST finished\n\nThe results are on the host's SD\n(/nifiresults4.txt)\n\nSTART: back to the menu\n");
                while (true) { swiWaitForVBlank(); scanKeys(); if (keysDown() & KEY_START) return; }
            }
            if (cmd.op == OP_RUN && cmd.phase != acked) {   // a new phase: counters from zero
                acked = cmd.phase;
                const int ime = enterCriticalSection();
                memset((void*)&s_cnt, 0, sizeof(s_cnt));
                s_curPhase = cmd.phase;
                leaveCriticalSection(ime);
            }
        }
        ReplyPkt r;
        memset(&r, 0, sizeof(r));
        r.magic = MAGIC; r.phaseAcked = acked; r.dsi = isDSiMode() ? 1 : 0;
        r.seq = ++replySeq;
        r.echoTime = have ? cmd.time : 0;
        {
            const int ime = enterCriticalSection();
            memcpy(&r.c, (const void*)&s_cnt, sizeof(r.c));
            leaveCriticalSection(ime);
        }
        memset(s_frameBuf, 0, sizeof(s_frameBuf));
        memcpy(s_frameBuf, &r, sizeof(r));
        Wifi_MultiplayerClientReplyTxFrame(s_frameBuf, FRAME);

        consoleSelect(&s_bottom);
        consoleClear();
        printf("AUTO TEST (client)\n\nphase %d\n\nbulk %lu snap %lu\nCMD %lu lost %lu\n\nSTART: stop\n", acked,
               (unsigned long)r.c.rxBulk, (unsigned long)r.c.rxSnap, (unsigned long)r.c.mpFrames, (unsigned long)r.c.mpLost);
    }
}

static void firmwareName(char* out, int size) {
    int n = 0;
    for (int i = 0; i < PersonalData->nameLen && i < 10 && n < size - 1; i++) {
        const u16 c = PersonalData->name[i];
        out[n++] = (c >= 32 && c < 127) ? (char)c : '?';
    }
    out[n] = 0;
    if (n == 0) snprintf(out, size, "Player");
}

static void hostMode(int ramBefore, int ramAfterInit) {
    consoleSelect(&s_top);
    Wifi_MultiplayerHostMode(MAXC, FRAME, FRAME);
    Wifi_MultiplayerFromClientSetPacketHandler(fromClientHandler);
    while (!Wifi_LibraryModeReady()) swiWaitForVBlank();
    char name[DSWIFI_BEACON_NAME_SIZE + 1];
    memset(name, 0, sizeof(name));
    firmwareName(name, 17);
    Wifi_MultiplayerHostName(name, (u8)strlen(name));
    Wifi_SetChannel(6);
    Wifi_MultiplayerAllowNewClients(true);
    Wifi_BeaconStart(SSID, GAME_ID);
    swiWaitForVBlank(); swiWaitForVBlank();
    const int ramAfterMode = freeRamKB();
    printf("Hosting as '%s' (up to %d clients)\n", name, MAXC);

    while (true) {
        swiWaitForVBlank();
        scanKeys();
        const u32 down = keysDown();
        if (down & KEY_B) { Wifi_IdleMode(); printf("Host cancelled\n"); return; }
        const int n = Wifi_MultiplayerGetNumClients();
        consoleSelect(&s_bottom);
        consoleClear();
        printf("HOST: waiting for players\n\nclients: %d / %d\n\nSTART: begin the test\n(with at least 1 client)\nB: cancel\n", n, MAXC);
        if ((down & KEY_START) && n > 0) {
            Wifi_ConnectedClient c[MAXC];
            const int got = Wifi_MultiplayerGetClients(MAXC, c);
            Wifi_MultiplayerAllowNewClients(false);
            const int ime = enterCriticalSection();
            s_nClients = 0;
            for (int i = 0; i < got && i < MAXC; i++) {
                memset((void*)&s_cl[i], 0, sizeof(Client));
                s_cl[i].aid = c[i].association_id;
                s_nClients++;
            }
            leaveCriticalSection(ime);
            consoleSelect(&s_top);
            printf("Starting with %d client(s)\n", s_nClients);
            break;
        }
    }
    hostAutoTest(ramBefore, ramAfterInit, ramAfterMode, name);
    Wifi_IdleMode();
    consoleSelect(&s_top);
    printf("Left host mode\n");
}

static void clientMode() {
    consoleSelect(&s_top);
    Wifi_MultiplayerClientMode(FRAME);
    while (!Wifi_LibraryModeReady()) swiWaitForVBlank();
    Wifi_MultiplayerFromHostSetPacketHandler(fromHostHandler);
    Wifi_ScanMode();

    Wifi_AccessPoint chosenAp;
    int chosen = 0;
    while (true) {
        swiWaitForVBlank();
        scanKeys();
        const u32 down = keysDown();
        if (down & KEY_B) { Wifi_IdleMode(); printf("Join cancelled\n"); return; }
        consoleSelect(&s_bottom);
        consoleClear();
        printf("JOIN: hosts of this test\n(UP/DOWN, A: join, B: cancel)\n\n");
        const int count = Wifi_GetNumAP();
        int shown = 0;
        static int index[16];
        for (int i = 0; i < count && shown < 16; i++) {
            Wifi_AccessPoint ap;
            if (Wifi_GetAPData(i, &ap) != WIFI_RETURN_OK) continue;
            if (ap.nintendo.game_id != GAME_ID) continue;
            index[shown++] = i;
        }
        if (down & KEY_UP) chosen--;
        if (down & KEY_DOWN) chosen++;
        if (chosen >= shown) chosen = shown - 1;
        if (chosen < 0) chosen = 0;
        for (int k = 0; k < shown; k++) {
            Wifi_AccessPoint ap;
            Wifi_GetAPData(index[k], &ap);
            char name[DSWIFI_BEACON_NAME_SIZE + 1];
            const int n = ap.nintendo.name_len < DSWIFI_BEACON_NAME_SIZE ? ap.nintendo.name_len : DSWIFI_BEACON_NAME_SIZE;
            memcpy(name, ap.nintendo.name, n);
            name[n] = 0;
            printf("%s %-16s %d/%d %s\n", k == chosen ? "->" : "  ", name, ap.nintendo.players_current, ap.nintendo.players_max,
                   ap.nintendo.allows_connections ? "" : "(full)");
            if (k == chosen) chosenAp = ap;
        }
        if (shown == 0) printf("  (none yet)\n");
        if ((down & KEY_A) && shown > 0) break;
    }

    consoleSelect(&s_top);
    printf("Joining...\n");
    Wifi_ConnectOpenAP(&chosenAp);
    while (true) {
        swiWaitForVBlank();
        scanKeys();
        if (keysDown() & KEY_B) { Wifi_IdleMode(); printf("Join cancelled\n"); return; }
        const int st = Wifi_AssocStatus();
        if (st == ASSOCSTATUS_ASSOCIATED) break;
        if (st == ASSOCSTATUS_CANNOTCONNECT) { Wifi_IdleMode(); printf("Cannot connect\n"); return; }
    }
    printf("Connected: waiting for the host\nto start (START on the host)\n");
    clientAutoTest();
    Wifi_IdleMode();
    consoleSelect(&s_top);
    printf("Left client mode\n");
}

int main() {
    videoSetMode(MODE_0_2D);
    videoSetModeSub(MODE_0_2D);
    vramSetBankA(VRAM_A_MAIN_BG);
    vramSetBankC(VRAM_C_SUB_BG);
    consoleInit(&s_top, 0, BgType_Text4bpp, BgSize_T_256x256, 31, 0, true, true);
    consoleInit(&s_bottom, 0, BgType_Text4bpp, BgSize_T_256x256, 31, 3, false, true);
    cpuStartTiming(0);

    consoleSelect(&s_top);
    printf("MinecraftDS NiFi test v4 (%s mode)\nup to 4 players\n\n", isDSiMode() ? "DSi" : "DS");
    const int ramBefore = freeRamKB();
    printf("Starting WiFi...\n");
    if (!Wifi_InitDefault(INIT_ONLY | WIFI_LOCAL_ONLY)) {
        printf("Can't start WiFi!\n");
        while (true) swiWaitForVBlank();
    }
    const int ramAfterInit = freeRamKB();
    printf("WiFi ready. RAM %d -> %d KB\n\n", ramBefore, ramAfterInit);

    while (true) {
        consoleSelect(&s_bottom);
        consoleClear();
        printf("X: Host (DSi recommended)\nY: Join\n");
        while (true) {
            swiWaitForVBlank();
            scanKeys();
            const u32 down = keysDown();
            if (down & KEY_X) { hostMode(ramBefore, ramAfterInit); break; }
            if (down & KEY_Y) { clientMode(); break; }
        }
    }
}
