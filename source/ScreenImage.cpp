#include "ScreenImage.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>

using namespace ScreenImage;

namespace {
    u8  s_pix[2][W * H] __attribute__((aligned(32)));
    u16 s_pal[2][256] __attribute__((aligned(32)));
    u16 s_lut[2][256];                 // palette with the alpha bit (16-bit screens)
    char s_name[2][32];
    // Back buffer with 8 guard rows above and below: the selection boxes of the top slot row start 2 rows above the screen (y = -2) and
    // were harmless in VRAM (unmapped space), but in RAM they must not land on other variables.
    const int GUARD_ROWS = 8;
    u16 s_backStore[(H + 2 * GUARD_ROWS) * W] __attribute__((aligned(32)));
    u16* const s_back = s_backStore + GUARD_ROWS * W;
    const int BACK_BYTES = W * H * 2;
    u32 s_gen[2] = { 1, 1 };
    u32 s_dispcnt[2] = { 0, 0 };
    u16 s_bg3cnt[2] = { 0, 0 };

    void presented(Slot e) {
        s_gen[e]++;
        s_dispcnt[e] = (e == TOP) ? REG_DISPCNT : REG_DISPCNT_SUB;
        s_bg3cnt[e] = (e == TOP) ? REG_BG3CNT : REG_BG3CNT_SUB;
    }

    // Compressed-file cache (see cacheClear in the header)
    struct CacheEntry { char name[32]; u8* data; int bytes; u16 pal[256]; u32 lastUse; };
    const int CACHE_ENTRIES = 14;
    const int CACHE_MAX_BYTES = 72 * 1024;
    const unsigned long CACHE_MIN_FREE = 256 * 1024;   // never cache when the heap would drop below this
    CacheEntry s_cache[CACHE_ENTRIES];
    int s_cacheBytes = 0;
    u32 s_cacheTick = 0;

    CacheEntry* cacheFind(const char* name) {
        for (int i = 0; i < CACHE_ENTRIES; i++)
            if (s_cache[i].data && strncmp(s_cache[i].name, name, sizeof(s_cache[i].name)) == 0) { s_cache[i].lastUse = ++s_cacheTick; return &s_cache[i]; }
        return nullptr;
    }

    void cacheDrop(CacheEntry& e) {
        if (!e.data) return;
        free(e.data);
        e.data = nullptr;
        s_cacheBytes -= e.bytes;
        e.bytes = 0;
        e.name[0] = 0;
    }

    unsigned long freeHeap() {
        struct mallinfo mi = mallinfo();
        return (unsigned long)(getHeapLimit() - getHeapEnd()) + mi.fordblks;
    }

    // Takes ownership of buf (malloc'ed, n bytes) if it is kept; returns false if the caller must free it
    bool cacheAdd(const char* name, u8* buf, int n, const u16* pal) {
        if (n > CACHE_MAX_BYTES / 2 || strlen(name) >= sizeof(s_cache[0].name)) return false;
        while (s_cacheBytes + n > CACHE_MAX_BYTES) {   // least recently used out
            int lru = -1;
            for (int i = 0; i < CACHE_ENTRIES; i++) if (s_cache[i].data && (lru < 0 || s_cache[i].lastUse < s_cache[lru].lastUse)) lru = i;
            if (lru < 0) break;
            cacheDrop(s_cache[lru]);
        }
        if (freeHeap() < CACHE_MIN_FREE) return false;   // buf is already allocated, so this is the free heap with it
        int slot = -1;
        for (int i = 0; i < CACHE_ENTRIES; i++) if (!s_cache[i].data) { slot = i; break; }
        if (slot < 0) {
            for (int i = 0; i < CACHE_ENTRIES; i++) if (slot < 0 || s_cache[i].lastUse < s_cache[slot].lastUse) slot = i;
            cacheDrop(s_cache[slot]);
        }
        CacheEntry& e = s_cache[slot];
        strncpy(e.name, name, sizeof(e.name) - 1);
        e.name[sizeof(e.name) - 1] = 0;
        e.data = buf;
        e.bytes = n;
        memcpy(e.pal, pal, 512);
        e.lastUse = ++s_cacheTick;
        s_cacheBytes += n;
        return true;
    }

    // Unpacks a whole .img.bin (LZ77 or raw) into dst; returns the pixel bytes (0 = error)
    int unpack(const u8* buf, long n, u8* dst, int dstBytes) {
        if (n <= 4) return 0;
        const int lzSize = buf[1] | (buf[2] << 8) | (buf[3] << 16);
        if (buf[0] == 0x10 && lzSize <= dstBytes && n < lzSize) {
            decompress(buf, dst, LZ77);   // BIOS LZ77 into RAM (byte writes are fine there)
            return lzSize;
        }
        if (n <= dstBytes) { memcpy(dst, buf, n); return (int)n; }
        return 0;
    }

