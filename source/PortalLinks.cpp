#include "PortalLinks.h"
#include "WorldSave.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

namespace {
    struct Entry { signed char dim; int x, y, z; };   // world block of the portal (x, z) and the eye height there
    const int MAX = 48;                                // ~700 bytes; the oldest entry goes when full
    Entry s_e[MAX];
    int s_n = 0;
    const char MAGIC[4] = { 'M', 'P', 'R', 'T' };

    void save() {
        char path[96];
        WorldSave::getBaseFilePath("portals.dat", path);
        FILE* f = fopen(path, "wb");
        if (!f) return;
        const int hdr[2] = { 1, s_n };   // version, count
        fwrite(MAGIC, 1, 4, f);
        fwrite(hdr, sizeof(int), 2, f);
        fwrite(s_e, sizeof(Entry), s_n, f);
        fclose(f);
    }

    int find(int dim, int x, int z, int reach) {   // an entry of this dimension within reach blocks on x and z
        for (int i = 0; i < s_n; i++)
            if (s_e[i].dim == dim && abs(s_e[i].x - x) <= reach && abs(s_e[i].z - z) <= reach) return i;
        return -1;
    }
}

void PortalLinks::load() {
    s_n = 0;
    char path[96];
    WorldSave::getBaseFilePath("portals.dat", path);
    FILE* f = fopen(path, "rb");
    if (!f) return;
    char magic[4];
    int hdr[2];
    if (fread(magic, 1, 4, f) == 4 && memcmp(magic, MAGIC, 4) == 0 && fread(hdr, sizeof(int), 2, f) == 2 && hdr[0] == 1 &&
        hdr[1] >= 0 && hdr[1] <= MAX && fread(s_e, sizeof(Entry), hdr[1], f) == (size_t)hdr[1]) {
        s_n = hdr[1];
    }
    fclose(f);
}

void PortalLinks::remember(int dim, float x, float y, float z) {
    const int ix = (int)floorf(x), iy = (int)floorf(y), iz = (int)floorf(z);
    const signed char d = dim < 0 ? -1 : 0;
    int i = find(d, ix, iz, 3);   // the same portal (a portal is up to 2 blocks wide)
    if (i >= 0) {
        if (s_e[i].x == ix && s_e[i].y == iy && s_e[i].z == iz) return;
    } else {
        if (s_n == MAX) { memmove(s_e, s_e + 1, sizeof(Entry) * (MAX - 1)); s_n--; }
        i = s_n++;
    }
    s_e[i].dim = d; s_e[i].x = ix; s_e[i].y = iy; s_e[i].z = iz;
    save();
}

void PortalLinks::forget(int dim, float x, float y, float z) {
    (void)y;
    const int i = find(dim < 0 ? -1 : 0, (int)floorf(x), (int)floorf(z), 3);
    if (i < 0) return;
    memmove(s_e + i, s_e + i + 1, sizeof(Entry) * (s_n - i - 1));
    s_n--;
    save();
}

bool PortalLinks::nearest(int dim, float x, float y, float z, float& ox, float& oy, float& oz) {
    const signed char d = dim < 0 ? -1 : 0;
    double best = -1.0;
    for (int i = 0; i < s_n; i++) {
        const Entry& e = s_e[i];
        if (e.dim != d) continue;
        const double dx = e.x + 0.5 - x, dy = e.y - y, dz = e.z + 0.5 - z;
        if (fabs(dx) > 128.0 || fabs(dz) > 128.0) continue;
        const double dist = dx * dx + dy * dy + dz * dz;
        if (best < 0.0 || dist < best) { best = dist; ox = e.x + 0.5f; oy = (float)e.y; oz = e.z + 0.5f; }
    }
    return best >= 0.0;
}
