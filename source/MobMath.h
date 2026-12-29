#ifndef MOBMATH_H
#define MOBMATH_H

#include <math.h>
#include <nds/arm9/trig_lut.h>

// 1.1: the mob AI used double atan2 / sin / cos (soft-float on the DS: thousands of cycles each, several per mob per tick). These are float
// versions good to about 0.001 degree (atan2) and 1/4096 (sin, cos; Beta's MathHelper.sin is itself a 65536-entry table).
namespace MobMath {
    // atan2(y, x) in degrees, -180..180 (polynomial on [0, 1], max error ~1e-5 rad)
    inline float atan2Deg(double yd, double xd) {
        const float y = (float)yd, x = (float)xd;
        const float ax = fabsf(x), ay = fabsf(y);
        if (ax == 0.0f && ay == 0.0f) return 0.0f;
        const bool swap = ay > ax;
        const float a = swap ? ax / ay : ay / ax;
        const float s = a * a;
        float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
        if (swap) r = 1.57079637f - r;
        if (x < 0.0f) r = 3.14159274f - r;
        if (y < 0.0f) r = -r;
        return r * 57.2957795f;
    }
    inline int lutAngle(float deg) { return (int)(deg * (32768.0f / 360.0f)); }   // libnds angle units: 32768 per turn
    inline float sinDeg(float deg) { return (float)sinLerp((s16)(lutAngle(deg) & 0x7FFF)) * (1.0f / 4096.0f); }
    inline float cosDeg(float deg) { return (float)cosLerp((s16)(lutAngle(deg) & 0x7FFF)) * (1.0f / 4096.0f); }
}

#endif
