# Local multiplayer roadmap (1.2)

Two players, two consoles, DS local wireless ("NiFi"), no router. This file is the plan we agreed on; tick items as they land.

## Decisions

**Library and SDK**
- Wi-Fi: BlocksDS DSWiFi local multiplayer mode (host = access point, client scans and joins). devkitPro's dswifi has no local
  mode, and the NiFi forks lose packets. The project moves to BlocksDS first (phase 0). In DSi mode DSWiFi uses the DS
  compatibility driver for local play, so DS, DS Lite and DSi (flashcart or SD) can all play together.
- Testing: two melonDS instances on one PC (melonDS 1.0+: one .exe, second instance from its multiplayer menu; each instance
  needs its own DLDI SD image). Real hardware later: DSi + DS Lite. A real console cannot link with melonDS.

**Authority**
- The host owns the world: blocks, chests, furnaces, dispensers, dropped items, mobs, time, weather, liquids, redstone and saving.
  The client moves its own player and asks the host to break or place blocks and to use containers.

**Names**
- One "Username:" box on the Local Multiplayer screen (GuiMultiplayer of the decomp). 3-16 characters, only A-Z a-z 0-9 _,
  saved in options.
- The client cannot join if its name equals the host's ("A player with that name is already in the game").
- The host always plays with the world's own inventory (meta.dat), whatever its username. The guest's inventory, health,
  position and armor are saved in the host's world as `players/<name>.dat`. A returning guest gets them back.

**Guest permissions ("OP")**
- The guest's debug menu shows Rain, Time, No Damage and Pseudo-Creative greyed out. The host's debug menu has a button
  "Player 2: OP on/off".
- Revoking OP turns the guest's No Damage and Pseudo-Creative off.
- Rain and Time from an OP guest are requests to the host. Keep Inventory is a world rule, host only.
- The host checks creative actions (items taken from the creative list) against the OP flag.

**Fixed settings**
- In multiplayer both consoles use one fixed preset. Chunk mode, render and LOD are greyed out in Video Settings; only Fog
  can be changed.
- Proposed preset: ds window (5 x 5 chunks) with the lightest render.
- Tether: the guest stays within 2 chunks of the host. The host simulates its own window plus the guest's 3 x 3 core.
- To decide with the first RAM numbers: DSWiFi costs RAM, and the host may be a DS Lite.

**Nether**
- Portals work as usual, but a player who enters one waits inside, with the animation and invulnerable, until the other
  player also stands in a portal. Walking out cancels.
- Both travel together. The host's portal decides the destination; the guest appears next to the host.
- Both players are always in the same dimension.
- Death in the Nether: the dead player who presses Respawn sees "Waiting for the other player to return to the Overworld".
  They respawn when the other player goes through a portal or dies and presses Respawn. The order of deaths and respawns
  decides, not host or guest.
- Death in the Overworld: normal respawn, no waiting.

**Skins**
- As cracked Minecraft: every console draws every player with its own local skin (no bandwidth). The nametag tells them apart.

**Connection**
- As clean as possible: remote player interpolated (no jumps), a joining screen with progress, and a clear message on
  disconnect ("Connection lost", "Host closed the world").

## Menus

1. Main menu: **Local Multiplayer** button between Singleplayer and Skins.
2. Local Multiplayer screen: "Username:" + box, then **Host**, **Join** and **Cancel**.
3. **Host** → the world selector of Singleplayer, with "Play" shown as "Host". Worlds can be created there too. Hosting
   opens the world and starts advertising it.
4. **Join** → a list like the world selector: host name, world name, players 1/2, greyed when the game version differs.
   Buttons **Join** and **Cancel**; the list refreshes while open.

## Protocol outline (to refine with the prototype's measurements)

- **Beacon:** game id, protocol version, host name, world name, player count.
- **Handshake:**
  - Client sends: version, username.
  - Host replies: accept or reject (name taken, full, version), then seed, terrain generator, dimension, time, weather,
    spawn, guest player data, OP flag.
