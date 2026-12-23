#include "PerlinNoise.h"
#include "Noise.h"
#include <math.h>

int PerlinNoise::permutations[512];
bool PerlinNoise::initialized = false;

void PerlinNoise::init(unsigned int seed) {
    // 1.1: every new Chunk object calls this; the table only depends on the seed, so it is built once per seed
    static unsigned int s_builtSeed = 0;
    if (initialized && seed == s_builtSeed) return;
    s_builtSeed = seed;
    int base[256];
    for (int i = 0; i < 256; i++) {
        base[i] = i;
    }

    for (int i = 0; i < 256; i++) {
        unsigned int roll = Noise::hashInt((int)seed, i, 500) % (256 - i);
        int j = i + (int)roll;
        int temp = base[i];
        base[i] = base[j];
        base[j] = temp;
    }

    for (int i = 0; i < 256; i++) {
        permutations[i] = base[i];
        permutations[i + 256] = base[i];
    }

    initialized = true;
}

float PerlinNoise::fade(float t) {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

float PerlinNoise::lerp(float t, float a, float b) {
    return a + t * (b - a);
}

float PerlinNoise::grad(int hash, float x, float y, float z) {
    int h = hash & 15;
    float u = h < 8 ? x : y;
    float v = h < 4 ? y : (h != 12 && h != 14 ? z : x);
    return ((h & 1) == 0 ? u : -u) + ((h & 2) == 0 ? v : -v);
}

float PerlinNoise::generateNoise3D(float x, float y, float z) {
    int X = (int)floorf(x) & 255;
    int Y = (int)floorf(y) & 255;
    int Z = (int)floorf(z) & 255;

    x -= floorf(x);
    y -= floorf(y);
    z -= floorf(z);

    float u = fade(x);
    float v = fade(y);
    float w = fade(z);

    int A  = permutations[X] + Y;
    int AA = permutations[A] + Z;
    int AB = permutations[A + 1] + Z;
    int B  = permutations[X + 1] + Y;
    int BA = permutations[B] + Z;
    int BB = permutations[B + 1] + Z;

    return lerp(w,
        lerp(v,
            lerp(u, grad(permutations[AA],     x,      y,      z),
                    grad(permutations[BA],     x-1.0f, y,      z)),
            lerp(u, grad(permutations[AB],     x,      y-1.0f, z),
                    grad(permutations[BB],     x-1.0f, y-1.0f, z))),
        lerp(v,
            lerp(u, grad(permutations[AA+1],   x,      y,      z-1.0f),
                    grad(permutations[BA+1],   x-1.0f, y,      z-1.0f)),
            lerp(u, grad(permutations[AB+1],   x,      y-1.0f, z-1.0f),
                    grad(permutations[BB+1],   x-1.0f, y-1.0f, z-1.0f))));
}

float PerlinNoise::fbmNoise2D(float x, float z) {
    const float BASE_FREQUENCY = 0.0625f;     // lowest octave: features about 16 noise units wide (80 blocks at the terrain's 0.2 scale)
    const float GAIN = 0.6f;                  // amplitude kept by each higher octave
    const float NORMALIZE = 1.0f / 2.38336f;  // 1 + 0.6 + 0.6^2 + ... + 0.6^5
    float total = 0.0f, amplitude = 1.0f, frequency = BASE_FREQUENCY;
    for (int i = 0; i < OCTAVE_COUNT; i++) {
        total += amplitude * generateNoise3D(x * frequency, z * frequency, 0.0f);
        amplitude *= GAIN;
        frequency *= 2.0f;
    }
    return total * NORMALIZE;
}

float PerlinNoise::octaveNoise2D(float x, float z) {
    float total = 0.0f;
    float frequency = 1.0f;

    for (int i = 0; i < OCTAVE_COUNT; i++) {
        total += generateNoise3D(x * frequency, z * frequency, 0.0f) / frequency;
        frequency /= 2.0f;
    }

    return total;
}
// ---- 1.1, terrain generator 2: integer version (see PerlinNoise.h) ----
static inline int fadeQ12(int t) {                     // t^3 (t (6t - 15) + 10), Q12
    const int t3 = (((t * t) >> 12) * t) >> 12;
    return (t3 * (((t * (t * 6 - 15 * 4096)) >> 12) + 10 * 4096)) >> 12;
}

static inline int gradQ12(int h, int x, int y) {      // generateNoise3D's grad with z = 0
    h &= 15;
    const int u = h < 8 ? x : y;
    const int v = h < 4 ? y : ((h == 12 || h == 14) ? x : 0);
    return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
}

static inline int lerpQ12(int t, int a, int b) { return a + ((t * (b - a)) >> 12); }

int PerlinNoise::noise2DQ12(int xq, int zq) {
    const int X = (xq >> 12) & 255, Y = (zq >> 12) & 255;
    const int x = xq & 4095, y = zq & 4095;
    const int u = fadeQ12(x), v = fadeQ12(y);
    const int* p = permutations;
    const int A = p[X] + Y, AA = p[A], AB = p[A + 1];
    const int B = p[X + 1] + Y, BA = p[B], BB = p[B + 1];
    return lerpQ12(v, lerpQ12(u, gradQ12(p[AA], x, y), gradQ12(p[BA], x - 4096, y)),
                      lerpQ12(u, gradQ12(p[AB], x, y - 4096), gradQ12(p[BB], x - 4096, y - 4096)));
}

int PerlinNoise::retroOctaveQ12(int gx, int gz) {
    // 0.2f = 13421773 / 2^26 exactly; octave i samples at x / 2^i with amplitude 2^i (octaveNoise2D), so the Q12 input is the product
    // shifted by 14 + i
    const long long px = (long long)gx * 13421773LL, pz = (long long)gz * 13421773LL;
    int total = 0;
    for (int i = 0; i < OCTAVE_COUNT; i++) total += noise2DQ12((int)(px >> (14 + i)), (int)(pz >> (14 + i))) << i;
    return total;
}

int PerlinNoise::terrainReliefQ12(int gx, int gz) {
    // octave i samples (g / 80) * 2^i (g * 0.2 noise scale * 0.0625 base frequency); 2^32 / 80 in a 64-bit product gives that in Q32
    static const int AMP[OCTAVE_COUNT] = { 5843, 3506, 2104, 1262, 757, 454 };   // 0.6^i * 3.4 / 2.38336, Q12
    const long long px = (long long)gx * 53687091LL, pz = (long long)gz * 53687091LL;
    int total = 0;
    for (int i = 0; i < OCTAVE_COUNT; i++)
        total += AMP[i] * noise2DQ12((int)(px >> (20 - i)), (int)(pz >> (20 - i)));
    return total >> 12;
}
