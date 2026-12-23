#include "ColorMaps.h"
#include "ColorMapData.h"
#include <stdlib.h>
#include <string.h>

static const unsigned char* s_grass = GRASS_TABLE;
static const unsigned char* s_foliage = FOLIAGE_TABLE;
static unsigned char* s_custom = nullptr;   // las dos tablas de un texture pack (solo existe con un pack que las trae)

// ColorizerGrass.getGrassColor: humedad *= temperatura; x = (1 - temperatura) * 255; y = (1 - humedad) * 255
// 1.1: the table position is turned into 8.8 fixed point once and the bilinear blend is done in integers (before: 12 software float
// lerps per colour, two colours per column, also for every chunk loaded from the SD). The colours can differ by 1 from the float version.
static void tablePos(float temperature, float humidity, int& base, int& u, int& v) {
    humidity *= temperature;
    int qx = (int)((1.0f - temperature) * (255.0f * 256.0f / 8.0f));
    int qy = (int)((1.0f - humidity) * (255.0f * 256.0f / 8.0f));
    if (qx < 0) qx = 0;
    if (qy < 0) qy = 0;
    if (qx > 8191) qx = 8191;
    if (qy > 8191) qy = 8191;
    base = ((qy >> 8) * 33 + (qx >> 8)) * 3;
    u = qx & 255;
    v = qy & 255;
}

static void blend(const unsigned char* table, int base, int u, int v, u8& r, u8& g, u8& b) {
    const unsigned char* p00 = table + base;
    const unsigned char* p01 = p00 + 33 * 3;
    int out[3];
    for (int c = 0; c < 3; c++) {
        const int a = p00[c] * 256 + (p00[c + 3] - p00[c]) * u;   // Q8
        const int d = p01[c] * 256 + (p01[c + 3] - p01[c]) * u;
        out[c] = (a * 256 + (d - a) * v + 32768) >> 16;
    }
    r = (u8)out[0];
    g = (u8)out[1];
    b = (u8)out[2];
}

void ColorMaps::grass(float temperature, float humidity, u8& r, u8& g, u8& b) {
    int base, u, v;
    tablePos(temperature, humidity, base, u, v);
    blend(s_grass, base, u, v, r, g, b);
}

void ColorMaps::foliage(float temperature, float humidity, u8& r, u8& g, u8& b) {
    int base, u, v;
    tablePos(temperature, humidity, base, u, v);
    blend(s_foliage, base, u, v, r, g, b);
}

void ColorMaps::bothQ8(int temperature, int humidity, u8* grassRgb, u8* foliageRgb) {
    if (temperature < 0) temperature = 0; else if (temperature > 256) temperature = 256;
    if (humidity < 0) humidity = 0; else if (humidity > 256) humidity = 256;
    humidity = (humidity * temperature) >> 8;            // ColorizerGrass: rainfall *= temperature
    int qx = ((256 - temperature) * 8160) >> 8;          // (1 - t) * 255 * 256 / 8, as tablePos
    int qy = ((256 - humidity) * 8160) >> 8;
    if (qx > 8191) qx = 8191;
    if (qy > 8191) qy = 8191;
    const int base = ((qy >> 8) * 33 + (qx >> 8)) * 3, u = qx & 255, v = qy & 255;
    blend(s_grass, base, u, v, grassRgb[0], grassRgb[1], grassRgb[2]);
    blend(s_foliage, base, u, v, foliageRgb[0], foliageRgb[1], foliageRgb[2]);
}

void ColorMaps::both(float temperature, float humidity, u8* grassRgb, u8* foliageRgb) {
    int base, u, v;
    tablePos(temperature, humidity, base, u, v);
    blend(s_grass, base, u, v, grassRgb[0], grassRgb[1], grassRgb[2]);
    blend(s_foliage, base, u, v, foliageRgb[0], foliageRgb[1], foliageRgb[2]);
}

void ColorMaps::useDefault() {
    s_grass = GRASS_TABLE;
    s_foliage = FOLIAGE_TABLE;
    free(s_custom);
    s_custom = nullptr;
}

bool ColorMaps::setCustom(const u8* grassTable, const u8* foliageTable) {
    if (!grassTable && !foliageTable) { useDefault(); return true; }
    if (!s_custom) s_custom = (unsigned char*)malloc(2 * TABLE_BYTES);
    if (!s_custom) { useDefault(); return false; }
    memcpy(s_custom, grassTable ? grassTable : GRASS_TABLE, TABLE_BYTES);
    memcpy(s_custom + TABLE_BYTES, foliageTable ? foliageTable : FOLIAGE_TABLE, TABLE_BYTES);
    s_grass = s_custom;
    s_foliage = s_custom + TABLE_BYTES;
    return true;
}

const u8* ColorMaps::grassTable() { return s_grass; }
const u8* ColorMaps::foliageTable() { return s_foliage; }
