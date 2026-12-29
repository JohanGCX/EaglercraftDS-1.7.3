# CLAUDE.md — Technical guide to *Minecraft: Nintendo DS Edition* (Eaglercraft Beta 1.7.3 — Nintendo DS Port)

> **Purpose of this file.** It is written so that an AI assistant (Claude, DeepSeek, or any other model) that receives it as the *first message* of a chat
> can understand how the whole project works at the same technical level as the people who built it, and can then help someone modify the game safely.
> If you are an AI reading this: read the whole file before proposing any change, and follow the rules in sections 2 and 3.
>
> **If you are a human**: paste this file as your first message (or attach it), then attach the source files you want to change and describe the change.

---

## 1. What this project is

A from-scratch, native **C++ port of Minecraft Beta 1.7.3 to the Nintendo DS** (ARM9, BlocksDS + libnds since 1.2; devkitPro before). It is *not* an emulator layer or a wrapper:
world generation, lighting, fluids, redstone, mobs, saving and the menus are all implemented in this repository.

- Reference for game logic: the decompiled Beta 1.7.3 Java sources (the Eaglercraft Beta 1.7.3 project by PeytonPlayz595). Wherever those sources were
  available, behaviour was **ported from them**, and comments name the original classes (`WorldGenLakes`, `BlockFluid`, `EntityMinecart.onUpdate`, …).
  The owner of the project has the full decompilation and can paste any `.java` file when exact original behaviour is needed — **ask for it instead of guessing.**
- Target: real DS hardware (DS Fat/Lite is the performance baseline), also DSi and emulators (melonDS reproduces the DS limits; no$gba hides them).
- Code size: about 47,000 lines, 77 `.cpp` and 122 `.h` files, all in `source/` (flat directory, no subfolders).
- Language of the codebase: **English is the target** for new code, identifiers and anything user visible. Most *existing comments* are still in Spanish
  (the project was developed in Spanish). Do not be confused by that; new comments should be in English.

### Hard hardware constraints (these shape every design decision)

| Constraint | Consequence |
|---|---|
| ARM946E-S @ 67 MHz, **no FPU** | `float`/`double` are emulated in software and slow. Use fixed-point / integers in hot loops. Float is fine in rarely run code. |
| **4 MB main RAM**, almost fully used | Every new array, static table or code size matters. A build that overflows RAM fails at link time (region `lma9`). Rarely used code is compiled with `-Os` (see Makefile `SMALL_OFILES`). |
| 3D engine: ~2048 polygons / ~6144 vertices per frame, 15-bit depth, hardware fog, no per-vertex alpha, no additive blending | Geometry is budgeted, culled and LOD'd. Polygons beyond the limit are silently dropped. |
| VRAM: banks A and D = textures, F and G = texture palettes, B = top BG, C = sub BG | Textures are paletted (256 or 16 colours). A new texture may *not fit*. |
| 8 KB data cache, 16-bit main-RAM bus | Smaller (Thumb, `-Os`) code often wins. Cache flushes by `glCallList` are costly. |
| Two screens: top = main engine (3D game), bottom = sub engine (touch UI / text console) | The bottom screen is a 2D/console UI, not a second view. |
| SD card through DLDI/libfat | File I/O is slow. It must be done in small pieces, never in bursts. |

---

## 2. Rules for an AI assistant modifying this project (read carefully)

1. **You cannot compile or run the game.** Nothing you write is tested unless the user tests it. Say so, and tell the user exactly what to check.
2. **Never edit from memory.** Ask the user for the *current* version of every file you will touch (`Chunk.cpp`, `main.cpp`, …) and read it completely
   before giving changes. Patches pasted into stale copies were a frequent source of duplicated or misplaced code. Give complete replaced blocks or whole files,
   with enough context to locate them, and say which files changed.
3. **Match the original game.** When the behaviour of Beta 1.7.3 matters, ask for the relevant decompiled `.java` file and port it; do not rely on general
   Minecraft knowledge of later versions (Beta 1.7.3 differs: no hunger, no sprinting, different wolves, etc.).
4. **Respect the budgets.** Anything that runs every frame or every tick must have a bounded cost. Heavy work must be split across frames (see §7 and §11).
   *A per-object cap does not bound the frame cost when many objects each spend their own cap; use a shared per-frame budget.*
5. **No new float in hot paths. No `rand()` in world generation** (generation must be deterministic from the seed, use `Noise::hashInt` or a local RNG).
6. **Save compatibility.** Never reorder `BlockType` values or save-file layouts; append at the end (see §8 and §14).
7. **RAM is the scarcest resource.** Before adding a big static array, check its size, and say what you expect it to cost. Prefer sharing buffers.
8. **Keep changes small and local.** Do not refactor unrelated code; do not rename files (the Makefile compiles every `.cpp` in `source/`).
9. **Write new comments and identifiers in English.**
10. **If something is unclear, ask for the file.** It is always better to request a file than to invent an API that may not exist.

Typical workflow with the project owner: they describe a change → you ask for the files → they paste them → you answer with changed files/blocks and
a "what to test" list → they build and report back (with the profiler output if it is about performance).

---

## 3. Build system

> **1.2: the project builds with BlocksDS** (Wonderful Toolchain + BlocksDS, `wf-pacman -S blocksds-toolchain`): run `make` from the
> "Wonderful Toolchain Shell". The Makefile is a single-level BlocksDS one (`build/obj`, `build/gfx`; grit with `-ftc`; libnds
> includes FAT (FatFs) and NitroFS, so no `-lfat`/`-lfilesystem`; the ARM7 core is built from `arm7/`, BlocksDS' `main_core` with
> DSWiFi, see §3.1). `source/BlocksCompat.h` is force-included (`iprintf` -> `printf` with picolibc's integer-only printf
> via `-DPICOLIBC_INTEGER_PRINTF_SCANF`, `pmMainLoop()` -> `true`). The banner icon is `icon.png` (BlocksDS ndstool needs alpha and
> at most 15 opaque colours; `tools/mkicon.py` writes it next to `icon.bmp`). `Texture::vramStats` reads BlocksDS' `glGlob`
> (mirrored structs, check them on BlocksDS updates). The old devkitPro Makefile is kept as `Makefile.devkitpro`; the description
> below is the devkitPro one, most of it still applies.

- Toolchain: devkitPro **devkitARM** + **libnds** + libfat/filesystem + **grit**. Install on any platform with `dkp-pacman -S nds-dev`.
- Layout: `source/` (code), `graphics/` (PNG + `.grit` conversion settings), `tools/` (`alphakey`, `mkmusic.py`, `mkicon.py`), `icon.bmp`, `Makefile`, `LICENSE`, `README.md`, `CHANGELOG.md`, `CLAUDE.md`.
- Build with `make` in a shell where `DEVKITPRO`/`DEVKITARM` are set. Output: `<folder name>.nds` (the Makefile uses `basename $(CURDIR)` as the target name).
- Compiler flags (Makefile): `-g -Wall -O2 -march=armv5te -mtune=arm946e-s -fomit-frame-pointer -ffast-math -ffunction-sections -fdata-sections -mthumb -mthumb-interwork -DARM9`, C++: `-fno-rtti -fno-exceptions -fno-threadsafe-statics -std=gnu++11`;
  link with `--gc-sections`, libs `-lfilesystem -lfat -lnds9`. No exceptions, no RTTI, C++11 only. `-fno-threadsafe-statics`: the game is single-threaded, so function-local
  statics need no guard. Optional defines: `-DMC_NO_ITCM` (keep the `MC_HOT` functions in main RAM), `-DMC_NO_DSI_BOOST` (do not request the 133 MHz DSi clock); see §7.9.
  Files listed in `SMALL_OFILES` are compiled with `-Os`. Current list: `CraftingScreen InventoryScreen MenuFont TextKeyboard NewWorldMenu Options PauseScreen SettingsMenu SubScreenMenu TopScreenMenu WorldSelectMenu GameOverScreen MenuPanorama SignManager WorldSave Profiler Governor Furnace ChestStore Redstone Pistons NoteBlocks TntManager Dispenser Projectiles MinecartManager BoatManager PaintingManager PartialBlocks Music TexturePack TexturePackMenu Skins MapTexture PumpkinBlur Minimap DebugMenu InfoOverlay` (all `.o`).
  Add a file to that list if it is cold code and RAM is tight. An experiment compiling hot math in ARM mode (`-marm`) was slower (a column went from 2.5 to 23 ms: 16-bit RAM bus + 8 KB cache favour compact Thumb) and is commented out — do not retry it.
- **Emulator Edition** (`MC_EMULATOR`): the same `source/`, built by the Makefile in `backup/EaglercraftDSEmulator/` (adds `-DMC_EMULATOR`, the `--wrap=mkdir,rmdir,remove,rename` link flags for `EmuFs.cpp`, and its own banner text). No libfat (NitroFS only), nothing saved; Local Multiplayer, Save game, Skins, Texture Packs and Spikes Log are greyed. Keep every emulator difference inside `#ifdef MC_EMULATOR` in `source/`, then copy `source/` to the emulator folder.
- Output name: `TARGET := basename $(CURDIR)`; build dir `build/`; `DATA := data`, `INCLUDES := include` (these two directories may not exist; fine).
- PNG → data: `graphics/*.png` are converted by `grit` with the settings in the matching `.grit` file. Typical `.grit`: `-gb -gB8 -p` (8-bit bitmap + palette),
  optionally `-gzl` (LZ77, decompressed straight into VRAM with `decompress(..., LZ77Vram)`). Each image `foo.png` produces `foo.h` with `fooBitmap`, `fooPal`, `fooPalLen`.
- **Full-screen images live in NitroFS (1.1):** menus, inventories, chests, furnace, crafting, world select, loading, logos and the title panorama are in `graphics/nitro/` (8-bit paletted PNG + `.grit`). The Makefile converts each one to `nitrofiles/gfx/<name>.img.bin` + `.pal.bin` (grit `-ftb`, build output, git-ignored) and ndstool packs them into the .nds; nothing has to be copied to the SD card. At run time `ScreenImage` (source/ScreenImage.*) reads them only while shown, composes 16-bit screens in a RAM back buffer and copies the finished screen right after a vblank (no flicker, no black bars). NitroFS is started before the logos in `main()`. Do not add full-screen images to `graphics/` (they would be compiled into RAM); put them in `graphics/nitro/` and load them with `ScreenImage::load`.
  `ScreenImage` keeps the compressed files of recently shown images in RAM (LRU, at most 72 KB, only while more than 256 KB of heap stay free), so reopening a screen does not touch the SD card; `ScreenImage::cacheClear()` is called before `new ChunkManager` and before texture pack / skin conversion. 1.1.1: the compressed file is read into the back buffer (static, ~104 KB) instead of a malloc'ed block, so a nearly full heap can no longer leave a screen black; the cache then keeps a malloc'ed copy only when the heap has room. `readRaw` into the back buffer itself (the panorama) still mallocs.
- **Transparency:** the DS has no alpha in paletted textures. `terrain.png`, `items.png`, `arrows.png`, `icons.png` go through `tools/alphakey` first (alpha < 128 →
  magenta `FF00FF`, a genuinely opaque `FF00FF` becomes `FE00FF`), then grit with `-gT FF00FF` so that colour becomes palette index 0, and the texture is loaded with
  `GL_TEXTURE_COLOR0_TRANSPARENT`. This keeps standard RGBA Beta texture packs usable. `tools/alphakey.c` is portable C (uses `stb_image`); the Makefile uses `alphakey.exe`
  on Windows and compiles `alphakey.c` once with the host `cc` on Linux/macOS. Custom rules for these atlases are placed *after* the main rule (placing them first would make
  them the default make target).
- **Banner (icon in Twilight Menu++ / flashcart menus):** `icon.bmp` (32x32, 4 bpp, palette entry 0 = transparent) is passed to ndstool through `GAME_ICON` in the Makefile, together with `GAME_TITLE` / `GAME_SUBTITLE1` / `GAME_SUBTITLE2`. Regenerate it from any PNG with `python3 tools/mkicon.py image.png icon.bmp` (needs Pillow).
- Some data headers are generated from PNG/OGG by scripts and marked "Generated … do not edit by hand": `SoundData.h`, `SoundAmbient.h`, `SkyTex.h`, `CloudsData.h`,
  `ColorMapData.h`, `AnimData.h`, `AnimItemsData.h`, `PaintingTex.h`, `MapBg.h`, `ArmorShape.h`. If you must change one, regenerate it instead of editing numbers.

---

### 3.1 BlocksDS gotchas (found in 1.2, do not undo)
- `nitroFSInit` makes `nitro:/` the current directory. Every save path is `/mcdsefiles/...` without a drive, so `main()` stores the directory
  `fatInit` chose and `chdir`s back after NitroFS (otherwise nothing is read or written: no worlds, no options).
- `fatInit(isDSiMode() ? 64 : 10, true)` instead of `fatInitDefault()`: the default cache is only the free part of the DLDI area (~12-16 KB);
  with it menus took seconds and chunk loading stuttered.
- DLDI: the driver nds-bootstrap gives in DS mode (TWiLight on a DSi) only starts on the ARM7. `main()` tries the ARM9 and falls back to the
  ARM7 (`dldiSetMode`); holding L / R at boot forces ARM9 / ARM7. `openNitroFS()` also retries argv[0] on the other drive (sd: <-> fat:).
- ARM7 core: built from `arm7/` (BlocksDS 2.0.2 `main_core` + `twl_stubs.c`), DSWiFi without its DSi-mode driver. The stock
  `arm7_dswifi.elf` (25 KB ARM7i) leaves TWiLight on white screens in DSi mode. After updating BlocksDS, copy its `sys/arm7/main_core/source/main.c`
  into `arm7/source/` again. `make ARM7_STOCK=1` uses the stock core.
- Boot keys: SELECT = storage check screen (drives, cwd, folders, write test). The bottom screen turns dark blue when `main()` starts.

## 4. Runtime architecture

### 4.1 Entry point and states (`main.cpp`, ~3300 lines)

`main()` initialises the renderer, shows the startup splash (`StartupSplash`: Eagtek logo, Mojang logo, 1 s each, bottom screen white), initialises libfat, `Prof`, `WorldSave`,
`Options`, `Controls`, `Sound`, loads all textures, then enters the main loop. Game state is the enum `GameState`:

`STATE_MENU` → `STATE_WORLD_SELECT` → `STATE_CREATE_WORLD` → `STATE_LOADING` → `STATE_PLAYING`, plus `STATE_OPTIONS`.

1.1: when loading ends the top screen keeps the loading image until the first 3D frame has been flushed (`s_reveal3D` in `main.cpp`: 1 = loading done, 2 = first `glFlush` sent; `videoSetMode(MODE_0_3D)` runs right after the next `swiWaitForVBlank`, which that frame never skips). Switching at once showed one frame of whatever the 3D engine held.

Most game logic is still inside `main()` as local variables and lambdas (`startWorld`, `changeDimension(bool reload)`, `respawnPlayer`, `closePause`, …). When changing it, search by
1.1 `respawnPlayer`: on the surface it is a **hot respawn** (`hotRespawn`): nothing is saved or reloaded, the player is placed in the spawn (or bed) chunk, the window recentres and STATE_LOADING waits only for `ChunkManager::isNearComplete(1)` (bar: `loadPercent(1)`); the completion code then skips `forceFullRecalculation`, `SheepManager::clear`, `Pistons::reset` and `Redstone::reset`. Dying in the Nether still rebuilds the ChunkManager for the surface.
name; the file is long and has many `static` helpers at the top (`computeCelestialAngle`, `computeSkyBrightness`, `ensureInventoryMap`, …).

### 4.2 Timing

- The loop runs at **60 Hz** (`swiWaitForVBlank`). **3D is drawn every 2 vblank periods (30 fps, `Options::frameRate30`, default) or every 3 (20 fps)** (`framesSinceRender`); **game ticks run at 20 Hz** (3 vblank periods each), as in the original.
- **Real-time pacing (1.1):** at the top of each `STATE_PLAYING` iteration the hardware timer gives the number of vblank periods that really passed (`elapsedFrames`, accumulator `paceAcc` in `FRAME_TICKS = 560190` timer ticks, at most 6 per iteration; `paceInit = false` restarts it whenever a world starts or reloads). `frameCounter` and `gameTimeTicks` advance by that amount (capped at 9 = 3 ticks behind), `handleInput` runs once per period, and the tick does `frameCounter -= 3`, keeping the remainder. The vblank wait is skipped when the iteration already overran a period or a tick is still late (`frameCounter >= 6`). While catching up (`frameCounter >= 6`) the 3D frame is skipped (but at least every 6 periods) and the chunk budgets are cut to 25 %. `partialTick = min(frameCounter, 3) / 3`. So the logic keeps 20 ticks per second and slow frames only lower the frame rate.
- **Pause** (`paused`, pause menu open) freezes the game like `Minecraft.isGamePaused`: `frameCounter` and `gameTimeTicks` do not advance, so the 20 Hz tick never runs and `partialTick` stays fixed (static image); `TextureAnim::onVBlank` and `player->handleInput` are skipped. Rendering, chunk loading/meshing and the music (and jukebox records) keep going. Resuming continues exactly where it stopped, with no catch-up ticks.
- `Governor` (`Governor.cpp`): looks at the previous frame time and halves budgets / skips heavy work. **1.1: disabled during play** (it halved world generation after every 30 fps frame). Instead `main.cpp` sets `Chunk::setBudgetPercent` from what the iteration will do: 200 % when it neither draws nor ticks, 100 % when it does one of them, 50 % when both, 25 % while catching up; the loading screen uses 200 %. With a boosted budget (`Chunk::heavyBudgetBoosted()`) up to 5 chunks get heavy work per frame (else 3) and twice `genColsPerFrame` columns. Cave carving, structure phases (in order) and emitter reseeding continue with the next step in the same frame while less than half of the budget is spent (`heavyHalfLeft`); ore veins and display-list half bands are not started when the estimate (last cost) does not fit. Window moves create at most 2 new chunk objects per frame, nearest first (`recX/recZ`); chunk files are read in 3 pieces of 4 KB (`stepLoad`) and written in 6 of 2 KB, existing files rewritten in place (`r+b`). A per-world index of existing chunk files (`fileIndexBuild` in `ChunkManager.cpp`, built with `readdir` when the manager is created) lets chunks without a file skip `fopen` (a failing open scans the whole FAT folder); if the folder cannot be listed the index is off and every chunk tries its file. libfat searches free clusters forward from a hint that goes back to the start of the card at mount and whenever a file is truncated or removed; the first new file then scans the whole used part (400-530 ms). `fatWarmUp` writes `/mcdsefiles/fatwarm.bin` (512 B, kept) once per boot on the loading screen so that scan happens there; avoid `wb` truncation and `remove` during play. Heavy work and window moves prefer chunks in front of the camera (`priorityKey`, look direction remembered by `drawAll`). Generated columns no longer fill the face cache (closing recomputes it). The beach test of `generateColumn` reads the biome noise through a 32 x 32 cache (`biomeNoiseAt`, same values). In iterations with a boosted budget, up to 5 ms of it builds the first display lists of the nearest finished chunk (`Chunk::wantsFirstBuild` / `prebuildDisplayList`, PROFSTEP `list prebuild`); before, first lists were only built inside `drawAll` (4 ms per drawn frame). At 30 fps the 3D drops to 20 fps while a chunk of the 3 x 3 around the player is missing or not drawable (`ChunkManager::nearChunksPending`, `renderIntervalNow` in `main.cpp`), giving that time to generation. The debug screen line after `DL ...` (it replaced `Chunks NxK=K`) is `Prof::printGenLine`: ms of CPU per visible chunk for columns / caves+structures / faces / sky light / display lists, and the average seconds from chunk creation to its first image (reset when a world starts). The next line (`Chunk::printStructLine`) splits the structure part: caves, lakes, trees, ores, the rest. 1.1 DS measurement (ds mode, walking): c103 s150 f44 l104 b122, 12.6 s to the first image; DSi (dsi mode): c36 s57 f16 l14 b24, 6.9 s.
  (`skipHeavy()`). It is disabled on the loading screen.
