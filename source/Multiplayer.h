#ifndef MULTIPLAYER_H
#define MULTIPLAYER_H

#include <nds.h>

class ChunkManager;
class DroppedItem;
class Inventory;

// 1.2: local multiplayer session (ROADMAP-MULTIPLAYER.md, phase 3), on top of the link in Net.cpp.
//
// The host owns the world. Both consoles generate the terrain from the seed; what differs from it travels:
//  - Block events (M_BLOCKS), both ways: every change of a complete chunk (Chunk::s_editHook) is remembered by cell and sent with the
//    cell's current type and metadata. The guest's changes are applied by the host as world changes (the neighbours react there, and
//    what they change comes back as more events). The guest applies the host's cells quietly (Chunk::s_quietRemote): it runs no world
//    simulation of its own (liquids, redstone, random ticks, mobs, weather).
//  - Chunk checks: the guest sends a checksum of every chunk it finishes generating (M_CHECK). The host answers only when its chunk
//    differs (or was modified and saved): the whole chunk goes in the bulk stream, PackBits compressed, and the guest writes it over
//    its own and relights it. Host events for that chunk that arrived meanwhile are applied again afterwards.
//  - Player state, every frame each way: position, look, sneaking, and the host's world time.
// The guest writes nothing of the host's world to its SD (ChunkManager::s_noSaves, WorldSave::beginSessionGuest).
namespace Mp {
    enum Role { NONE, HOST, GUEST };
    Role role();
    bool active();             // a session is running (host or guest)
    bool isHost();
    bool isGuest();
    bool guestPresent();       // host: a guest is linked

    struct WorldInfo {         // M_WORLD: what the guest needs to start the host's world
        u32 seed, time;
        float x, y, z, yaw;    // the host's player (y = eye height, as Player::y)
        float spawnX, spawnZ;
        s8 dimension;
        u8 terrainGen, spawnSet;
    };

    // Host: called before startWorld when the world is opened from Host Game. Guest: when Join Game connected (hostName for the nametag).
    // Both fix the multiplayer preset (chunk mode ds, render smart, no LOD walls) until end().
    // The players may always go apart: a DS host plays in the fast chunk mode (3 x 3) and keeps a 3 x 3 window around its guest; a DSi
    // host keeps full windows (ds, or dsi with a DSi guest). A returning guest appears where it left (players/<name>.dat).
    void beginHost();
    bool hostFree();                       // host: always true (kept for the chunk mode choice in main.cpp)
    void beginGuest(const char* hostName);
    // Leaving: tells the other console (a few frames of link to deliver it), restores the options, frees everything. Net::stop is the caller's.
    void end();
    bool pollJoin(WorldInfo& out);   // guest on the join screen: true once the host's world info arrived

    struct Local {             // this console, every main-loop iteration
        ChunkManager* cm;
        float x, y, z, yaw, pitch;
        bool sneaking;
        int dimension;
        u32 time;
        u32 seed;
        int terrainGen;
        float spawnX, spawnZ;
        bool spawnSet;
        bool loading;          // the loading screen is up
        // phase 4: what the other console draws
        u8 held;               // BlockType in the hand (0 = empty)
        float swing;           // HandAnimations swing progress 0..1
        signed char armor[4];  // SteveModel armor materials (-1 none, SteveModel::PUMPKIN_HEAD)
        bool hurt, dead;
        bool asleep;           // in bed, fully asleep (the night passes only when both are)
        int sleepDir;          // lying in a bed with this direction (0..3), -1 = not in a bed (drawn lying down by the other console)
        bool riding;           // in a minecart, boat or on a pig (drawn sitting)
        bool portalReady;      // phase 6: stood in a portal long enough, waiting for the other player to stand in one
        bool respawnWait;      // phase 6: dead in the Nether, Respawn pressed, waiting for the other player
        const Inventory* inv;  // guest: whether a host item fits (Inventory::canAccept) before asking for it; its copy kept by the host
        int health;
    };
    enum Event { EV_NONE, EV_LOST, EV_HOST_LEFT, EV_GUEST_JOINED, EV_GUEST_LEFT };
    Event update(const Local& me);   // once per main-loop iteration while a world is open (loading or playing)
    bool guestSynced();              // guest: every loaded chunk was checked and no chunk data is coming (the loading screen waits for it)