- **Chunks:**
  - Each console generates terrain from the seed.
  - The client sends a checksum per chunk it loads. The host answers "ok" or sends the chunk: always when modified, or when
    the checksum differs, which also covers any generator difference.
  - The guest keeps received chunks in RAM only (it writes nothing to its SD for the host's world).
- **Events, both ways:**
  - Block changes.
  - Container open, close and slot changes (a container open by one player is locked for the other).
  - Item drops and pickups, hits, health.
  - Sleeping (the night passes only if both are in bed), portal state, death and respawn.
- **State at 10-20 Hz:**
  - Player position, yaw/pitch, sneaking, swing, held item.
  - Mobs near the guest (positions, kind, animation state), dropped items.
- **Keepalive:** a few seconds without packets = disconnect. The host saves the guest's data when the guest leaves.

## Phases

- [x] **0. Migration to BlocksDS.** (done: builds and runs.) The game must build with `make` and behave exactly as with devkitPro: frame times
  (spikes.txt), saving, NitroFS music, texture packs, skins, DSi clock boost, ITCM, emulator edition.
- [x] **1. Wi-Fi prototype (separate small .nds).** (done in melonDS: see "Phase 1 results" below; tools/nifitest) Host and join list, names, ping, packets per second and bytes per second,
  packet loss, RAM cost of DSWiFi. Test on 2 melonDS instances, then DSi + DS Lite.
- [x] **2. Menus.** (Net.cpp, LocalMultiplayerMenu.cpp, JoinMenu.cpp; the host advertises while playing, joining connects the consoles) Local Multiplayer button, username screen and storage, Host world selector, Join list.
- [x] **3. Session core.** Handshake, fixed preset, tether, chunk checksums and chunk transfer, block events, player state,
  keepalive, disconnect handling, joining screen. (code done, testing: Net.cpp link + bulk stream, Multiplayer.cpp; the remote player is
  already drawn with its own animation, nametag in phase 4. Tether is 12 blocks, not 16: the guest's reach must stay inside the host's
  5 x 5 window, which is at least 15 blocks around the host. Portals are blocked until phase 6.)
- [x] **4. Remote player.** (code done, testing: held item, swing, armor, hurt tint, hidden while dead, nametag (NameTag.cpp), PvP hits
  (M_HIT, applied by the hit console with its armor and invulnerability, no difficulty scaling)) Steve model (walk, sneak, swing, held item, armor) and nametag billboard. The nametag reuses the
  sign font texture, so no new VRAM.
- [x] **5. Host-owned systems.** (in progress: dropped items (host-owned, snapshots at 10 Hz in DATA frames, pickup by request) and chests /
  dispensers (contents on open, slot changes both ways while open, the host spills a container the guest breaks) are coded; mobs (host simulates, MobSync puppets on the guest, hostiles target the nearer
  player, guest hits mobs) and guest data (players/<name>.dat) are coded; furnaces (host ticks, guest sees the progress and edits slots),
  guest mob interactions (saddle, shears, dye, bucket, wolf items; done by the host, the guest uses up the item), weather (rain, thunder
  and bolts from the host) and sleep (the night passes only with both asleep) are coded; OP is coded (host debug menu "Player 2: OP", kept in players/<name>.dat; a guest without OP has No Damage,
  Pseudo-Creative, Rain and Time greyed, Keep Inventory follows the host; the creative list is not checked by the host, the guest's
  locked Pseudo-Creative is the check); the guest rides a saddled pig (its puppet; the host keeps that pig for it). Phase 5 code done) Containers, dropped items, mobs (host simulates, guest draws), damage, time, weather, sleep,
  death and respawn, guest data in `players/<name>.dat`, OP button and its checks.
- [x] **6. Nether rules.** Portal waiting and travelling together, death and respawn waiting. (coded: PState flag PF_PORTAL and pad bit 7
  (respawn wait); the host travels when both wait in a portal and sends M_TRAVEL, the guest loads the dimension and appears where the host
  arrived; leaving the Nether alone is allowed when the other player is dead there; a guest in another dimension catches up through any
  portal; Mp clears its per-dimension state (dirty cells, checks, watches, mirrors, the chunk being decoded) when the dimension changes)
- [x] **6b. Distance.** (coded) A DSi host allocates room for a second chunk window around the guest (ChunkManager::s_guestWindow /
  setGuestCenter: loaded, simulated and saved, not drawn); then there is no tether, mobs spawn around both players (alternating) and
  despawn only far from both (MobCull::second). A DS host (about 250 KB free) keeps the 12-block tether. With both consoles on a DSi
  the shared preset switches to the dsi chunk mode (7 x 7) while the guest is linked (PState pad bits: DSi console, dsi mode, wide).
- [x] **6c. Free for everyone.** (coded) The players may always go apart. DS host: fast mode (3 x 3) for both and a 3 x 3 window
  around the guest (pool 9 + 9 + 7, less than ds); DSi host: full windows (ds, dsi with a DSi guest). The tether only remains as a
  fallback when the guest window cannot exist. players/<name>.dat ends with where the guest was (valid, dim, x, y, z, yaw; not kept
  when it left dead): the guest comes back there (same dimension), otherwise next to the host. A "Together" mode (World Select button)
  was tried and dropped. Render and LOD walls are each player's own in multiplayer (only the chunk mode is fixed).
- [x] **7. Polish.** Interpolation and smoothing, error screens, guest pause menu (no saving, no freezing), README / CLAUDE.md /
  CHANGELOG. (done: the other player is drawn smoothed (`Mp::remoteSmoothed`), join refusals / connection lost / host left have their
  messages, the guest's pause menu does not freeze and cannot save; README "Local multiplayer", CLAUDE.md §19, CHANGELOG 1.2; protocol
  version 2.) Next idea, not started: up to 4 players with a DSi host (all in the ds chunk mode).

## Up to 4 players (DSi host only)

Only when the host console runs in DSi mode and the player picks more than 2 players; everything above (the 2-player mode, any DS host)
stays as it is. All players use the ds chunk mode (4 windows of 25 chunks on the host, about 3.2 MB; dsi windows would need ~12 MB).

tools/nifitest v4 (3 clients, melonDS in DS and in DSi mode; real hardware loses a little more, so the budget keeps a margin): CMD/REPLY
of 128 B at ~63/s with almost no loss; 480 B DATA to each client every frame (86 KB/s in total) with no loss, also with snapshots; twice
that (172 KB/s) saturated in DS mode (61 % lost to one client, the link did not recover at once). The host cannot see the saturation
(the TX queue does not report it), so the game stays under a fixed budget.

- [x] **8.1 Network.** (coded, `Net` multi mode) `Net::hostBegin(user, world, maxGuests)`; beacon game id bit 7 = a multi game. CMD =
  every player's state (the host relays each guest's REPLY state; slot 0 = host, 1..3 = guests). REPLY = the 2-player frame. DOWN = one
  DATA frame per guest per iteration at most: acknowledgement of its messages, the host's reliable messages for it (≤ 200 B) and bulk
  bytes (at most 2 frames with bulk bytes per iteration, rotating). Per-guest links (`GuestLink`: queues, state, 4 KB bulk ring, ~6.5 KB
  each), handshake per guest (names unique among all players, WELCOME carries the slot), timeouts and kicks per guest.