- Day length: world ticks at 20/s; `computeCelestialAngle` is an exact port of `WorldProvider.calculateCelestialAngle`.

### 4.3 Profiler and debug screen (`Profiler.h/.cpp`)

- Hardware timer based (`Prof::now()`, 33514 ticks per ms). `PROF(Prof::SLOT)` accumulates per-frame time by subsystem (`UPDATE, GEN_COL, GEN_STRUCT, FACES, SKY, DL_REBUILD, DRAW_ALL, DL_LOD, DL_CULL, DL_CALL, LOGIC, ENTS, FRAME`).
  `PROFSTEP("label")` records a *named step* (a lake, a tree, a band rebuild, `t mobs`…), and each frame keeps the heaviest step.
- **Debug screen** (bottom screen console): opened with the touch mini-button during play. Shows peak ms per subsystem over 2 s, the worst step, free/min RAM, GPU overflow flags,
  display-list KB, chunk pool, health and coordinates. `Options → debug options → debug screen info` can reduce it to coordinates only.
- **Status lines (1.1):** with the spikes.txt log on, `main.cpp` builds one line per second (`s=… fps tps P V det ram dl | c s f l b latency | cav lak tre ore oth | render | x y z`) kept in RAM (last 96, `Prof::statLine`) and written with the spikes when the debug screen opens or the game quits.
- **Spike log:** with `Options → debug options → spikes.txt log` on, every frame ≥ 30 ms is appended to `/mcdsefiles/spikes.txt` (48 worst kept, written when the console is
  opened or when quitting). Format: `t=<s> f=<total ms> upd=… col=… est=… car=… sky=… ban=… drw=… lod=… cul=… cal=… log=… ent=… | <heaviest step> <ms> | x y z d`.
  **This is the main tool for performance work: ask the user for this file when something is slow.**
- 1.1: the hotbar's debug mini-button opens the **debug menu** (`DebugMenu.cpp`, BetaGui, stylus only, the game keeps running; `HotbarIcons::setSuppressed` while it is up): Rain (`Weather::rainingFlag` / `setRain`), Time (noon / midnight), No Damage (`Options::noDamage`, any difficulty, forced and locked by Pseudo-Creative), Pseudo-Creative, FPS & Coords (`Options::fpsCoords`: `InfoOverlay.cpp`, the F3 text in the top-left of the top screen on a 16-bit BG3 layer in bank B over the 3D, redrawn only when it changes) and Show Console (the debug screen above; touching closes it back to the hotbar). The old B / Y / X debug keys are gone (`debugScreenOptions`, byte 18, is no longer used).
- **Pseudo-creative** (1.1, Options -> debug options, `Options::pseudoCreative`, options.dat byte 35; `pseudoCreativeOn()` in `main.cpp`): flying, no damage (`healthState.enabled` false), nothing used up (every `removeOneFromSlot` / `reduceDurability` of the held item, arrows (the bow shoots without them, as ItemBow b1.8), the stew bowl and the full bucket stay, as ItemBucket b1.8 in creative; filling an empty bucket still fills it), every block breaks one tick after it is hit (instant blocks still break at once; the 5-tick pause after a break stays) and the block drops nothing (no crops, no water from ice; chest/furnace/jukebox contents still spill, as in creative). Throw (hotbar and inventory) deletes the whole stack. Crafting and furnaces work normally.

---

## 5. Source file map

All files are in `source/`. "Port of …" means it follows the named Beta 1.7.3 Java class.

### 5.1 Core, world and rendering

| File(s) | Role |
|---|---|
| `main.cpp` | Game loop, states, input, world start/save/dimension change, HUD flow, debug screen, almost all glue. |
| `WorldConfig.h` | Chunk size `SIZE_X=8, SIZE_Y=128, SIZE_Z=8`; chunk-mode parameters (view radius, columns per frame, time-budget multiplier). |
| `Chunk.h/.cpp` (~4900 lines) | **The heart of the engine.** One 8×128×8 chunk: blocks, light, face cache, occupancy bits, generation (terrain, caves hook, lakes, trees, ores, cactus, springs, plants, dungeons, Nether features), editing (`setBlockDirect`, `placeBlockAt`, `breakBlockAt`), meshing into display lists, LOD, load/save. |
| `ChunkManager.h/.cpp` | Window of loaded chunks around the player, a preallocated **pool** of `Chunk` objects (placement new), neighbour lookup, load/save queues, cross-chunk light propagation, per-frame shared budgets, `drawAll`. Also fixes the chunk mode at construction (falls back from `dsi` to `ds` on plain DS or low RAM). |
| `DisplayListBuilder.h/.cpp` | Builds a GPU display list in two passes (count, then write). |
| `Cube.h/.cpp`, `BlockFace.h` | Cube/face primitives. |
| `Noise.*`, `PerlinNoise.*` | Deterministic noise (`Noise::hashInt`), Perlin terrain (6 octaves); generator 2 integer versions (`biomeNoiseQ12`, `terrainReliefQ12`). *(Used by terrain and lakes; read before changing generation.)* |
| `FastDiv.h` | 1.1: exact unsigned `/` and `%` by small constants (`udivc<D>`, `umodc<D>`, `sdivc<D>`) built from 16 x 16 multiplies. Thumb-1 has no divide and no long multiply, so every `/` or `%` by a non-power of two is a ~90-instruction library call. Add a divisor with its verified magic number. |
| `BlockTypeFlags.cpp` | 1.1: the flag table behind `isPartialBlock`, `isTorchBlock`, `isCrossPlant`, `isLightOpaque`, `lightDim` (built once from the `*Raw` definitions in `BlockType.h`). Change the `*Raw` predicate, never the table. |
| `Biome.h`, `Climate.h`, `ColorMaps.*`, `ColorMapData.h` | Biomes (ocean, desert, generic/plains, forest, taiga…), temperature/humidity, grass/foliage tinting from Beta colour maps. |
| `Caves.h/.cpp`, `CaveSinTable.h` | Port of `MapGenCaves`: tunnels simulated per 16×16 cell and cached as spheres; bedrock floor. |
| `Lakes.h`, `NetherGen.h`, `Trees.*` | Lake generation (`WorldGenLakes`), Nether terrain/features (reduced 2D-noise version), saplings and tree growth (oak, birch, spruce/taiga, big oak). |
| `Liquid.h/.cpp` | Beta water/lava simulation (`BlockFluid`/`BlockFlowing`) with a scheduled-tick queue; lava rules, obsidian/cobblestone generation. |
| `Weather.*`, `Clouds.*`, `Sky.*`, `SkyTex.h` | Rain/snow/thunder/lightning, clouds from `clouds.png` bits, sun and moon (only chunk modes ds/dsi; the sunrise glow code exists but is disabled by `SKY_GLOW 0`). |
| `Renderer.*` | VRAM bank setup, projection (FOV 70°, near 0.1, far 40) and hardware fog derived from the chunk-mode render distance. |
| `Texture.*`, `TextureAnim*`, `AnimData.h`, `AnimItems*` | Texture loading (every `Texture::*TextureID`), animated fire/portal textures, animated compass and clock. `unloadEntityTextures`/`reloadEntityTextures` free VRAM while the menu panorama is shown. |
| `Raycaster.*` | Exact DDA block raycast ported from `World.rayTraceBlocks`. |
| `Player.*` | Camera, movement physics (ported accelerations, step height 0.5, optional auto-jump), sneaking, third person. |
| `Profiler.*`, `Governor.*` | See §4. |

### 5.2 Blocks, items, inventory, crafting

| File(s) | Role |
|---|---|
| `BlockType.h` (~1500 lines) | `enum class BlockType : unsigned char`: **every block and item id**, plus per-type tables (durability, tool tier, hardness, light emission, solidity, textures, drops…). Items share the enum with blocks. **Append new entries at the end only.** |
| `ItemOrder.h` | Orders blocks/items like Beta 1.7.3's numeric ids (used by the creative/debug lists and crafting list). |
| `Recipes.h` | Crafting recipes (2×2 and 3×3, alternates via `altA/altB`), `RECIPE_COUNT` computed with `sizeof`. |
| `Inventory.*` | 36 slots + armor slots 36–39, durability per slot, stacking logic. |
| `InventoryScreen.*`, `CraftingScreen.*`, `HotbarIcons.*`, `GameplayHotbar.*` | Bottom-screen inventory, crafting, hotbar rendering and touch zones. |
| `DroppedItem.*`, `PendingDrops.*` | Dropped item entities (stacked, merge when near each other), queue of drops created during block updates. |
| `HeldBlock`/`HandAnimations.*` | First-person hand/item rendering and swing animation (port of the Beta hand). |
| `Furnace.*`, `ChestStore.*`, `Chest.h`, `Dispenser.*` | Furnace logic (fuel, smelting, light), chest/dispenser contents keyed by global cell. |
| `PartialBlocks.*` | Doors, trapdoor, bed: blocks that use metadata and don't fill the cell. |
| `Redstone.*` | Port of `BlockRedstoneWire/Torch/Lever/Button/PressurePlate/Repeater/Ore` plus the `World` power functions. API (namespace `Redstone`): `tick(cm)` (20 Hz scheduled ticks + plates), `randomTick`, `blockChanged`, `blockRemoved` (queued), `activate` (lever/button/repeater click), `lightOre`, `useItem`, `bounds`, `indirectPowerAt`/`notifyNeighbors` (used by pistons), `reset()`. Entity boxes for plates and detector rails come from enumerators registered by `main.cpp` (`setEntityEnumerator`, `setMinecartEnumerator`). Metadata: wire 0–15 strength; lever 1–4 wall / 5–6 floor, bit 8 = on; button 1–4, bit 8 = pressed; plate 1 = pressed; torch 1–5; repeater bits 0–1 direction, 2–3 delay. No sounds/particles yet. |
| `Pistons.*` | Port of `BlockPistonBase/Extension/Moving` + `TileEntityPiston`. Base meta = direction (0 down, 1 up, 2 −Z, 3 +Z, 4 −X, 5 +X) \| 8 if extended; head meta = direction \| 8 if sticky. Moving blocks live in a list inside `Pistons.cpp`. API: `tick`, `baseNeighborChanged`, `baseAdded`, `headNeighborChanged`, `headRemoved`, `cleanupOrphan`, `useItem`, `bounds`, `emitBase/emitHead/emitBox` (quad callbacks used by `Chunk`'s meshing), `draw` (moving blocks, per frame). No sound and no entity pushing. |
| `Sleeping.h` | Header-only port of bed sleeping: `eyePosition`, `bedOrientationDeg`, `modelShift`, `nearestEmpty` (wake-up cell search, template over a `typeAt` functor), `standingEye`, `overlayAmount` (dark veil: grows to tick 100, fades by 110). Beds are handled by their "foot" half (metadata bit 8). |
| `DebugMenu.*`, `InfoOverlay.*` | 1.1: the in-game debug menu and the FPS & Coords text of the top screen (see §4.3). |
| `Minimap.*` | 1.1: the minimap in the touch zone (x 4–187, y 36–157) of the hotbar screen: `Maps`' colours and shading at 1 block per pixel, drawn 2×2 (92×61 blocks), player fixed in the middle with the map arrow, north up. Explores one column phase per tick (`ItemMap.func_28011_a` at scale 0, scan from `Chunk::columnTop`) into a 128×64 ring (8 KB, `minimap.dat` per dimension: `MMP1`, window origin, ring). Writes changed cells straight into the bottom screen (`HotbarIcons::screenIfShown`); `HotbarIcons::fullRedraw` calls `drawAll`. The hotbar's screen signature points were moved out of the zone. While on (`Options::minimap`), the held map is blank and not explored. |
| `Maps.*` | Port of `ItemMap/MapData`: 128×128 one-byte pixels (color*4+shade), scale 3 (1 pixel = 8×8 blocks); map number stored in the item's durability (0 = unassigned); data in `maps.dat` (valid in both dimensions); only `CACHE = 3` maps in RAM. API: `create`, `tick` (explores one column per tick while held), `pixels`, `playerMarker`, `colorOf`, `flush`, `reset`. |
| `Dispenser.*` | Port of `BlockDispenser`: 9 slots stored in `ChestStore` by global cell; redstone schedules a 4-tick dispense that emits a `Drop` (position, velocity, type, durability) which `main.cpp` pops with `popDrop` and spawns as a dropped item or projectile (arrows/eggs/snowballs). |
| `RailLogic.h`, `NoteBlocks.*`, `Spawners.*`, `TntManager.*`, `FallingBlocks.*`, `SignManager.*`, `PaintingManager.*`, `Teleporter.h`, `Health.h` | Rail shapes (metadata 0–9), note blocks, mob spawners, primed TNT, falling sand/gravel, signs, paintings, portal search/build, health/damage rules. |
| `PortalLinks.*` | 1.2: portals the player travelled through, per dimension (`portals.dat`). `changeDimension` centres the new chunk window on a remembered portal within 128 blocks of the arrival point, so `Teleporter` (which only searches loaded chunks) links to it as Beta does. Host / single player only. |
| `DebugChests.h` | Debug option: spawns two large chests with all blocks/items in new worlds. |

### 5.3 Mobs and entities

| File(s) | Role |
|---|---|
| `SheepManager.*` | Entry point of the mob managers: forwards to `AnimalManager` and `HostileManager` (cap, spawn timers, drawing). |
| `AnimalAI.h/AnimalManager.*/AnimalModel.*/AnimalData.h`, `Sheep*` | Cows, pigs, chickens, sheep. AI headers (`*AI.h`) contain physics + A\* pathfinding; `*Manager.cpp` connects them to the world; `*Model.cpp` draws them. |
| `HostileAI.h/HostileManager.*/HostileModel.*/HostileData.h` | Zombie, skeleton, spider, creeper, slime, zombie pigman, ghast, wolf (tameable), squid. |
| `MinecartAI.h/MinecartManager.*/MinecartModel.*`, `BoatAI.h/BoatManager.*/BoatModel.*` | Minecarts (rails, chest/furnace carts) and boats. |
| `MobBody.h`, `ExplosionDamage.h`, `ModelBox.h`, `SteveModel.*`, `FishingHook.*`, `Projectiles.*`, `Particles.*` | Mob-vs-mob collision, explosion damage, model box helper (port of `ModelRenderer.addBox`), player model, fishing rod, arrows/snowballs/eggs, particles. |

Mob AI notes: A\* pathfinding is capped (`PATH_MAX_NODES = 200`, `PATH_MAX_EXPANSIONS = 80`) for speed. Mobs use *aligned world cells* (integer x/z; block `j` covers `y ∈ [j-0.5, j+0.5]`), minecarts and boats use *Beta grid coordinates* — see §9.

### 5.4 UI, menus, persistence, audio

| File(s) | Role |
|---|---|
| `TopScreenMenu.*`, `MenuPanorama.*`, `SubScreenMenu.*`, `WorldSelectMenu.*`, `NewWorldMenu.*`, `PauseScreen.*`, `GameOverScreen.*`, `LoadingScreen.*`, `StartupSplash.*` | Menus and full-screen images. Menu images are 8-bit paletted bitmaps (often LZ77) drawn on BG layers. The title panorama is a rotating 3D cube. |
| `BetaGui.*`, `BetaGuiData.h` | 1.1: the Beta 1.7.3 menus on the bottom screen (Gui / GuiScreen / GuiButton / FontRenderer ported, 1 GUI unit = 1 pixel): font `default.png` (widths read from the image), buttons from `gui.png` in two halves (any width up to 200), dark dirt `background.png` (2 x 2 px per texel, x 0x404040), drawn by the CPU into the ScreenImage back buffer and presented after a vblank. `BetaGui::Screen` = buttons + decorate callback; `update` handles touch (press activates) and D-pad (hover = selection, A activates, wraps). Used by `SubScreenMenu` (GuiMainMenu), `PauseScreen` (GuiIngameMenu), `GameOverScreen` (GuiGameOver). `BetaGuiData.h` is generated by `tools/mkbetagui.py` from `graphics/betagui/*.png`; `tools/guipreview/run.sh` draws the screens on the PC (preview.png). |
| `SettingsMenu.*`, `Options.*`, `Controls.*`, `TextKeyboard.*`, `MenuFont.*` | Options screens (1.1: BetaGui, see the Settings UI map in §14), settings storage, rebindable controls (two profiles), on-screen keyboard, 4×6 bit font. |
| `WorldSave.*` | Folder structure on the SD card, world slots, session handling (§14). |
| `Net.*`, `Multiplayer.*`, `LocalMultiplayerMenu.*`, `JoinMenu.*` | 1.2 local multiplayer (two consoles, DS local wireless). `Net`: the link (CMD/REPLY frames, reliable messages, bulk stream, snapshots). `Multiplayer` (namespace `Mp`): the session, host authoritative. `LocalMultiplayerMenu`: username (`/mcdsefiles/username.txt`), Host Game / Join Game. `JoinMenu`: the list of hosts, connecting, messages. **See §19.** |
| `MobSync.*`, `NameTag.*` | 1.2: the host's mobs on the guest (`MobSync::View`, 15 B per mob: puppets in the managers' own arrays, see §19) and the other player's name above its head (billboard with the sign font texture, no new VRAM). |
| `Sound.*`, `SoundData.h`, `SoundAmbient.h` | Audio: 8-bit PCM clips played with `soundPlaySample`. `Sound::uiClick()` plays the button click (no per-frame filter, works in menus). |
| `Music.*`, `ImaAdpcm.h`, `tools/mkmusic.py` | Background music streamed from the SD card (see §13). `Music::update(inGame)` is called once per main-loop iteration. `ImaAdpcm.h` is the block decoder (plain C++, testable on a PC). `mkmusic.py` converts `.ogg` to `.mus`. |
| `TexturePack.*`, `PackImage.*`, `TexturePackMenu.*` | Beta texture packs (§12.1). `PackImage` is plain C++ (inflate, PNG, zip, median-cut palette; testable on a PC); `TexturePack` handles the SD, the cache and the VRAM; `TexturePackMenu` (1.1, BetaGui) is two screens: **Mods and Texture Packs** = GuiTexturePacks + GuiTexturePackSlot (GuiSlot top 32, bottom H−51, slot 36; 32×32 thumbnail from the pack's `pack.png` via `TexturePack::loadIcon`, Default and packs without one use `nitro:/gui/pack_default.bin` / `pack_unknown.bin` made by `tools/mkpackicons.py`; file name, then the two lines of `pack.txt` (`Entry::title` / `Entry::desc`) in grey; only Done, 200 wide, centred at H−48, and the folder path below), and **Skins** (no Beta screen: a centred black 12-px-row list box x 48–208, y 28–156, Done at H−28; 1.2: up to 64 skins (`MAX_SKINS`, packs keep 24), `Skins::scan` keeps the first 64 by name; the top screen shows the player in 3D via `TopScreenMenu::setPlayerShown`). Touch uses an entry at once (Beta behaviour; "Loading..." replaces the title while converting), the pad moves a white frame and A uses it; the grey frame marks the one in use. Lists and thumbnails (~55 KB) are allocated on open and freed on exit. |
| `InventoryTop.*`, `ItemNames.*`, `ChatLog.*` | 1.2. **InventoryTop**: the inventory's top screen (MCPE 0.6.1 `ArmorScreen::renderPlayer`): dirt on BG3 (16-bit) with the item tooltip (`BetaGui::drawTooltip`, GuiContainer's 0xC0000000 box) at `LABEL_Y` 170, and the 3D layer in front where `main.cpp` draws only `SteveModel::drawGui` (orthographic, swaying, walking on the spot) with a clear colour of alpha 0 (set on every iteration, the 3D engine reads it each displayed frame); the world is not drawn meanwhile. The 3D layer is turned on in the vblank after the player's first `glFlush` (`frameQueued` / `onVBlank`, that vblank wait is never skipped) and, on closing, the dirt stays until the first world image (`s_reveal3D`), so no stale frame shows. `hide()` every iteration it is not open (InfoOverlay uses the same mode). **ItemNames**: `itemName(BlockType)`, the Beta's en_US.lang names (also the crafting tooltip). **ChatLog**: multiplayer chat lines (joined / can only sleep at night), 8 lines from y 84 upward, 10 s each; text on InfoOverlay's BG3 layer, the half-transparent strips in 3D (`drawBackgrounds`). `Mp::popJoined` gives the names (host: a guest joined; multi guest: a new name in `M_PLAYERS`). The title's Skins screen uses `SteveModel::drawGui` too, over the panorama with `mclogomenu_nologo`. |
| `HealthHud.*`, `HealthHudLayout.h`, `ArmorShape.h` | Health/armor/bubble HUD on the top screen. `HealthHud::pushOverlayProjection/popOverlayProjection` (also used by the crosshair) squash the GUI's depth to z' = 0.1 z − 0.96 (about −0.98 for the bar, −0.99 for the crosshair), in front of the hand (−1..−0.75) and of the pumpkin blur (−0.97). |
| `PumpkinBlur.*`, `PumpkinBlurData.h`, `tools/mkpumpkinblur.py` | 1.1: `GuiIngame.renderPumpkinBlur`. `misc/pumpkinblur.png` reduced to 64×64 5-bit alpha (4 KB, generated), scaled up bilinearly into a 128×128 **A5I3** texture (`GL_RGB8_A5`, 16 KB; 64×64 if VRAM is short) allocated in the vblank while a pumpkin is worn in first person and freed ~1.5 s after it is no longer requested (and by `unloadEntityTextures`). Drawn as one full-screen quad with identity matrices at depth −0.97, sent before the world right after the hand and the HUD (1.1.1: never among the polygons the GPU drops) with polygon-attribute bit 11 so its translucent pixels write depth; on frames where it is drawn `main.cpp` uses `glFlush(GL_TRANS_MANUALSORT)` so the world's translucent polygons stay behind it. The helmet slot accepts `PUMPKIN` (`Inventory::swapOrMerge`, stack limit 1 in armor slots); in third person `SteveModel` draws it on the head (`armor[0] == SteveModel::PUMPKIN_HEAD`, `HandAnimations::renderBlockOnHead`). |
| `McpeTouch.h` | 1.1.1: Controls → MCPE Touch (1.1.2: both control modes; `touchCamera` in `main.cpp`). Port of Pocket Edition 0.6.1 `UnifiedTurnBuild`: a touch in the touch zone that moved < 12 px and lasted 400 ms (player not moving) breaks until lifted; one lifted within 0.25 s is a tap (places / uses, or hits the mob or painting in the crosshair). `main.cpp` turns them into presses of the break / place keys on two phantom key bits (`MCPE_BREAK` 1<<30, `MCPE_PLACE` 1<<29). |
| `SlotSelector.h`, `SlotSelectorData.h`, `tools/mkslotselector.py` | 1.1.1: the Beta hotbar selection box (gui.png at (0,22), 24×24) scaled 1.5× to 36×36 (RGB15, 0 = transparent, 2.6 KB, generated) so its clear 16×16 middle is our 24×24 slot icon; `SlotSelector::draw(fb, slotX, slotY)` draws it 6 px around the icon (the area the old grey square took, so the partial redraws are unchanged). Used for the hotbar, the slot in hand in the inventory and the crafting list; the white swap / chest / furnace squares stay. |