    struct Remote { float x, y, z, yaw, pitch; bool sneaking, hurt, dead, riding; u8 held; float swing; signed char armor[4]; const char* name;
                    int sleepDir;      // sleepDir: bed direction 0..3 while lying in a bed (y is then its eyes), -1 awake
                    int slot; };       // 1.2: player slot, 0 = the host, 1..3 = the guests (map arrow colour); set by remoteAt only
    bool remote(Remote& out);        // the other player in this dimension, false if none
    // 1.3: every other player drawn here (the 2-player mode: the other one; a multi game: up to 3). key = 1..3, the SteveModel slot.
    // smoothed: as remoteSmoothed (call once per drawn frame). remoteMovedAt: the walking animation's step (20 Hz), as remoteMoved.
    // 1.2: the chat's "<name> joined the game.": host, a guest that came in; guest of a multi game, another guest (from M_PLAYERS).
    // Up to 4 waiting; main.cpp takes them while playing.
    bool popJoined(char* name, int cap);
    int remoteCount();
    int localSlot();                 // 1.2: this console's player slot: 0 = host (or no session), 1..3 = guest (map arrow colour)
    bool remoteAt(int i, Remote& out, int& key, bool smoothed);
    void remoteMovedAt(int i, float& dx, float& dz);
    bool multi();                    // 1.3: a game of 3-4 players (DSi host)
    // 1.3, host, guest k = 0..2 (the 2-player mode has only k = 0): its player (same dimension), its hits from mobs, OP, pig ridden
    bool guestAt(int k, Remote& out);
    void sendMobHitToGuestAt(int k, int damage, float fromX, float fromZ, bool explosion, float kx, float ky, float kz);
    bool guestPresentAt(int k);
    const char* guestNameAt(int k);   // "" when nobody
    bool guestOpAt(int k);
    void setGuestOpAt(int k, bool op);
    int guestRideAt(int k);
    // The same, smoothed for drawing (call once per drawn frame): halfway to the latest state each time, so a lost or late frame
    // does not make it jump; a teleport (more than 4 blocks) snaps
    bool remoteSmoothed(Remote& out);
    void remoteMoved(float& dx, float& dz);   // its horizontal movement since the last call (20 Hz, for the walking animation)
    // Tether: false = going from (ox, oz) to (nx, nz) takes this player too far from the other one (and not back towards it); no tether
    // while the other one is dead
    bool tetherAllows(float ox, float oz, float nx, float nz);
    const float TETHER = 12.0f;      // blocks: the guest's reach stays inside the host's chunk window (ds mode: at least 15 blocks around it)
    bool hostTime(u32& t);           // guest: the host's world time
    // PvP: the crosshair ray (eye at o, unit direction d) against the other player's box; its distance in dist
    bool pickRemote(float ox, float oy, float oz, float dx, float dy, float dz, float maxDist, float& dist);
    void hitRemote(int damage, float fromX, float fromZ);   // this player hit the other one (EntityPlayer.attackTargetEntityWithCurrentItem)
    // Hits received (applied by main.cpp): from the other player (PvP: no difficulty scaling) or, on the guest, from the host's mobs
    // (mob = true: scaled by the difficulty as any mob hit; explosion: pushed by (kx, ky, kz) instead of knocked back)
    struct Hit { int damage; float fromX, fromZ; bool mob, explosion; float kx, ky, kz; };
    bool popHit(Hit& out);
    // Phase 5: mobs. Host: a mob hit the guest (HostileManager::popGuestHit). Guest: this player hit mob idx (SheepManager index).
    void sendMobHitToGuest(int damage, float fromX, float fromZ, bool explosion, float kx, float ky, float kz);
    void hitMob(int index, int damage, float fromX, float fromZ);
    bool popMobHit(int& index, int& damage, float& fromX, float& fromZ);   // host: the guest hit one of the mobs

    // Phase 5: the guest's inventory and health are kept by the host in <world>/players/<name>.dat. The guest sends them every few seconds
    // (when they changed) and before leaving; the host writes the file when the guest leaves and when the host saves (saveGuestData), and
    // sends it back when that guest joins again (takeInventory on the guest).
    struct PlayerData { u8 type[40], count[40]; s16 durability[40]; int health; };
    bool takeInventory(PlayerData& out);   // guest: the host's copy arrived (apply it to the inventory and the health)

    // Phase 5: the rest of the host-owned systems.
    // Sleep: the host's night passes only when the guest is fully asleep too (the guest wakes when the host's clock reaches the day).
    bool allAsleep();                      // host: the other player (if any, here) is asleep as well
    // Weather: the guest shows the host's rain, thunder and bolts (Weather::setRemote during the session).
    // Furnaces: as chests, plus the burning and cooking progress from the host; the guest's furnaces do not tick.
    void furnaceOpened(int gx, int gy, int gz);   // guest
    // Mob interactions of the guest (saddle, shears, dye, bucket, bone / pork / hand on a wolf): done by the host, which answers which of
    // them took place, so the guest uses up the item. bits: 1 saddled, 2 sheared, 4 dyed, 8 milked, 16 wolf took the item.
    void useMob(int index, int heldType, int slot);          // guest
    bool popMobUse(int& index, int& heldType, int& slot);    // host: do it (main.cpp) and answer with mobUseResult
    void mobUseResult(int slot, int heldType, int bits);     // host
    bool popMobResult(int& slot, int& heldType, int& bits);  // guest