    int readPixelsFile(const char* name, u8* dst, int dstBytes, u8** keep, long* keepBytes);
    bool readPalette(const char* name, u16* pal256);

    // A full-screen image (pixels + palette), through the cache
    bool readImage(const char* name, u8* dst, int dstBytes, u16* pal256) {
        if (CacheEntry* e = cacheFind(name)) {
            memcpy(pal256, e->pal, 512);
            return unpack(e->data, e->bytes, dst, dstBytes) == dstBytes;
        }
        u8* buf = nullptr;
        long n = 0;
        const bool ok = readPixelsFile(name, dst, dstBytes, &buf, &n) == dstBytes && readPalette(name, pal256);
        if (buf && !(ok && cacheAdd(name, buf, (int)n, pal256))) free(buf);
        return ok;
    }

    // 1.1.1: the compressed file is read into the back buffer (~104 KB, static) instead of a malloc'ed block. With the heap nearly full
    // (dsi mode, everything at max) the malloc of 10-40 KB could fail, and the screen came out black except for what is drawn on it
    // (the crafting list, the hotbar after closing it). The back buffer is free while an image loads: it is composed after the load.
    // Not when the destination is the back buffer itself (the panorama): then malloc as before.
    u8* scratchFor(const u8* dst, long n) {
        const u8* b0 = (const u8*)s_backStore;
        const u8* b1 = b0 + sizeof(s_backStore);
        if (dst + 1 > b0 && dst < b1) return nullptr;
        if (n > (long)sizeof(s_backStore)) return nullptr;
        return (u8*)s_backStore;
    }

    // nitro:/gfx/<name>.img.bin: grit -gzl output (LZ77: 0x10 + 24-bit decompressed size, smaller than the image) or raw pixels
    // keep != null: the file bytes are handed back (malloc'ed) instead of freed, for the cache
    int readPixelsFile(const char* name, u8* dst, int dstBytes, u8** keep, long* keepBytes) {
        char path[64];
        snprintf(path, sizeof(path), "nitro:/gfx/%s.img.bin", name);
        FILE* f = fopen(path, "rb");
        if (!f) return 0;
        setvbuf(f, nullptr, _IONBF, 0);   // 1.1.1: no stdio buffer (one less malloc; the reads go straight into our buffers)
        fseek(f, 0, SEEK_END);
        const long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        int out = 0;
        if (n > 4) {
            if (u8* scratch = scratchFor(dst, n)) {
                if (fread(scratch, 1, n, f) == (size_t)n) out = unpack(scratch, n, dst, dstBytes);
                // the cache keeps a copy only while the heap has plenty to spare (cacheAdd checks it again with the copy made)
                if (keep && out > 0 && freeHeap() > CACHE_MIN_FREE + (unsigned long)n) {
                    if (u8* copy = (u8*)malloc(n)) { memcpy(copy, scratch, n); *keep = copy; *keepBytes = n; }
                }
            } else if (u8* buf = (u8*)malloc(n)) {
                if (fread(buf, 1, n, f) == (size_t)n) out = unpack(buf, n, dst, dstBytes);
                if (keep && out > 0) { *keep = buf; *keepBytes = n; }
                else free(buf);
            }
        }
        fclose(f);
        return out;
    }

    int readPixels(const char* name, u8* dst, int dstBytes) { return readPixelsFile(name, dst, dstBytes, nullptr, nullptr); }

    bool readPalette(const char* name, u16* pal256) {
        char path[64];
        snprintf(path, sizeof(path), "nitro:/gfx/%s.pal.bin", name);
        memset(pal256, 0, 512);
        FILE* f = fopen(path, "rb");
        if (!f) return false;
        setvbuf(f, nullptr, _IONBF, 0);
        const size_t got = fread(pal256, 1, 512, f);
        fclose(f);
        return got > 0;
    }
}

bool ScreenImage::load(Slot slot, const char* name) {
    if (strncmp(s_name[slot], name, sizeof(s_name[slot])) == 0) return true;   // already decoded
    s_name[slot][0] = 0;
    s_gen[slot]++;   // the clean image changes: partial updates of the previous screen are no longer possible
    const bool ok = readImage(name, s_pix[slot], W * H, s_pal[slot]);
    if (!ok) {
        memset(s_pix[slot], 0, W * H);
        memset(s_pal[slot], 0, 512);
    }
    for (int i = 0; i < 256; i++) s_lut[slot][i] = s_pal[slot][i] | BIT(15);
    if (ok) {
        strncpy(s_name[slot], name, sizeof(s_name[slot]) - 1);
        s_name[slot][sizeof(s_name[slot]) - 1] = 0;
    }
    return ok;
}