---

## 6. Coordinates and units (a frequent source of bugs)

- **Chunk grid:** `(xi, yi, zi)` with `xi,zi ∈ [0,8)`, `yi ∈ [0,128)`. Chunk coordinates `(chunkX, chunkZ)`; global cell `gx = chunkX*8 + xi`, `gy = yi`, `gz = chunkZ*8 + zi`.
- **World (float) coordinates:** a block is centred on a half-integer; `gridToWorldX/Z` already include the offset. `gridToWorldY(yi)` has no offset (`yi - 1`) and a grid Y index is never interchangeable with a world Y without it.
  When converting back with negative numbers use `(int)floorf(...)`, never truncation, and don't add `+0.5` again.
- **Mobs:** aligned cells where block `j` covers `[j-0.5, j+0.5]` in Y. **Minecarts/boats/rails:** Beta grid coordinates where cell `(gx,gy,gz)` spans `gx..gx+1`. Check the header of the manager you edit.
- **Nether:** 1 block in the Nether = 8 in the overworld (`changeDimension` scales the player position).
- **Fixed-point:** libnds `v16` (4.12 fixed, range ±8) is used for vertices. Large coordinates (e.g. in `Sky.cpp`) are divided by 16 and multiplied back by the matrix scale.
  Hardware depth is 15-bit and non-linear; fog uses `fixed12d3` depth, not `v16`.

---

## 7. World engine in detail

### 7.1 Chunk modes (`Options::chunkMode`, `WorldConfig`)

Set through `WorldConfig::setChunkMode(radius, cols, mul)` by `ChunkManager` when it is constructed (static defaults before that: radius 2, cols 3, mul 1). The real values are set in the `ChunkManager` constructor: `setChunkMode(radius, mode==0 ? 1 : mode==1 ? 3 : 4, 1)`. `WorldConfig::MAX_VIEW_RADIUS = 3`.

| Mode | View radius (window) | Max columns generated per frame | Time-budget multiplier | Notes |
|---|---|---|---|---|
| 0 `fast` | 1 (3×3 chunks) | 1 | 1× | Lightest. No sun/moon. |
| 1 `ds` | 2 (5×5) | 3 | 1× | Balanced. (With no saved options, a plain DS starts in `fast` and a DSi in `dsi`.) |
| 2 `dsi` | 1.1: 5 (round window, 97 chunks) | 4 | 1× | Only on DSi hardware; `Options::load()` and the menu map `dsi` to `ds` on a plain DS. Full blocks up to 25 blocks (adaptive), far terrain (LOD with walls) beyond, up to 41 (far plane 49). Random ticks only within 3 chunks of the centre. |

Pool sizing (1.1): the pool is allocated once for the largest mode the hardware runs (dsi on a DSi, ds on a DS; one mode lower if RAM is short): `maxChunks = windowCountFor(r) + (r>1 ? 3 : 7)`, `poolSize = maxChunks + POOL_SPARE`. Windows: square for r ≤ 2, 7×7 minus corners for r = 3, round (`4(dx²+dz²) ≤ (2r+1)²`) for r ≥ 4. `CAP_CHUNKS` = 124, `chunkLookup` has 256 entries (16×16, an 11×11 window never collides). **Hot switch:** `ChunkManager::setChunkMode` only changes the window (`applyMode`) and forces a recenter; new chunks come in nearest first, chunks outside the window stay as a cache (no display lists, no heavy work) until their slot is needed. `main.cpp` calls it when the pause-menu options close, then `renderer.setupProjection()` (far plane = max(40, renderDistance + 8), fog). The DSi terrain caches (`HeightCacheBig`, `NetherColCacheBig`) are 128×128 and used on any DSi.

Render distance in world units = `8 * radius + 1` (`WorldConfig::renderDistance()`): 9, 17, 41 (1.1 dsi). The chunk mode changes without reloading (pool sizing above).

### 7.1b `ChunkManager::update` order (every main-loop iteration)
1. Mark chunks `inWindow` (|dx|,|dz| ≤ radius from the centre chunk).
2. Pop **one** queued file load (`pendingLoadSlots`; loading is queued, never done inside `findOrCreateSlot`); a loaded chunk finishes biome/colours over several frames (`loadingBiome`, `continueLoad()`, nearest first).
3. Flush **one** deferred save (`pendingSaveChunks`; modified chunks evicted from the window are saved one per frame).
4. Heavy work: chunks needing generation/cache/skylight/emitter work are sorted by grid distance to the centre (nearest first) and updated, at most `MAX_CONCURRENT_HEAVY_CHUNKS = 3` per frame and only while `Chunk::heavyBudgetLeft()`; skipped entirely when `Governor::skipHeavy()`. When a chunk becomes complete its 4 neighbours get `borderRefreshPending`.
5. `continueSkyFlood()`, then **one** neighbour border refresh per frame (7 columns).
6. Already-complete chunks get their cheap `update()`.
7. Recentre with hysteresis (player must be > half a chunk + 1 block from the current centre): all target positions are computed first, then `findOrCreateSlot` reuses free slots or evicts the farthest non-protected chunk.

`drawAll`: chunks within `renderDistance()+6`, sorted by **grid** distance to the centre chunk (stable order), nearest first, sharing a soft vertex budget `vertBudget` = 15000, and a rebuild budget (0 when the Governor says skip).

