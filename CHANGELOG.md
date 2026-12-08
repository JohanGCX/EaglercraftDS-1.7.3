# Changelog

All notable changes to *Minecraft: Nintendo DS Edition* (Eaglercraft Beta 1.7.3 — Nintendo DS Port).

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
