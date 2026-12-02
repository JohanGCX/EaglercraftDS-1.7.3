#ifndef FASTDIV_H
#define FASTDIV_H

// 1.1: exact unsigned division and modulo by small constants. The game is compiled as Thumb-1, which has no long multiply, so gcc turns
// every x / 100 or x % 100 into a call to __aeabi_uidivmod (~90 instructions). mulhi32 builds the high word of the 32 x 32 product from
// four 16 x 16 products (~18 instructions); the magic numbers are the usual round-up reciprocals, verified for every 32-bit x (the
// error of each one is at most 2^s). The results are bit-identical to the / and % operators, so the generated worlds do not change.

#include <nds/ndstypes.h>

static inline u32 mulhi32(u32 a, u32 b) {
    const u32 al = a & 0xFFFFu, ah = a >> 16, bl = b & 0xFFFFu, bh = b >> 16;
    const u32 lo = al * bl, m1 = ah * bl, m2 = al * bh;
    const u32 t = (lo >> 16) + (m1 & 0xFFFFu) + (m2 & 0xFFFFu);
    return ah * bh + (m1 >> 16) + (m2 >> 16) + (t >> 16);
}

template <u32 D> struct UDiv;
#define MC_UDIV(D, M, S) template <> struct UDiv<D> { static inline u32 q(u32 x) { return mulhi32(x, M##u) >> S; } };
// divisors whose reciprocal needs 33 bits: q = (t + (x - t) / 2) >> (s - 1)
#define MC_UDIV33(D, M, S) template <> struct UDiv<D> { static inline u32 q(u32 x) { const u32 t = mulhi32(x, M##u); return (t + ((x - t) >> 1)) >> (S - 1); } };
MC_UDIV(3, 2863311531, 1)
MC_UDIV(5, 3435973837, 2)
MC_UDIV(9, 954437177, 1)
MC_UDIV(12, 2863311531, 3)
MC_UDIV(17, 4042322161, 4)
MC_UDIV(20, 3435973837, 4)
MC_UDIV(26, 1321528399, 3)
MC_UDIV(6, 2863311531, 2)
MC_UDIV(40, 3435973837, 5)
MC_UDIV(48, 2863311531, 5)
MC_UDIV(77, 892460737, 4)
MC_UDIV(100, 1374389535, 5)
MC_UDIV33(7, 613566757, 3)
MC_UDIV33(19, 2938661835, 5)
MC_UDIV33(39, 2753184165, 6)
#undef MC_UDIV
#undef MC_UDIV33

template <u32 D> static inline u32 udivc(u32 x) { return UDiv<D>::q(x); }
// signed division truncating toward zero, like the / operator
template <u32 D> static inline int sdivc(int x) { return x < 0 ? -(int)UDiv<D>::q((u32)-x) : (int)UDiv<D>::q((u32)x); }
template <u32 D> static inline u32 umodc(u32 x) { return x - UDiv<D>::q(x) * D; }

#endif