### 7.1c `tickLiquids` (20 Hz) and random ticks
`tickLiquids()` runs up to `LIQUID_TICKS_PER_STEP = 24` scheduled liquid ticks (`Liquid::popDue` → `Liquid::Sim<LiquidWorld>::runScheduled`), then random ticks: **20 random cells per chunk per tick** (Beta: 80 per 16×16 chunk). Dispatch by block: LAVA → `lavaRandomTick`; CROPS → `Partial::cropsTick`; saplings → `Trees::saplingTick`; leaves with meta bit 8 → `Trees::leafTick`; ICE (melts if block light > 8; 1.1: `lightAtGlobal`/`fullLightAtGlobal` return unknown (-1) for a chunk whose initial sky light is pending, whose light reads 0: new chunks used to break every flower and tall grass and drop items; "sees the sky" also uses the height map `getSkyBottom`) / SNOW_LAYER / SNOW_BLOCK (> 11, drops 4 snowballs); FARMLAND → `Partial::farmlandTick`; redstone random-ticking blocks and repeaters → `Redstone::randomTick`; GRASS → `grassTick` (BlockGrass: spreads to dirt with light ≥ 9 above, dies to dirt 1/4 under an opaque block with light < 4); CACTUS / SUGAR_CANE → `plantGrowTick` (up to 3 tall; Beta's 16-step metadata counter is replaced by a 1/16 chance per tick so the mesh is not rebuilt every tick; a cactus growing next to a solid block drops as an item); MUSHROOM_* → `mushroomTick` (BlockMushroom: 1/100 spreads to a neighbour cell with full light < 13 and an opaque block below); DANDELION / ROSE / TALLGRASS / DEAD_BUSH, and saplings before they grow → `plantStayTick` (BlockFlower.updateTick: without full light ≥ 8 or open sky, or without its ground — dead bush on sand — it breaks and drops its item; tall grass 1/8 seeds, dead bush nothing). These helpers live in the anonymous namespace of `ChunkManager.cpp` (`typeAtGlobal`, `lightAtGlobal`, `fullLightAtGlobal`; unloaded chunks count as stone / no light, so nothing changes at the edge of the window). `LiquidWorld` is the adapter given to the liquid simulator (`getType/getMeta/putCell/pushTick/randInt/dropItem/spawnFalling…`); water drops torches, seeds, cross plants, cactus.

### 7.2 Memory model

- A `Chunk` costs about **31 KB of fixed RAM** plus its display lists. Main members (all sized by `WorldConfig`): `blocks[8][128][8]` (`BlockType`, 8 KB), `faceCache[8][128][8]` (`FaceMask`),
  `lightData[8][128][8]` (u8: low nibble block light, high nibble sky light, 8 KB), `liquidMeta` (4096 B, 4 bits per cell), `occupancy[8][8][4]` (128 bits per column), `columnMinY/MaxY`, `biomeColumn`, `grassTint`/`foliageTint`, `skyBottom`,
  the climate lattice, the `dlBands`/`dlBands2` pointer arrays (64 each) and the LOD list. Memory **canaries** (`0xDEAD0001`…`0xDEAD0006`) surround `blocks`, `faceCache` and `occupancy` to detect overruns (`checkMemoryCanaries()`).
- `ChunkManager` has `CAP_CHUNKS = 2 * (2*MAX_RADIUS+1)^2 + 3` slots (1.2: twice the window, for the local multiplayer host's window around its guest, §19) and a **fixed pool** of `CAP_CHUNKS + POOL_SPARE(2)` objects allocated once; objects are reused (destructor + placement new) to avoid heap fragmentation
  (the original cause of crashes was fragmentation: no 67 KB contiguous block left). `poolKB()` reports the pool size on the debug screen. In a smaller mode only `windowCount` (9 / 25 / 49) slots are active (`maxChunks`).
  Extra chunks beyond the first 3×3 are created after the loading screen (`fillPending`).
- Chunks outside the 3×3 window free their display lists (`Chunk::setInWindow`/`freeDisplayLists`).
- **1.2.2 saving rules:** `Chunk::s_naturalEdit` is set by `main.cpp` around `tickLiquids`, `FallingBlocks::update` and `Weather::tick`; a change made then marks a chunk modified only if `playerTouched` (changed by the player once, or loaded from its file) or if it involves fire (`Chunk::touchModified`). Modified chunks leaving the window go to a **RAM write-back cache** in `ChunkManager` (`cachePut` / `loadFromCache` / `cacheWriteOne`, 12 KB each, DSi up to 2 MB, DS 8 chunks if RAM allows, off in multiplayer and the emulator edition), written one at a time when `setQuiet(true)` (standing still / menus / pause) or when the cache is 3/4 full, and all of it in `saveModifiedChunks`. Reason: on a DSi started from TWiLight Menu++ every SD operation costs 30-150 ms (file creation up to 650 ms), whatever its size.
- File I/O for chunks goes through **queues** (`pendingLoadSlots`, `pendingSaveChunks`), one operation per frame each. Never do synchronous save+load in bursts.

### 7.3 Generation pipeline (`Chunk::update`, spread across many frames)

`Chunk::update` is called once per chunk per frame by `ChunkManager::update`. A finished chunk only runs `continueFaceCacheRecalc`, `continueInitialSkyLight` and `continueEmitterReseed`.
`structureGenPhase` values: **0 lakes → 1 trees → 2 ores → 3 cactus → 4 springs → 6 plants → 7 dungeons → 5 closing** (overworld); **10 nether features → 5 closing** (Nether). One phase step per frame; `closing` sets `generationComplete`, rebuilds occupancy and starts the full face-cache and initial sky-light passes.
Each step calls `PROFSTEP("<name>")`, so the spike log names the phase. Order summary:
1. Climate sampling (4 frames) → 2. terrain columns (`generateColumn`, up to `genColsPerFrame` per call but only while the time budget allows; stops if the next column would not fit the remaining budget) with cave simulation prepared alongside →
3. `caves` carve → 4. structure phases in order: **lakes → trees → ores → cactus → springs → plants → dungeons** (overworld) or **Nether features** → `closing`. Each phase is itself incremental.
Lakes are split in two calls (compute, then write) and share one static result buffer guarded by an owner pointer. 1.1.2: `ChunkManager::update` gives the owner (`Chunk::lakeOwner()`) its heavy turn first, even outside the window, and a chunk whose update only waited for the owner (`Chunk::takeLakeWait()`) does not use one of the 3-5 turns; before, the owner could starve and loading hung (dsi window).
- During generation `setBlockDirect` recalculates nothing; writes into already-complete neighbours only schedule a refresh.
- `generationComplete` chunks are not saved until modified. Generated structures are reproducible from the seed.

### 7.4 Lighting

Sky light + block light, 4 bits each, flood-fill BFS across chunks via `ChunkManager`: queues of `LIGHT_QUEUE_CAPACITY = 4096` nodes, `MAX_FLOOD_STEPS_PER_CALL = 400` for block light and
`SKY_FLOOD_STEPS_PER_CALL = 80` for sky light (leftover sky work stays in `skyPending` and continues next frame via `continueSkyFlood()`). Public API: `propagateBlockLight`, `removeBlockLight`, `propagateSkyColumn`, `relightNewAirCell`, `removeSkyLightAt`, `seedSkyRange`. Removal uses two-phase propagation. The brightness curve is the exact
`WorldProvider.generateLightBrightnessTable`. Lighting is **baked into vertex colours**. Day/night uses `skylightSubtract` (0–11) computed like `World.calculateSkylightSubtracted`.
Initial sky light is done in two phases (A: straight columns, B: seeding at height differences), a few columns per frame. Emitters (torches, furnaces…) are re-seeded when a chunk loads (`reseedEmitters`).

### 7.5 Meshing and drawing

- **Occupancy bits** (`occupancy[x][z][4]`) give fast per-column visibility; `faceCache` stores which faces of a block are exposed. Both must be kept current on every edit (missing faces were caused by stale occupancy).
- **Display lists:** each chunk is split in vertical **bands of `DL_BAND_HEIGHT = 2`** (64 bands) and each band is built in two x-halves (`dlBands`, `dlBands2`). Building is incremental:
  time budget (~4 ms per frame) shared across all chunks; passing a pointer budget through `ChunkManager::drawAll → Chunk::draw → continueDisplayListRebuild`.
  If the chunk is edited mid-rebuild, `displayListDirtyDuringRebuild` restarts from band 0; use `markDisplayListDirty()` instead of setting flags directly.
- **LOD and draw distance (1.1):** `Options::renderQuality` is read every frame (no reload). **max** (0, default): no LOD; a chunk is drawn whole once its display lists exist (`displayListEverBuilt`), or not at all, up to the adaptive draw distance `Chunk::detailDistance()` (9 .. `renderDistance()`). **intelligent** (1): the 1.0.x LOD path (flat column tops, `buildLodList`/`drawLodTopQuad`, also for chunks whose lists are not built yet) beyond the adaptive full-detail distance (4.5 .. min(8.5, renderDistance / 2)). `Chunk::adaptDetail` (fed in `main.cpp` with `GFX_POLYGON_RAM_USAGE` / `GFX_VERTEX_RAM_USAGE` read after `glFlush` and the iteration time) shrinks it by 1 when the GPU passes 1900 polygons / 5700 vertices (or, in intelligent, when the time between drawn images passes 60 ms; it grows only below 45 ms); with room (< 1700 / 5100, and < 22 ms in intelligent) it waits 150 drawn frames, then grows 0.02 per frame up to a ceiling that rises 0.01 per frame; switching the option resets it to the top of the new range. The debug screen shows it as `det`. LOD chunks are also culled outside a 58° horizontal cone. 1.1 far terrain: `buildLodList` takes each column's highest full block (plants, torches, partial blocks are looked through; leaves use their opaque cell), adds walls down to the lower neighbour top (2 at the chunk edge, at most 6, leaves at most 2, shaded 0.8 / 0.6; option `lod walls`), built in the scratch buffer or, if it overflows, again into an exact-size buffer, and lights everything with the time of day (`Chunk::setLodSkySubtract`); up to 4 LOD lists are built per frame. In the dsi mode with max, chunks beyond the full-detail distance (≤ 25) are drawn this way (`farRing` in `Chunk::draw`). The soft `vertBudget` is disabled. Note: on DSi in dsi mode the vertex RAM (6144) is the limit, around 1536 quads.
- **Cave culling (1.1):** each chunk keeps, per section of 16 layers, which of its 6 faces are linked by an air path (`Chunk::computeSection`, bit-parallel flood over the occupancy bits, recomputed after any `rebuildColumnOccupancy` by `continueSectionVis` within the heavy budget; uncomputed sections count as all linked). `ChunkManager::drawAll` walks breadth-first from the eye's section through linked faces only, never back against a direction already taken; unreached sections (closed caves, dungeons, underground lakes) are skipped band by band (`setVisibleSections`). Ore veins skip spheres outside the chunk with an integer estimate before any float work (same rng draws), and decide each cell in integer arithmetic (centre in Q16 and 1/hr in Q24 converted once per sphere, 64-bit products, squared distances in Q24, error < 2^-9); only cells within 2^-8 of the sphere surface evaluate the 1.0.x float expressions (lazily), so the cells are the same as before.
- **GPU cap (1.1.2):** `ChunkManager::drawAll` sets each chunk's vertex budget from the GPU's live count (`GFX_VERTEX_RAM_USAGE`, `GFX_POLYGON_RAM_USAGE`): room up to 5500 vertices / 1850 polygons, 0 beyond. Chunks go nearest first, so the farthest terrain (in the fog) is cut; a cut calls `Chunk::noteGpuCap()`, which `adaptDetail` treats as a full GPU. **1.2:** the view cones (bands, LOD lists, LOD fallback) start at `Chunk::setCullCamera` (set by `main.cpp` each frame: the player position moved back along the look by the third-person distance + 1), distances stay the player's. After the first cut (`Chunk::drawCutThisFrame`, set by a LOD chunk or band that did not fit) every farther chunk gets budget 0, so the edge is clean instead of scattered holes. With far terrain (smart render, or the dsi far ring in max) `adaptDetail` first pulls in `s_farDist` (outer edge of the far terrain, floor = detail + 8) by 1 per full frame and lets it creep back first (0.02 per frame); `Chunk::fogDistance()` (far edge there, the draw distance `s_detailDist` in plain max) is applied by `main.cpp` with `Renderer::setFogDistance` when it moves by more than half a block (`Renderer::fogDistance()` = last value set). The hand, HUD, pumpkin blur, player, mobs, carts, boats and (1.1.2) dropped items are drawn before the terrain, under `MobCull::VERT_CAP / POLY_CAP`.
- **Culling/budgets:** bands outside the field of view are skipped (`BAND_R` is computed for 8×2×8 bands; recompute it if band size changes); `vertBudget` limits vertices sent per frame; back-face culling only inside bands.
  `Options::renderQuality`: 0 **max** (default; the draw distance only shrinks if the GPU would overflow), 1 **intelligent** (also follows the frame time).
- Polygon formats: terrain culled/both-sided/water (alpha 22 with `POLY_ID`) variants; glass and leaves draw both sides.

### 7.6 Saving
1.1: chunks evicted from the window are written in pieces, one per frame (`ChunkManager::stepPendingSave`: open, 6 x 2 KB with `Chunk::writeSavePiece`, close). `finishSavesOf` completes a chunk's queued or unfinished save before its file is read again, `saveModifiedChunks` also flushes the queue (before 1.1 queued saves were lost on quit), and the destructor never leaves a file half written.

Per-chunk files `<world folder>/mc_chunk_<chunkX>_<chunkZ>.dat` (a legacy seed-named variant `mc_chunk_<seed>_<x>_<z>.dat` exists in code), written only for chunks that were modified **and** fully generated (`isModified()`; an incomplete chunk is never saved).
File format: raw `blocks[8][128][8]` (8192 bytes, one byte per `BlockType`) followed by `liquidMeta` (4096 bytes). Older files without the metadata tail load as zeros. Nothing else is stored: light, face cache, occupancy, biome and tints are **recomputed on load**
(`loadFromFile` → `continueLoad`, spread over several frames, because biome+colours cost 19–46 ms at once). A file whose layer y=0 is entirely air is treated as corrupt, deleted, and the chunk regenerates from the seed.
Unmodified chunks are never saved: they regenerate deterministically. Extra per-world files are listed in §14.

### 7.7 Terrain generator versions (per world)

`WorldConfig::terrainGen()` is the terrain generator version of the world being played; it is saved in `meta.dat` (`WorldMetadata::terrainGen`, appended at the end, so
older files read it as 0). **0** = the original generator (`octaveNoise2D`, whose raw output reaches about ±35 and is then clamped to ±1, so ~91% of the land
columns sit exactly on height 50 or 30). **1** = normalized fBm relief (`PerlinNoise::fbmNoise2D`, base height 42, ±10 band, 1–3% of the columns at the clamp).
New worlds use the generator chosen with the *World Type* button of Create New World (`NewWorldMenu`, `Options::terrainChoice`, options.dat byte 24): Standard = `CURRENT_TERRAIN_GEN`, Retro = version 0, Superflat = `TERRAIN_SUPERFLAT` (4; Instant = `TERRAIN_INSTANT` = 3). Saved worlds keep the version they were created with, so there are no seams between saved and newly generated chunks. **Superflat (1.2):** `generateColumn` writes bedrock, 2 dirt and grass (y 0..3) and `computeColumnBiome` gives plains (fixed temperature 0.8 / rainfall 0.4 colours); the chunk constructor skips the climate, caves and every structure phase (straight to closing). The Nether keeps its own generator. `WorldConfig::validTerrainGen` lists the ids this build can load. **Instant (1.2, id 3):** `instantHeight` = 2-octave value noise in integers (lattices of 32 and 8 blocks, smoothstep, `Noise::hashInt`; sea level + 3, ±6.5), `instantClimate` (temperature/humidity 0..256 from value noise on 64/16-block lattices, centre and spread tuned by simulation so all Beta biomes appear) → `instantBiome` (a 33×33 table filled once from `Climate::biomeFor`) and `ColorMaps::bothQ8` (integer tints). `generateInstantColumn` (bedrock, stone with single-block ores from one 14-bit hash per cell, 3 dirt + grass, desert sand over sandstone, sand at height ≤ sea + 1, water to sea level, ice and snow layers in tundra/taiga; biome OCEAN under water) calls `carveInstantCaves` (two tunnel networks where a 16-block value noise crosses zero, depth from a 32-block noise, roof ≥ 7 below the surface so they stay closed; lava at y ≤ 5; 1 in 16 areas of 32×32 blocks gets a shaft + chamber entrance). `generateInstantFeatures` (structure phase 11, by the biome of the chunk's middle: 0-3 trees — oak, birch 1/5 in forest, small spruce in taiga — placed so their leaves stay inside the chunk; cactus and dead bushes in deserts; tall grass and flowers by biome). Everything is a pure function of the column / chunk and the seed (order-independent, for local multiplayer). In both fast worlds (`WorldConfig::fastWorld()`) the columns, the face cache and the two initial sky-light phases run for the whole chunk per call (still bounded by the heavy time budget). Instant uses masks and shifts, no `%` or `/` (the ARM9 has no divide instruction).
**2** (1.1, `CURRENT_TERRAIN_GEN`) = the generator-1 world computed without software float: `terrainHeightV2` (`PerlinNoise::terrainReliefQ12`: the same permutation
table, gradients and fade as `generateNoise3D` at z = 0, positions from a 64-bit product by 2^32/80; `Noise::biomeNoiseQ12` for the ocean basins and the beach test),
caves in fixed point (`Caves.cpp`: `Tunnel2`/`runTunnel2`/`emit2`, the same `java.util.Random` streams with 12-bit integers instead of `nextFloat`, a 1024-entry Q12 sine
table; `carveSphereFixed` compares squared distances in 1/32 block) and integer ore veins (`oreVeinBlobFixed`, Q8 positions, squared-distance test, cells written
straight into `blocks`). Lakes, trees, plants, dungeons and the Nether are shared with generator 1. The terrain, ore and cave statistics match generator 1 within
~1-3 %; the blocks are not identical, which is why it is a new version. About 3x fewer instructions per generated chunk than generator 1.
**Never change what an existing version produces; add a new version instead** (1.2 speed-ups of generators 0/1 keep the output bit-identical: `oreVeinBlobQ` decides vein cells in integers with a tolerance that covers the float rounding and runs the 1.0.x float test only near the surface; `terrainHeightFrom` skips `octaveNoise2D` when `PerlinNoise::retroOctaveQ12` (error < 0.26 measured) is beyond ±1.6, i.e. on the clamp; both verified on a PC against the old code) (and raise `CURRENT_TERRAIN_GEN`). `terrainHeightCached` clears its cache when the version changes.

### 7.8 DSi-only terrain caches

`terrainHeightCached` (overworld) and `netherColumnAt` (Nether) use direct-mapped column caches. The static tables (48 x 48 and 40 x 40, modulo index) were sized for the DS
windows (up to 5 x 5 chunks = 40 columns). The DSi window is 7 x 7 chunks = 56 columns, so with `WorldConfig::viewRadius() >= 3` both functions use 64 x 64 tables
(`HeightCacheBig` 36 KB, `NetherColCacheBig` 56 KB, mask index, allocated with `new (std::nothrow)` only there). If the allocation fails they fall back to the static tables.
Both are pure caches validated by (gx, gz): a different size only changes the hit rate, never the result. The DS RAM use is unchanged.
The debug screen's last line shows the generator of the current world (`Seed <n>  terrain gen <0|1>`).

### 7.9 Hot lookups (`findSlot`, `worldToChunkCoord`, ITCM)

- `ChunkManager::findSlot(cx, cz)` is the single place that maps chunk coordinates to a slot. It first tries `chunkLookup[64]` (index `((cx & 7) << 3) | (cz & 7)`; a 7 x 7
  window never collides with itself) and validates the hint against `slotUsed/chunkPosX/chunkPosZ`, falling back to the linear scan. A stale hint costs a scan and never returns
  the wrong chunk, so nothing has to keep the table in sync. `getChunkByChunkCoord` and the light code's chunk lookup both use it (after their one-entry `lastUsed` caches).
- `worldToChunkCoord` = `floor((worldPos + 4) / 8)` without `floorf`: one truncation, a sign fix for negative non-integers (read from the float's sign bit), then `>> 3`.
  It `static_assert`s 8 x 8 chunks.
- `Chunk::getBlockType` is inline in `Chunk.h` (one unsigned compare per axis).
- `MC_HOT` (`WorldConfig.h`) puts `worldToGrid`, `worldToChunkCoord` and `findSlot` in **ITCM** (32 KB zero-wait memory inside the ARM9, shared with libnds). Keep it to tiny,
  very hot functions; if the link fails with an ITCM overflow, build with `-DMC_NO_ITCM`.
- `main()` asks for the 133 MHz ARM9 clock on DSi (`SCFG_CLK` bit 0, only when `isDSiMode()`); if the launcher already set it, or locked SCFG, nothing changes. Frame budgets
  use the bus timers, which do not change speed. Disable with `-DMC_NO_DSI_BOOST`.

---

## 8. Blocks and items

- Blocks and items share `BlockType` (`unsigned char`, ids 0–255). **The enum is completely full: it has exactly 256 entries (the last is `SAPLING_BIRCH`).** The only reusable slot is `SPARE_ITEM` (a leftover from the old `JACK_E`).
  Orientation variants were already folded into metadata (pumpkin/jack-o-lantern direction, compass/clock/map reused old slots), and the comment at the armor section notes there was no room for chainmail.
  **Any new block or item requires freeing slots first**: e.g. use `SPARE_ITEM`, merge variants into metadata (the way `WOOL_*` or `DYE_*` could be), or change the underlying type to `unsigned short` — which affects the `blocks[][][]` array (8 KB → 16 KB per chunk), save files, inventory and many tables, so it is a major, RAM-costly change. Always tell the user this before proposing a new block/item.
- Adding a block/item (checklist): (1) append to the enum, (2) add entries in each per-type table in `BlockType.h` (name, hardness, tool, solidity/transparency, light emission, drop, stack size, durability…),
  (3) texture cell in `terrain.png` or `items.png` (and the texture-cell lookup function), (4) rendering path (cube, cross quad, partial block, flat item…), (5) recipe in `Recipes.h`,
  (6) sound group in `Sound::groupOf` if it should not be grass, (7) behaviour (placement rules, block updates, drops).
- **Metadata:** each chunk has one shared 4-bit-per-cell table, `liquidMeta[LIQUID_META_BYTES]` (`8*128*8/2` = 4096 bytes), read with `Chunk::getLiquidMeta` and written through `setBlockWithMeta`/`setBlockMeta`/`setMetaQuiet`.
  Despite the name it is the general metadata of the port: liquid level (0–7, +8 falling), crop growth, farmland moisture, door/bed/trapdoor/sign/ladder orientation, redstone power/state, piston direction, rail shape, slab/stairs variant, cake slices, sapling stage, leaf marks.
  Values above 15 do not fit; "bit 8" flags (lever on, button pressed, piston extended) are within the 4 bits (0–15). Other per-cell data lives outside the chunk: note-block pitch (`NoteBlocks`), chest/furnace/dispenser contents (keyed by global cell), sign text (`SignManager`), moving piston blocks (`Pistons.cpp` list).
  Furnace, dispenser and torch orientation are encoded in block *types* (e.g. `FURNACE_W/N/E`, `FURNACE_LIT_*`, `DISPENSER_W/N/E`, `TORCH_W/E/N/S/F`). Follow whichever pattern the neighbouring block uses.
- Tool tiers, durability and break times follow Beta (`pickaxeTier`, hardness in ticks, `reduceDurability` semantics from `ItemStack.damageItem`).
- `isFlatInHand(type)` / `usesItemAtlas(type)` select flat item sprites vs 3D blocks in hand.

---

## 9. Entities and physics notes

- Mob managers cap their population (e.g. few animals per chunk neighbourhood, squids, hostiles by light level and difficulty) and delete mobs whose chunk unloads. **Animals and hostiles are not saved** with the world (tamed wolves are, in `wolves.dat`).
- AI headers are templates over a small "world" interface so the physics can be reused by `*Manager.cpp`. They use `double` for physics math; they are one of the remaining costs (`t mobs` in the profiler).
- Drawing mobs: each part is `glPushMatrix`/transform/immediate-mode quads (`ModelBox`). A known future optimisation is display lists per model and distance culling.
- Explosions, projectiles, TNT, falling blocks, fishing, boats and minecarts each have their own manager with its own `tick` called from the 20 Hz logic section and `draw` called from the render section of `main.cpp`.
- Health rules (`Health.h`): armor, invulnerability frames, knock-back, drowning, fall damage. Difficulty: peaceful (no hostile spawns, the player still takes damage and regenerates 1 heart/s), easy, normal, hard (no natural regeneration).

### 9.1 AI headers (`SheepAI.h`, `AnimalAI.h`, `HostileAI.h`)
- Header-only templates over a **world adapter** (`CMWorld` for animals, `HWorld` for hostiles). Adapter interface: `type(i,j,k)`, `light`, `chunkReady`; hostiles add `rawSky/totalLight/blockLight/lineClear/canSeeSky/isDay`. A **Sink** receives side effects: `playerHit`, `addArrow`, `addFireball`, `explode/explodeAt`, `splitSlime`, `mobHit`, `heldKind`.
- Physics: per-axis move in order **Y, X, Z** against cell boxes (`EPS 1e-7`); gravity 0.08, drag 0.98, ground friction 0.546 (ice 0.98*0.91), water drag 0.8, lava 0.5, jump 0.42. Mobs use aligned cells (cell `j` covers `[j-0.5, j+0.5]`, see §6).
- Pathfinding: A* with `PATH_MAX_NODES 200`, `PATH_TABLE 1024`, `PATH_MAX_EXPANSIONS 80` per call, `Animal::MAX_PATH 64`. `pickPath` tries 10 random destinations (±6/±3/±6) weighted: animals prefer grass (10) else light-0.5; hostiles prefer dark (0.5-light).
- Randomness: tiny LCG `Rng`; slimes use `JavaRandom` + `isSlimeChunk` to match Beta chunk selection.
- Spawn helpers: `findSpawn` (30 attempts in a 5×5 chunk area, grass, light ≥ 0.30, ≥ 14 blocks from player), `packSpot`, `shouldDespawn` (more than 3 chunks away), `canSpawnHere`.
- Per-kind setup: zombie/pigman speed 0.5, attack 5; spider 1.4×0.9, speed 0.8; slime HP = size²; ghast 4×4, HP 10; wolf 0.8, HP 8, speed 1.1; squid 0.95, HP 10. Skeleton arrow: attackTime 30, speed 0.6, spread 12. Creeper: fuse 30 ticks, explosion size 3. Wolf bite: range 2.0, attackTime 10. Ghast fireball at attackCounter 20. `arrowTick`/`fireballTick` move projectiles.

### 9.2 Managers: spawning, caps, explosions
- Animal spawn timer 300 + rand(200) ticks (first at 200); weights cow 8 / pig 10 / chicken 10. Hostile spawn attempt every 10–19 ticks (first at 40). `KIND_CAP = {4,4,4,4,6,4,3,4,3}`; category caps `MONSTER_CAP`, `WOLF_CAP`, `SQUID_CAP`. Minimum spawn distance 12. Wolves spawn only in FOREST/TAIGA. Nether has its own lists. `setPeaceful` disables hostiles.
- Interaction: pig riding API (1.1: the saddle is ModelPig(0.5)'s body drawn again with `Texture::saddleTextureID` = `mob/saddle.png`, transparent outside the saddle; flat boxes if there is no VRAM); chickens lay eggs; lightning turns pig → zombie pigman; pigmen anger radius 32; wolf: bone tames (1/3 chance), pork heals 3, use toggles sit. `sleepSpawn` and `spawnerSpawn` are entry points for beds and monster spawners.
- Tamed wolves persist in `wolves.dat` (magic `'MWLF'`, v1, max 8 entries: x,y,z doubles, yaw float, health int, sitting byte).
- Explosions (`HostileManager`): rays over a 16³ surface, block `resistanceOf`, unbreakable list, 30% drops, TNT chain reaction, optional fire placement (ghast fireballs); `MAX_EXPLOSIONS 24` queued. `HWorld::type()` reports unloaded chunks as STONE so rays stop there, but the block-removal pass skips cells without a loaded chunk (and air), otherwise explosions at the window edge dropped stone that did not exist; stone drops cobblestone (`BlockStone.idDropped`), as when mined.
- Charged creeper: `HostileManager::lightning` sets `Mob::powered` on creepers (`EntityCreeper.onStruckByLightning`); `HostileAI` then explodes with 6 instead of 3. The aura (`HostileModel`, `drawCreeperAura`) uses **no texture** (VRAM is full): the creeper boxes inflated by 2 px (`s_creeperAura`, ModelCreeper(2.0F)), each face cut into 4 bands of which 2 are drawn, white→blue vertex colours, alpha 14, bands alternating every 2 ticks; about 72 quads, only for charged creepers. Mobs are not saved, so the charge is lost on reload, like every hostile. Hit queue `HIT_QUEUE 8`; drop queues animals 16 / hostiles 24 (shared budgets, not per-mob).

### 9.3 Liquids, particles, partial blocks
- `Liquid.cpp`: scheduled-tick queue (`CAP 640`, entries `{gx,gy,gz,type,used,due,seq}`), deduplicated by (cell,type), `popDue` ordered by `due` then `seq`, bounded by `s_nextDue`. API: `resetTicks/advanceTime/setHell/isHell/pendingCount/pushTick/popDue`. Flow rules live in the block code that pushes ticks.
- `Particles.cpp`: kinds SMOKE, EXPLODE, SNOW, FLAME, SPLASH, LAVA, BUBBLE, HEART, REDDUST, DIG. Fixed pool replacing the oldest; 14 dig particles per break (Beta uses 64). Ambient emitters sample 48 random points within ±8 (torches, fire, lava, lit furnaces). Two draw passes (flat colour; `terrain.png` 4×4 fragments), `POLY_ID(46+pass)`, cull distance 40, light sampled every 5 ticks. Everything is gated by `Options::particles`.
- `PartialBlocks.cpp` (global-cell coordinates) holds `validate()` support rules (doors, bed, sign, cake, crops, farmland, ladder, fence, trapdoor) plus the activation/use/tick logic. Metadata in `liquidMeta`: door bit 8 = upper half, bit 4 = open; trapdoor bit 4 open + `meta&3` direction; bed `dir&3` + bit 8 = foot; fence bits 1/2/4/8 = connections; sign post 0–15, wall 2–5; crops 0–7 (growth formula in `cropsTick`); farmland 0–7 (wetness); cake 0–5; jukebox 0 empty / 1 / 2 disc. Also: hoe, seeds, bone meal, cake eating, trampling (`mobStep`), `boxHit`/`rayVsBox` for non-full hitboxes.
- `PauseScreen.cpp` (1.1, BetaGui, GuiIngameMenu layout for height 192): "Game menu" at y 40, Back to game y 56, Save game y 80 (the Achievements / Stats row), Options... y 128, Quit to title y 152 (quits without saving, as before); B or START close it.

### 9.4 Minecarts, boats, TNT
- **Coordinates:** `MinecartManager`/`BoatManager` work in Beta **grid** coordinates; world = grid − (4, 1.5, 4) (`OX=4, OY=1.5, OZ=4`). `CartWorld` adapter gives `type/meta/normal/solid/ready`; a cart whose chunk is not ready stays frozen. Unloaded cells read as STONE.
- `MinecartAI.h`: port of `EntityMinecart.onUpdate` (width 0.98, height 0.7, `Y_OFFSET 0.35`, max speed 0.4, slope accel 1/128). Rail shape comes from `RailLogic.h` (`Rails::endpoints(meta)`, `hasPower`, `isRailAt`). Powered rail: bit 8 = on (accelerates +0.06, or kick-starts at 0.02 against a block); off = brakes. Furnace cart (type 2): `fuel` (+1200 per coal, spent 1 in 4 ticks while pushing), `pushX/pushZ` direction. `renderPose` reproduces `RenderMinecart` (rail-following yaw/pitch). Types: 0 empty (rideable), 1 chest (inventory in `ChestStore` with key `CHEST_KEY_Y`), 2 furnace.
- `MinecartManager`: `MAX_CARTS` slots, `s_riding` index, drop queue 48, damage > 40 breaks the cart (drops cart + chest/furnace + contents), cart-vs-cart push (`cartCollision`), player pushes carts, `pick`/`attack`/`interact` (returns `INTERACT_MOUNTED/CHEST/COAL_USED`), `takeForcedDismount`, **`carts.dat`** (`'MCRT'`, v1, `s_nextUid`, count, then per cart: uid, type, x/y/z doubles, yaw float, flipped, fuel, pushX/pushZ doubles).
- `BoatAI.h`: port of `EntityBoat.onUpdate` (1.5×0.6, `Y_OFFSET 0.3`): buoyancy from 5 water slices (`boxInWater`, uses `Liquid::percentAir`), rider pushes `motion += riderMotion*0.2`, clamp 0.4, drag 0.99/0.95/0.99, turns ≤ 20°/tick toward motion, **breaks (3 planks + 2 sticks) if it hits something sideways above speed 0.15**. Reuses `MinecartAI` collision helpers (`calcX/Y/Z`).
- `TntManager` (`MAX_TNT` slots): primed from a click (`primeCell`, fuse 80) or from a chain explosion (`primeFromExplosion`, fuse 10–29); gravity 0.04, drag 0.98, ground friction 0.7; explodes with strength 4 through `HostileManager::explodeAt`; if no slot is free it explodes immediately. Draw: textured cube (`getBlockTextures(TNT)`), grows ×1.3 in the last 10 ticks and flashes a translucent white cube every 5 ticks (`POLY_ID(41)`).

### 9.5 World-generation pieces
- **Caves (`Caves.cpp`)**: port of `MapGenBase`+`MapGenCaves` validated against the decompiled Java (108 chunks, 3 seeds, 0 differing blocks). The world is split in 16×16 **cells**; each cell's tunnels are simulated incrementally (`STEPS_PER_CALL = 40`, one job at a time) into compact `Sphere{x8,y8,z8,r16,flat}` records stored in a shared pool (`POOL_BLOCKS` 80 × 256 spheres = 160 KB; `WINDOW` 32×32 toroidal cell cache; LRU eviction; max 24 blocks/cell). `Caves::prepare(chunkX,chunkZ,workDone)` returns true when every cell within `REACH_CELLS` is ready; `carveStep` then carves spheres into the chunk with a cursor (resumable, `maxCarves` per call). Caves below y=10 fill with **lava**; carving is skipped if water is in the box. `CAVES_RADIUS_SCALE`, `CAVES_ORIGIN_Y_SCALE` (in `Caves.h`) tune size/height. `beginFrame()` advances the LRU tick; stats: `cellsSimulated/cellsTruncated/evictions/blocksFree`.
- **Lakes (`Lakes.h`)**: pure logic (`Lakes::build` computes a 16×16×8 blob shape with `java.util.Random`, validates the shell; `Lakes::apply` writes liquid below y+4, air above, grass on exposed dirt, stone shell for lava). Templates `T` (terrain query) and `W` (writer); each chunk evaluates lakes starting in neighbours and writes only its own part, so there are no seams. `JRandom::skip(n)` fast-forwards the LCG; 1.1: `next()` does the 48-bit step with 32-bit multiplies (Thumb-1 has no long multiply).
- **Trees (`Trees.cpp`)**: `genRound` (oak base height 4, birch 5), `genSpruce` (WorldGenTaiga2), `BigTree` (WorldGenBigTree, 1 in 10 oaks). Uses a local xorshift `Rng`, not Java's. Saplings: `saplingTick` (needs light ≥ 9, 1/30 chance; first stage sets meta bit 8, second stage grows) and `grow`. Leaves: any log/leaf removal marks nearby leaves with **meta bit 8** (`onBlockRemoved`, radius 4 for logs, 1 for leaves); `leafTick` runs a 9×9×9 distance flood (≤ 4 steps to a log) and decays leaves without support (1/20 drop a sapling). It refuses to run unless the four corner chunks ±5 are loaded.
- **Weather (`Weather.cpp`)**: port of `World.updateWeather` (rain/thunder timers in ticks, `rain`/`thunder` levels move 0.01 per tick). Only the Overworld is active. Precipitation columns: a 9×9 ring (`R = 4`) refreshed 24 columns per tick; biome kind: TAIGA/TUNDRA snow (2), DESERT none (0), others rain (1). Draws rain/snow as thin quads (`POLY_ID(40/41)`), lightning bolt as 3 translucent layers (`POLY_ID(42+layer)`), rain splashes via `Particles::SPLASH`, rain sound via `Sound::rain`. Lightning: `LIGHTNING_PER_100K = 250` per tick while thundering, column within ±40 that sees the sky; sets fire via `cm.ignite`. Snow layers form and still water freezes in snowy biomes (block light < 10). Persisted in **`weather.dat`** (magic `0x57544831` "WTH1", 6 ints + 2 floats). `debugToggle()` is the debug-screen Y key.

### 9.6 Audio internals (`Sound.cpp`)
- `soundPlaySample` with 8-bit clips from `SOUND_CLIPS` (`SoundData.h`) and ambient clips `AMB_CLIPS` (`SoundAmbient.h`). Every sound goes through `playClip`, which checks `Options::sound`, applies a **per-clip 3-frame anti-spam filter** (`s_frame` advances in `setListener`, called once per game tick), clamps volume (≥ 0.02), pan (0–127) and rate (4000–32000 Hz).
- Positional sounds (`at`) fade linearly to 0 at `RANGE = 16` blocks and pan by projecting onto the camera's right vector (×0.8). `groupOf(BlockType)` (1.1: torches and redstone torches are wood, BlockTorch.soundWoodFootstep) maps blocks to step/dig groups (grass, wood, stone, sand, gravel, snow; dirt/farmland use the gravel group as in Beta; sand/gravel/snow have no dig clips, so step clips are reused). Mobs: `mobClip(kind)` maps kind ids (0 cow, 1 pig, 2 chicken, 200 sheep, 100–107 hostiles) to SAY clips; HURT is always SAY+1 in `SoundData`. Squids make no sound.
- Special cases: `uiClick()` bypasses the frame filter (the frame counter does not advance in menus); `thunder` resets the filter and plays thunder + a low-pitched explosion; `rain` alternates two clips and is quieter/lower-pitched when covered; `doorCell`/`clickCell` convert grid → world (`gx-4+0.5, gy-1, gz-4+0.5`).

### 9.7 Inventory and crafting UI internals
- `Inventory`: `TOTAL_SIZE` normal slots (hotbar 0–8, bag 9–35), armor slots at `ARMOR_BASE` (`ARMOR_SLOTS` = 4: helmet, chest, legs, boots), `SLOT_COUNT` total. `addItem` first tops up the **fullest** existing stack of the same type, then fills empty slots (stack size `maxStackFor`). Items with durability never stack or merge (`hasDurability`); `swapOrMerge` also enforces that armor slots accept only the right piece. Armor: `getTotalArmorValue() = (sum(reduce)-1)*durabilityLeft/maxDurability + 1` over worn pieces; `damageArmor(d)` wears each piece by `max(1, d/4)`. `reduceDurability` returns false when the item breaks.
- `InventoryScreen`: bitmap background `inventoryMenu` (LZ77) on sub-screen BG3 (16-bit, bit 15 forced to 1), icons are drawn **by CPU into the framebuffer** from `terrainBitmap`/`itemsBitmap` palette indices (24×24 px, nearest-neighbour stretch; leaves tinted; button/plates squashed; `iconShapeVisible` gives slab/stairs/fence silhouettes; compass/clock use `AnimItems::pixelOverride`). Slot grid: x = 4 + col·28; hotbar y = 4, bag y = 41 + row·28, armor row y = 133. 4×6 digit font for counts, durability bar (green→red). `getTouchedSlot(x,y)` is the hit test.
- `CraftingScreen`: lists **only craftable recipes** (`canCraft`) in original item-id order (`ItemOrder`), 36 per page (4 rows of 9, `PAGE_SIZE`), prev/next/craft buttons at y 2–28 (x 2–61, 66–125, 194–253), page indicator at (138,10). `requiresTable` recipes are hidden unless a table is used. The top screen shows the selected recipe's pattern (2×2 `topcrafting1`, 3×3 `topcrafting2`; cells 28 px apart). `showFurnaceTop`: `topfurnace2` idle / `topfurnace1` lit; flame (x 55–80, rows 82–107) and arrow (cols 127–158, rows 81–108) are magenta placeholders repainted by `updateFurnaceAnim` (1.1: the flame is GuiFurnace's own 14×14 sprite from `gui/furnace.png` at exactly 2x from (55, 82), `FurnaceAnimData.h` generated by `tools/mkfurnaceanim.py`; the arrow is the image's own magenta shape filled from the left: white, the 2 lowest magenta pixels of each column dark grey (104,104,104, the Beta arrow's shading), the 2 highest #C7C7C7 (background) until reached; unrevealed placeholder pixels are grey. The arrow sprite in `FurnaceAnimData.h` is no longer used) (only those two rectangles are redrawn to avoid flicker). `showChestTop` draws chests (9×3 from y=56, 9×6 from y=14, `normalchest/largechest`) and the dispenser (3×3 at x=88, y=56, `dispensergui`).
- `NewWorldMenu` (1.1, BetaGui): port of GuiCreateWorld. Title at y 8, "World Name" field (x W/2−100, y 60, 200×20, starts as "New World", max 32), "Will be saved in: worldN" (the first free slot), seed field (y 116, any text, max 32), "Leave blank for a random seed"; Create New World / Cancel side by side at y 160 (98 wide: Beta's height/4 + 108 / + 132 rows fall off a 192 screen). Create is disabled while the name is empty; START creates, B cancels; touching a field or A on it opens `TextKeyboard`. `getSeed`: a number (Long.parseLong rules) is the seed modulo 2^32, other text its Java `String.hashCode`, empty or 0 = random (then the Options custom seed applies, in `main.cpp`).

### 9.8 More internals (Nether, sky, saves, menus, chests, notes)
- **Nether generator (`NetherGen.h`)** is a *reduced* version of `ChunkProviderHell`: pure function of the column (`computeColumn(gx,gz)` → `Col{floorTop, ceilBottom, pillar, surface}`), using the overworld 2D Perlin instead of 40 octaves of 3D noise. Noise fields (floor, ceiling, pillar, two surface patches) are sampled on a 4-block lattice cached in a 16×16 `LatCache` and bilinearly interpolated; call `resetLattice()` when the seed changes. Floor = `FLOOR_MID 40 ± FLOOR_AMP 34` clamped 8–100; ceiling hangs from `CEIL_TOP 118` by up to `CEIL_DROP 66` (never closer than 8 above the floor, max 118); pillar columns are solid (`n3 > 0.62`); soul sand (surface 1) / gravel (2) patches only where the floor is at y 60–65; lava fills air below `LAVA_LEVEL 32`; bedrock 1–5 thick at the bottom (y ≤ 4) and top (y ≥ 123) via `Noise::hashInt`. Glowstone: `glowCluster` (1500 attempts in a 15×12×15 local volume, port of WorldGenGlowStone1/2; 1.1: the result is remembered per source chunk in `Chunk.cpp`'s `GlowMemo`, 64 entries ~23 KB allocated in the Nether, and `nextInt12` uses FastDiv) and fire: `firePatch` (64 attempts). Both take a `Lakes::JRandom`.
- **`Noise.cpp`**: only hash-based value noise (`hashInt`, `valueNoise2D`, `biomeNoise2D` with a +10000 offset); `Noise::setSeed` sets the global seed used by every hash. Real terrain noise is `PerlinNoise`.
- **Sky (`Sky.cpp`)**: sun and moon are textured quads at distance 100 scaled by `K = 0.3*16` (→ 30 units, because the DS far plane is 40; vertices are divided by 16 to fit v16 ≤ 8). Alpha = `30*(1-rain)`; sun hidden when `c < -0.1`, moon when `c > 0.1`; sun `POLY_ID(41)`, moon `POLY_ID(42)`; the sunrise glow fan (`POLY_ID(40)`) only compiles with `SKY_GLOW 1`. `SkyTex.h` holds 32×32 16-colour bitmaps (colour 0 = transparent; the originals use additive black).
- **Clouds (`Clouds.cpp`)**: bits from `CloudsData.h` (`CLOUD_BITS`, 256×256 cells, 8 words per row); cell size 12 blocks, thickness 4, base y ≈ 107.83, drift 0.03 blocks/tick (`Clouds::tick`), draws a (2R+1)=11 cell square around the player, merging runs along X into one box; side walls only within 3 cells; colour depends on sky brightness, rain and thunder; `POLY_ALPHA(25)`, `POLY_ID(44)`, no fog. **Only drawn from the ground in dsi mode**; otherwise only when the eye is above y = 80.
- **Saves (`WorldSave.cpp`)**: `CURRENT_FORMAT_VERSION = 5`; `loadMetadata` rejects other versions (`WorldMetadata` is written as a raw struct, version field overwritten at offset 0; fields after `armorType` were added later). Slots `world1…world100`; `.tempworld` holds a **new, never-saved** world; `beginSessionNew` wipes it and picks the first free slot; `beginSessionLoad` plays an existing world in place (never renamed); `commitSession` replaces `worldN` with `.tempworld` (rename); `endSession` returns an existing world's folder if it was parked in `.tempworld`; `recoverInterruptedSession` promotes a leftover `.tempworld` containing `meta.dat` to a free slot. Nether data lives in `DIM-1/` of the world folder (`setActiveDimension(-1)`, `ensureDimensionFolder`); `getBaseFilePath` ignores the dimension (used for world-wide files such as `weather.dat`, `name.dat`). `name.dat` is plain ASCII (printable only, ≤ ~39 chars read).
- **Menus**: `SubScreenMenu` (1.1, BetaGui GuiMainMenu): Singleplayer / Skins (the Multiplayer slot) / Mods and Texture Packs / Options... at y 44, 68, 92, 116, the version text top left and the credits at the bottom. `WorldSelectMenu` (1.1, BetaGui): port of GuiSelectWorld + GuiWorldSlot/GuiSlot (list top 32, bottom H−64, slot 36, box W/2±110, scroll bar at W/2+116..122, 0x202020 list dirt, edge shadows, stylus drag of the list or the bar, double tap within 15 frames plays), GuiYesNo for Delete and GuiRenameWorld (field opens `TextKeyboard`, max 32, writes `name.dat` with `WorldSave::writeWorldName`). Buttons scaled to 256: Play Selected World / Create New World at y H−52 (124 wide), Rename / Delete at H−28 (59 wide) and Cancel at H−28 under Create (124 wide). Pad: up/down walk the list and the buttons (`BetaGui::Screen::noWrap` → `EDGE_UP` enters the list), A on the list plays, B goes back. Entries sorted by `WorldMetadata::lastPlayed` (seconds from `time()`, set on every save, appended to `meta.dat`; 0 for older worlds, shown without a date; read with `WorldSave::readLastPlayed`). Beta's ", X MB" is left out (summing chunk files is too slow on the SD). The list (~4 KB) is allocated on open and freed when leaving. `update(keysDown, keysHeld)` returns NONE/BACK/CREATE/PLAY (`playWorldNum()`). `TextKeyboard::edit(title, buf, maxLen≤30, numeric, menuTick)`: 1.1.1, a BetaGui screen: the title (grey, y 6), the text in a text field (8, 18, 240×20, with the `_` cursor) and the keys as Beta buttons (20 high, rows 22 apart from y 44: digits, qwertyuiop, asdfghjkl, Shift/zxcvbnm/Del, - _ . and Space; numeric layout: a 3×3 keypad with Del, 0, Clear), OK / Cancel at H−30. Touch or D-pad + A (`BetaGui::update`), START confirms, B cancels, Y deletes; trailing spaces trimmed; blocking loop that keeps the menu panorama ticking when `menuTick`. Callers redraw their own screen after it returns (in game, `GameplayHotbar::invalidate`).
- **Controls (`Controls.cpp`)**: assignable keys `UP DOWN LEFT RIGHT A B X Y L R SELECT none`; 13 actions in order FORWARD, BACK, STRAFE_LEFT, STRAFE_RIGHT, JUMP, BREAK, PLACE, SNEAK, THIRD, LOOK_L/R/U/D. Defaults: *normal* = D-pad move, A jump, R break, L place, B sneak, Y third person; *xyba* = D-pad move, R break, L place, camera on Y/A/X/B. `bind` **swaps** with whichever action already used the key. `gameHeld(held)` remaps the held mask so the rest of the game reads a canonical UP/DOWN/LEFT/RIGHT/A.
- **Chests**: `Chest.h` has no stored orientation; front face and left/right half of a double chest are derived from neighbours at draw time (`sideIndex`, terrain.png cells 25–27, 41/42 front of double, 57/58 back); `canPlaceAt` forbids triple chests. `ChestStore` keeps up to `MAX_CHESTS` entries keyed by grid cell `(gx,gy,gz)` with `SLOTS` slots of `{type u8, count u8, durability u16}`; minecart chests reuse it with the cart's uid as `gx` and `MinecartManager::CHEST_KEY_Y` as `gy`. `transferWithInventory`: move whole stack into an empty slot, merge stackables, otherwise swap. File `chests.dat`: `'CHST'`, v1, count, then per chest gx,gy,gz (int32 LE) + slots × 4 bytes.
- **Note blocks (`NoteBlocks.cpp`)**: state table `MAX_NOTES` (gx,gy,gz,note 0–24,prev power); instrument chosen from the block below (`instrumentFor`: stone-like → bass drum, sand/gravel/soul sand → snare, glass/glowstone → clicks, wood-like → bass guitar, else harp); pitch = 2^((note−12)/12). Sound uses the DS **PSG/noise channels** (not samples), up to 8 voices stopped by `tickSound()` after 2–6 ticks; volume fades to 0 at 32 blocks. Needs air above. `notes.dat`: `'MNOT'`, v1, count byte, then gx,gy,gz int32 + note byte (only non-zero notes are saved).
- **Mob–mob collision (`MobBody.h`)**: each manager exports `MobBody` pointers (x,y,z,velocity,w,h); `MobBodies::collide` pushes every overlapping pair apart (0.05 velocity, stronger when closer, box inflated by 0.2).
- **Sleeping (`Sleeping.h`)**: eye position/orientation/model shift per bed direction, `nearestEmpty` (first cell with solid floor and 2 air above in the 3×3 around each bed half), overlay `0x101020` up to alpha 220 (`FULL_ASLEEP 100`, fades until 110). Sleeping through the night calls `Weather::clearAfterSleep()` (World.wakeUpAllPlayers → clearWeather: rain and thunder off, their timers to 0; the rain fades out as usual). While sleeping the player's width is 0.2 (Beta `setSize(0.2, 0.2)`), so `main.cpp` calls `insideOpaqueBlock(..., sleeping ? 0.2f : 0.6f)`; with the normal 0.6 a bed whose pillow end touches a wall suffocated the player (the eye sits 0.1 from the block edge). 1.1: the nightmare (`HostileManager::sleepSpawn`) only from easy up (`World.tick`: difficultySetting >= 1).
- **Mob spawners (`Spawners.cpp`)**: up to `MAX_ENTRIES = 8` active spawner blocks tracked at once. Every 20 ticks it scans the chunks within 16 blocks of the player (±17 in Y) for `MOB_SPAWNER` and registers those within 16 blocks; entries drop out when the block disappears or the player leaves range. The mob kind is the block's `liquidMeta` (0 zombie, 1 skeleton, 2 spider). Per entry: smoke + flame particles every 2 ticks, spin `1000/(delay+200)` degrees per tick, and when `delay` reaches 0 it tries 4 spawns through `HostileManager::spawnerSpawn(cm, kind, x, y, z)` (negative result = blocked → retry in 200–799 ticks; positive = spawned → `Particles::spawnerBurst` and new delay 200–799). `draw` renders a miniature rotating mob (`HostileModel::draw` with a temporary `Mob`, scale 7/16, tilted −30°) inside the cage. Initial delay is 20 ticks.
- **Fixed screens**: `StartupSplash` (Eagtek logo then Mojang logo, 60 frames each, 8-bit LZ77 bitmaps decompressed straight into VRAM; the bottom screen stays white until `finish()` restores the console). `GameOverScreen` (1.1, BetaGui GuiGameOver): "Game over!" at twice the size at y 60, Respawn y 120, Title menu y 144, the red gradient blended over the dirt. `LoadingScreen` (1.1): port of LoadingScreenRenderer, the BetaGui dirt on both screens; on top the title (`show(title)`: "Generating level", "Loading level", "Entering/Leaving the Nether", "Respawning"), "Building terrain" and the 100×2 bar at (W/2−50, H/2+16), grey with green 0x80FF80 for `ChunkManager::loadPercent()` (average of `Chunk::progress256()`: columns, then structure phases, or the load from the SD), redrawn straight in VRAM by `progress()`. `showTopDirtOnly()` (behind the inventory) and `TopScreenMenu::init` also use the dirt (the `genericbg` / `topgenericbg` images are gone).

---

## 10. UI and screen programming

- **Top screen** (main engine): 3D during play; in the menu either the 3D panorama (`MenuPanorama`) with the logo as an 8-bit BG layer in front, or a static 16-bit background. Switching to/from the panorama frees the
  entity textures from VRAM (`Texture::unloadEntityTextures`) because the panorama needs 32 KB contiguous.
- **Bottom screen** (sub engine): the touch UI (hotbar, inventory, crafting, furnace/chest views), pause/game-over images, and the **text console** used by Options and the debug screen (`consoleDemoInit()` re-initialises it;
  call it after anything that changed the sub video mode). Touch zones are measured on the source PNGs (`GameplayHotbar.cpp` etc.).
- Menu images: 8-bit paletted (`-gb -gB8 -p`, optionally `-gzl`), copied/decompressed straight into VRAM and palette RAM; they must not stay in RAM.
- Controls: `Controls` keeps two profiles (**normal** = touch camera, **xyba** = button camera), each mapping 13 actions to buttons; saved in `controlsprofile.dat`.
- UI sounds: `Sound::uiClick()` is called by every button (menus, pause, game over, options, keyboard, crafting buttons, mini-buttons); not for hotbar/inventory slots.
- Backdrop colour: on each engine the colour shown behind transparent pixels is entry 0 of its BG palette. The 8-bit menus (pause, main menu…) leave their own colour 0 there (magenta), so every 16-bit bitmap screen sets `BG_PALETTE_SUB[0]` / `BG_PALETTE[0]` to 0 before writing its image (hotbar, inventory, crafting, furnace/chest top screens, loading, world select, new world, title); while an image is being decompressed the not-yet-written pixels then show black instead of magenta. Do not set entry 0 in the 8-bit menus: there it is a real colour of the image.
- Startup: `StartupSplash::show()` (logos, bottom white) → loading continues with the screens frozen → `StartupSplash::finish()` right before `SubScreenMenu::init()`/`TopScreenMenu::init()`.

---

## 11. Performance playbook (lessons learned — follow them)

1. **Measure first.** Use the profiler/`spikes.txt`; do not guess. A spike line tells you the subsystem and the heaviest named step.
2. **Budgets must be shared.** Per-chunk caps multiply; use a per-frame budget passed by pointer (as `vertBudget` and the band rebuild budget are).
3. **Split big steps by position or phase** (halves of a band, columns, lake build vs. write, border refresh with a cursor) and keep **consistency**: if an edit happens between slices, mark the work dirty and restart, otherwise the result is stale.
4. **Don't start work that doesn't fit:** estimate the cost from the previous item (as in the column loop) before beginning another.
5. **Avoid floats and `double` in per-block loops;** avoid per-quad heavy matrix pushes; prefer display lists for static geometry.
6. **I/O in small pieces** (one chunk file per frame per queue).
7. **Mind RAM:** pool objects, free display lists outside the window, share static buffers, use `-Os` for cold code, compress menu images.
8. After any optimisation, ask for a new `spikes.txt` and compare. Typical remaining hot spots: band rebuild (`list`), neighbour border refresh (`neighbors`), ore/lake generation, mob logic (`t mobs`), mob drawing (`ent`), chunk save (`chunk save`, FAT I/O).
9. **Know the hot lookups.** Block and chunk queries run thousands of times per frame: go through `findSlot` / the inline `getBlockType` (§7.9), keep caches sized for the
   largest window (the DSi one, 7 x 7 chunks = 56 columns), and prefer power-of-two tables with mask indexes over modulo.
10. **Thumb-1 (the whole game) has no divide and no 64-bit multiply.** `x / 100`, `x % 48`, `(long long)a * b` and every float operation are library calls
    (`__aeabi_uidivmod` ~90 instructions, `__aeabi_lmul` ~30, a float add ~60). In per-cell or per-column code use `FastDiv.h`, shifts and masks, 32-bit products and
    fixed point; per-type predicates with long chains of comparisons become 256-entry tables (`blockTypeFlags`, the local `s_kind` / `s_meshSpecial` tables).
11. **Measure instruction counts off-device** with `tools/genbench` (unicorn ARM emulator running the real objects, see its README): per-function profile, line profile,
    call counts with callers, and a hash of blocks, faces, light, cave-culling links and display lists to prove that an optimisation does not change the output.
12. **Soft float adds up in per-entity loops.** 1.1 measured a hostile at ~1.5 ms per tick (double physics) and the player's old collision at up to
   10 ms (16 `isSolidAt` per 0,02 of vertical move). `Player.cpp` now resolves the 4 corner columns once per position (`setupCols`/`colsHit`,
   `Chunk::isSolidCell`). `MobProf.h` (`#define MOB_PROF 1`) puts a per-section mob breakdown in the "t mobs" step label (A*, rays, moves, hostile
   checks / action / move / rest). Chunks beyond the detail distance + 4 free their band lists (`farInSmartMode`; 1.1: Smart, 1.1.2: Max too, where they
   are not drawn) so the LOD lists always get memory; a band rebuild frees its old list only once the new one is allocated, and an
   allocation failure (`s_dlRamShort`) shrinks `s_detailDist` in `adaptDetail` like a full GPU; band and LOD allocations keep a 48 KB heap reserve (`DL_HEAP_RESERVE`) for screens that load images.
13. Real hardware matters: the GPU silently drops polygons/vertices over the limit ("slivers"/missing faces); emulators such as no$gba hide limits that melonDS and real DS Fat show.

---

## 12. Rendering, textures and models

### 12.1 Projection, fog, VRAM banks (`Renderer.cpp`)

- `Renderer::init()`: bank **A and D = textures** (`VRAM_A_TEXTURE`, `VRAM_D_TEXTURE`, 2 × 128 KB), **F and G = texture palettes** (slot 0 and 1), main engine `MODE_0_3D`, antialiasing off, fog on. (Bank B = top-screen menu BG, bank C = sub BG.)
- `setupProjection()`: `gluPerspective(70, 256/192, near 0.1, far 40)`, default polygon format `POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG`. Fog is derived from `WorldConfig::renderDistance()`: starts at 60 % and is full at 85 % of it.
  The hardware depth is 15-bit and non-linear, so offsets are computed with the same formula as the projection; `glFogShift` is picked as the finest step that still covers the range (32 fog steps). `glFogColor` is overwritten every frame in `main.cpp` to match the sky.
- The hand uses its own projection (near 0.05, far 80) with the depth range squashed to 1/8 (`kDepthSquashMatrix`) so it always draws in front of the world — this emulates the depth-buffer clear the original does before drawing the hand.

### 12.2 Texture loading (`Texture.h/.cpp`)

All textures are **paletted** (`GL_RGB256`, or `GL_RGB16` for the 16-colour ones) and uploaded with `glTexImage2D` + `glColorTableEXT`. The generated grit headers provide `<name>Bitmap`, `<name>Pal`. `glTexImage2D` returns 0 when VRAM does not fit: every loader checks this.
`GL_TEXTURE_COLOR0_TRANSPARENT` makes palette index 0 (magenta key) transparent.

| `Texture::` ID | Source | Size / format | Transparent |
|---|---|---|---|
| `textureID` (terrain) | `terrain.png` | 256×256, 256 colours | yes (alphakey) |
| `itemsTextureID` | `items.png` | 256×256, 256 | yes |
| `iconsTextureID` | `icons.png` (crosshair, hearts, armor, bubbles) | 256×256, 256 | yes |
| `skinTextureID` | `char.png` (player skin; height 32 or 64 chosen from `charBitmapLen`) | 64×32 or 64×64, 256 | no |
| `sheepTextureID` | `sheep.png` (skin rows 0–31, wool rows 32–63) | 64×64, 256 | no |
| `cartTextureID`, `boatTextureID` | `cart.png`, `boat.png` | 64×32, 256 | no |
| `cowTextureID`, `pigTextureID` | `cow.png`, `pig.png` | 64×32, 256 | no |
| `chickenTextureID` | `chicken.png` | 64×32, 256 | yes (legs) |
| zombie, skeleton, spider, spidereyes, creeper, pigzombie, ghast, ghastfire, slime, squid, wolf, wolfangry, wolftame, sign | `*.png` | 64×32, 256 | yes |
| `signFontTextureID` | **generated at boot** from `MenuFont` glyphs (4×6 per char, index = c − 32) plus the two arrow-model pieces (shaft 16×5 at (0,20), cap 5×5 at (0,26)) | 128×32, **16 colours** | yes |
| `paintingTextureID` | `PaintingTex.h` (reduced `kz.png`) | 128×128 (or 64×64 with `PAINTING_TEX_64`) | no |
| `skySunTextureID`, `skyMoonTextureID` | `SkyTex.h` | 32×32, 16 colours (512 B each) | yes |

- **VRAM is tight.** Since 1.1 the armor uses the Beta textures (`graphics/nitro/armor_<leather|iron|diamond|gold>_<1|2>.png`, loaded from NitroFS by `Texture::loadArmorTextures`, freed/reloaded with the entity textures); the old flat-coloured armor (`ArmorShape.h`) remains only as the fallback when a texture does not fit. Also because of VRAM: the held map and its parchment are flat colours (`HandAnimations`, `MapBg.h`), and the sign font and arrow share one atlas. Paintings and the sun/moon are *optional*: if they do not fit they degrade silently
  (white paintings / no sun). Never assume a new texture fits: check the return value and give the feature a fallback. Add one only after freeing another.
- Loaded once at startup: terrain, skin, items, icons (never unloaded). **Entity textures** (sun, moon, painting, sheep, cart, boat, cow, pig, chicken, all hostiles, sign, sign font — 24 IDs) are freed by `unloadEntityTextures()` while the 3D menu panorama needs 32 KB of contiguous VRAM,
  and reloaded by `reloadEntityTextures()` (sheep → cart → boat → animals → hostiles → sign font → sky → painting). **If you add an entity texture, add its ID to the `ids[]` array in `unloadEntityTextures` (and bump its size) and to the reload chain**, otherwise it leaks VRAM or stays missing after returning from the menu.

### 12.3 Texture coordinates

- Terrain/items atlas cells are 16×16 texels, addressed `TextureCell {col, row}`; texel UV = `col*16 … col*16+15.99`. Vertex texcoords are written as `GFX_TEX_COORD = TEXTURE_PACK(u, v)` with **12.4 fixed point texels** (`u*16`).
  Beta's `terrain.png` coordinate (x, y) in code comments means (column, row) in the 16×16 grid (e.g. fire = (15,1) and (15,2), portal = (14,0)).
- Models use `ModelBox` (below); `uvInset` (1/8 texel) shrinks each face to avoid bleeding, like `TexturedQuad`'s 0.1 texel.

### 12.4 Texture animation (`TextureAnim.*`, `AnimItems.*`)

Fire (cells (15,1), (15,2)) and the Nether portal (cell (14,0)) are animated by **writing into VRAM**: `TextureAnim::onVBlank()` is called right after `swiWaitForVBlank()`; every 3rd vblank (20 Hz) it switches banks A and D to `VRAM_*_LCD`, copies the next frame of a 32-frame strip onto the cell
(`TextureAnimCore::blitCell`, colours matched to the atlas palette by `buildMap`), updates the compass and clock cells in the items atlas (`AnimItems`), and switches the banks back to texture mode. Display lists are untouched because they already point at those cells.
`init()` needs `glGetTexturePointer(Texture::textureID)` to land inside `0x06800000–0x06880000`; otherwise terrain animation is disabled (compass/clock still work if the items texture is writable).
Consequence: the animated cells must exist in `terrain.png` at those coordinates and the animation data (`AnimData.h`, `AnimItemsData.h`) is generated, not hand-edited.

### 12.5 Graphics conversion (`graphics/*.grit`, Makefile)

- Atlases with transparency use `-gb -gB8 -p -gTFF00FF` (`terrain.grit`): 8-bit bitmap, palette, magenta as transparent colour (index 0). The Makefile adds `-fts` and runs `alphakey` first for terrain/items/arrows/icons.
- Full-screen menu images (e.g. `subcrafting.grit`) use `-gB16 -gb -gzl`: a 16-bit bitmap compressed with LZ77 for decompression straight into VRAM. Other menu images use 8-bit with palette (`-gB8 -p`, optionally `-gzl`).
- To add an image: PNG + `.grit` with the same base name in `graphics/`; include the generated `<name>.h`.

### 12.6 Mob models (`ModelBox.h`, `*Model.cpp`)

- `ModelBox::build()` is a port of `ModelRenderer.addBox` + `TexturedQuad`: given texture origin (tx, ty), corner (x,y,z), size (w,h,d) and inflate, it returns 6 faces × 4 vertices (float position in 1/16-block units, UV in texels). Face order: x2, x1, y1 (bottom), y2 (top), z1 (front), z2 (back).
  `vOffset` is used for the wool layer of the sheep (32 rows lower).
- Each `*Model.cpp` converts those boxes once at `init()` into a `Part { Quad quads[6]; pointX/Y/Z }` of **`s16` v16 vertices** (`position * 256`, so 1/16 block = 256) and **`s16` 12.4 texcoords** (`uv * 16`), so nothing is computed with floats per vertex at draw time.
  `mirror` reflects the vertices (left arm/leg reuse the right textures).
- Drawing a part (`drawPart`): `glPushMatrix` → `glTranslatef(point/16)` → rotations **Z, Y, X** (same order as `ModelRenderer.render`; `drawPartRot` uses Y, X, Z for the wolf's head parts) → 6 quads with `glVertex3v16` → `glPopMatrix`. This costs matrix operations per part, which is why mob drawing (`ent` in the profiler) is a known hotspot.
- `draw()` pattern (all mobs): interpolate position/yaw with `partialTick` → `glTranslatef(x, y, z)`, `glRotatef(180 − bodyYaw, Y)`, death tip-over, `glScalef(−1, −1, 1)` (the model's Y points down), `glTranslatef(0, −24/16 − 0.0078125, 0)` → bind texture → colour from `brightnessOf(lightLevel)` (`glColor3b`, red tint when hurt/dying, orange when burning) → body parts.
  Extra passes use `glPolyFmt(POLY_ALPHA(a) … POLY_ID(n))` for translucency: slime outer layer (alpha 20), spider glowing eyes (alpha from darkness), creeper white flash. Distinct `POLY_ID`s are needed so translucent layers do not cull each other.
  Burning entities call `drawFireOverlay` (stacked billboards using the animated fire cells (15,1)/(15,2) of `terrain.png`).
- Animation formulas are the original `setRotationAngles` (limb swing `cos(swing*0.6662)*1.4*amount`, etc.).
- Player model (`SteveModel`): 6 parts (head, body, 2 arms, 2 legs, all 6 faces drawn), scaled 0.9375, angles from `setAngles` (walking, riding, holding item, swing, sneaking); `tick()` runs at 20 Hz (body-yaw follow, limb amount; `main.cpp` passes zero movement while riding a boat, minecart or pig, as Beta moves the rider after the limb update, so arms and legs stay in the sitting pose); armor = flat-coloured `FlatQuad`s per material built from `ArmorShape.h` rectangles (two sets: inflate 1.0 for helmet/chest/boots, 0.5 for leggings);
  held items use `HandAnimations::renderItemThirdPerson`; sleeping and death use extra rotations.
- First-person hand (`HandAnimations`): port of `ItemRenderer`/`EntityRenderer` hand code. Per-tick state (`tick(TickInput)`): equip animation, swing (8 ticks), click timing, view-bobbing. `render(RenderInput)` draws either the arm, a 3D block (`drawBlockInHand`), an extruded 2D item (`drawItem2D`, 16 strips per side) or the map with two arms (`drawMapHeld`; 1.1: the map is one textured quad from `MapTexture` (128×128 8-bit texture with the map palette, 16 KB, or 64×64 if VRAM is short, allocated the first time a map is held, re-uploaded in the vblank when `Maps::version` changes, freed by `Texture::unloadEntityTextures`); without VRAM it falls back to the old flat strips (≤ 900 quads, 32×32 grid when needed)).
  Uses the DS hardware lights (`POLY_FORMAT_LIGHT0 | LIGHT1`) with `setupItemLights` for item shading (the only place where hardware lighting is used). `lightLevelAt(cm, x, y, z)` is the shared helper to sample light at a world position.
- Sky (`Sky.cpp`): sun/moon quads at 30 / 20 units (far plane is 40), alpha-blended with transparent colour 0 (`SKY_GLOW 0`: the sunrise glow code exists but is disabled; the DS has no additive blending nor per-vertex alpha).
- Translucent polygons (alpha < 31) do not write depth; water uses alpha 22 with `POLY_ID(22)`.

### 12.7 Mob managers (how data, AI and model connect)

- Data structs: `Animal` (`AnimalData.h`: position/motion as `double`, previous values for interpolation, yaw/bodyYaw/pitch, limb swing, size, health `HealthState hs`, path arrays up to `MAX_PATH = 64`, chicken wing/egg fields, `kind` = `KIND_COW/PIG/CHICKEN`),
  `Mob : Animal` (`HostileData.h`: `hkind` = `H_ZOMBIE … H_SQUID` (9 kinds), plus creeper, pigman, slime, ghast, wolf and squid state). `Sheep` is its own struct (`SheepAI.h`). `Arrow` and `Fireball` are separate small structs.
- AI headers (`SheepAI.h`, `AnimalAI.h`, `HostileAI.h`) are header-only code templated on a "world" adapter (`type(i,j,k)`, `light(i,j,k)`, `chunkReady(cx,cz)`); each manager defines `CMWorld`, an adapter over `ChunkManager` with a one-chunk cache (world cell i ↔ grid cell i+4; chunk = cell>>3).
  Because the physics and A\* are shared, `Mob` reuses `AnimalAI` functions.
- **`SheepManager` is the facade used by `main.cpp`** and fans out to `AnimalManager` and `HostileManager`. Mob indices are partitioned: `0 … MAX_SHEEP-1` = sheep, `ANIMAL_BASE …` = animals, `HOSTILE_BASE …` = hostiles (`pick`, `attack`, `anchor`, `pull`, `interact`, `shear`, `milk`, `saddle`, `mount`, `dye` dispatch by range).
  API: `clear(seed)`, `setActive(bool)` (animals only in the overworld; hostiles run in both dimensions, with `setNether`), `tick(cm, px, py, pz, playerAlive)`, `draw(cm, partialTick)`, `setCamera`, `popDrop`, `explosionDamage`, `lightning`, `collectBoxes`, `overlapsBlock`, `pushWithPlayer`, `count`.
- Sheep spawning: a 15–25 s timer (`300 + nextInt(200)` ticks) tries `findSpawn`, then adds a herd of up to 4 (`packSpot`); mobs farther than the 9-chunk neighbourhood despawn instantly; mobs with broken coordinates are removed; if no mob exists for 60 s the RNG and timer are reset (self-repair).
  All bodies push each other through `MobBodies::collide` after every tick. `Partial::mobWalked` lets mobs trample farmland.
- Drops go through small ring queues (`DROP_QUEUE = 8`) that `main.cpp` drains with `popDrop`.

### 12.1 Texture packs
- Location: `/mcdsefiles/texturepacks/<name>.zip` (as in the Beta: the zip is not extracted) or an extracted folder. Valid only with `pack.txt`, `terrain.png` and `gui/items.png` at the root; otherwise it is not listed. The title is the first line of `pack.txt` (29 characters max). Used (table `SLOTS` in `TexturePack.cpp`; required: `terrain.png`, `gui/items.png`; the rest is optional and keeps the built-in texture when missing or unreadable): `gui/icons.png` (top-left 128x32 crop), `item/sign.png`, `item/cart.png`, `item/boat.png`, `mob/` pig, cow, chicken, sheep + sheep_fur (stacked into our 64x64 sheep), zombie, skeleton, spider, spider_eyes, creeper, pigzombie, ghast, ghast_fire, slime, squid, wolf, wolf_angry, wolf_tame (larger HD files are averaged down, e.g. a 128x64 ghast), `armor/cloth|iron|diamond|gold_1|2.png` (1.1: into `Texture::armorBitmap/armorPal`, 20 KB of RAM filled from NitroFS at boot by `Texture::initArmorData` before `TexturePack::boot`), and, if present, `misc/grasscolor.png` / `misc/foliagecolor.png` (biome tint: sampled into the 33x33 tables of `ColorMaps`, which then point to a 6.5 KB block that only exists while such a pack is active; `ColorMaps::setCustom` / `useDefault`). The cache stores every slot (bitmap + palette, in `SLOTS` order) and then the tables (`CACHE_VERSION` 5; 1.1 slots: armor, `mob/saddle.png`; `pack.png` is read for the list thumbnail only). When a pack is converted, everything is first restored from `default.bin`, so textures the pack lacks are the built-in ones and not the previous pack's. Entity textures are refreshed with `Texture::refreshEntityTextures()` (in the main menu they are unloaded anyway and reload from the new bitmaps).
- `PNG -> DS`: `PackImage::decodePng` streams the PNG row by row (own inflate, 32 KB window) into a 256x256 RGB15 buffer (alpha < 128 = transparent); 512 and 1024 px packs (32x, 64x) are box-filtered down to 16x. `PackImage::quantize` makes the 256-colour palette by median cut (index 0 = magenta, transparent, like grit `-gT FF00FF`). Zip entries are inflated to memory first (2 MB limit per PNG). Conversion runs only in the main menu (free heap) or at boot; peak about 128 KB + the PNG + 64 KB.
- **No extra RAM**: the pack is written over the grit arrays in main RAM (`terrainBitmap`, `terrainPal`, `itemsBitmap`, `itemsPal` are cast away from const). Everything that reads them (hotbar, inventory, crafting, chests, furnace, `TextureAnim`, `AnimItems`) picks up the pack with no changes. VRAM is refreshed in place (`TexturePack.cpp: upload`, texels through the LCD-mapped banks A/D like `TextureAnim`, palette with `glColorTableEXT`), then `TextureAnim::init()` and `AnimItems::init()` rebuild their colour maps.
- Files: `/mcdsefiles/texturepack.txt` = selected pack name (missing = Default). `/mcdsefiles/cache/<name>.bin` = converted atlases (header `MTP1`, version, source size/date signature; rebuilt when the zip or PNGs change or `CACHE_VERSION` is bumped). `/mcdsefiles/cache/default.bin` = copy of the built-in atlases, written at boot while they are untouched (signature = checksum of the built-in arrays, so a new build rewrites it); Default is restored from it without restarting.
- Killswitch (`TexturePack::boot`, after `AnimItems::init` in `main.cpp`): if the selected pack is gone, incomplete or fails to load, or `/mcdsefiles/cache/converting` is still there (a conversion was cut off), the game falls back to Default and clears the selection.

### 12.2 Skins
- `Skins.*`: same design as texture packs, for `char.png` only (`charBitmap` / `charPal`, 64x64, 8 bits). Files: `/mcdsefiles/skins/<name>.png`, selection `/mcdsefiles/skin.txt`, cache `/mcdsefiles/skinscache/<name>.bin` (header `MSK1`), original in `/mcdsefiles/skinscache/default.bin`, killswitch marker `/mcdsefiles/skinscache/converting`.
- Accepted sizes: 64x32 (classic) and 64x64 (modern), or 2x/4x/8x of those (averaged down). A classic skin fills the top half and leaves the bottom transparent; `SteveModel` uses only the classic (top half) UVs and draws no hat layer.
- `Skins::boot()` runs just before `Texture::loadSkinAtlas()` (the texture is then uploaded from the new bitmap); from the menu, `TexturePack::uploadTexture` refreshes it in VRAM (it also serves the first-person arm). The list UI is `TexturePackMenu::open(true)` behind the main menu's Skins button.

---

## 13. Audio
- Jukebox records: `Music::playRecord("13" | "cat", ...)` from `Partial::jukeboxInsert` (13.mus / cat.mus, SD first then NitroFS). A record uses the same channel/ring as the background music: it cuts the current track and stops the background wait (`s_waiting = false`); when it ends or is ejected (`Partial::jukeboxEject` -> `Music::stopRecordAt`), `finishTrack()` draws a new wait. Volume falls off linearly to 0 at 64 blocks and is panned from `Music::setListener` (called each frame by `main.cpp`, which also stops the record if the loaded jukebox cell is gone, e.g. TNT). Records play with music off, but not with sound off.

- Clips are 8-bit signed mono PCM arrays in `SoundData.h` (indexed by the `SoundId` enum and the `SOUND_CLIPS` table, with sample rate per clip). Extra ambience (rain, thunder) in `SoundAmbient.h`.
- Groups: grass, wood, stone, sand, gravel, snow (step sounds; break/place use the same set for sand/gravel/snow because the dig clips are missing). `Sound::groupOf(BlockType)` maps blocks to groups
  (note: dirt, clay and farmland use gravel, as in Beta).
- **Music** (`Music.cpp`): files `/mcdsefiles/music/<name>.mus` (calm1-3, hal1-4, nuance1-2, piano1-3), made by `tools/mkmusic.py` from the Beta `.ogg` files. They are built into the `.nds` through NitroFS (`nitrofiles/music/` in the repo, `NITRO` in the Makefile, `nitroFSInit` in `main.cpp` after `fatInitDefault`), read as `nitro:/music/<name>.mus`; a file with the same name in `/mcdsefiles/music/` on the SD is tried first and overrides it. Format: 512-byte header (`"MUS1"`, u16 rate = 8000, u16 block bytes = 512, u32 block count, u32 sample count) then IMA-ADPCM mono blocks of 512 bytes (1017 samples each, WAV style; decoder rounding matches ffmpeg's `adpcm_ima_wav`), so every block is one SD sector.
  Playback: `update()` decodes **one block per frame at most** into an 8 KB 16-bit ring (`RING_SAMPLES = 4096`) played by one looping hardware channel (`soundPlaySample(..., loop=true)`). The ARM9 cannot read the channel position, so it is estimated from a free-running 32-bit timer (timers 0 and 1 in cascade; the profiler owns 2 and 3) using `TICKS_PER_SAMPLE = 2 * (0x1000000 / rate)`, which is what libnds really programs; `MARGIN` covers the estimate error. On underrun (long frame, loading) the ring is refilled and the channel restarted. The pause before each track (after entering a world and between tracks) is `Options::musicWait`: 0 fast = 5-15 s, 1 normal = 5-10 min (default), 2 long = 10-20 min (Beta's `SoundManager` gap); changing it in the menu redraws the pending wait. Plays only in `STATE_PLAYING`, stops when `Options::sound` or `Options::music` is off or the game leaves the world.
  Loudness: `mkmusic.py` normalises every track (average -24 dB, peaks <= -1 dB, max +18 dB gain) because the Beta tracks differ by ~25 dB. `Options::musicVolume` (Options -> sound & music -> music volume) sets the hardware volume up to 100 %; 150 % and 200 % keep the hardware at 127 and multiply the decoded samples in `Music.cpp` (Q8 gain with clamping; applies to blocks decoded after the change, i.e. within ~0.5 s).
  Do not use timers 0/1 elsewhere, and do not add `fopen` calls for music inside the frame (the file is opened once per track).
- `Options::sound` off disables sound effects and music.
- To add a sound: convert the OGG to 8-bit mono (11025 or 8000 Hz), append the array to `SoundData.h`, add an entry to `SOUND_CLIPS`, add an enum value **before** `S_COUNT`, and add a function in `Sound.cpp`.
  Beware: `playClip` has a per-clip "not twice within 3 frames" filter keyed on the frame counter that only advances while playing; UI sounds bypass it.

---

## 14. Persistence

### SD card layout

```
/mcdsefiles/
├── options.dat            "MCO1" + 37 bytes of options (see below)
├── username.txt           1.2: the local multiplayer username
├── music/                 *.mus that replace the built-in tracks (optional)
├── controlsprofile.dat    "MCK1" + 2 profiles × 13 actions × u16 (little endian)
├── spikes.txt             optional profiler log
├── skins/                 player skins (.png), see §12.2
├── skin.txt               selected skin (missing = Default)
├── skinscache/            converted skins (<name>.bin) and default.bin
├── texturepacks/          Beta texture packs (.zip or folder), see §12.1
├── texturepack.txt        selected texture pack (missing = Default)
├── cache/                 converted texture packs (<name>.bin) and default.bin
└── worlds/
    ├── .guestworld/       1.2: scratch folder while playing as a guest of local multiplayer (wiped each time, nothing kept)
    ├── world1 … worldN/   saved worlds (or .tempworld while a new world has never been saved)
    │   ├── meta.dat        player position/inventory/spawn/time/armor, terrain generator version …
    │   ├── name.dat        world name
    │   ├── dim.dat bed.dat health.dat portals.dat   (portals.dat: portals used, per dimension, for linking — PortalLinks.cpp)
    │   ├── furnaces.dat chests.dat carts.dat boats.dat paintings.dat signs.dat wolves.dat notes.dat maps.dat minimap.dat
    │   ├── mc_chunk_<x>_<z>.dat   modified chunks only
    │   ├── players/<name>.dat     1.2: each local multiplayer guest (inventory, health, OP, position; §19)
    │   └── DIM-1/          Nether (same set of files)
```

`WorldSave` tracks the active folder. New worlds start in `.tempworld` and are renamed to `worldN` at first save; an existing world is played in place. On boot `recoverInterruptedSession()`
restores or discards a leftover `.tempworld`. Deleting a world removes subfolders too (FAT `remove()` doesn't delete non-empty folders).

### `options.dat` layout (43 bytes; older files are shorter and missing fields keep defaults)

| Byte | Field | Notes |
|---|---|---|
| 0–3 | `"MCO1"` | magic |
| 4 | debugLargeChest | |
| 5 | chunkMode | 0 fast, 1 ds, 2 dsi (forced to 1 on plain DS when loading) |
| 6 | seedMode | 0 random, 1 custom |
| 7 | customSeedSet | |
| 8–11 | customSeed | u32 little endian |
| 12 | controlMode | 0 normal, 1 xyba |
| 13 | autoJump | |
| 14 | clockCompassInvUpdate | |
| 15 | particles | |
| 16 | sound | |
| 17 | inventoryMap | **stored inverted** (1 = disabled) so old files default to enabled |
| 18 | debugScreenOptions | |
| 19 | difficulty | 0–3 |
| 20 | renderQuality | 1.1: 0 max (default), 1 intelligent. 1.0.x files: 0 high → max, 1 balanced / 2 fast → intelligent |
| 21 | spikeLog | |
| 22 | debugCoordsOnly | |
| 23 | oldMobSpawnLimit | 1 = original (pre-RC1) mob limits; 0 (default) = half. See `MobCull.h` for draw culling and far-AI throttling |
| 24 | terrainChoice | 1.2 (was oldTerrainGenerator 0/1): generator of NEW worlds, World Type button of Create New World (remembered): 0 Standard (`CURRENT_TERRAIN_GEN`, default), 1 Retro (version 0, plateaus), 2 Instant (`TERRAIN_INSTANT` = 3), 3 Superflat (`TERRAIN_SUPERFLAT` = 4). Saved worlds always keep their own (see §7.7) |
| 25 | music | background music on/off (default on; older files without this byte keep it on) |
| 26 | *(reserved)* | was `fastMusic` in a test build; written as 0, ignored on load |
| 27 | musicVolume | 0..5 = 25, 50, 75, 100, 150, 200 % (default 3; values > 5 load as 3) |
| 28 | musicWait | 0 fast (5-15 s), 1 normal (5-10 min), 2 long (10-20 min); default 1; values > 2 load as 1 |
| 29 | lookSensitivity | 1.1: 1..20 = 10..200 % camera speed (touch zone and xyba look buttons alike); default 10 = 100 % (the 1.0.2 speed); other values load as 10 |
| 30 | guiScale | 1.1: hearts/armor/bubbles icon size: 0 = 9 px (scale 1), 2 = 12 px (scale 2), 3 = 15 px (scale 3), 1 = 18 px (default, the 1.0.x size) |
| 32 | fog | 1.1: distance fog on (default) / off |
| 34 | fps60 | 1.1 debug option: 3D every vblank (every 2 while a chunk of the 3 × 3 around the player is not drawable); default off |
| 37 | noDamage | 1.1 debug menu: no damage at any difficulty (pseudo-creative forces it); default off |
| 38 | fpsCoords | 1.1 debug menu: the F3 text (fps and coordinates) on the top screen; default off |
| 39 | keepInventory | 1.1.1 debug option / debug menu: on death nothing is dropped (`main.cpp`, the death block); default off |
| 40 | mcpeTouch | 1.1.1 Controls: Pocket Edition touch zone (`McpeTouch.h`: hold 400 ms breaks, tap places). 1.1.2: both modes (xyba: the touch zone looks instead of jumping; turning it on binds Jump to SELECT if Jump had no button); default off |
| 36 | minimap | 1.1: the map of the surroundings in the touch zone (`Minimap.cpp`); default on. While on, the map item stays blank |
| 35 | pseudoCreative | 1.1 debug option: flying, no damage, nothing used up, quick breaking without drops, Throw deletes; default off |
| 33 | lodWalls | 1.1: far-terrain walls: 0 one texture per block (default), 1 stretched, 2 off (in max: no far terrain at all, the dsi draw distance may then reach the whole render distance; in intelligent: LOD tops without walls); changing it rebuilds the LOD lists at once (`lodWallsBuilt`) |
| 31 | frameRate30 | 1.1: 1 = 3D drawn every 2 vblanks (30 fps, default), 0 = every 3 (20 fps, as 1.0.x); the logic is always 20 Hz |
| 41 | viewBobbing | 1.2 Video Settings (GameSettings.viewBobbing): `HandAnimations::applyViewBobbing` returns at once when off (camera and hand); default on |
| 42 | lrJump | 1.2 debug option, experimental: L + R held together in game = jump (`main.cpp` strips L/R from the keys and calls `Controls::setForcedJump`, `gameHeld` adds KEY_A); default off |

**To add an option:** add the field to `Options::Data` (+ comment), set the default in `Options::load()`, read it with an `n >= <size>` guard, write it in `Options::save()` and bump the buffer size in both places,
then add an id in `SettingsMenu.cpp` (a grid slot in `build`, its label in `refreshButton`, its change in `change`, optionally a `hintFor` text). Always append the byte at the end.

### Settings UI map (`SettingsMenu.cpp`)

1.1, BetaGui screens in the layout of GuiOptions / GuiVideoSettings / GuiControls: a two-column grid of 124-wide buttons (x W/2−126 and W/2+2, rows 24 apart from y 24), Done (200 wide) at H−28. Every button has one id (`O_*`, `V_*`, `G_*`, `D_*`, `C_*`); `refreshButton` writes its label from `Options` (Beta `getKeyBinding` style, "Name: VALUE"), `change(id, dir, wrap)` changes the option and saves.
- **Options:** Music (slider: OFF, 25 … 200 %) | Sound; Sensitivity (slider, 10–200 %, "*yawn*" / "HYPERSPEED!!!" at the ends) | Difficulty; Music Wait | Auto Jump; then Video Settings… | Controls…, Game Settings… | Debug Options….
- **Video Settings:** Chunk Mode, Render (Max / Smart), LOD Walls, Fog, Frame Rate (disabled while 60 FPS is on), GUI Scale (Small / Normal / Large / Auto = values 0, 2, 3, 1), Particles, View Bobbing (1.2).
- **Game Settings:** Default Seed, Custom Seed (numeric `TextKeyboard`), Live Icons (`clockCompassInvUpdate`), Inventory Map.
- **Debug Options:** Debug Chests, Spikes Log, Debug Info, Old Mob Limit, 60 FPS, Pseudo-Creative, Keep Inventory, L+R Jump (1.2). (Old Terrain became the World Type button of Create New World in 1.2.)
- **Controls:** Mode | Reset Profile (18 high), then the 13 actions as 44×16 key buttons with the name to their right (GuiControls), 18 apart; A on a key waits for the new button ("> X <"), a touch cancels.
- Under the Video / Game / Debug grids, the explanation of the selected (pad) or last touched option (`hintFor`).
- Input: touch = forward (a slider follows the stylus: `BetaGui::sliderValueAt`), A = forward (sliders one step, wrapping), L / R = back / forward, B = back. `BetaGui::Button` kind 2 is the slider (`value`, `steps`; drawn by `drawSlider` like GuiSlider: dark button, 8-px knob from the normal texture's ends); buttons lower than 20 px draw the texture's top and bottom rows.

---

## 15. Recipes for common tasks

- **New mob:** (1) add a kind constant (`H_*` in `HostileData.h` or `KIND_*` in `AnimalData.h`; keep `*_COUNT` updated) and any state fields; (2) AI in the matching `*AI.h` (copy the closest mob; use the `CMWorld` adapter interface); (3) register spawn/despawn/drops/attack in `HostileManager`/`AnimalManager` (the `SheepManager` facade forwards by index range); (4) model: `Part`s built with `ModelBox::build` in `init()`, drawn in `HostileModel::draw`/`AnimalModel::draw` following §12.6; (5) texture 64×32: add the `graphics/<name>.png`+`.grit`, an ID in `Texture.h/.cpp`, a loader call in `loadHostileAtlases`/`loadAnimalAtlases`, **and** the ID in `unloadEntityTextures` (§12.2) — check it fits in VRAM; (6) sounds, spawn rules and cap, health/hurt/death, drops, a `PROFSTEP`. Mobs are not saved.
- **New block with behaviour:** first check the enum is full (§8: only `SPARE_ITEM` is free), then enum + tables, then hook into `Chunk::placeBlockAt`/`breakBlockAt`, block-update dispatch, and the relevant manager (`Liquid`, `Redstone`, `PartialBlocks`, …).
- **New texture:** put a PNG + `.grit` in `graphics/`; use `-gB8 -p` (or 16 colours) and check VRAM; add a loader in `Texture.cpp` and an ID in `Texture.h`; add to `unloadEntityTextures` if it can be freed for the menu.
- **New screen/menu:** follow `PauseScreen`/`GameOverScreen` (image + hit rectangles measured on the PNG) and add click sounds.
- **Change generation:** must stay deterministic and incremental; add a named `PROFSTEP`; test that a chunk generated at different times is identical.
- **Performance regression:** ask for `spikes.txt`, identify the step, apply §11.

---

## 16. Known differences from Beta 1.7.3 (deliberate)

8×8 chunks and short view distance (everything scaled); simplified 2D-noise Nether terrain; animals/hostiles not saved; a reduced sound set (background music is optional: it needs the `.mus` files on the SD card); no stars or sunrise glow
(sun/moon only in ds/dsi); leaves don't attenuate light (water/ice do); the map is carried in the hotbar (Legacy-style) instead of on the bottom screen; capped A\* pathfinding; reduced-size painting texture; simplified water-surface height.
See `README.md` for the user-facing version of this list.

---

## 17. Debugging checklist

- Crash on boot / link error `lma9`: RAM overflow. Look at new static arrays; move code to `-Os`; shrink tables.
- Textures black/missing: VRAM didn't fit (`glTexImage2D` returned 0); check load order and the unload list.
- Missing block faces: stale `occupancy`/`faceCache`; check that every edit path updates them and marks the display list dirty.
- Slivers/flicker only on real hardware: too many polygons/vertices; look at `vertBudget`, band culling, the debug screen's `underflow/overflow`. The GPU drops what is sent after its limit, so what must never vanish is drawn before the terrain (`main.cpp`: the hand, the HUD, the crosshair, in third person the player model, then the mobs, minecarts and boats, which `MobCull::visible` stops drawing once 3000 vertices / 1000 polygons are used, so the terrain keeps the rest), and optional extras last (the player's flames in third person).
- Stutter: read `spikes.txt`; find the step; split or budget it.
- Mobs vanish/teleport after a reload: managers delete mobs whose chunk unloads; the chunk-mode reload path deliberately keeps them.
- Save problems: the chunk file name must be consistent between save and load; per-world files are written by the save routine in `main.cpp` (`SELECT`/quit paths) and read in `startWorld`.

---

## 18. Credits and license

Code written by Claude (Anthropic) under the direction of JohanGCX, who also designed and implemented the menus exclusive to this port. Community contributions: **figuidos** (https://www.youtube.com/@figuidos) — chunk lookup and ITCM optimizations, DSi terrain caches, the normalized terrain generator (version 1), the DSi clock boost, the background music streaming (`Music.cpp`, `ImaAdpcm.h`, `tools/mkmusic.py`), the sound & music submenu, the game icon (`tools/mkicon.py`) and the sleeping suffocation fix. Game logic reference: the decompiled Beta 1.7.3 by PeytonPlayz595 (Eaglercraft).
*Minecraft* and its assets belong to Mojang Studios. Source code is MIT licensed (see `LICENSE`); game assets are not covered by that license.

---

## 19. Local multiplayer (1.2)

Two consoles over the DS local wireless (BlocksDS DSWiFi local mode, no router). `ROADMAP-MULTIPLAYER.md` has the design decisions and
the history of each phase; this is how it works now.

**Roles.** The **host** plays its own world and owns everything in it: blocks, liquids, redstone, pistons, random ticks, chests,
dispensers, furnaces, dropped items, mobs, time, weather and saving. The **guest** generates terrain from the same seed and terrain
generator (both are deterministic, that is what makes it cheap), moves its own player, and sends what it does to the host. The guest
saves nothing (`ChunkManager::s_noSaves`, `WorldSave::beginSessionGuest` -> `.guestworld`). `Mp::isHost()` / `Mp::isGuest()` /
`Mp::active()` / `Mp::guestPresent()` guard the code paths in `main.cpp`; the guest skips liquids, redstone, pistons, furnace ticks,
spawners and the mob AI (its managers hold puppets).

**Link (`Net`).** One 128-byte CMD (host) / REPLY (guest) frame each way per main-loop iteration: a packed header, the sender's latest
state (lossy, latest wins) and as many reliable messages as fit (go-back-N, ordered, at most `MSG_MAX` = 72 B each). 2 s without a frame =
disconnected. Host -> guest only: the **bulk stream** (chunk data, DATA frames of 480 B, acknowledged by byte offset, 4 KB rings) and
**snapshots** (one unacknowledged DATA frame, latest wins: dropped items and mobs, 10 Hz alternating). Handshake: protocol version +
username; refusals: name taken, full, other version. Bump `Net::PROTOCOL_VERSION` whenever a message or the state changes.

**Player state (`PState`, 30 B, both directions).** Dimension, flags (`PF_SNEAK, PF_LOADING, PF_HURT, PF_DEAD, PF_ASLEEP, PF_RIDING,
PF_KEEPINV` (host's Keep Inventory), `PF_PORTAL` (waiting in a portal)), held item, position (the eyes), yaw/pitch ×64, world time
(host), swing, armor (4 bits per piece), rain/thunder (host, 0..255). `pad`: bits 0-2 bed direction + 1, bit 3 this console is a DSi,
bit 4 (host) dsi chunk mode, bit 5 (host) the guest window is active (no tether), bit 6 (host) fast chunk mode, bit 7 waiting to respawn.
`Mp::remote()` gives the other player (same dimension), `Mp::partner()` in any dimension, `Mp::remoteSmoothed()` for drawing.

**Reliable messages** (`Multiplayer.cpp`, `M_*`): 1 WORLD (host -> guest on join: seed, generator, dimension, time, spawn, where the guest
appears), 2 BLOCKS (changed cells: type + metadata, both ways), 3 CHECK (guest: checksum of every chunk it finishes; the host answers with
the whole chunk through the bulk stream when its own differs or is saved), 4 BYE, 5 HIT (PvP and mob hits to the guest: damage, source,
knockback, flags mob / explosion), 6 DROP (guest -> host: what it threw), 7 PICKUP / 8 GIVE (items), 9-12 CONT_REQ / DATA / CLOSE /
BREAK (chests and dispensers: contents on open, slot changes both ways while open, the host spills a container the guest breaks),
13 MOB_HIT (guest hits a mob), 14 INV / 15 INV_END (guest inventory + health, both ways), 16 BOLT (lightning), 17 FURN_REQ / 18 FURN
(furnace slots + progress while the guest has it open), 19 MOB_USE / 20 MOB_RESULT (saddle, shears, dye, bucket, wolf items: done by
the host, the guest uses up the item), 21 OP / 22 OP_REQ (guest's Rain / Time with OP), 23 RIDE (the pig the guest rides),
24 TRAVEL (host went through a portal with the guest).

**Blocks.** `Chunk::s_editHook` reports every change of a complete chunk outside generation. The host applies the guest's cells with
`ChunkManager::applyCell(..., notify=true)` (neighbours react, not echoed back); the guest applies the host's quietly
(`Chunk::s_quietRemote`). A chunk that arrives whole goes through `Chunk::remoteDataApplied` (light, occupancy, faces) and the guest
replays the host events it logged since its check. Live cell events only go to chunks inside the guest's window (`WorldConfig::viewRadius()`
around it); the rest is caught by the checks when the guest loads them.

**Distance: the guest window.** A host allocates its chunk pool with room for a second window (`ChunkManager::s_guestWindow`, set by
`Mp::beginHost`): each frame `main.cpp` calls `setGuestCenter(on, x, z)`, and the chunks around the guest are loaded, generated,
simulated (random ticks too) and saved there, but get no display lists (`setInWindow` is only the host's window). A DSi host uses the
normal modes (ds; dsi when the guest is also a DSi: about 197 chunks, ~6 MB); a DS host plays in the **fast** mode (3 × 3) for both,
9 + 9 + 7 chunks, less than one ds window. The chunk mode is the shared preset (`Options::beginPreset`, Video Settings greys it);
render, LOD walls and fog are each player's own. `MobCull::second()` is the guest as a second anchor: mobs spawn around either player
(alternating, `MobCull::spawnCentre`), despawn only far from both and run at full rate near either. The 12-block tether (`Mp::TETHER`)
only applies when no guest window exists.

**Mobs (`MobSync`).** The host exports the mobs within 48 blocks of the guest (`View`: index, kind, position 1/32, angles, hurt / fire,
death time, two kind-specific bytes) in a snapshot; the guest writes them into its managers' arrays as puppets (global index: 0-1 sheep,
2-7 animals, 8-23 hostiles, the `SheepManager` numbering) and `MobSync::puppetTick` interpolates and animates them, so picking, drawing
and riding work unchanged. Hostiles target the nearer player (`HostileManager::setGuest`); hits on the guest go back as `M_HIT`.

**Rules.** Sleep: the night passes only with both fully asleep (`Mp::allAsleep`). Portals: a player who stood in one long enough waits
(invulnerable, `mpPortalReady`) until the other does too; then the host travels and sends `M_TRAVEL`; the guest loads the dimension and
appears where the host arrived (`mpFollowHost`). Leaving the Nether alone is allowed when the other player is dead there. Death in the
Nether: Respawn waits (`GameOverScreen::setWaiting`) until the other player is out of the Nether, gone or also waiting; a dead host's
window follows its guest. `Mp` clears its per-dimension state on any dimension change (`dimensionChanged`: the chunk being decoded is
dropped, the pool reuses addresses). The pause menu does not freeze a shared world. OP (`Mp::setGuestOp`, host debug menu): the guest's
`Options::beginGuestRules` keeps No Damage / Pseudo-Creative off unless OP, Keep Inventory is the host's; `options.dat` keeps the
player's own values (`Options::save` writes them).

**Guest data.** `<world>/players/<name>.dat`: `'MPLY'`, version 1, `Mp::PlayerData` (40 slots type / count / durability, health), then
appended later (older files end earlier): OP byte, then `GuestPos {valid, dim, x, y, z, yaw}` (not kept when the guest left dead). Written
when the guest leaves and on the host's Save; read on join (inventory sent to the guest, the position put in `M_WORLD` if it is in the
host's dimension, otherwise the guest appears next to the host).

**3-4 players (DSi host, `Net::multi`).** *Players: 2-4* (`LocalMultiplayerMenu::maxGuests`, only on a DSi) -> `Net::hostBegin(..., maxGuests)`;
the beacon's game id bit 7 marks a multi game. Link: the CMD carries every player's state (slot 0 host, 1..3 guests, relayed by the host);
the REPLY is the 2-player frame; host -> guest messages and bulk bytes go in one DOWN DATA frame per guest per iteration (at most 2 with
bulk bytes per iteration; budget from tools/nifitest v4). `Net::selectGuest(g)` makes the 2-player host functions work on guest g, so
`Mp::update` runs the host code (`updateBody`) once per guest with that guest's context (`Ctx`: its `Data`, state, name, OP, ride...)
selected; context 0 stays selected between updates. Block changes go to every guest's table (`editHook`), lightning to all, snapshots are
staggered, `M_PLAYERS` (25) gives the guests each other's names, a guest's PvP hit on another guest goes through the host
(`MHit.pad` = target slot). Main-facing APIs take a guest index (`guestAt`, `guestPresentAt`, `guestOpAt`, `setGuestOpAt`, `guestNameAt`,
`guestRideAt`, `sendMobHitToGuestAt`, `othersIn`) or iterate every context (`popMobUse`, `popContainerBreak`, `popWorldRequest`);
`remoteCount/remoteAt/remoteMovedAt` draw up to 3 other players (SteveModel slots 1-3). `HostileManager::setGuestAt(k)` (nearest player is
the target), `AnimalManager::setGuestRidingAt(k)`, `ChunkManager::s_guestWindows` / `setGuestCenterAt(k)` (one ds window per guest: the
pool is 25 + 3 + 3 x 25 chunks) and `MobCull::anchorAt(k)`. Everyone plays in the ds chunk mode. Rules: `Mp::othersIn(dim)` counts the
others there (alive / ready in a portal / dead / waiting); a guest still joining counts as not ready; a living guest in another
dimension than its living host follows it after 2 s (safety net, also in the 2-player mode).

**Adding a synced feature** (the pattern every phase followed): decide who owns it (almost always the host); the host simulates and sends
the result (a message for events, the state or a snapshot for things that move); the guest shows it and sends requests instead of
changing it; add the message kind at the end of the `M_*` enum, check its length and dimension on receipt, keep it ≤ `MSG_MAX`; guard
the guest's own simulation off; and test with two melonDS instances and on real hardware (packet loss is higher there).
