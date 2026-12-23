#ifndef NET_H
#define NET_H

#include <nds.h>

// 1.2: local multiplayer link (ROADMAP-MULTIPLAYER.md), a thin layer over BlocksDS DSWiFi in local mode (no router, no IP stack).
// The host console becomes an access point advertising this game; the other console scans, lists the hosts and joins.
// DSWiFi is started only when the player enters Local Multiplayer (~41 KB of heap, measured with tools/nifitest) and stays started.
//
// Link layer (phase 3), from the real-hardware measurements of tools/nifitest:
//  - One frame every main-loop iteration each way: the host's CMD and the guest's automatic REPLY (fixed 128 bytes). They also
//    keep the link alive: 2 seconds without a frame from the other side = disconnected.
//  - Each frame carries the sender's latest "state" (lossy, latest wins: positions...) and as many queued reliable messages as fit.
//  - Reliable messages (events: blocks, containers, handshake...): ordered, at most MSG_MAX bytes each. Go-back-N: every frame
//    resends the oldest messages the other side has not acknowledged yet; the receiver acknowledges the last one it delivered in
//    order and drops the rest. With 10-15 % of the REPLY lost this still delivers everything, a few frames late.
//  - Handshake: the guest sends its version and username; the host accepts or refuses (name taken, full).
//  - Bulk stream (host -> guest only): a byte stream for chunk data in DATA frames of 480 bytes (one every 1 or 2 iterations, see
//    setBulkInterval), go-back-N on the byte offset the guest acknowledges in every REPLY. Its buffers (4 KB host, 4 KB guest) are
//    allocated only while hosting / joined.
namespace Net {
    // Bumped when the protocol changes: hosts of another version are listed greyed out and cannot be joined
    const u8 PROTOCOL_VERSION = 2;   // 2: the 1.2 release (phases 4-7: bigger state, messages 5-24)
    // Fixed size of the multiplayer frames (set when entering host / client mode): CMD host -> guest, REPLY guest -> host
    const int CMD_SIZE = 128, REPLY_SIZE = 128;
    const int STATE_MAX = 40;   // per-frame state bytes
    const int MSG_MAX = 72;     // one reliable message

    struct HostInfo {
        char name[17];      // the host's username (beacon name field, ASCII)
        char world[33];     // the world name (beacon SSID)
        u8 players, maxPlayers;
        bool open;          // accepts new players
        bool versionOk;     // same protocol version
        bool multi;         // 1.3: a game of 3-4 players (DSi host)
        int rssi;
    };

    bool start();           // DSWiFi in local mode, once; false = the wireless could not be started
    bool started();
    // Host: advertise this world. The beacon carries the username and the world name.
    // 1.3: maxGuests 2..3 = a game of 3-4 players (multi mode; main.cpp only asks for it on a DSi). 1 = the 2-player mode.
    bool hostBegin(const char* username, const char* worldName, int maxGuests = 1);
    bool hosting();
    // Guest: scan, list the hosts of this game (index = position in the list), join one with this username
    void scanBegin();
    int scanList(HostInfo* out, int max);
    bool joinBegin(int index, const char* username);
    enum JoinState { JOIN_NONE, JOIN_CONNECTING, JOIN_HANDSHAKE, JOIN_ACCEPTED, JOIN_FAILED, JOIN_REFUSED_NAME, JOIN_REFUSED_FULL,
                     JOIN_LOST };
    JoinState joinState();
    void stop();            // back to idle: no host, no scan, disconnected (DSWiFi stays started)

    // Once per main-loop iteration in any state: sends this frame, reads what arrived, runs the handshake and the timeout
    void update();
    // Host: a guest is connected and accepted (its username in guestName). Guest: accepted and the host is alive.
    bool linked();
    const char* guestName();
    const char* myName();   // 1.2: this console's player name (the chat's "joined the game")

    // Reliable ordered messages (after the handshake). send: false if the queue is full (try again next frame).
    bool send(const void* msg, int len);
    int receive(void* out, int max);   // next message (its length), 0 = none
    // Lossy per-frame state, latest wins
    void setState(const void* p, int len);
    int peerState(void* out, int max); // the other side's latest state (its length), 0 = none yet
    // Link statistics for the debug screen: frames lost in each direction (gaps), resends
    void stats(u32& rxFrames, u32& rxLost, u32& resent);
    int outPending();                  // reliable messages queued and not acknowledged yet

    // Bulk stream. Host: bulkWrite queues bytes (all or nothing, at most bulkSpace()); guest: bulkRead takes them in order.
    int bulkSpace();
    bool bulkWrite(const void* p, int len);
    u32 bulkUnacked();
    void setBulkInterval(int frames);
    int bulkRead(void* out, int max);
    u32 bulkResent();
    // Snapshots (host -> guest, one DATA frame of at most 488 bytes, no acknowledgement, the latest wins): items and mobs. The first
    // byte of the buffer is overwritten with the frame's magic. snapshot(): the newest one not read yet (its length), 0 = none.
    const int SNAPSHOT_MAX = 488;
    bool sendSnapshot(const void* p, int len);
    int snapshot(void* out, int max);

    // ---- 1.3: multi mode (3-4 players, DSi host). The 2-player functions above keep working for the 2-player mode (and, on a guest,
    // in a multi game too: send / receive / peerState = the host / bulkRead / snapshot). A multi host uses these instead, per guest g (0..2):
    const u8 MULTI_FLAG = 0x80;        // in the beacon's game id: a multi game
    bool multi();                      // this session is a multi game
    int maxGuests();
    bool guestLinked(int g);
    u32 guestSession(int g);           // changes when another player takes that link
    const char* guestNameOf(int g);
    bool sendTo(int g, const void* msg, int len);
    int receiveFrom(int& g, void* out, int max);   // the next message from any guest (which one in g), 0 = none
    int guestState(int g, void* out, int max);
    int outPendingTo(int g);
    int bulkSpaceOf(int g);
    bool bulkWriteTo(int g, const void* p, int len);
    u32 bulkUnackedOf(int g);
    bool sendSnapshotTo(int g, const void* p, int len);
    void guestStats(int g, u32& rxFrames, u32& rxLost, u32& resent);
    // The 2-player host functions (linked, guestName, send, receive, peerState, stats, outPending, bulk*, sendSnapshot) work on the
    // selected guest of a multi host, so Multiplayer.cpp runs its host code once per guest
    void selectGuest(int g);
    // guest of a multi game
    int mySlot();                      // 1..3 (0 = not a guest of a multi game, or not accepted yet)
    int playerState(int slot, void* out, int max);   // slot 0 = the host, 1..3 = the guests (its own included), 0 = none
}

#endif
