# Changelog

All notable changes to *Minecraft: Nintendo DS Edition* (Eaglercraft Beta 1.7.3 — Nintendo DS Port).

## 1.2.2

### Fixed
- **Stutter and 1 FPS drops on a DSi started from TWiLight Menu++** (DSi or DS mode), mostly in Standard and Retro worlds. Reading and
  writing the SD card that way is very slow (each operation 30-150 ms, creating a file up to 650 ms), and the game wrote every changed chunk
  it left behind while you walked. Now:
  - **Only chunks you changed are saved.** Water from springs and lakes, falling sand, grass, snow... changing a chunk you never touched no
    longer saves it: it is generated again from the seed when you come back. Chunks you changed (and chunks that already had a file) are
    saved with everything in them, natural changes included. Fire is always kept.
  - **Chunks wait in RAM** instead of being written at once: on a DSi up to 2 MB (about 170 chunks), on a DS a few if there is memory to
    spare. One is written to the SD card at a quiet moment (standing still, a menu or the pause menu open), or steadily if the cache fills
    up. Walking back to a cached chunk takes it from RAM. *Save game*, leaving the world and portals write the rest. Off in multiplayer.
  - **The music** no longer turns a slow frame into a long freeze: after running dry it refills over a few frames instead of all at once.
  - Leaving without saving now also discards the chunks still waiting in RAM, like the rest of what was not saved.
- Far terrain (LOD) stayed dark after leaving a world at night and opening another one at day, until the time of day changed.

## 1.2.1

### Fixed
- **Local multiplayer with 3-4 players** (DSi host): the blocks a guest placed or broke reached the host but not the other guests. They
  only saw the side effects (flowing water, falling sand, a torch dropping...) or the whole chunk when they loaded it again, so each
  console could show something different. The host now passes every guest's changes on to all the other guests. The 2-player mode was
  not affected. Only the host needs 1.2.1 for the fix; 1.2 and 1.2.1 consoles can still play together.

## 1.2

### Added
- **Superflat worlds**: *World Type → Superflat* creates the classic flat world (bedrock, two layers of dirt and grass),
  plains everywhere, with no caves, trees or structures. It generates almost instantly. The Nether keeps its normal terrain.

- **Instant worlds**: *World Type → Instant* is a terrain made to generate as fast as possible: gentle grassy hills around sea level with
  ponds and sandy shores, single-block ores in the stone, every Beta biome (forests, taiga with spruces and snow, deserts with cactus,
  tundra with frozen water, swamps, rainforests…) with its own colours and trees, and closed caves with an entrance now and then. There
  are no lakes or mountains, and each chunk is generated, lit and finished in a few steps instead of dozens.

- **Local multiplayer** for two consoles (DS, DS Lite or DSi, no router): *Local Multiplayer* on the title screen, a username,
  **Host Game** (opens one of your worlds or a new one) and **Join Game** (lists the games nearby, with their players and version).
  - The host's world is the shared world: blocks, water, lava, redstone, pistons, crops, chests, dispensers, furnaces (with their
    progress), dropped items, mobs, time, weather and lightning all come from the host, so both players see the same thing.
  - Each player sees the other with its armor, held item and animations, and its name above the head. Players can hit each other.
  - The guest can shear, milk, dye, saddle and ride pigs, tame and command wolves, and fight the host's mobs; hostile mobs go for the
    nearer player.
  - **The players can go anywhere, apart from each other.** The host keeps the world loaded around the guest too: a DSi host with full
    windows, a DS host in the *fast* chunk mode (3 × 3) for both. With both consoles on a DSi the game switches to the *dsi* chunk mode.
  - **Sleeping** skips the night only when both are in bed. **Portals** take both players together: the first one to step in waits
    there (invulnerable) for the other. A player who dies in the Nether waits on the Game Over screen until the other one leaves the
    Nether (or also dies), so both are always in the same dimension.
  - **Only the host saves.** The guest's inventory, health, armor, position and OP are kept in the host's world
    (`players/<name>.dat`): coming back with the same name, the guest gets them back and appears where it left.
  - **OP**: the host's debug menu has *Player 2: OP*. Without OP the guest's Rain, Time, No Damage and Pseudo-Creative are greyed; with it,
    Rain and Time change the host's world. Keep Inventory is the host's rule.
  - The pause menu does not stop a shared world. The chunk mode is set by the game while playing together (Video Settings greys it);
    render and LOD walls stay each player's own. Leaving and connection losses take the guest back to the menus with a message.
  - **Up to 4 players with a DSi as host**: on a DSi, *Players: 2-4* next to Host Game. Every player sees the others with their names,
    can go anywhere (the host keeps the world loaded around each one), fights with and against everyone; hostile mobs go after the nearest
    player. The night passes when everyone is asleep, portals take everyone together, and a player who dies in the Nether respawns when
    nobody alive is left there. In the host's debug menu, *Player: <name>* picks a player and *OP* gives or takes its OP. With 3-4 players
    everyone plays in the *ds* chunk mode. A DS host keeps the 2-player game.

