# genbench: instruction counts of the world generator, off the DS

`genbench` links the game's own ARM9 objects (everything but `main.o`) with a small driver (`bench.cpp`) and runs it in the
[unicorn](https://www.unicorn-engine.org/) ARM emulator. It counts instructions, not cycles (roughly 1.5 cycles per instruction on the
ARM946 for this code), so it is for **comparing** two versions of the code, not for absolute timings.

## Setup

* `pip install unicorn`
* An `arm-none-eabi` g++ with newlib (`$TC/root/usr/bin`, default `TC=$HOME/tc`; `ARMPREFIX` overrides the tool prefix for `run2.py`).
* The game objects compiled with the Makefile flags into one directory (default `$TC/build/obj`).

```
./mkstubs.sh [objdir]      # once, or when the link reports new undefined symbols: writes stubs.s
./build.sh [objdir] [out]  # work/bench.elf (everything generated goes to work/)
python3 run2.py work/bench.elf <mode> <arg0> <arg1> <seed> [top] [slice]
```

## Modes

* `mode = gen` (0, 1, 2): generate `arg0 x arg0` chunks from chunk (`arg1`, `arg1`) with no ChunkManager (terrain, caves, structures only).
  Prints the block counts, a hash of the blocks and the profile per generated chunk.
* `mode = 16 + gen`: a real `ChunkManager` in ds mode at (0, 0), `arg0` iterations of `update` + `drawAll`. Prints the debug-screen generation
  line (`c s f l b`, ms per visible chunk with 0.75 timer ticks per instruction) and, at the end, a hash of the blocks, face masks, light,
  column ranges, cave-culling links and band display lists of every finished chunk.

* `mode = 32 + gen`: save and reload. A `ChunkManager` runs `arg0` iterations, every finished chunk is marked modified and saved into an
  in-memory file system (`memfs` in `bench.cpp`: `_open/_read/_write/...`; the stubs are weak), the manager is deleted and a new one loads
  them back for up to `arg1` iterations, then 150 frames of `update` + `drawAll`. Seed bits: 1 = every block type written into the chunks
  before saving, 2 = Nether, 4 = the player far from the start chunk (a saved world: the window recentres on the loading screen).

## Options (environment)

* `FREEZE=1`: the timer always reads 0, so every budget is unlimited and the order of the work does not depend on the speed of the code.
  Use it to compare hashes: an optimisation that must not change the output gives the same hash.
* `FOCUS=<name>`: source lines of the functions whose name contains `<name>` (`FOCUSLR=1`: the callers instead).
* `COUNT=a,b,...`: number of calls of the functions whose name starts with each prefix (`CALLERS=1`: per caller).
* `PROG=1`: progress every 50 M instructions.

The emulated DMA is always idle and the I/O page is memory, so `Chunk::draw` / `drawAll` costs are the CPU side only.
