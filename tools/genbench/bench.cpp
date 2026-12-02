// Instruction-count harness for the world generator (run under unicorn, see run.py)
#define private public
#define protected public
#include "Chunk.h"
#include "ChunkManager.h"
#undef private
#undef protected
#include "Caves.h"
#include "Liquid.h"
#include "WorldConfig.h"
#include <new>
#include "ChunkManager.h"
#include "Options.h"
#include "Profiler.h"
#include <stdio.h>
#include <string.h>
extern "C" {
__attribute__((used)) volatile int g_mode = 0, g_arg0 = 0, g_arg1 = 0, g_seed = 12345;
__attribute__((used)) volatile int g_marker = 0;
__attribute__((used)) volatile unsigned g_hash = 2166136261u;
__attribute__((used)) unsigned g_counts[256];
__attribute__((used)) unsigned g_heights[64];
__attribute__((used)) unsigned g_caveAir;
__attribute__((used)) unsigned g_dlWords;
__attribute__((used)) char g_text[256];
__attribute__((used)) volatile int g_frames;   // host watches writes to this to split phases
extern char __heap_start[];
static char* s_brk = __heap_start;
void* _sbrk(int inc) { char* p = s_brk; s_brk += (inc + 7) & ~7; return p; }
__attribute__((used)) volatile int g_poison = 0;
// first-fit allocator with a free list (seed bit 3): freed memory is handed out again with its old contents, as newlib does on the DS
struct BlockHdr { unsigned size; BlockHdr* next; unsigned pad[2]; };
static BlockHdr* s_freeList = 0;
void* malloc(unsigned n) {
    n = (n + 15) & ~15u;
    if (g_poison) {
        for (BlockHdr** pp = &s_freeList; *pp; pp = &(*pp)->next)
            if ((*pp)->size >= n) { BlockHdr* b = *pp; *pp = b->next; return b + 1; }
    }
    BlockHdr* b = (BlockHdr*)_sbrk((int)(n + sizeof(BlockHdr)));
    b->size = n;
    if (g_poison) memset(b + 1, 0xA5, n);
    return b + 1;
}
void free(void* p) { if (!p || !g_poison) return; BlockHdr* b = (BlockHdr*)p - 1; b->next = s_freeList; s_freeList = b; }
void* calloc(unsigned a, unsigned b) { void* p = malloc(a * b); memset(p, 0, a * b); return p; }
void* realloc(void* p, unsigned n) { void* q = malloc(n); if (p) { unsigned m = ((BlockHdr*)p - 1)->size; memcpy(q, p, m < n ? m : n); free(p); } return q; }
void __cxa_pure_virtual() {}
int __aeabi_atexit(void*, void (*)(void*), void*) { return 0; }
void* __dso_handle = 0;
extern void (*__init_array_start[])(); extern void (*__init_array_end[])();
}
void* operator new(unsigned n) { return malloc(n); }
void* operator new[](unsigned n) { return malloc(n); }
void* operator new(unsigned n, const std::nothrow_t&) noexcept { return malloc(n); }
void* operator new[](unsigned n, const std::nothrow_t&) noexcept { return malloc(n); }
void operator delete(void* p) noexcept { free(p); }
void operator delete[](void* p) noexcept { free(p); }
void operator delete(void* p, unsigned) noexcept { free(p); }

static void mark(int m) { g_marker = m; }
extern "C" { extern bool g_isTwlMode; }

