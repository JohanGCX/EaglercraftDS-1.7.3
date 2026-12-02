#ifndef SCREENIMAGE_H
#define SCREENIMAGE_H

#include <nds.h>

// 1.1: full-screen 2D images (menus, inventories, chests, logos, the title panorama) are not compiled into the program any more.
// The Makefile turns every graphics/nitro/<name>.png into nitro:/gfx/<name>.img.bin (8-bit pixels, LZ77 or raw) + <name>.pal.bin
// (256 colours), packed inside the .nds. They are read only while shown, so they cost no RAM the rest of the time.
//
// Flicker-free presentation: the picture is prepared in RAM first and copied to VRAM right after a vblank starts. The copy (DMA) is faster
// than the screen scan-out, so the new image appears whole in one frame: no black bars, no half-drawn screens.
//  - 8-bit screens (main menu, pause, game over, new world, logos): presentMain8 / presentSub8.
//  - 16-bit screens (hotbar, inventory, crafting, chests, furnace, world select, loading): compose16 expands the image into the RAM
//    back buffer (alpha bit set), the caller draws icons and text on it, then presentMain16 / presentSub16.
namespace ScreenImage {
    enum Slot { TOP = 0, SUB = 1 };   // one decoded image per screen (also the clean background used to restore areas)
    const int W = 256, H = 192;

    // Reads nitro:/gfx/<name> into the slot (skipped when that image is already there). false if the file is missing (slot cleared).
    bool load(Slot slot, const char* name);
    const u8* pixels(Slot slot);      // W x H palette indices
    const u16* palette(Slot slot);    // 256 colours (RGB15)

    // Reads any nitro:/gfx image (e.g. the 256 x 128 panorama texture) into dst; returns the number of pixel bytes (0 = error).
    int readRaw(const char* name, u8* dst, int dstBytes, u16* pal256);

    // 8-bit BG3 bitmap (256 x 256 layer): waits for the vblank, sets the mode and copies pixels + palette. Returns the bg id.
    int presentMain8(Slot slot);
    int presentSub8(Slot slot);

    // 16-bit BG3 bitmap: compose16 fills the back buffer with the slot image and returns it. present* waits for the vblank, sets the
    // mode and copies the back buffer. They return the bg id. The back buffer (96 KB) may also be used as scratch memory in between.
    u16* compose16(Slot slot);
    u16* backBuffer();
    int presentMain16();
    int presentSub16();

    // Expands the clean image of a slot into a 256-wide 16-bit buffer (VRAM or the back buffer), rectangle [x0,x1) x [y0,y1)
    void restore16(Slot slot, u16* dst, int x0, int y0, int x1, int y1);

    // Partial updates: a screen that presented itself keeps generation(engine) (TOP = main engine, SUB = sub engine) and later asks
    // stillShown(engine, gen). True only if nothing was presented or loaded on that engine since, and the display mode and the BG3 setup
    // are still the ones the present left (the text console, 3D gameplay or any other screen make it false). Then it may restore and
    // redraw single areas straight in VRAM instead of composing the whole screen again.
    u32 generation(Slot engine);
    bool stillShown(Slot engine, u32 gen);

    // 1.1: the compressed files (5 to 13 KB each) of recently shown images stay in RAM (at most 72 KB, least recently used first out, and
    // only while more than 256 KB of heap stay free), so opening the inventory, a chest or the crafting table again does not read the SD
    // card (each NitroFS open + read cost 10 to 30 ms on a DS). cacheClear frees it all: called before big allocations (the chunk pool of a
    // new world, texture pack and skin conversion).
    void cacheClear();
}

#endif
