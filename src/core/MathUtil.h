#ifndef CORE_MATHUTIL_H
#define CORE_MATHUTIL_H

#include <math.h>

#include <NiPoint2.h>

#include "core/Angles.h"

// A double operation's result as the original's game thread produced it: Direct3D sets the x87 to 24-bit precision
// at CreateDevice (no D3DCREATE_FPU_PRESERVE; the oracle reads fpcw 0x7F), so from then on every double add,
// multiply and divide there is rounded to a float's mantissa. Wrap each such operation whose result must match.
// Intrinsics, because /fp:fast may drop a (double)(float) round trip.
#ifdef PIRATES_MODERN
#if defined(__aarch64__)
// No SSE: the same rounding (to nearest even) as cvtsd2ss / cvtss2sd; the macOS build has no fast-math
// (-ffp-contract=off), so the round trip stays.
__forceinline double X87Single(double value) {
    return (double)(float)value;
}
#else
#include <emmintrin.h>
__forceinline double X87Single(double value) {
    __m128d d = _mm_set_sd(value);
    return _mm_cvtsd_f64(_mm_cvtss_sd(d, _mm_cvtsd_ss(_mm_setzero_ps(), d)));
}
#endif
#else
__forceinline double X87Single(double value) {
    return value;  // the x87 does it
}
#endif

// (int)value as the original's __ftol2 does it: truncated to 64 bits (fistp qword), the low 32 kept. So NaN and
// anything outside the 64-bit range give 0, the low half of 0x8000000000000000, where x64's 32-bit cvttsd2si gives
// 0x80000000 (an index that faults). Use where such a value reaches an index.
//
// IsNanUnderFastMath: true for a NaN in the modern build. The original's x87 compares are false for NaN, as
// /fp:precise's are, but /fp:fast may compile `a < b` as `!(a >= b)`, which is true for NaN; test this first where
// a NaN must pass a compare as it did in the original. False (and folded away) in the matching build.
#ifdef PIRATES_MODERN
__forceinline int X87Ftol(double value) {
#if defined(__aarch64__)
    // arm64's conversion saturates; cvttsd2si 64-bit gives 0x8000000000000000 (low half 0) for NaN and for
    // anything outside [-2^63, 2^63).
    if (!(value >= -9223372036854775808.0 && value < 9223372036854775808.0)) {
        return 0;
    }
    return (int)(unsigned int)(unsigned long long)(long long)value;
#elif defined(_M_X64)
    return (int)_mm_cvttsd_si64(_mm_set_sd(value));
#else
    return (int)(long long)value;
#endif
}
__forceinline bool IsNanUnderFastMath(float value) {
    union {
        float f;
        unsigned int u;
    } bits;
    bits.f = value;
    return (bits.u & 0x7fffffff) > 0x7f800000;
}
#else
__forceinline int X87Ftol(double value) {
    return (int)value;  // __ftol2
}
__forceinline bool IsNanUnderFastMath(float) {
    return false;
}
#endif

// A heading from degrees, wrapping past a full turn as the original's __ftol2 does (ANGLE_DEGREES is for constants
// under 180). Where the original multiplied by the negative constant, write X87Ftol(degrees * -ANGLE_UNITS_PER_DEGREE)
// rather than negating this: the values are the same, and the matching build keeps the original's negative constant.
__forceinline int DegreesToHeading(double degrees) {
    return X87Ftol(degrees * ANGLE_UNITS_PER_DEGREE);
}

// Rounds to the nearest integer, halves toward zero.
__forceinline int RoundHalfTowardZero(double value) {
    double whole;
    double fraction = modf(value, &whole);
    if (fraction < 0.0) {
        return (int)(whole - (fraction < -0.5 ? 1 : 0));
    }
    return (int)(whole + (fraction > 0.5 ? 1 : 0));
}

// base to the power exponent (exponent >= 0), by squaring.
__forceinline int IntPower(int base, int exponent) {
    int result = 1;
    for (;;) {
        if (exponent & 1) {
            result *= base;
        }
        exponent >>= 1;
        if (exponent == 0) {
            return result;
        }
        base *= base;
    }
}

// value cut to `places` decimal places, toward zero.
__forceinline float TruncateToPlaces(double value, int places) {
    double whole;
    double fraction = modf(value, &whole);
    return (float)((float)(int)(fraction * IntPower(10, places)) / IntPower(10, places) + whole);
}

// Steps the seed as RandomUnit does and returns a number in [0, n): the seed as a fraction of 2^32, times n.
// Inlined at some callers (SoundGroup::Start).
inline unsigned int RandomBelow(unsigned int* seed, unsigned int n) {
    *seed = *seed * 214013 + 2531011;
    return (unsigned int)((double)*seed * (double)n * (1.0 / 4294967296.0));
}

// Steps the seed (seed * 214013 + 2531011, the CRT rand's generator, all 32 bits) and returns it as a fraction of
// 2^32, in [0, 1). render/WaterSparkle's random numbers; inlined at most of its callers (its body is in
// audio/LandBattleSounds.cpp).
float RandomUnit(unsigned int* seed);

// ---- Segments in the plane (core/MathUtil.cpp)

// Whether segments aStart-aEnd and bStart-bEnd cross; where goes to *hit. Nearly parallel segments (within 0.005)
// count only when an end of the first lies on the second.
bool IntersectSegments2D(NiPoint2 aStart, NiPoint2 aEnd, NiPoint2 bStart, NiPoint2 bEnd, NiPoint2* hit);
// The distance from point to the nearest point of the segment start-end.
float DistanceToSegment2D(NiPoint2 point, NiPoint2 start, NiPoint2 end);

#endif