- **Music in the menus**: the background music also plays on the title screen and in the other menus, as in the Beta (the first
  track starts a few seconds after booting). A jukebox record still stops when you leave the world.
- **Move one item or half a stack**: in the inventory, furnace and chests, hold **L** while moving a stack to move one item, or **R**
  to move half (as the Beta's right click). In the inventory the rest stays selected, so you can keep dropping one by one.
- **Save message**: *Save game* in the pause menu shows "Saving...", then "Game saved" or "Save failed! Check the SD card" at the top
  left of the bottom screen (after saving, meta.dat is read back, so a card that moved in its slot is caught).
- **Your player in the inventory**: the top screen of the inventory shows your character in 3D, as in Pocket Edition 0.6.1: it faces
  you, sways from side to side and walks on the spot, with your skin, the armor you wear and the item in your hand.
- **Item names**: the inventory shows the name of the item you picked (or the one in your hand) under your character, and the crafting
  screens the name of the selected recipe, in the Beta's tooltip (white text on a translucent black box), with the Beta's names.
- **Chat messages in local multiplayer**: "<name> joined the game." (yellow) and "You can only sleep at night" (white), at the top left as
  in the Beta. Up to 8 lines; each one goes after 10 seconds.
- **View Bobbing** (*Video Settings*): turns off the swaying of the camera and the hand while walking, as the Beta's option.
- **L+R Jump** (*Debug Options*, experimental): holding L and R together jumps.
- **Keep taking with L / R** in chests, dispensers and furnaces: after L (one) or R (half) moved part of a slot into an empty inventory
  slot, tapping that same inventory slot again with L / R keeps taking from it (one more, or half of what is left) instead of putting
  it back. Tapping another slot, changing the selected slot or tapping without L / R goes back to the usual behaviour.
- **Player arrows on the maps** in local multiplayer: the held map and the minimap show every player, the host in white and players 2,
  3 and 4 in blue, red and green. Your own arrow has your colour and is drawn on top.
- **Held D-pad repeats** in the menus (title, worlds, texture packs, skins, multiplayer, options and debug lists) and in the chest and
  dispenser grids. In the chest grid the selection wraps to the other side of the row or column. In the options, left / right still
  change a value once per press.
- **Portal linking**: the game remembers the portals you travel through (`portals.dat` in the world folder). As in the Beta, a portal
  within 128 blocks of the arrival point is used instead of building a new one; before, only the loaded chunks were searched, so coming
  back from the Nether often built a second portal some 50 blocks away.
- **Quit without saving?**: *Quit to title* asks first when the world was not saved from that visit to the pause menu. *Save game* is
  greyed out after a save that worked (no save spamming) and comes back if the save failed or when the pause menu is opened again.

### Fixed
- In local multiplayer the guest could not pick up any item on the ground (the host refused every request while checking the item's
  pickup delay). It now picks them up like the host, after the same delay.
- Joining a local multiplayer game could hang on "Building terrain" after having been in the Nether as a guest: emptying the guest's
  scratch folder retried a file it could not delete thousands of times. Emptying a folder (also when deleting a world) now gives up on
  what cannot be deleted.
- Holes in the terrain between the full chunks and the far terrain when looking down (flying): the far terrain was left out to the sides
  of the view by a test that only looked at the horizontal direction. It now uses the same 3D view test as the full chunks.
- Empty chunk-sized holes in the far terrain (dsi chunk mode, max render, stretched LOD walls, and smart render): when the GPU was full,
  far chunks were skipped here and there. Now the far edge pulls in a little and the fog follows it, so nothing is missing in sight; the
  edge goes back out slowly when there is room again.
- Missing chunks near the player while the far ones were drawn (third person, flying and looking down, in max and smart): the view test
  started at the player instead of the camera, which in third person is up to 4 blocks behind.
- A ring of invisible chunks between the full blocks and the far terrain (dsi chunk mode, max render, LOD walls on): a near chunk whose
  block lists were not built yet was not drawn at all. It now shows as far terrain until its blocks are ready, as in smart render.
- Sealed rooms kept sky light and got darker and lighter with the day: when a roof block was placed, the full sky light below it was
  taken for a light source and spread again. The column under the roof now loses it, so a closed room is dark as in the Beta.
- Fire and portal textures stood still while a world or the Nether was still generating (the animation only stepped when the game
  waited for the vblank, which it skips while catching up). They now keep moving, a little less smoothly, during generation.

### Performance
- Retro worlds generate faster with exactly the same terrain: the ore veins are decided with integers (the float maths only runs for the
  few cells right on a vein's surface), and the ~86 % of columns that sit on the plateau / basin heights skip the six float noise octaves.
  Both were checked against the old code on a PC (4 million veins and 60 million columns, no difference).
- Initial sky light: a height step only seeds the cells that face something transparent (most face stone), fewer flood steps per chunk.
- No more 50-57 ms "chunk save" stutters when walking back to a chunk you edited a moment ago: it is taken back from the save queue as it
  is in memory, instead of being written to the SD card and read again in the same frame.

### Changed
- The game is now built with **BlocksDS** instead of devkitPro (needed for local multiplayer: its DSWiFi has the DS local wireless
  mode). Nothing changes for the player.
- The title menu has a **Local Multiplayer** button again (Skins moved below it).
- Booting from TWiLight Menu++: in DSi mode the game now starts (its own ARM7 core, without the DSi wireless driver it does not use), and
  in DS mode the SD card works with card drivers that only run on the ARM7 (detected by itself; hold **L** or **R** while booting to
  force the ARM9 or ARM7 driver). Holding **SELECT** while booting shows a storage check (card driver, folders, a write test).
- Item counts (inventory, hotbar, crafting, furnace, chests) use the Beta font with its shadow, larger and easier to read.
- **Skins screen**: the list is centred and your character is shown in 3D on the top screen (over the title panorama, without the logo)
  with the skin you pick, instead of the small 2D figure beside the list. Up to 64 skins are listed (was 24), in name order.
- Skins and texture packs saved as 16-bit PNG now load. An interlaced PNG still does not, and now says so ("interlaced PNG").
- **World Type button** on the Create New World screen (under the seed; the name and seed boxes moved up): **Standard** (the current
  terrain), **Instant**, **Superflat** or **Retro** (the original terrain, what *Debug Options → Old Terrain: ON* made, which is gone).
  The last choice is remembered for the next world. Saved worlds keep the terrain they were created with.
- **New game icon** (a grass block) in TWiLight Menu++ and flashcart menus.
- **Emulator Edition** (for emulators without an SD card, which saves nothing): *Local Multiplayer*, *Save game*, *Skins*,
  *Mods and Texture Packs* and *Spikes Log* are greyed out instead of doing nothing, and *Quit to title* does not ask about saving.
  It now shares the source code with the normal edition (its differences are under `MC_EMULATOR`).

## 1.1.2

### Changed
- **MCPE Touch now works in the XYBA control mode too.** With it on, the touch zone turns the camera, breaks and places (as in Normal mode)
  instead of jumping; with it off it jumps as before. Turning it on in XYBA gives Jump the SELECT button if Jump had no button (it can be
  changed in Controls).

### Fixed
- Some worlds never finished loading in the `dsi` chunk mode (the loading bar stopped). The chunks share one table to build lakes; the chunk
  holding it could be left without a turn while the chunks that got the turns all waited for it. The holder now always goes first.
- With Render on Max and little RAM (DS / DS Lite), a block placed or broken could stay invisible or stay drawn until switching to Smart:
  the edited part of the chunk could not get memory for its new image. Now the chunks beyond the draw distance free their block images in
  Max too (they are not drawn there), an edit that does not fit keeps the old image instead of a hole, and a shortage of RAM shrinks the
  draw distance a little, as a full GPU already did.
- With everything at max (dsi chunk mode, Max render, stretched LOD walls) the terrain could fill the GPU's polygon memory: broken lines
  on screen, and dropped items, particles and other things drawn after the terrain vanished. The terrain now stops before the GPU's limit,
  from the farthest chunks (inside the fog), and also shrinks the draw distance; dropped items are drawn before the terrain, like the mobs.
- A burning player is put out by the rain, and a fire block no longer sets a player standing in the rain on fire again (`Entity.isWet`).
  Zombies and skeletons no longer burn in daylight while it rains, as in the Beta.
- Big oak trees (the round ones with branches) had their trunk one block above the top of their leaves. The trunk now stops at 61.8 % of the
  tree's height, as in the Beta (`WorldGenBigTree`). Trees in chunks that are already saved keep their old trunk.

## 1.1.1

### Added
- **MCPE Touch** (*Options → Controls*, the free place under *Look Up*): the touch zone works as in Minecraft Pocket Edition. Dragging turns
  the camera, holding still for 0.4 s starts breaking the block in the crosshair, and a quick tap places or uses the held item (or hits the
  mob in the crosshair). Ported from Pocket Edition 0.6.1 (`UnifiedTurnBuild`). Normal control mode only; in XYBA it is always off.
- **Keep Inventory** (*Debug Options* and the in-game debug menu): on death nothing is dropped, and you respawn with the same inventory and armor.

### Changed
- The on-screen keyboard (world name, rename, seed, signs) is now a Beta-style screen: the Beta font and buttons, the text box at the top
  updating as you type, and a Space bar. It works with the touch screen or with the D-pad and A, like every menu; START accepts, B cancels
  and Y deletes the last character.
- World selection screen: the Delete, Create New World and Cancel buttons are centred.
- The selected slot in the hotbar, the inventory (the slot in hand) and the crafting list is marked with the Beta's selection box (from
  `gui.png`) instead of a flat grey square.

### Fixed
- The XYBA look buttons turned slower at low frame rates (their smooth start and their speed depended on the frame rate, and the look
  sensitivity barely helped). They now turn at the same speed at 20, 30 and 60 FPS.
- The pumpkin blur flickered when the terrain filled the GPU's polygon memory: it is now sent before the world, like the hand and the HUD.
- Coal ore drops one coal, as in the Beta (it dropped 1-3, a leftover from testing).
- The top of the block under a cactus (usually sand) was not drawn, so the gap around the narrower cactus showed through it.
- With little free RAM (dsi mode with everything at max) a 2D screen could come out black except for its icons (crafting, then the
  hotbar after closing it): its image is now read into a buffer that always exists instead of a new block of memory.

## 1.1

### Highlights
- **30 FPS.** The 3D is drawn every 2 frames instead of 3. The game logic still runs at the Beta's 20 ticks per second, and a frame that does not fit
  falls back to 20 FPS on its own. *Options → Video Settings → Frame Rate* switches between 30 and 20 FPS.
- **Longer view distance.** Far terrain is drawn as a cheap level of detail (LOD) with walls under the fog. In the `dsi` mode the window is round and
  reaches further. The chunk mode now changes without reloading the world.
- **World generation about three times faster** on DS and DSi. New worlds use terrain generator 2: the 1.0.2 terrain, caves and ores, computed
  in integers and fixed point. Worlds from 1.0.x keep the generator they were created with, and they also generate faster thanks to optimizations
  that produce the same output.
- **The original Beta 1.7.3 menus** on the touch screen, with the Beta font, buttons and dirt background. They work with the stylus or with the
  D-pad and A, and the selected button turns blue as if the mouse were on it:
  - Title menu: Singleplayer, Skins (in the Multiplayer slot), Mods and Texture Packs, Options...
  - Select World: a scrolling list with the name, folder and date of the last game; Play, Rename, Delete (with the Beta's confirmation), Create New
    World. Touch a world twice to play it
  - Create New World: world name, "Will be saved in:" and the seed. As in the Beta, the seed is a number or any text
  - Options, Video Settings and Controls in the Beta's layout (two columns, sliders for Music and Sensitivity), plus Game Settings and Debug Options
  - Pause, game over, "Building terrain" loading screen with its progress bar
  - Mods and Texture Packs: the Beta's pack list with thumbnails (`pack.png`) and the two lines of `pack.txt`
  - Skins: a front view of the skin in use next to the list

### Added
- An in-game **debug menu** (the debug button of the touch screen) that does not pause the game: rain on/off (it follows the weather), day/night,
  No Damage (any difficulty), Pseudo-Creative, 60 FPS, FPS & Coords (the frame rate and coordinates in the top-left corner of the top screen, like the
  Beta's F3) and Show Console (the debug screen with all its data). It replaces the debug keys of the console.
- A **minimap** in the touch zone of the bottom screen, with the look of the Beta's map (colours, height shading, water depth) at one block
  per pixel: the player stays in the middle with the map's arrow and the terrain scrolls. What it explores is saved with the world. It can be
  turned off in *Options → Game Settings → Minimap*; while it is on, the map item stays blank.
- Armor drawn with its real textures, also replaced by texture packs.
- The furnace's flame is the Beta's own (`gui/furnace.png`) instead of flat yellow, and the progress arrow fills in white with the Beta arrow's shading.
- The pig's saddle drawn with the Beta's `saddle.png` (texture packs too) instead of two flat-colour boxes.
- Options: look sensitivity (10% to 200%), GUI scale for the hearts, armor and air bubbles (9, 12, 15 or 18 pixels), fog on/off, frame rate,
  LOD walls (blocks, stretched or off), render (*Max*: full chunks only, *Smart*: LOD far away, adapts to the frame rate).
- Explanations of the options under the buttons in Video Settings, Game Settings and Debug Options.
- Debug option *Pseudo-Creative*: fly with a double jump, no damage, blocks, items, durability and buckets are never used up, blocks break quickly
  without drops, and Throw deletes the held item.
- Debug option *60 FPS* (experimental, meant for the DSi).
- Rename for worlds, and the date of the last save on the world list (worlds are sorted newest first).
- Flames on the player in third person while burning.
- **Pumpkin on the head**: a pumpkin goes in the helmet slot (one per slot, as `SlotArmor`). In first person the view is the Beta's
  `misc/pumpkinblur.png`, blur included (5-bit alpha texture); in third person the pumpkin is drawn on the player's head.
- Debug screen: FPS, ticks per second, polygons, vertices, free VRAM and free RAM.

### Changed
- Respawning on the surface no longer reloads the world: the chunk window moves to the spawn point (or the bed) and the game only waits
  for the chunks around it, so near the spawn it is immediate. Mobs, dropped items, machines and the weather keep going, as in the Beta.
  Dying in the Nether still loads the surface, like going through a portal.
- The Nether generates faster (its glowstone clusters are worked out once per source chunk instead of up to nine times, with a faster
  random number generator), with exactly the same terrain. Far terrain (LOD) now works in the Nether: it shows the cave floor instead of the
  top of the bedrock ceiling, which could never be seen.
- Every full-screen image (menus, inventories, logos, title panorama) is read from inside the `.nds` (NitroFS) only while it is shown, which frees
  about 400 KB of RAM.
- 2D screens appear whole, with no flicker or black bars. The hotbar, inventory, chests, furnace and crafting redraw only what changed instead of the
  whole screen (a slot change used to cost about 50 ms).
- Loading a world takes about half as long (35 s → 18.5 s in the test world, before the generation speedups).
- Chunk saves and loads are split into small pieces across frames, and an index of the chunk files avoids looking for files that do not exist.
- Dropped items behave as in the Beta (`EntityItem`).
- The loading screens show the Beta's titles: "Generating level", "Loading level", "Entering the Nether", "Leaving the Nether" and "Respawning".
- With many chunks on screen, the player model in third person, the mobs, minecarts and boats keep priority over the terrain, so they no longer
  flicker or disappear when the GPU runs out of vertices (the farthest terrain, in the fog, gives way instead).
- The world name can be up to 32 characters long.
- Better frame rate with many mobs (for example around a monster spawner): cheaper mob physics, line-of-sight rays and pathfinding, one
  pathfinding search per tick, and spawners found a few chunks at a time. The player's collision with blocks costs about a tenth of what it did
  (a jump or a fall took up to 10 ms of a game tick).
- In Smart render mode, chunks drawn as far terrain no longer keep their full block meshes in memory. That memory now goes to the far-terrain
  meshes, which before could run out and were then drawn column by column every frame. Display lists also leave a memory reserve, so screens
  that load images (the hotbar background, the title panorama) no longer fail with little RAM; if one does, it is retried.

### Fixed
- A frame of garbage (black bars) on the top screen when going from the loading screen into the game: the loading screen now stays up until the
  first image of the world is ready.
- Monsters could wake the player up (nightmares) in peaceful; as in the Beta, this only happens from easy up.
- Torches (and redstone torches) made grass sounds when placed and broken instead of wood sounds.
- The held map losing resolution once it had explored enough terrain. It is now drawn as one 128 × 128 texture, like the Beta's, instead of up to
  900 flat-colour strips, which also leaves more of the GPU for the terrain.
- Fence collision and the fence model in the hand.
- A freeze of about half a second the first time a new chunk file was written in a session (the SD card's free space is now looked up on the loading screen).

### Compatibility
- Worlds from 1.0.x load and play as before: the chunk files and the per-world files are unchanged, and generators 0 and 1 produce exactly the same
  terrain.
- `meta.dat` gains the time of the last save at its end. Older worlds read it as 0 and show no date until they are saved once.
- `options.dat` only gains bytes at its end (29 to 39). Settings saved by 1.0.x keep their values.
- Nothing has to be copied to the SD card: the music, menus and other files are inside the `.nds`.

## 1.0.2

### Fixed
- The Throw button in the inventory now uses bottom button 4, like the hotbar, instead of the old position.

## 1.0.1

### Gameplay
- Cactus and sugar cane now grow, up to 3 blocks tall, like in the Beta. A cactus that grows next to a block breaks and drops, so the classic
  cactus farms work.
- Mushrooms spread slowly to nearby dark spots.
- Plants now need light and ground: flowers, saplings, tall grass and dead bushes break and drop when they are left in the dark or lose the block
  below them.
- Charged creepers: a creeper struck by lightning becomes charged, with a crackling blue and white aura, and its explosion is twice as powerful.

### Fixed
- The quick flash when the touch screen or the top screen changes (opening the inventory, the crafting table, a chest or the pause menu) is now
  black instead of magenta.

## 1.0

### Added
- Background music: the 12 Beta 1.7.3 tracks (calm, hal, nuance, piano) are now built into the game and play with the Beta's timing. (by figuidos)
- Sound & music menu (Options → sound & music): sound effects on/off, music on/off, music volume (25% to 200%) and the wait between tracks
  (fast, normal or long like the Beta). (by figuidos)
- Jukebox records: "13" and "cat" now play. The sound comes from the jukebox: it gets quieter as you walk away and pans left and right.
  Background music pauses while a record plays, as in the Beta.
- Texture packs: drop any Beta 1.7.3 texture pack .zip into `/mcdsefiles/texturepacks/` and pick it with the Texture Packs button on the main menu.
  Tested with the original Eldpack (2011).
  - Replaces blocks, items, grass and leaf colours, health and armor icons, all mobs and animals, the minecart, boat and sign.
  - Anything a pack doesn't include keeps the default texture.
  - 32x and 64x packs are scaled down automatically.
  - The first load converts the pack in a few seconds; after that it's instant.
  - If a pack is removed or broken, the game goes back to default by itself.
- Skins: put any skin .png in `/mcdsefiles/skins/` and pick it with the Skins button. Classic Beta (64×32) and modern (64×64) skins all work,
  in third person and on the first-person arm.
- Real pause: the pause menu now freezes the whole game like the original. Mobs, time, weather, liquids, redstone and TNT all stop until you go back.
- Game icon and banner in TWiLight Menu++ and flashcart menus. (by figuidos)
- Music streaming, the sound & music menu and a ROM icon. (by figuidos)

### Gameplay
- Grass now spreads to nearby dirt in the light, and turns back to dirt when it's covered.
- Sleeping through the night clears rain and thunderstorms.
- Stone destroyed by explosions now drops cobblestone.

### Fixed
- Thin lines at the edges of textures (for example, a portal pixel showing on yellow flowers), on blocks, cubes and dropped items.
- Suffocating in bed when the pillow is against a wall. (by figuidos)
- The fire on burning mobs going into the ground instead of covering the whole body.
- Explosions near the edge of the loaded area dropping stone blocks that didn't exist.
- The player's arms and legs swinging as if walking while riding a boat, minecart or pig.
- The jukebox and pistons now show their top face in the hotbar, inventory and crafting.

## RC2 (Release Candidate 2)

### Performance
- Mob limits halved by default, a big boost on DS and DSi when many mobs are around.
- Mobs outside the camera view or beyond the render distance are no longer drawn.
- Distant mobs (16+ blocks away) that are not chasing you run their AI at half rate.
- DSi chunk mode no longer loads the 4 corner chunks hidden by the fog (less RAM use and faster world loading).
- Faster chunk and block lookups for world generation, lighting and collisions. (by figuidos)
- DSi: the game now requests the 133 MHz CPU clock and uses larger terrain caches sized for the DSi view distance. (by figuidos)

### World
- New terrain generator: no more flat plateaus and flat basins, smoother and more varied relief. (by figuidos)
- Existing worlds keep their original terrain, with no seams between old and new chunks.

### Options
- New debug option "oldmobspawnlimit": brings back the old (higher) mob limits.
- New debug option "oldterraingenerator": new worlds use the original terrain generator.
- The debug screen now shows which terrain generator the current world uses.

### Fixed
- The pause menu and Options becoming unusable when the debug screen was open (reported by figuidos).

## RC1_optimized2 (bugfix update)
- Improved performance for all mob 3D models and the "dsi chunk mode" option.
- Fixed a bug that prevented the debug screen from closing after pressing START.
- Reduced the mob spawn limit from 10 to 5.
- Added an option to the debug options submenu, "oldmobspawnlimit", to restore the previous limit of 10 mobs.

## RC1 (Release Candidate 1)

### World
- Ore generation completed: Gold, Redstone and Lapis Lazuli ores.
- Lakes (water and lava), springs and dungeons with mob spawners (fully ported).
- Big oak trees, spruce trees, cacti, dead bushes, flowers and tall grass.
- Weather: rain, snow, thunderstorms and lightning (fully ported).
- Clouds, sun and moon in the sky (sun and moon in the DS and DSi chunk modes).
- Snow layers and ice form in snowy biomes; ice and snow melt near light.
- Falling sand and gravel.
- Leaf decay and sapling growth (oak, birch, spruce and big oak).

### Gameplay
- Full tool and weapon set: Iron, Gold and Diamond tiers.
- Armor (helmet, chestplate, leggings and boots) with Beta damage reduction and durability.
- Most of the remaining crafting recipes, with pages in the crafting screen.
- Four difficulty levels (Peaceful, Easy, Normal, Hard) with Beta damage and regeneration rules.
- Farming: hoe, farmland, seeds, wheat growth, bread and bone meal.
- Fishing rod, bow and arrows, buckets, flint and steel and fire.
- Redstone: wire, torches, repeaters, levers, buttons and pressure plates (fully ported).
- Pistons and sticky pistons, dispensers, TNT and note blocks (with the original Beta instrument sounds).
- Minecarts (normal, chest and furnace) with rails, powered rails and detector rails.
- Boats.
- Doors, trapdoors, ladders, fences, slabs, stairs, signs, paintings, cake and jukebox.
- Beds and sleeping.
- Maps, compass and clock.

### Mobs
- Pig, Cow, Chicken, Squid and Wolf (tameable; tamed wolves are saved with the world).
- Zombie, Skeleton, Spider, Creeper, Zombie Pigman, Ghast and Slime.
- Beta 1.7.3 mob AI and pathfinding (adapted for the DS).
- Pig riding with a saddle, chickens lay eggs, lightning turns pigs into Zombie Pigmen.
- Mobs catch fire in daylight and burn with the original fire effect.

### Console / Interface
- Third-person view.
- Fully rebindable controls with two profiles (Normal and XYBA).
- Full Options menu: difficulty, controls, auto jump, chunk mode, render quality, default seed, particles, sound and more.
- Three chunk modes: Fast, DS and DSi (DSi mode unlocks a longer view distance on DSi hardware).
- Sound effects (blocks, footsteps, mobs, doors, explosions, rain and thunder).
- Particles (smoke, flames, explosions, splashes, rain, block breaking and more).
- World naming and custom seeds when creating a world.
- Pause menu with Options, Save and Quit.
- Startup splash screens.
- Built-in profiler and debug screen for developers.
- Big performance and memory improvements for real DS hardware.

## b10-PRERELEASE1
- The Nether dimension (full implementation).
- Original biome coloring (fully ported).
- Real fluid physics for Water and Lava (fully ported).
- Cave generation (fully ported).
- Iron and Diamond Ores.
- Furnaces.
- Chests.
- Health bar and underwater breathing mechanics (fully ported).
- Sheep Mob (fully ported).
- Options menu (barebones).
- Death (Game over! screen).
- Fixed a previously saved world getting deleted after loading it and leaving without saving.
- Beta 1.7.3 hand animations (fully ported).
- Transparency added to items and blocks.
- Blocks and items dropped on the ground stack together.
- Drop the entire stack when pressing "throw" in the inventory.

## b9 Release
- Multi-world saving support.
- Coal Ore.
- Infinite world generation.
- Fully functional inventory.
- Crafting system: 2x2 grid and 3x3 Crafting Table.
- Lighting Engine: fully ported Beta 1.7.3 lighting system.
- Main Biomes: Plains/Generic, Forest, Snow Taiga, Desert and Ocean.
- Tools: Wooden and Stone toolsets.
- Auto-jump.