    // OP: the host's debug menu gives the guest OP (kept in players/<name>.dat). Without it the guest's No Damage, Pseudo-Creative, Rain and
    // Time are greyed (Options::guestLocked); with it, Rain and Time are requests to the host. Keep Inventory is the host's.
    void setGuestOp(bool op);              // host
    bool guestOp();                        // host: the linked guest has OP
    enum WorldRequest { REQ_NONE = 0, REQ_RAIN = 1, REQ_TIME = 2 };
    void requestWorld(WorldRequest r);     // guest with OP
    WorldRequest popWorldRequest();        // host: what to apply (only from a guest that has OP)

    // Riding: the guest mounts a saddled pig puppet itself and tells the host (index in SheepManager's numbering, -1 = got off), so the
    // host lets nobody else mount it. The pig keeps wandering on the host, as in Beta; the guest sits on its puppet.
    void rideMob(int index);               // guest
    int guestRide();                       // host: the mob the guest rides (-1 none or no guest)

    // Phase 6: the Nether. Both players are always in the same dimension: a player who stood in a portal long enough waits there
    // (invulnerable) until the other one does too; then the host travels and tells the guest (sendTravel), which loads the same dimension
    // and appears where the host arrived. Leaving the Nether alone is allowed when the other player is dead. A player dead in the Nether
    // who presses Respawn waits until the other one is out of the Nether, gone, or also waiting to respawn.
    struct Partner { bool present, dead, respawnWait, portalReady, loading; int dim; float x, y, z, yaw; };
    bool partner(Partner& out);            // the other console's player, any dimension (present = false without one)
    void sendTravel(int dim);              // host: both go to dim now (1.3: every living guest in the host's dimension)
    // 1.3: the other players present in dimension dim: alive (of them, waiting in a portal: ready), dead (of them, waiting to respawn)
    struct Others { int alive, ready, dead, waiting; };
    Others othersIn(int dim);
    bool popTravel(int& dim);              // guest: the host travelled to dim

    // Distance: the host keeps a second chunk window around the guest when its pool has room (DSi host, ChunkManager::setGuestCenter);
    // then there is no tether. With both consoles on a DSi the host switches the shared preset to the dsi chunk mode (7 x 7), the guest follows.
    void setWide(bool wide);               // host: the guest window is active
    bool wide();                           // both: no tether
    bool peerIsDSi();                      // the other console runs in DSi mode
    void setDsiMode(bool on);              // host: both use the dsi chunk mode now
    bool hostDsiMode();                    // guest: the host asks for the dsi chunk mode
    void setFastMode(bool on);             // host: both use the fast chunk mode (a free game on a DS host)
    bool hostFastMode();                   // guest: the host asks for the fast chunk mode
    void saveGuestData();                  // host: write players/<name>.dat now (the world's Save)
    void debugLine(char* out, int n);   // link statistics for the debug screen

    // Phase 5: dropped items. The host's items are the world's: the guest forwards everything it drops (spawned in its own array, sent and
    // removed the next iteration) and draws mirrors of the host's items from the snapshots. Walking into one asks the host for it.
    void setDroppedItems(DroppedItem* items, int count);   // the world's item array (both roles)
    void tickItems();                                       // guest, 20 Hz: spin and bob of the mirrors
    void drawItems(float px, float py, float pz, float yaw, float partialTick);   // guest
    bool popGive(int& type, int& count, int& durability);   // guest: an item the host gave (picked up)

    // Phase 5: chests and dispensers (ChestStore, host-owned). The guest asks for the contents when it opens one; while it is open both
    // consoles send every slot that changes. A guest that breaks one asks the host to spill what it holds.
    void containerOpened(const int (*cells)[3], int n);    // guest: the chest (1 or 2 cells) or dispenser menu opened
    void containerClosed();                                 // guest
    bool takeContainerRefresh();                            // guest: the open container changed (redraw its menu)
    void containerBroken(int gx, int gy, int gz);           // guest
    bool popContainerBreak(int& gx, int& gy, int& gz);      // host: spill and remove that container (main.cpp)
}

#endif
