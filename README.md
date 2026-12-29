<div align="center">

<img src="gamelogo.png" alt="Minecraft: Nintendo DS Edition" width="720">

# Minecraft: Nintendo DS Edition
### Eaglercraft Beta 1.7.3 — Nintendo DS Port

A from-scratch port of Minecraft Beta 1.7.3 to the Nintendo DS, written in C++ with BlocksDS / libnds.

![Platform](https://img.shields.io/badge/platform-Nintendo%20DS%20%2F%20DSi-red)
![Toolchain](https://img.shields.io/badge/toolchain-BlocksDS%20%2B%20libnds-blue)
![License](https://img.shields.io/badge/license-MIT-green)
![Status](https://img.shields.io/badge/version-1.2.2-brightgreen)

</div>

---

## About

**Minecraft: Nintendo DS Edition** is an adaptation (a semi-port) of everything that
[Eaglercraft Beta 1.7.3](https://github.com/PeytonPlayz595/Beta-1.7.3) brings, rebuilt for the
Nintendo DS family. It is not a wrapper or an emulator layer: the game is a native ARM9 program with its own
world generator, lighting engine, fluid simulation, mob AI, redstone, save system and menus,
all written to fit a console with **4 MB of RAM, no FPU, and a geometry engine capped at roughly 2,000
polygons per frame**.

The goal is to follow Beta 1.7.3 behaviour as closely as the hardware allows. Wherever the original
Java code could be consulted (via the decompiled Eaglercraft sources), the logic was ported from it rather than guessed,
and wherever the DS could not keep up, the deviation is deliberate and documented in
[Known differences](#known-differences-from-beta-173).

> **Status:** 1.2.2 (fixes for 1.2: multiplayer, and stutter on a DSi started from TWiLight Menu++, see [CHANGELOG.md](CHANGELOG.md)). The game is feature-complete for what the hardware can carry and has been tested on
> emulators and real hardware. 1.2 brings **local multiplayer** (up to 4 players with a DSi as host), new world types and many
> quality-of-life additions (see [What's new in 1.2](#whats-new-in-12)); 1.1 brought 30 FPS, a longer view distance, faster world
> generation and the original Beta 1.7.3 menus (see [What's new in 1.1](#whats-new-in-11)). Every change is listed in
> [CHANGELOG.md](CHANGELOG.md). Bug reports are very welcome.

## What's new in 1.2

- **Local multiplayer** over the DS local wireless, no router: two consoles in any combination, or **up to 4 players with a DSi as host**.
  The host's world is shared (blocks, redstone, chests, furnaces, mobs, time and weather), the players can go anywhere, sleep and travel
  through portals together, and only the host saves (the guests' inventories are kept in the host's world). See [Local multiplayer](#local-multiplayer)
- **World types** on Create New World: *Standard*, *Instant* (made to generate as fast as possible, with every Beta biome), *Superflat* and
  *Retro* (the original terrain)
- **Portal linking** as in the Beta: coming back from the Nether takes you to the portal you used, instead of building a new one nearby
- **Player arrows on the maps** in multiplayer: the host in white, players 2, 3 and 4 in blue, red and green
- **Inventory**: your character in 3D on the top screen, item and recipe names, and **L** (one item) / **R** (half a stack) to split
  stacks in the inventory, chests, dispensers and furnaces (tapping the same slot again keeps taking)
- **Menus**: music on the title screen, held D-pad keys repeat (the chest grid wraps around), *Save game* in the pause menu shows whether
  it worked and greys out after saving, and *Quit to title* asks before leaving an unsaved world
- **View Bobbing** option, and fixes to lighting (sealed rooms are dark again), far terrain (no more missing chunks in `dsi` + *Max*)
  and animated textures during world generation
- The game is now built with **BlocksDS** (needed for the local wireless)

## What's new in 1.1

- **30 FPS.** The 3D is drawn every 2 frames instead of 3 (*Options → Video Settings → Frame Rate*); the game logic still runs at 20 ticks per second like the Beta.
  An experimental 60 FPS mode for the DSi is in *Debug Options*
- **Longer view distance.** Far terrain is drawn as a cheap level of detail with walls, the `dsi` mode reaches further, the chunk mode changes without reloading the
  world, and fog and render detail (*Max* / *Smart*) are options
- **World generation about three times faster.** New worlds use terrain generator 2 (the 1.0.2 terrain, caves and ores computed in integers). Worlds from 1.0.x keep
  their own generator and also generate faster
- **The original Beta 1.7.3 menus** on the touch screen, with the Beta font, buttons and dirt background: title menu, world list (scrolling, date of the last
  game, Rename, Delete confirmation), Create New World, Options with sliders, Video Settings, Controls, pause, game over, texture packs with thumbnails, a skins
  screen with a preview and the "Building terrain" loading screen. Everything works with the stylus or with the D-pad and A
- **Armor** is drawn with its real textures (texture packs included), and a **pumpkin** can be worn on the head, with the Beta's blurred view through it
- **Instant 2D screens:** no flicker or black bars, and the hotbar, inventory, chests, furnace and crafting no longer stall the game. The full-screen
  images now live inside the `.nds` (NitroFS), which frees about 400 KB of RAM
- New options: look sensitivity, GUI scale for the hearts, armor and air bubbles, fog, frame rate, and a *Pseudo-Creative* debug mode (flying, no damage,
  nothing is used up)
- Worlds from 1.0.x load and play as before

## Features

**World**
- Deterministic, chunked terrain (8 × 128 × 8 chunks) with normalized Perlin (fBm) relief, biomes (ocean, desert, forest, taiga, plains), trees (including
  the big oak and spruce shapes), cacti, dead bushes, flowers and tall grass
- Caves, bedrock floor, ore veins (coal, iron, gold, diamond, redstone, lapis), lakes, springs and dungeons with mob spawners
- The **Nether**: obsidian portals, a separate dimension with its own terrain, lava seas and a portal-linked 8:1 coordinate scale
- Day/night cycle, weather (rain, snow, thunderstorms and lightning), clouds, and a sun and moon in the sky (DS and DSi chunk modes)
- Beta-style fluids: flowing water and lava, obsidian and cobblestone generation, falling sand and gravel
- Living world: grass spreads, cactus and sugar cane grow, mushrooms spread, and plants without light or ground break

**Gameplay**
- 36-slot inventory with persistent tool durability, 2×2 and 3×3 crafting, furnaces, chests, dispensers, armor and health
- Mining times, tool tiers, and the full tool and weapon set (wood, stone, iron, gold, diamond)
- Farming (hoe, seeds, wheat, bread), fishing, bows and arrows, buckets, flint and steel and fire
- Redstone (wire, torches, repeaters, levers, buttons, pressure plates), pistons, TNT, note blocks, minecarts with rails, boats, signs, paintings
- Beds and sleeping, maps, compass and clock, and a minimap of the surroundings on the touch screen (with every player's arrow in multiplayer)
- Four difficulty levels (peaceful, easy, normal, hard) with Beta's damage and regeneration rules

**Mobs**
- Pigs, cows, sheep (with dyeable wool), chickens, squid, wolves (tameable)
- Zombies, skeletons, spiders, creepers (charged by lightning), zombie pigmen, ghasts and slimes, with the Beta pathfinding approach (A\*, capped for the DS)

**Console-specific**
- Dual-screen UI: the game on the top screen, hotbar, inventory, crafting and menus on the touch screen
- Two control profiles (**normal**, with touch-screen camera, and **xyba**, with button camera) and fully rebindable buttons
- Three chunk modes — **fast**, **ds** and **dsi** — to trade view distance for speed (see [Performance](#performance))
- A world list like the Beta's (last played date, rename, delete), custom seeds (a number or any text, as in the Beta), and settings that persist on the SD card
- Beta texture packs: drop the pack's `.zip` in `/mcdsefiles/texturepacks/` and pick it in *Mods and Texture Packs*
- Custom skins (classic 64 × 32 and modern 64 × 64): drop the `.png` in `/mcdsefiles/skins/` and pick it from the main menu
- Background music and jukebox records ("13" and "cat") built into the game
- **Local multiplayer** for two consoles nearby, no router needed (see [Local multiplayer](#local-multiplayer))
- Built-in profiler and debug screen for developers (off by default)

## Requirements

### To play

- A Nintendo DS, DS Lite or DSi with a **flashcart**, **or** an emulator
  such as [melonDS](https://melonds.kuribo64.net/) or [no$gba](https://problemkaputt.de/gba.htm)
- An **SD card** with a working DLDI driver. The game stores worlds and settings in `/mcdsefiles/` on the card
- For emulators without an SD card (such as DraStic or melonDS on Android) there is an **Emulator Edition** (the same source built with
  `MC_EMULATOR`): it plays normally but saves nothing, and *Local Multiplayer*, *Save game*, *Skins*, *Mods and Texture Packs* and the
  *Spikes Log* are greyed out
- Real hardware is the target. The original DS (Phat) is the baseline for performance work, and running on a DSi unlocks the `dsi` chunk mode

### To build

- [BlocksDS](https://blocksds.skylyrac.net/) with the **Wonderful Toolchain**. After installing the Wonderful Toolchain, install BlocksDS with:

  ```sh
  wf-pacman -S blocksds-toolchain
  ```

- The older devkitPro Makefile is kept as `Makefile.devkitpro` (`make -f Makefile.devkitpro` from the devkitPro shell), but local
  multiplayer needs the BlocksDS build

## Building

The project uses a BlocksDS Makefile (single level: objects go to `build/`).

```
EaglercraftDS-1.7.3/
├── source/       C++ sources and headers
├── graphics/     PNG textures and grit conversion settings (nitro/: full-screen images, betagui/: the Beta GUI font, buttons and dirt)
├── nitrofiles/   Files packed inside the .nds (NitroFS): music and GUI thumbnails; gfx/ is generated by the Makefile
├── tools/        Build helpers (alphakey, mkmusic.py, mkicon.py, mkbetagui.py, mkpackicons.py) and development tools (genbench, guipreview, devcheck)
├── icon.bmp      Game icon shown in Twilight Menu++ / flashcart menus
├── Makefile
├── LICENSE
├── README.md
└── CHANGELOG.md  What changed in each version
```

1. Install the Wonderful Toolchain and BlocksDS (see [To build](#to-build)).
2. Open the **Wonderful Toolchain Shell** (or any shell where `BLOCKSDS` and `WONDERFUL_TOOLCHAIN` point to them; the defaults are
   `/opt/blocksds/core` and `/opt/wonderful`).
3. Clone the repository and build:

   ```sh
   git clone https://github.com/JohanGCX/EaglercraftDS-1.7.3.git
   cd EaglercraftDS-1.7.3
   make
   ```

4. The result is `EaglercraftDS-1.7.3.nds` in the project folder (the name follows the folder name).
5. To rebuild from scratch: `make clean && make`.

Notes:

- Optional build defines, passed as `make EXTRA=...`: `-DMC_NO_ITCM` keeps the hot functions out of ITCM (use it if the link fails with an
  ITCM overflow) and `-DMC_NO_DSI_BOOST` does not request the 133 MHz DSi clock.
- The build converts the PNGs in `graphics/` with `grit`. For the terrain and item atlases it first runs `tools/alphakey`, which turns
  PNG transparency into the magenta key colour (`FF00FF`) that the DS needs. This keeps standard RGBA texture packs usable.
- Main RAM is almost fully used. Rarely used code (menus, saving, redstone, …) is compiled with `-Os` on purpose. Please keep that in mind when
  adding code. A build that overflows main RAM fails at link time.

### Windows, Linux and macOS

BlocksDS and the Wonderful Toolchain support Windows, Linux and macOS, and the game source is plain C++ with libnds, so the project is not tied to one platform.
The only helper tool is `tools/alphakey`, whose source (`tools/alphakey.c`, using the public-domain `stb_image` headers) is portable C. The Makefile picks the right one automatically:

- **Windows:** uses the prebuilt `tools/alphakey.exe`
- **Linux and macOS:** compiles `tools/alphakey.c` once with the system C compiler (`cc`, `gcc` or `clang`), the first time you run `make`. If you have no compiler, install one
  (for example `sudo apt install build-essential` on Debian/Ubuntu, or the Xcode command line tools on macOS)

> Windows is the platform the project is developed on. The Linux and macOS path follows the same toolchain, but it has had less testing.
> If you hit a problem there, please open an issue.

## Installing and running

1. Copy `EaglercraftDS-1.7.3.nds` to your flashcart's SD card (or open it in an emulator).
2. Launch it from your flashcart menu. On first run the game creates `/mcdsefiles/` on the SD card:

   ```
   /mcdsefiles/
   ├── options.dat           Settings
   ├── controlsprofile.dat   Button bindings
   ├── skins/                Player skins (.png)
   ├── skinscache/           Converted skins
   ├── texturepacks/         Texture packs (.zip or folder)
   ├── cache/                Converted texture packs
   └── worlds/world1, …      Saved worlds
   ```

3. Choose **Singleplayer**, then **Create New World** or one of your worlds, and play.

Worlds are saved when you leave through the pause menu. Use the in-game menu to exit rather than turning the console off.

## Controls

Default bindings of the **normal** profile (the camera is moved by dragging on the touch screen):

| Action | Button |
|---|---|
| Move | D-pad |
| Jump | A |
| Sneak | B |
| Break block / attack | R |
| Place block / use item | L |
| Toggle third person | Y |

The hotbar, inventory and crafting are used with the stylus or your finger on the bottom screen.
The **xyba** profile moves the camera with the face buttons instead of touch. Every action can be rebound in
**Options → Controls**.

## Options

Open the pause menu and choose **Options...** (also available from the title screen). The screens follow the Beta's layout: two columns of
buttons, touch a button to change it (or select it with the D-pad and press A; L and R move it back and forward), drag the sliders.

| Screen | Options |
|---|---|
| Options | **Music** (slider: OFF, 25% to 200%), **Sound** (effects), **Sensitivity** (camera speed, slider), **Difficulty**, **Music Wait** (pause between tracks), **Auto Jump** |
| Video Settings | **Chunk Mode** (`fast`, `ds`, `dsi`, see [Performance](#performance)), **Render** (*Max*: full chunks only, *Smart*: far terrain as LOD), **LOD Walls**, **Fog**, **Frame Rate** (30 or 20 FPS), **GUI Scale** (size of the hearts, armor and bubbles), **Particles**, **View Bobbing** |
| Controls | Control profile (**normal**: touch camera, **xyba**: button camera), reset, and the button of every action |
| Game Settings | **Default Seed** (random or custom) and **Custom Seed** for new worlds, **Live Icons** (compass and clock animated in the inventory), **Inventory Map** (new worlds start with a map in the last hotbar slot), **Minimap** (the map around you in the touch zone; while on, the map item stays blank) |
| Debug Options | Developer tools: debug chests, `spikes.txt` log, debug screen contents, old mob limits, 60 FPS (experimental), Pseudo-Creative, Keep Inventory and L+R Jump (experimental: L and R together jump) |

The screens of Video Settings, Game Settings and Debug Options explain the selected option below the buttons.

In game, the debug button of the touch screen opens a **debug menu** that does not pause the game: rain, day/night, No Damage, Pseudo-Creative,
**FPS & Coords** (the frame rate and coordinates in the top-left corner of the top screen, like the Beta's F3) and the debug console.

## Texture packs

Beta 1.7.3 texture packs work as they did on PC: copy the pack's `.zip` (no need to extract it) to `/mcdsefiles/texturepacks/` and choose it in **Mods and Texture Packs** on the main menu. An extracted folder works too.
The list is the Beta's: each pack with its thumbnail (`pack.png`), file name and the first two lines of `pack.txt`. Touch a pack to use it (or move with the D-pad and press A), then **Done**.

- A pack is listed only if it has `pack.txt`, `terrain.png` and `gui/items.png`
- Used from the pack: blocks and items (`terrain.png`, `gui/items.png`), grass and leaf colours (`misc/`), the health and armor icons (`gui/icons.png`), the mobs and animals (`mob/`), and the minecart, boat and sign (`item/`). Anything the pack does not include keeps the default texture; the menus, skins, paintings, sun and moon are not replaced
- The first time a pack is chosen the console converts it to 256 colours, which takes a few seconds; the result is kept in `/mcdsefiles/cache/`, so later loads are instant
- 16x packs are used as they are; 32x and 64x packs are reduced to 16x
- If the chosen pack is removed or cannot be loaded, the game goes back to the default textures by itself

## Skins

Copy a skin `.png` to `/mcdsefiles/skins/` and choose it with the **Skins** button of the main menu (the top screen shows your character in 3D with the skin in use). Both the classic Beta skin (64 × 32) and the modern one (64 × 64) work, as well as HD versions (they are reduced). The player model uses the classic layout, so of a modern skin only the top half is used (no hat layer or separate left arm and leg).
Up to 64 skins are listed, in name order. The PNG may be 8 or 16 bits per channel, but not interlaced (save it again without interlacing).
As with texture packs, the first use converts the skin (kept in `/mcdsefiles/skinscache/`), and if the chosen skin is removed the game goes back to Steve.

## Music

The Beta music (calm, hal, nuance, piano) plays in game, with Beta's timing (a pause before each track, chosen in *Options → Music Wait*: `fast` 5-15 seconds, `normal` 5-10 minutes (default), `long` 10-20 minutes like the Beta).
The tracks are built into the `.nds` (NitroFS, from `nitrofiles/music/` in the repository), so nothing has to be copied to the SD card. A `.mus` file with the same name in `/mcdsefiles/music/` on the SD card replaces the built-in track.
Convert `.ogg` files with `python3 tools/mkmusic.py <folder with oggs> -o <output folder>` (needs ffmpeg). The sound settings are in *Options*: the Music slider (OFF, or a volume from 25% to 200%), Sound (effects on/off) and Music Wait.
For testing, set *Music Wait* to `Fast`: the first track starts 5 to 15 seconds after entering a world.

## Local multiplayer

Two consoles (DS, DS Lite or DSi, in any combination) can play the same world over the DS local wireless, with no router or internet.
With a **DSi as host**, up to **4 players** can play: choose *Players: 2-4* next to Host Game (the other consoles can be DS or DSi).
Everyone needs the same version of the game.

1. On both consoles choose **Local Multiplayer** on the title screen and type a username (3 to 16 letters, numbers or `_`).
2. One player chooses **Host Game** and opens one of their worlds (or creates one). That console is the *host*: the world is theirs.
3. The other player chooses **Join Game**, waits for the host's game to appear in the list and joins it.

How it works:
- The host's console runs the world: blocks, water and lava, redstone, crops, chests, furnaces, dropped items, mobs, time and weather.
  Everything the guest does is sent to the host, so both see the same world.
- The players can go anywhere, apart from each other. With a DSi as host the view distance stays as usual; with a DS as host both use the
  `fast` chunk mode (the DS has just enough memory to keep the world loaded around both players that way). If both consoles are DSi, the
  game uses the `dsi` chunk mode. The chunk mode is chosen by the game while playing together; Render, LOD Walls and Fog stay yours.
- **Only the host saves the world.** The guest's inventory, health, armor and position are kept in the host's world under its username:
  join again with the same name to get them back and appear where you left.
- The night passes only when both players sleep. Portals take both players: the first one to step in waits inside (without taking
  damage) for the other. If one player dies in the Nether, they respawn when the other one leaves the Nether (or also dies).
- The pause menu does not stop the game while playing together.
- **OP**: in the host's debug menu, *Player 2: OP* lets the guest use Rain, Time, No Damage and Pseudo-Creative. Keep Inventory follows
  the host's setting.

## Performance

The DS has very little memory and processing power, so the engine is built around a few ideas:

- **Chunk modes.** `fast` is the lightest (shortest view distance), `ds` is balanced, and `dsi` uses the extra speed of DSi hardware for
  longer view distance. On a regular DS, `dsi` is not available and is switched to `ds` automatically
- **Time-sliced work.** World generation, lighting, mesh building and saving are split across frames with a shared time budget so the frame
  rate stays steady
- **30 FPS with 20 ticks per second.** The 3D is drawn every second frame and the game logic keeps the Beta's 20 ticks per second; a frame that does not fit
  falls back to 20 FPS on its own
- **Display lists** for terrain, level of detail (with walls) for distant chunks, view-based culling, hardware fog and a fixed-point-heavy design (no FPU)
- **Fast lookups for the hot paths.** Chunk and block queries use a direct-mapped slot table, inline block reads and a few tiny functions placed in the
  ARM9's zero-wait ITCM memory. On DSi the game also requests the 133 MHz CPU clock and uses larger terrain caches sized for the `dsi` window
- **A built-in profiler.** It is shown on the debug screen (open it with the touch screen mini-button; *Options → Debug Options → Debug Info* chooses
  how much it shows), and *Spikes Log* saves slow frames to `/mcdsefiles/spikes.txt`

## Known differences from Beta 1.7.3

This is a port to very limited hardware, so some things are intentionally different:

- Chunks are 8 × 8 blocks (instead of 16 × 16) and view distance is short. Terrain, caves, lakes and structures are scaled to match
- The Nether terrain is a simplified version of the original generator (2D noise) for performance
- Overworld terrain is a 2D height field (normalized fBm noise) instead of Beta's 3D density field. New worlds use generator 2 (the same terrain computed in
  integers); worlds keep the generator they were created with, and *World Type → Retro* (Create New World) creates new worlds with the original one (version 0)
- Animals and hostile mobs are not saved with the world, to save space on the SD card. Tamed wolves are saved
- Multiplayer is local (two consoles over the DS wireless, up to four with a DSi as host) instead of over the internet, with a host console instead of a server
- Background music is streamed at 8 kHz mono (see [Music](#music)). Sound effects are a reduced set
- No stars or sunrise/sunset glow in the sky. The sun and moon are shown only in `ds` and `dsi` chunk modes, at a shorter distance
- Leaves do not block light; only water and ice do
- The map is carried in the hotbar (as on the Legacy console editions) instead of being shown on the lower screen
- Some textures were reduced to fit in video memory
- The menus follow the Beta's, adapted to the 256 × 192 touch screen: smaller buttons, some rearranged, *Local Multiplayer* instead of
  Multiplayer, and no "Open texture pack folder". The world list does not show the size of each world (adding up its files on the SD card would take too long)

## Roadmap

- More testing of the Linux and macOS build
- More mob and block polish, and further optimization of mob rendering
- Documentation for contributors

## Contributing

Bug reports, performance traces and testing on real hardware are the most useful contributions. When reporting a problem, please include:

- Your console model (DS, DS Lite, DSi, 3DS) and whether you use a flashcart or an emulator
- The chunk mode and render setting in use
- Steps to reproduce, and the contents of `/mcdsefiles/spikes.txt` if the problem is about performance (enable it in *Options → Debug Options → Spikes Log*)

## Credits

This project would not exist without:

- **Claude** (by [Anthropic](https://www.anthropic.com)): wrote the code of the implementation, from the engine and world generation to the mobs, redstone and
  save system, working from the decompiled Beta 1.7.3 sources
- **[JohanGCX](https://github.com/JohanGCX)**: project lead; guided the vision and direction of the development and designed and implemented the menus
  exclusive to this port
- **[figuidos](https://www.youtube.com/@figuidos)**: community contributor; chunk lookup and ITCM optimizations, DSi terrain caches and clock boost, the
  normalized terrain generator, the background music streaming, the sound & music menu, the game icon and the sleeping suffocation fix,
  plus testing and bug reports
- **[PeytonPlayz595](https://github.com/PeytonPlayz595)**: the decompilation of Minecraft Beta 1.7.3
  ([Eaglercraft Beta 1.7.3](https://github.com/PeytonPlayz595/Beta-1.7.3)), the reference for the game logic
- **The community and fans**, who proposed ideas, reported bugs and gave feedback during development through itch.io and YouTube
- **[Mojang Studios](https://www.minecraft.net)**, creators and owners of Minecraft, including its game design, textures, sounds
  and music. Everything this port reproduces comes from their work
- **[BlocksDS](https://blocksds.skylyrac.net/)**, the **Wonderful Toolchain**, **libnds**, **DSWiFi** and **grit**, and the **[devkitPro](https://devkitpro.org)**
  team (the toolchain used up to 1.1.2), which make homebrew development on the DS possible

## License

The source code of this port is released under the [MIT License](LICENSE).

## Legal notice

This is an unofficial, non-commercial fan project. It is **not** affiliated with, endorsed by or sponsored by Mojang Studios,
Microsoft or Nintendo. *Minecraft* is a trademark of Mojang Studios. *Nintendo DS* and *DSi* are trademarks of Nintendo.

The MIT license applies only to the code written for this port. It does **not** grant any rights over Minecraft's game design, names,
textures, sounds, music or other assets, which belong to Mojang Studios and Microsoft, and are used here with the credit they deserve. If you
are a rights holder and have a concern about this project, please open an issue and it will be addressed promptly.