- [x] **8.2 First playable step.** (coded: `LocalMultiplayerMenu` "Players: 2-4" on a DSi; `Net::selectGuest` routes the 2-player host
  functions to one guest; `Mp` keeps one context (`Ctx`: Data, peer state, name, flags) per guest and runs the host code once per guest
  (`updateBody`); block changes go to every guest's table; lightning to all; snapshots staggered per guest; `M_PLAYERS` (25) gives the
  guests each other's names; `Mp::remoteCount/remoteAt/remoteMovedAt` and SteveModel slots 1-3 draw every other player. Until 8.3-8.6
  only guest 1 (context 0) gets PvP, mob targeting, pig riding and the sleep / portal / death rules; guests stay within 12 blocks of the
  host (no guest windows yet).) *Player Amount* (2-4) next to Host Game, only on a DSi; Mp keeps up to 3 guests: world info, chunk
  checks and block events per guest; every player sees the others (models and names for up to 3 remote players).
- [x] **8.3 Host-owned systems per guest.** (coded: items, containers and inventories already worked per context in 8.2; OP per guest
  (debug menu "P2 / P3 / P4 OP"), PvP between every player (`Mp::pickRemote` finds any of them; a guest's hit on another guest goes
  through the host: `MHit.pad` = target slot), container breaks / Rain-Time requests / mob uses from any guest.) Items, chests / dispensers / furnaces, inventories (`players/<name>.dat` already per name),
  OP per guest, PvP between all.
- [x] **8.4 Mobs and world.** (coded: `HostileManager::setGuestAt(k)`, the nearest of every player is the target, arrows / fireballs /
  explosions per guest, `PlayerHit.guest` -> `Mp::sendMobHitToGuestAt`; `AnimalManager::setGuestRidingAt(k)`; weather already shared.) MobSync snapshots per guest, hostiles target the nearest player, mob hits and uses from any guest, weather.