// A tiny in-memory file system (the newlib syscalls; stubs.s makes the defaults weak) so the bench can save chunks and load them back
namespace memfs {
struct File { char name[96]; unsigned char* data; int size, cap; bool used; };
File files[200];
struct Fd { int file, pos; bool used; };
Fd fds[16];
int find(const char* n) { for (int i = 0; i < 200; i++) if (files[i].used && !strcmp(files[i].name, n)) return i; return -1; }
}
extern "C" {
int _open(const char* name, int flags, int) {
    using namespace memfs;
    int f = find(name);
    if (f < 0) {
        if (!(flags & 0x200)) return -1;   // O_CREAT
        for (f = 0; f < 200 && files[f].used; f++) {}
        if (f == 200) return -1;
        files[f] = File(); files[f].used = true; strncpy(files[f].name, name, 95);
    }
    if (flags & 0x400) files[f].size = 0;   // O_TRUNC
    for (int d = 0; d < 16; d++) if (!fds[d].used) { fds[d].used = true; fds[d].file = f; fds[d].pos = (flags & 8) ? files[f].size : 0; return d + 3; }
    return -1;
}
int _close(int fd) { if (fd >= 3) memfs::fds[fd - 3].used = false; return 0; }
int _read(int fd, char* buf, int n) {
    if (fd < 3) return 0;
    memfs::Fd& d = memfs::fds[fd - 3]; memfs::File& f = memfs::files[d.file];
    int k = f.size - d.pos; if (k > n) k = n; if (k < 0) k = 0;
    memcpy(buf, f.data + d.pos, k); d.pos += k; return k;
}
int _write(int fd, const char* buf, int n) {
    if (fd < 3) return n;
    memfs::Fd& d = memfs::fds[fd - 3]; memfs::File& f = memfs::files[d.file];
    if (d.pos + n > f.cap) { int c = (d.pos + n) * 2; unsigned char* p = (unsigned char*)malloc(c); if (f.size) memcpy(p, f.data, f.size); f.data = p; f.cap = c; }
    if (d.pos > f.size) memset(f.data + f.size, 0, d.pos - f.size);
    memcpy(f.data + d.pos, buf, n); d.pos += n; if (d.pos > f.size) f.size = d.pos; return n;
}
int _lseek(int fd, int off, int wh) {
    if (fd < 3) return 0;
    memfs::Fd& d = memfs::fds[fd - 3];
    d.pos = wh == 0 ? off : wh == 1 ? d.pos + off : memfs::files[d.file].size + off; return d.pos;
}
int _fstat(int fd, void* st) { memset(st, 0, 64); return 0; }
int _isatty(int) { return 0; }
int _unlink(const char* n) { int f = memfs::find(n); if (f < 0) return -1; memfs::files[f].used = false; return 0; }
}