const u8* ScreenImage::pixels(Slot slot) { return s_pix[slot]; }
const u16* ScreenImage::palette(Slot slot) { return s_pal[slot]; }

int ScreenImage::readRaw(const char* name, u8* dst, int dstBytes, u16* pal256) {
    const int n = readPixels(name, dst, dstBytes);
    if (n <= 0 || !readPalette(name, pal256)) return 0;
    return n;
}

int ScreenImage::presentMain8(Slot slot) {
    DC_FlushRange(s_pix[slot], W * H);
    DC_FlushRange(s_pal[slot], 512);
    swiWaitForVBlank();
    videoSetMode(MODE_5_2D | DISPLAY_BG3_ACTIVE);
    vramSetBankB(VRAM_B_MAIN_BG_0x06000000);
    const int id = bgInit(3, BgType_Bmp8, BgSize_B8_256x256, 0, 0);
    dmaCopy(s_pal[slot], BG_PALETTE, 512);
    dmaCopy(s_pix[slot], bgGetGfxPtr(id), W * H);
    presented(TOP);
    return id;
}

int ScreenImage::presentSub8(Slot slot) {
    DC_FlushRange(s_pix[slot], W * H);
    DC_FlushRange(s_pal[slot], 512);
    swiWaitForVBlank();
    videoSetModeSub(MODE_5_2D | DISPLAY_BG3_ACTIVE);
    vramSetBankC(VRAM_C_SUB_BG);
    const int id = bgInitSub(3, BgType_Bmp8, BgSize_B8_256x256, 0, 0);
    dmaCopy(s_pal[slot], BG_PALETTE_SUB, 512);
    dmaCopy(s_pix[slot], bgGetGfxPtr(id), W * H);
    presented(SUB);
    return id;
}

u16* ScreenImage::compose16(Slot slot) {
    const u8* src = s_pix[slot];
    const u16* lut = s_lut[slot];
    u32* dst = (u32*)s_back;
    for (int i = 0; i < W * H; i += 2) *dst++ = lut[src[i]] | ((u32)lut[src[i + 1]] << 16);
    return s_back;
}

u16* ScreenImage::backBuffer() { return s_back; }

int ScreenImage::presentMain16() {
    DC_FlushRange(s_back, BACK_BYTES);
    swiWaitForVBlank();
    videoSetMode(MODE_5_2D | DISPLAY_BG3_ACTIVE);
    vramSetBankB(VRAM_B_MAIN_BG_0x06000000);
    BG_PALETTE[0] = 0;   // backdrop: black (an 8-bit menu may have left its own colour 0)
    const int id = bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    dmaCopy(s_back, bgGetGfxPtr(id), BACK_BYTES);
    presented(TOP);
    return id;
}

int ScreenImage::presentSub16() {
    DC_FlushRange(s_back, BACK_BYTES);
    swiWaitForVBlank();
    videoSetModeSub(MODE_5_2D | DISPLAY_BG3_ACTIVE);
    vramSetBankC(VRAM_C_SUB_BG);
    BG_PALETTE_SUB[0] = 0;
    const int id = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    dmaCopy(s_back, bgGetGfxPtr(id), BACK_BYTES);
    presented(SUB);
    return id;
}

void ScreenImage::restore16(Slot slot, u16* dst, int x0, int y0, int x1, int y1) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W) x1 = W;
    if (y1 > H) y1 = H;
    const u16* lut = s_lut[slot];
    for (int y = y0; y < y1; y++) {
        const u8* s = s_pix[slot] + y * W;
        u16* d = dst + y * 256;
        for (int x = x0; x < x1; x++) d[x] = lut[s[x]];
    }
}

u32 ScreenImage::generation(Slot engine) { return s_gen[engine]; }

bool ScreenImage::stillShown(Slot engine, u32 gen) {
    if (gen != s_gen[engine]) return false;
    if (engine == TOP) return REG_DISPCNT == s_dispcnt[TOP] && REG_BG3CNT == s_bg3cnt[TOP];
    return REG_DISPCNT_SUB == s_dispcnt[SUB] && REG_BG3CNT_SUB == s_bg3cnt[SUB];
}

void ScreenImage::cacheClear() {
    for (int i = 0; i < CACHE_ENTRIES; i++) cacheDrop(s_cache[i]);
}
