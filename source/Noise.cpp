#include "Noise.h"
#include <math.h>

static unsigned int currentSeed = 0;

void Noise::setSeed(unsigned int seed) {
    currentSeed = seed;
}

static int hash2D(int x, int z, int salt) {
    int n = x * 374761393 + z * 668265263 + (int)currentSeed * 982451653 + salt * 1620364959;
    n = (n ^ (n >> 13)) * 1274126177;
    return n ^ (n >> 16);
}

unsigned int Noise::hashInt(int x, int z, int salt) {
    return (unsigned int)hash2D(x, z, salt);
}

static float randomGridValue(int x, int z) {
    int h = hash2D(x, z, 0) & 0x7fffffff;
    return (float)h / (float)0x7fffffff;
}


static float smoothstep(float t) {
    return t * t * (3.0f - 2.0f * t);
}

float Noise::valueNoise2D(float x, float z) {
    int x0 = (int)floorf(x);
    int z0 = (int)floorf(z);
    int x1 = x0 + 1;
    int z1 = z0 + 1;

    float tx = x - x0;
    float tz = z - z0;

    float v00 = randomGridValue(x0, z0);
    float v10 = randomGridValue(x1, z0);
    float v01 = randomGridValue(x0, z1);
    float v11 = randomGridValue(x1, z1);

    float sx = smoothstep(tx);
    float sz = smoothstep(tz);

    float ix0 = v00 + (v10 - v00) * sx;
    float ix1 = v01 + (v11 - v01) * sx;

    return ix0 + (ix1 - ix0) * sz;
}

float Noise::biomeNoise2D(float x, float z) {
    // Offset grande para desacoplar este ruido del de altura del
    // terreno, aunque usen la misma función/semilla internamente
    return valueNoise2D(x + 10000.0f, z + 10000.0f);
}
// ---- 1.1, terrain generator 2 ----
int Noise::biomeNoiseQ12(int gx, int gz) {
    // position (g * 0.015 + 10000) in Q12: 0.015 * 2^32 in a 64-bit product, then the +10000 offset of biomeNoise2D
    const int xq = (int)(((long long)gx * 64424509LL) >> 20) + (10000 << 12);
    const int zq = (int)(((long long)gz * 64424509LL) >> 20) + (10000 << 12);
    const int x0 = xq >> 12, z0 = zq >> 12;
    const int tx = xq & 4095, tz = zq & 4095;
    const int v00 = (hash2D(x0, z0, 0) & 0x7fffffff) >> 19, v10 = (hash2D(x0 + 1, z0, 0) & 0x7fffffff) >> 19;
    const int v01 = (hash2D(x0, z0 + 1, 0) & 0x7fffffff) >> 19, v11 = (hash2D(x0 + 1, z0 + 1, 0) & 0x7fffffff) >> 19;
    const int sx = (((tx * tx) >> 12) * (3 * 4096 - 2 * tx)) >> 12;   // smoothstep, Q12
    const int sz = (((tz * tz) >> 12) * (3 * 4096 - 2 * tz)) >> 12;
    const int ix0 = v00 + (((v10 - v00) * sx) >> 12), ix1 = v01 + (((v11 - v01) * sx) >> 12);
    return ix0 + (((ix1 - ix0) * sz) >> 12);
}