- [x] **8.5 Distance.** (coded: `ChunkManager::s_guestWindows` (0..3) and `setGuestCenterAt(k)`: one ds window per guest; a multi host's
  pool is sized for the ds mode, 25 + 3 + 3 x 25 = 103 chunks; `MobCull::anchorAt(k)`: spawns rotate between the host and every guest,
  despawn far from all, full AI rate near any; no tether for anybody (PAD_WIDE). The host's debug menu row is "Player: <name>" (picks a
  guest) + "OP: ON".) One guest window per guest in `ChunkManager`, `MobCull` anchors for every player.
- [x] **8.6 Rules.** (coded: `Mp::othersIn(dim)` counts the other players there (alive / ready in a portal / dead / waiting to
  respawn); sleep: every living guest in the host's dimension; portals: the host travels when every living guest there waits in a
  portal (alone when none is alive there; out of the Nether the dead stay), `M_TRAVEL` to each of them; a guest leaves the Nether alone
  only if the host is dead and nobody else is alive there; death in the Nether: Respawn waits until nobody is left there but the dead
  who also wait. Riding was done in 8.4.) Sleep (all players), portals (all in a portal), death in the Nether (wait for all), riding.
- [x] **8.7 Docs.** (CHANGELOG 1.2, README "Local multiplayer", CLAUDE.md §19 "3-4 players". Also fixed: `WorldSave::clearFolderContents`
  retried an undeletable entry 5000 x 5000 times (the guest hung wiping `.guestworld/DIM-1` on melonDS); it now gives up.)

## Phase 1 results (tools/nifitest v3)

Measured on real hardware: DS Lite + DSi, both in DS mode. melonDS (two instances) was cleaner and faster and hid both problems
below, so the real numbers are the ones that count.

| What | Real DS + DSi | melonDS |
|---|---|---|
| RAM (DSWiFi without IP stack) | 41 KB of heap after init, nothing more in host / client mode | same |
| CMD every frame (host -> client) | ~1 % lost | 0 % |
| REPLY every frame (client -> host) | 10-15 % lost | < 1 % |
| CMD -> REPLY round trip, idle | avg 26 ms, max 69 ms | 18 ms |
| Host DATA 256 B x 1/frame (15 KB/s) | 2.5 % lost, round trip avg 75 ms | 0 %, 18 ms |
| Host DATA 512 B x 2/frame (60 KB/s asked) | 55 KB/s arrive, 5 % lost, round trip avg 280 ms (max 510) | 0 %, 18 ms |
| Host DATA ceiling | ~65-70 KB/s (1024 B x 2/frame: half the sends refused, queue full) | ~240 KB/s |
| Client DATA 128 B x 1/frame | 0 % lost | 0 % |
| Client DATA 512 B x 1/frame (30 KB/s) | 3.8 % lost, link stays up | link collapsed for good |
| Client DATA 128 B x 2/frame | 17.5 % lost | - |
| Recovery after the load | yes, back to idle numbers | - (collapsed) |
| CPU per send call | 35-150 us | 35-125 us |

The two problems:
- **Packets are lost on real hardware.** This needs reliable delivery for events and chunks.
- **Queued host DATA delays everything else** (bufferbloat). With ~55 KB/s of host DATA, the CMD / REPLY round trip went from 26 ms
  to ~300 ms.

**Protocol rules from these numbers**
- **State that is resent all the time goes lossy, latest wins:** positions, time, mobs. The host sends it in its CMD every frame;
  the client sends it in its REPLY every frame. A lost one is replaced by the next.
- **Events and data go reliable:** blocks, containers, items, chunks, chat-like messages. Our own sequence numbers and
  acknowledgements, carried in CMD / REPLY; resend after ~100 ms without an acknowledgement; the receiver drops duplicates.
- **Host DATA budget while playing:** about 1 frame of up to 512 B every 2 frames (~15 KB/s), and only when there is something to
  send. This keeps the round trip near ~50-100 ms.
- **Joining (loading screen):** the host may burst to ~50 KB/s, since latency does not matter there.
- **Chunks are compressed (RLE)** before sending: most are long runs of stone and air.
- **Client DATA:** at most 128 B per frame, only for what does not fit in the REPLY. With a 76-128 B REPLY every frame and 10-15 %
  of it lost, the REPLY is still ~5 KB/s of state + events + acknowledgements.
- **DS mode on both consoles.** DSi mode with the DS compatibility driver is still to be tried.