extern "C" __attribute__((section(".text.bench_entry"), used)) void bench_entry() {
    for (void (**f)() = __init_array_start; f < __init_array_end; f++) (*f)();
    const unsigned seed = (unsigned)g_seed;
    WorldConfig::setTerrainGen(g_mode & 15);
    if (g_seed & 8) g_poison = 1;   // seed bit 3: new memory is filled with 0xA5 (as reused heap on the DS), to find members left uninitialized
    if ((g_mode >> 4) == 2) {
        // scenario 2: generate the ds window (g_arg0 iterations), mark every chunk modified, save, delete the manager, then a new one loads
        // them back: g_frames counts the iterations until isGenerationComplete (g_arg1 = limit), g_counts[1] the files written
        // seed bit 1: in the Nether
        if (g_seed & 2) { Chunk::setDimension(-1); Liquid::setHell(true); }
        if (g_seed & 16) { g_isTwlMode = true; Options::get().chunkMode = 2; }   // seed bit 4: a DSi (dsi chunk mode)
        const float qx = (g_seed & 4) ? 300.0f : 4.0f, qz = (g_seed & 4) ? -200.0f : 4.0f;   // seed bit 2: the player far from the start chunk
        Options::get().chunkMode = 1;
        Options::get().renderQuality = 1;
        Options::get().fog = 1;
        ChunkManager* cm = new ChunkManager(seed, 0, 0);
        for (int f = 0; f < g_arg0; f++) { Chunk::setBudgetPercent(100); cm->update(qx, qz); cm->drawAll(qx, 60.0f, qz, 0.0f, -0.3f, 1.0f); Prof::endFrame(); }
        for (int i = 0; i < cm->maxChunks; i++) if (cm->slotUsed[i] && cm->chunks[i]->generationComplete) {
            cm->chunks[i]->modified = true;
            if (g_seed & 1) for (int k = 0; k < 64; k++) {   // odd seed: every block type somewhere (what an old, played world holds), raw
                const int t = (int)(g_counts[0] * 64 + k) & 255;
                cm->chunks[i]->blocks[k >> 3][100][k & 7] = (BlockType)t;
                cm->chunks[i]->blocks[k >> 3][45][k & 7] = (BlockType)((t + 128) & 255);
            }
            g_counts[0]++;
        }
        cm->saveModifiedChunks();
        delete cm;
        for (int i = 0; i < 200; i++) if (memfs::files[i].used) g_counts[1]++;
        mark(5);
        cm = new ChunkManager(seed, 0, 0);
        int f = 0;
        for (; f < g_arg1 && !cm->isGenerationComplete(); f++) { Chunk::setBudgetPercent(200); cm->update(qx, qz); g_frames = f; }
        g_counts[2] = f;
        g_counts[3] = cm->isGenerationComplete();
        mark(6);
        for (int k = 0; k < 150; k++) { Chunk::setBudgetPercent(100); cm->update(qx, qz); cm->drawAll(qx, 60.0f, qz, 0.0f, -0.3f, 1.0f); Prof::endFrame(); g_frames = 100000 + k; }
        mark(7);
        for (int i = 0; i < cm->maxChunks; i++) if (cm->slotUsed[i]) { g_counts[4]++; if (!cm->chunks[i]->generationComplete) { g_counts[5]++; g_counts[6] = cm->awaitingLoad[i] * 1 + cm->loadingBiome[i] * 2 + cm->chunks[i]->loadStaging * 4; } }
        snprintf(g_text, sizeof(g_text), "saved %u files %u | reload frames %u complete %u | slots %u incomplete %u state %u", g_counts[0], g_counts[1], g_counts[2], g_counts[3], g_counts[4], g_counts[5], g_counts[6]);
        mark(9);
        return;
    }
    if ((g_mode >> 4) == 1) {
        // scenario 1: a ChunkManager in ds mode at (0, 0), g_arg0 iterations of update + drawAll; generation statistics at the end
        Options::get().chunkMode = 1;
        Options::get().renderQuality = 1;
        Options::get().fog = 1;
        if (g_seed & 2) { Chunk::setDimension(-1); Liquid::setHell(true); }   // seed bit 1: the Nether
        mark(1);
        ChunkManager* cm = new ChunkManager(seed, 0, 0);
        mark(2);
        const float px = 4.0f + 8.0f * g_arg1, pz = 4.0f;
        for (int f = 0; f < g_arg0; f++) {
            Chunk::setBudgetPercent(100);
            cm->update(px, pz);
            cm->drawAll(px, 60.0f, pz, 0.0f, -0.3f, 1.0f);
            Prof::endFrame();
            g_frames = f;
        }
        mark(3);
        {   // hash of the blocks, faces, light and column ranges of every complete chunk of the window
            unsigned h = 2166136261u;
            for (int cx = -3; cx <= 3; cx++) for (int cz = -3; cz <= 3; cz++) {
                Chunk* c = cm->getChunkByChunkCoord(cx, cz);
                if (!c || !c->isGenerationComplete()) continue;
                const unsigned char* p = (const unsigned char*)c->faceCache;
                for (unsigned i = 0; i < sizeof(c->faceCache); i++) { h ^= p[i] & 0x3F; h *= 16777619u; }
                p = (const unsigned char*)c->blocks;
                for (unsigned i = 0; i < sizeof(c->blocks); i++) { h ^= p[i]; h *= 16777619u; }
                p = (const unsigned char*)c->lightData;
                for (unsigned i = 0; i < sizeof(c->lightData); i++) { h ^= p[i]; h *= 16777619u; }
                for (int x = 0; x < 8; x++) for (int z = 0; z < 8; z++) { h ^= (unsigned)c->columnMinY[x][z] * 131u + (unsigned)c->columnMaxY[x][z]; h *= 16777619u; }
                for (int q = 0; q < Chunk::SECTIONS; q++) for (int f = 0; f < 6; f++) { h ^= c->secConn[q][f]; h *= 16777619u; }
                for (int k = 0; k < Chunk::DL_BAND_COUNT * 2; k++) {
                    const u32* l = k < Chunk::DL_BAND_COUNT ? c->dlBands[k] : c->dlBands2[k - Chunk::DL_BAND_COUNT];
                    if (!l) { h ^= 0xABCDu; h *= 16777619u; continue; }
                    for (u32 i = 0; i <= l[0]; i++) { h ^= l[i]; h *= 16777619u; g_dlWords++; }
                }
                g_counts[0]++;
            }
            g_hash = h;
        }
        char a[64], b[64];
        Prof::genText(a, sizeof(a));
        Chunk::structText(b, sizeof(b));
        snprintf(g_text, sizeof(g_text), "%s | %s | visible %u", a, b, Prof::visibleChunks());
        mark(9);
        return;
    }
    Caves::reset(seed);
    Chunk::setDimension(0);
    // g_mode 0: generate g_arg0 x g_arg0 chunks starting at (g_arg1, g_arg1) up to generationComplete
    const int n = g_arg0;
    for (int cx = g_arg1; cx < g_arg1 + n; cx++)
        for (int cz = g_arg1; cz < g_arg1 + n; cz++) {
            mark(1);
            Chunk* c = new Chunk(cx, cz, seed);
            mark(2);
            int guard = 0;
            while (!c->isGenerationComplete() && guard++ < 100000) c->update(nullptr);
            mark(3);
            unsigned h = g_hash;
            for (int x = 0; x < 8; x++) for (int y = 0; y < 128; y++) for (int z = 0; z < 8; z++) { h ^= (unsigned)c->getBlockType(x, y, z); h *= 16777619u; g_counts[(unsigned)c->getBlockType(x, y, z)]++; if (y >= 1 && y <= 26 && (c->getBlockType(x, y, z) == BlockType::AIR || c->getBlockType(x, y, z) == BlockType::LAVA)) g_caveAir++; h ^= (unsigned)c->getLiquidMeta(x, y, z); h *= 16777619u; }
            g_hash = h;
            mark(4);
        }
    mark(9);
}
