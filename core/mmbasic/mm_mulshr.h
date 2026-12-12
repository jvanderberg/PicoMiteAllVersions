/*
 * mm_mulshr.h - MULSHR(a, b, bits): (a * b) >> bits through a 128-bit
 * product, the magnitude shifted and the sign applied after, so the result
 * rounds toward zero. The interpreter's MULSHR( and the VM's, with the
 * sqrshr, mulshr and mulshradd operations of '!FAST and '!ASM code, all
 * compute it here.
 */
#ifndef MM_MULSHR_H
#define MM_MULSHR_H

#include <stdint.h>
#include "MMBasic.h" /* error */

static inline uint64_t mm_uabs64(int64_t v) {
    if (v >= 0) return (uint64_t)v;
    return (uint64_t)(-(v + 1)) + 1u;
}

static inline int64_t mm_mulshr(int64_t a, int64_t b, int bits) {
    uint64_t ua, ub;
    uint64_t a0, a1, b0, b1;
    uint64_t p0, p1, p2, p3;
    uint64_t hi, lo, add, mag;
    int negative;

    if (bits < 0 || bits > 62)
        error("Number out of bounds");

    ua = mm_uabs64(a);
    ub = mm_uabs64(b);
    negative = ((a < 0) != (b < 0));

    a0 = ua & 0xFFFFFFFFu;
    a1 = ua >> 32;
    b0 = ub & 0xFFFFFFFFu;
    b1 = ub >> 32;

    p0 = a0 * b0;
    p1 = a0 * b1;
    p2 = a1 * b0;
    p3 = a1 * b1;

    lo = p0;
    hi = p3;

    add = p1 << 32;
    lo += add;
    if (lo < add) hi++;
    hi += p1 >> 32;

    add = p2 << 32;
    lo += add;
    if (lo < add) hi++;
    hi += p2 >> 32;

    if (bits == 0) {
        if (hi != 0) error("Integer overflow");
        mag = lo;
    } else {
        mag = (hi << (64 - bits)) | (lo >> bits);
    }

    if (!negative) {
        if (mag > (uint64_t)INT64_MAX) error("Integer overflow");
        return (int64_t)mag;
    }

    if (mag > (uint64_t)INT64_MAX + 1u) error("Integer overflow");
    return -(int64_t)mag;
}

#endif
