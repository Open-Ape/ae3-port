// PS2 instructions as C++ functions. One function per instruction, named after it.
//
// EE_EXACT defined:  float arithmetic bit for bit like the console, four numbers at a time (ps2_exact_simd.h).
// EE_SOFT too:       the same results from software arithmetic, for tests (ps2float/, link ps2float.c). Ignores MXCSR.
// otherwise:         SSE.
// Without EE_SOFT the caller has set MXCSR to truncate, flush to zero, denormals are zero.
// Everything that is not float arithmetic is the same code, and the console's result, in both forms.
//
// Vector registers: lane 0 = lowest word = x. Destination masks and fields are the bits
// x = 1, y = 2, z = 4, w = 8, as in the arguments of the old compiler's builtins.
// General registers: 128 bits. Instructions of 32 and 64 bits take and return the low 64 bits.
#ifndef EE_H
#define EE_H

#include <stdint.h>
#include <smmintrin.h>
#ifdef EE_SOFT
#ifndef EE_EXACT
#define EE_EXACT
#endif
#include "ps2float/ps2float.h"
#elif defined(EE_EXACT)
#include "ps2_exact_simd.h"
#endif

typedef float ee_v4 __attribute__((vector_size(16)));
typedef int32_t ee_i4 __attribute__((vector_size(16)));
typedef uint32_t ee_u4 __attribute__((vector_size(16)));
typedef int16_t ee_h8 __attribute__((vector_size(16)));
typedef uint16_t ee_uh8 __attribute__((vector_size(16)));
typedef int8_t ee_b16 __attribute__((vector_size(16)));
typedef uint8_t ee_ub16 __attribute__((vector_size(16)));
typedef int64_t ee_d2 __attribute__((vector_size(16)));
typedef uint64_t ee_ud2 __attribute__((vector_size(16)));
typedef unsigned __int128 ee_u128;

#define EE_FN static inline
enum { EE_X = 1, EE_Y = 2, EE_Z = 4, EE_W = 8, EE_XYZ = 7, EE_XYZW = 15 };

// ---------------------------------------------------------------- bits

EE_FN uint32_t ee_bits(float f) { return __builtin_bit_cast(uint32_t, f); }
EE_FN float ee_float(uint32_t u) { return __builtin_bit_cast(float, u); }
EE_FN uint64_t ee_bits_d(double d) { return __builtin_bit_cast(uint64_t, d); }
EE_FN double ee_double(uint64_t u) { return __builtin_bit_cast(double, u); }
EE_FN ee_v4 ee_vec(ee_u128 g) { return __builtin_bit_cast(ee_v4, g); }
EE_FN ee_u128 ee_gpr(ee_v4 v) { return __builtin_bit_cast(ee_u128, v); }
EE_FN uint64_t ee_lo(ee_u128 g) { return (uint64_t)g; }
EE_FN uint64_t ee_hi(ee_u128 g) { return (uint64_t)(g >> 64); }
// A 32- or 64-bit instruction leaves the upper half of its destination as it was.
EE_FN ee_u128 ee_setlo(ee_u128 g, uint64_t lo) { return ((g >> 64) << 64) | lo; }
EE_FN uint64_t ee_sx32(uint32_t w) { return (uint64_t)(int64_t)(int32_t)w; }
EE_FN ee_v4 ee_splat(float f) { return ee_v4{f, f, f, f}; }
EE_FN ee_v4 ee_vf0() { return ee_v4{0.0f, 0.0f, 0.0f, 1.0f}; }
EE_FN float ee_getx(ee_v4 v) { return v[0]; }
EE_FN ee_v4 ee_setx(ee_v4 v, float f) { return (ee_v4)_mm_move_ss((__m128)v, _mm_set_ss(f)); }

// Lanes of the mask from b, the others from a.
EE_FN ee_v4 ee_blend(int mask, ee_v4 a, ee_v4 b)
{
    switch (mask & 15) {
#define EE_CASE(m) case m: return (ee_v4)_mm_blend_ps((__m128)a, (__m128)b, m);
    EE_CASE(1) EE_CASE(2) EE_CASE(3) EE_CASE(4) EE_CASE(5) EE_CASE(6) EE_CASE(7) EE_CASE(8)
    EE_CASE(9) EE_CASE(10) EE_CASE(11) EE_CASE(12) EE_CASE(13) EE_CASE(14)
#undef EE_CASE
    case 15: return b;
    default: return a;
    }
}
EE_FN int ee_lane_of(int field) { return field == EE_X ? 0 : field == EE_Y ? 1 : field == EE_Z ? 2 : 3; }
EE_FN float ee_field(ee_v4 v, int field) { return v[ee_lane_of(field)]; }
EE_FN ee_v4 ee_bc(ee_v4 v, int field)
{
    const __m128 a = (__m128)v;
    switch (field) {
    case EE_X: return (ee_v4)_mm_shuffle_ps(a, a, 0x00);
    case EE_Y: return (ee_v4)_mm_shuffle_ps(a, a, 0x55);
    case EE_Z: return (ee_v4)_mm_shuffle_ps(a, a, 0xAA);
    default: return (ee_v4)_mm_shuffle_ps(a, a, 0xFF);
    }
}
EE_FN ee_v4 ee_yzx(ee_v4 v) { return (ee_v4)_mm_shuffle_ps((__m128)v, (__m128)v, _MM_SHUFFLE(3, 0, 2, 1)); }
EE_FN ee_v4 ee_zxy(ee_v4 v) { return (ee_v4)_mm_shuffle_ps((__m128)v, (__m128)v, _MM_SHUFFLE(3, 1, 0, 2)); }

// ---------------------------------------------------------------- comparison, minimum, conversion (vectors)
// Exponent 255 is a normal number and there is no NaN, so the integer units do this.

EE_FN ee_v4 ee_maxv(ee_v4 a, ee_v4 b)
{
    const __m128i x = (__m128i)a, y = (__m128i)b;
    return (ee_v4)_mm_blendv_ps((__m128)_mm_max_epi32(x, y), (__m128)_mm_min_epi32(x, y), (__m128)_mm_and_si128(x, y));
}
EE_FN ee_v4 ee_minv(ee_v4 a, ee_v4 b)
{
    const __m128i x = (__m128i)a, y = (__m128i)b;
    return (ee_v4)_mm_blendv_ps((__m128)_mm_min_epi32(x, y), (__m128)_mm_max_epi32(x, y), (__m128)_mm_and_si128(x, y));
}
EE_FN ee_v4 ee_absv(ee_v4 a) { return (ee_v4)((ee_u4)a & 0x7FFFFFFFu); }

// Float to integer with 0, 4, 12 or 15 fraction bits: truncates, saturates.
EE_FN ee_v4 ee_ftoiv(ee_v4 a, int fraction)
{
    const __m128i x = (__m128i)a;
    const __m128 scaled = fraction ? _mm_mul_ps((__m128)a, _mm_set1_ps((float)(1 << fraction))) : (__m128)a;
    // 80000000 is what SSE gives for everything out of range; right for negative numbers.
    const __m128i high = _mm_cmpgt_epi32(x, _mm_set1_epi32(0x4EFFFFFF - (fraction << 23)));
    return (ee_v4)_mm_xor_si128(_mm_cvttps_epi32(scaled), high);
}
// Integer to float: truncates. The low bits that do not fit are cleared first, so any rounding mode is right.
EE_FN ee_v4 ee_itofv(ee_v4 a, int fraction)
{
    const __m128i x = (__m128i)a;
    const __m128i mag = _mm_abs_epi32(x);
    __m128i low = _mm_srli_epi32(mag, 24);
    low = _mm_or_si128(low, _mm_srli_epi32(low, 1));
    low = _mm_or_si128(low, _mm_srli_epi32(low, 2));
    low = _mm_or_si128(low, _mm_srli_epi32(low, 4));
    const __m128 sign = (__m128)_mm_and_si128(x, _mm_set1_epi32((int)0x80000000u));
    __m128 r = _mm_or_ps(_mm_cvtepi32_ps(_mm_andnot_si128(low, mag)), sign);
    if (fraction)
        r = _mm_mul_ps(r, _mm_set1_ps(1.0f / (float)(1 << fraction)));
    return (ee_v4)r;
}

// ---------------------------------------------------------------- float arithmetic, four lanes

#if defined(EE_EXACT) && !defined(EE_SOFT)
// Accumulator overflow is not carried from one instruction to the next; see README.
EE_FN ee_v4 ee_addv(ee_v4 a, ee_v4 b) { return (ee_v4)ps2x_exact::add((__m128)a, (__m128)b); }
EE_FN ee_v4 ee_subv(ee_v4 a, ee_v4 b) { return (ee_v4)ps2x_exact::sub((__m128)a, (__m128)b); }
EE_FN ee_v4 ee_mulv(ee_v4 a, ee_v4 b) { return (ee_v4)ps2x_exact::mul((__m128)a, (__m128)b); }
EE_FN ee_v4 ee_maddv(ee_v4 acc, ee_v4 a, ee_v4 b) { return (ee_v4)ps2x_exact::madd((__m128)acc, (__m128)a, (__m128)b); }
EE_FN ee_v4 ee_msubv(ee_v4 acc, ee_v4 a, ee_v4 b) { return (ee_v4)ps2x_exact::msub((__m128)acc, (__m128)a, (__m128)b); }
EE_FN float ee_div1(float a, float b) { return ps2x_exact::any::div(a, b); }
EE_FN float ee_sqrt1(float a) { return ps2x_exact::any::sqrt(a); }
EE_FN float ee_rsqrt1(float a, float b) { return ps2x_exact::any::rsqrt(a, b); }
#elif defined(EE_EXACT)
// Accumulator overflow is not carried from one instruction to the next (last argument 0); see README.
#define EE_LANES(expr) ee_u4 r; for (int i = 0; i < 4; i++) r[i] = ps2f_raw(expr); return (ee_v4)r
EE_FN ee_v4 ee_addv(ee_v4 a, ee_v4 b) { const ee_u4 x = (ee_u4)a, y = (ee_u4)b; EE_LANES(ps2f_add(x[i], y[i])); }
EE_FN ee_v4 ee_subv(ee_v4 a, ee_v4 b) { const ee_u4 x = (ee_u4)a, y = (ee_u4)b; EE_LANES(ps2f_sub(x[i], y[i])); }
EE_FN ee_v4 ee_mulv(ee_v4 a, ee_v4 b) { const ee_u4 x = (ee_u4)a, y = (ee_u4)b; EE_LANES(ps2f_mul(x[i], y[i])); }
EE_FN ee_v4 ee_maddv(ee_v4 acc, ee_v4 a, ee_v4 b) { const ee_u4 c = (ee_u4)acc, x = (ee_u4)a, y = (ee_u4)b; EE_LANES(ps2f_madd(c[i], x[i], y[i], 0)); }
EE_FN ee_v4 ee_msubv(ee_v4 acc, ee_v4 a, ee_v4 b) { const ee_u4 c = (ee_u4)acc, x = (ee_u4)a, y = (ee_u4)b; EE_LANES(ps2f_msub(c[i], x[i], y[i], 0)); }
#undef EE_LANES
EE_FN float ee_div1(float a, float b) { return ee_float(ps2f_raw(ps2f_div(ee_bits(a), ee_bits(b)))); }
EE_FN float ee_sqrt1(float a) { return ee_float(ps2f_raw(ps2f_sqrt(ee_bits(a) & 0x7FFFFFFFu))); }
EE_FN float ee_rsqrt1(float a, float b) { return ee_float(ps2f_raw(ps2f_rsqrt(ee_bits(a), ee_bits(b)))); }
#else
// Exponent 255 would be infinity or NaN: operands are limited to the largest IEEE number ...
EE_FN __m128 ee_fin(ee_v4 a)
{
    const __m128i x = _mm_min_epi32((__m128i)a, _mm_set1_epi32(0x7F7FFFFF));
    return (__m128)_mm_min_epu32(x, _mm_set1_epi32((int)0xFF7FFFFFu));
}
// ... and a result that reaches it becomes the PS2's largest number, 7FFFFFFF, with its sign.
EE_FN ee_v4 ee_fout(__m128 r)
{
    const __m128i x = (__m128i)r;
    const __m128i big = _mm_cmpgt_epi32(_mm_and_si128(x, _mm_set1_epi32(0x7FFFFFFF)), _mm_set1_epi32(0x7F7FFFFE));
    return (ee_v4)_mm_or_si128(x, _mm_srli_epi32(big, 1));
}
EE_FN ee_v4 ee_addv(ee_v4 a, ee_v4 b) { return ee_fout(_mm_add_ps(ee_fin(a), ee_fin(b))); }
EE_FN ee_v4 ee_subv(ee_v4 a, ee_v4 b) { return ee_fout(_mm_sub_ps(ee_fin(a), ee_fin(b))); }
EE_FN ee_v4 ee_mulv(ee_v4 a, ee_v4 b) { return ee_fout(_mm_mul_ps(ee_fin(a), ee_fin(b))); }
// A product that overflows decides the result alone, as on the console.
EE_FN ee_v4 ee_macv(ee_v4 acc, ee_v4 product, bool negate)
{
    const __m128i p = _mm_xor_si128((__m128i)product, _mm_set1_epi32(negate ? (int)0x80000000u : 0));
    const __m128i over = _mm_cmpeq_epi32(_mm_and_si128(p, _mm_set1_epi32(0x7FFFFFFF)), _mm_set1_epi32(0x7FFFFFFF));
    const ee_v4 sum = ee_fout(_mm_add_ps(ee_fin(acc), ee_fin((ee_v4)p)));
    return (ee_v4)_mm_blendv_ps((__m128)sum, (__m128)p, (__m128)over);
}
EE_FN ee_v4 ee_maddv(ee_v4 acc, ee_v4 a, ee_v4 b) { return ee_macv(acc, ee_mulv(a, b), false); }
EE_FN ee_v4 ee_msubv(ee_v4 acc, ee_v4 a, ee_v4 b) { return ee_macv(acc, ee_mulv(a, b), true); }
// The result of a division or a root stops at 7F7FFFFF. The compiled C code adds and multiplies with the PC's own instructions, and for
// those 7FFFFFFF is a NaN: a length of zero would leave NaNs in the game's variables, where the console has zeros.
EE_FN float ee_with_sign(__m128 r, uint32_t sign)
{
    return ee_float((ee_bits(ee_getx((ee_v4)ee_fin((ee_v4)r))) & 0x7FFFFFFFu) | (sign & 0x80000000u));
}
EE_FN float ee_div1(float a, float b)
{
    return ee_with_sign(_mm_div_ss(ee_fin(ee_splat(a)), ee_fin(ee_splat(b))), ee_bits(a) ^ ee_bits(b));
}
EE_FN float ee_sqrt1(float a) { return ee_with_sign(_mm_sqrt_ss(ee_fin(ee_absv(ee_splat(a)))), 0); }
EE_FN float ee_rsqrt1(float a, float b)
{
    const __m128 root = _mm_sqrt_ss(ee_fin(ee_absv(ee_splat(b))));
    return ee_with_sign(_mm_div_ss(ee_fin(ee_splat(a)), root), ee_bits(a));
}
#endif

// ---------------------------------------------------------------- FPU

EE_FN float ee_add_s(float a, float b) { return ee_getx(ee_addv(ee_splat(a), ee_splat(b))); }
EE_FN float ee_sub_s(float a, float b) { return ee_getx(ee_subv(ee_splat(a), ee_splat(b))); }
EE_FN float ee_mul_s(float a, float b) { return ee_getx(ee_mulv(ee_splat(a), ee_splat(b))); }
EE_FN float ee_madd_s(float acc, float a, float b) { return ee_getx(ee_maddv(ee_splat(acc), ee_splat(a), ee_splat(b))); }
EE_FN float ee_msub_s(float acc, float a, float b) { return ee_getx(ee_msubv(ee_splat(acc), ee_splat(a), ee_splat(b))); }
EE_FN float ee_adda_s(float a, float b) { return ee_add_s(a, b); } // these five return the new accumulator
EE_FN float ee_suba_s(float a, float b) { return ee_sub_s(a, b); }
EE_FN float ee_mula_s(float a, float b) { return ee_mul_s(a, b); }
EE_FN float ee_madda_s(float acc, float a, float b) { return ee_madd_s(acc, a, b); }
EE_FN float ee_msuba_s(float acc, float a, float b) { return ee_msub_s(acc, a, b); }
EE_FN float ee_div_s(float a, float b) { return ee_div1(a, b); }
EE_FN float ee_sqrt_s(float a) { return ee_sqrt1(a); }             // of the absolute value
EE_FN float ee_rsqrt_s(float a, float b) { return ee_rsqrt1(a, b); } // a / sqrt(|b|)
EE_FN float ee_mov_s(float a) { return a; }
EE_FN float ee_neg_s(float a) { return ee_float(ee_bits(a) ^ 0x80000000u); }
EE_FN float ee_abs_s(float a) { return ee_float(ee_bits(a) & 0x7FFFFFFFu); }
EE_FN float ee_max_s(float a, float b) { return ee_getx(ee_maxv(ee_splat(a), ee_splat(b))); }
EE_FN float ee_min_s(float a, float b) { return ee_getx(ee_minv(ee_splat(a), ee_splat(b))); }
// Order of a number as an integer. Denormals are zero, and both zeros are equal.
EE_FN int32_t ee_order(float a)
{
    const uint32_t u = ee_bits(a);
    const int32_t mag = (u & 0x7F800000u) ? (int32_t)(u & 0x7FFFFFFFu) : 0;
    return (u >> 31) ? -mag : mag;
}
EE_FN bool ee_lt_s(float a, float b) { return ee_order(a) < ee_order(b); }
EE_FN bool ee_le_s(float a, float b) { return ee_order(a) <= ee_order(b); }
EE_FN bool ee_eq_s(float a, float b) { return ee_order(a) == ee_order(b); }
EE_FN float ee_cvt_s_w(int32_t w) { return ee_getx(ee_itofv(ee_splat(ee_float((uint32_t)w)), 0)); }
EE_FN int32_t ee_cvt_w_s(float a) { return (int32_t)ee_bits(ee_getx(ee_ftoiv(ee_splat(a), 0))); }

// ---------------------------------------------------------------- double
// The console has no unit for this: the game calls libgcc's software routines (dpadd, dpmul, ...) as Sony built
// them. They truncate, know no denormals, and convert to a float that has no infinity. Integer code, so the
// caller's MXCSR does not matter; the same in both forms.

struct ee_dparts { int kind, sign, exp; uint64_t frac; }; // kind: 0 NaN, 1 infinity, 2 zero, 3 number (frac has 60 bits below 1.0)
EE_FN ee_dparts ee_unpack_d(double d)
{
    const uint64_t u = ee_bits_d(d), f = u & 0xFFFFFFFFFFFFFull;
    const int e = (int)(u >> 52) & 0x7FF, s = (int)(u >> 63);
    if (e == 0) return {2, s, 0, 0};
    if (e == 0x7FF) return f ? ee_dparts{0, s, 0, f} : ee_dparts{1, s, 0, 0};
    return {3, s, e - 1023, (f | 0x10000000000000ull) << 8};
}
EE_FN double ee_pack_d(ee_dparts p)
{
    uint64_t f = 0, e = 0;
    if (p.kind == 0) { e = 0x7FF; f = p.frac | 0x8000000000000ull; }
    else if (p.kind == 1) e = 0x7FF;
    else if (p.kind == 3 && p.frac != 0 && p.exp >= -1022) {
        if (p.exp > 1023) e = 0x7FF;
        else { e = (uint64_t)(p.exp + 1023); f = p.frac >> 8; }
    }
    return ee_double((uint64_t)p.sign << 63 | e << 52 | (f & 0xFFFFFFFFFFFFFull));
}
EE_FN uint64_t ee_shift_jam(uint64_t f, int n) // right shift that keeps lost bits in the lowest one
{
    return n == 0 ? f : (f >> n) | ((f & ((1ull << n) - 1)) != 0);
}
EE_FN double ee_addsub_d(double x, double y, int flip)
{
    ee_dparts a = ee_unpack_d(x), b = ee_unpack_d(y);
    b.sign ^= flip;
    if (a.kind == 0) return ee_pack_d(a);
    if (b.kind == 0) return ee_pack_d(b);
    if (a.kind == 1) return ee_pack_d(b.kind == 1 && a.sign != b.sign ? ee_dparts{0, 0, 0, 0} : a);
    if (b.kind == 1) return ee_pack_d(b);
    if (b.kind == 2) { if (a.kind == 2) a.sign &= b.sign; return ee_pack_d(a); }
    if (a.kind == 2) return ee_pack_d(b);
    const int diff = a.exp - b.exp;
    if (diff > 0) b.frac = diff < 64 ? ee_shift_jam(b.frac, diff) : 0;
    if (diff < 0) { a.frac = diff > -64 ? ee_shift_jam(a.frac, -diff) : 0; a.exp = b.exp; }
    ee_dparts r = {3, a.sign, a.exp, 0};
    if (a.sign == b.sign) {
        r.frac = a.frac + b.frac;
        if (r.frac >> 61) { r.frac = ee_shift_jam(r.frac, 1); r.exp++; }
        return ee_pack_d(r);
    }
    const int64_t t = (int64_t)(a.sign ? b.frac - a.frac : a.frac - b.frac);
    r.sign = t < 0;
    r.frac = t < 0 ? 0 - (uint64_t)t : (uint64_t)t;
    if (r.frac) { const int n = __builtin_clzll(r.frac) - 3; r.frac <<= n; r.exp -= n; }
    return ee_pack_d(r);
}
EE_FN double ee_add_d(double a, double b) { return ee_addsub_d(a, b, 0); }
EE_FN double ee_sub_d(double a, double b) { return ee_addsub_d(a, b, 1); }
EE_FN double ee_mul_d(double x, double y)
{
    ee_dparts a = ee_unpack_d(x), b = ee_unpack_d(y);
    const int sign = a.sign ^ b.sign;
    if (a.kind == 0) { a.sign = sign; return ee_pack_d(a); }
    if (b.kind == 0) { b.sign = sign; return ee_pack_d(b); }
    if (a.kind == 1 || b.kind == 1) return ee_pack_d(a.kind == 2 || b.kind == 2 ? ee_dparts{0, 0, 0, 0} : ee_dparts{1, sign, 0, 0});
    if (a.kind == 2 || b.kind == 2) return ee_pack_d({2, sign, 0, 0});
    ee_dparts r = {3, sign, a.exp + b.exp, (uint64_t)(((ee_u128)a.frac * b.frac) >> 60)};
    if (r.frac >> 61) { r.frac >>= 1; r.exp++; }
    return ee_pack_d(r);
}
EE_FN double ee_div_d(double x, double y)
{
    ee_dparts a = ee_unpack_d(x), b = ee_unpack_d(y);
    if (a.kind == 0) return ee_pack_d(a);
    if (b.kind == 0) return ee_pack_d(b);
    a.sign ^= b.sign;
    if (a.kind == 1 || a.kind == 2) return ee_pack_d(a.kind == b.kind ? ee_dparts{0, 0, 0, 0} : a);
    if (b.kind == 1) return ee_pack_d({3, a.sign, 0, 0});
    if (b.kind == 2) return ee_pack_d({1, a.sign, 0, 0});
    a.exp -= b.exp;
    if (a.frac < b.frac) { a.frac <<= 1; a.exp--; }
    uint64_t q = 0;
    for (uint64_t bit = 1ull << 60; bit; bit >>= 1) {
        if (a.frac >= b.frac) { q |= bit; a.frac -= b.frac; }
        a.frac <<= 1;
    }
    a.frac = q;
    return ee_pack_d(a);
}
EE_FN int ee_cmp_d(double x, double y) // dpcmp: below 0, 0, above 0; 1 if one of them is a NaN
{
    const ee_dparts a = ee_unpack_d(x), b = ee_unpack_d(y);
    if (a.kind == 0 || b.kind == 0) return 1;
    const uint64_t u = a.kind == 2 ? 0 : ee_bits_d(x) & ~(1ull << 63), v = b.kind == 2 ? 0 : ee_bits_d(y) & ~(1ull << 63);
    const int64_t m = a.sign ? -(int64_t)u : (int64_t)u, n = b.sign ? -(int64_t)v : (int64_t)v;
    return m < n ? -1 : m > n;
}
EE_FN bool ee_lt_d(double a, double b) { return ee_cmp_d(a, b) < 0; }
EE_FN bool ee_le_d(double a, double b) { return ee_cmp_d(a, b) <= 0; }
EE_FN bool ee_eq_d(double a, double b) { return ee_cmp_d(a, b) == 0; }
EE_FN bool ee_gt_d(double a, double b) { return ee_cmp_d(a, b) > 0; }
EE_FN bool ee_ge_d(double a, double b) { return ee_cmp_d(a, b) >= 0; }
EE_FN double ee_neg_d(double a) { return ee_double(ee_bits_d(a) ^ (1ull << 63)); }
EE_FN float ee_cvt_s_d(double d) // double to float
{
    const ee_dparts p = ee_unpack_d(d);
    const uint32_t sign = (uint32_t)p.sign << 31;
    if (p.kind < 2 || (p.kind == 3 && p.exp > 128)) return ee_float(sign | 0x7FFFFFFFu);
    if (p.kind == 2 || p.exp < -126) return ee_float(sign);
    return ee_float(sign | (uint32_t)(p.exp + 127) << 23 | ((uint32_t)(p.frac >> 37) & 0x7FFFFFu));
}
EE_FN double ee_cvt_d_s(float f) // float to double
{
    const uint32_t u = ee_bits(f), e = (u >> 23) & 0xFF;
    const uint64_t sign = (uint64_t)(u >> 31) << 63;
    return ee_double(e == 0 ? sign : sign | (uint64_t)(e + 896) << 52 | (uint64_t)(u & 0x7FFFFFu) << 29);
}
EE_FN double ee_cvt_d_w(int32_t w)
{
    if (w == 0) return 0.0;
    uint64_t m = w < 0 ? (uint64_t)-(int64_t)w : (uint64_t)w;
    const int n = 63 - __builtin_clzll(m);
    return ee_double((uint64_t)(w < 0) << 63 | (uint64_t)(n + 1023) << 52 | ((m << (52 - n)) & 0xFFFFFFFFFFFFFull));
}
EE_FN int32_t ee_cvt_w_d(double d) // truncates, saturates, NaN is 0
{
    const ee_dparts p = ee_unpack_d(d);
    if (p.kind == 0 || p.kind == 2 || (p.kind == 3 && p.exp < 0)) return 0;
    if (p.kind == 1 || p.exp > 30) return p.sign ? INT32_MIN : INT32_MAX;
    const int32_t v = (int32_t)(p.frac >> (60 - p.exp));
    return p.sign ? -v : v;
}

// ---------------------------------------------------------------- VU0 macro mode
// (mask, sources, old destination). bc = the broadcast field of ft. The accumulator is a value: the *a forms return it.

#define EE_VOP(name, fn) \
    EE_FN ee_v4 ee_v##name(int mask, ee_v4 fs, ee_v4 ft, ee_v4 fd) { return ee_blend(mask, fd, fn(fs, ft)); } \
    EE_FN ee_v4 ee_v##name##bc(int mask, ee_v4 fs, ee_v4 ft, int bc, ee_v4 fd) { return ee_blend(mask, fd, fn(fs, ee_bc(ft, bc))); } \
    EE_FN ee_v4 ee_v##name##f(int mask, ee_v4 fs, float f, ee_v4 fd) { return ee_blend(mask, fd, fn(fs, ee_splat(f))); }
EE_VOP(add, ee_addv) EE_VOP(sub, ee_subv) EE_VOP(mul, ee_mulv) EE_VOP(max, ee_maxv) EE_VOP(mini, ee_minv)
EE_VOP(adda, ee_addv) EE_VOP(suba, ee_subv) EE_VOP(mula, ee_mulv) // the old destination is the accumulator
#undef EE_VOP
#define EE_VMAC(name, fn) \
    EE_FN ee_v4 ee_v##name(int mask, ee_v4 acc, ee_v4 fs, ee_v4 ft, ee_v4 fd) { return ee_blend(mask, fd, fn(acc, fs, ft)); } \
    EE_FN ee_v4 ee_v##name##bc(int mask, ee_v4 acc, ee_v4 fs, ee_v4 ft, int bc, ee_v4 fd) { return ee_blend(mask, fd, fn(acc, fs, ee_bc(ft, bc))); } \
    EE_FN ee_v4 ee_v##name##f(int mask, ee_v4 acc, ee_v4 fs, float f, ee_v4 fd) { return ee_blend(mask, fd, fn(acc, fs, ee_splat(f))); } \
    EE_FN ee_v4 ee_v##name##a(int mask, ee_v4 acc, ee_v4 fs, ee_v4 ft) { return ee_blend(mask, acc, fn(acc, fs, ft)); } \
    EE_FN ee_v4 ee_v##name##abc(int mask, ee_v4 acc, ee_v4 fs, ee_v4 ft, int bc) { return ee_blend(mask, acc, fn(acc, fs, ee_bc(ft, bc))); }
EE_VMAC(madd, ee_maddv) EE_VMAC(msub, ee_msubv)
#undef EE_VMAC
EE_FN ee_v4 ee_vopmula(ee_v4 fs, ee_v4 ft, ee_v4 acc) { return ee_blend(EE_XYZ, acc, ee_mulv(ee_yzx(fs), ee_zxy(ft))); }
EE_FN ee_v4 ee_vopmsub(ee_v4 acc, ee_v4 fs, ee_v4 ft, ee_v4 fd) { return ee_blend(EE_XYZ, fd, ee_msubv(acc, ee_yzx(fs), ee_zxy(ft))); }
EE_FN ee_v4 ee_vmove(int mask, ee_v4 fs, ee_v4 ft) { return ee_blend(mask, ft, fs); }
EE_FN ee_v4 ee_vmr32(int mask, ee_v4 fs, ee_v4 ft)
{
    return ee_blend(mask, ft, (ee_v4)_mm_shuffle_ps((__m128)fs, (__m128)fs, _MM_SHUFFLE(0, 3, 2, 1)));
}
EE_FN ee_v4 ee_vabs(int mask, ee_v4 fs, ee_v4 ft) { return ee_blend(mask, ft, ee_absv(fs)); }
#define EE_VCVT(n) \
    EE_FN ee_v4 ee_vftoi##n(int mask, ee_v4 fs, ee_v4 ft) { return ee_blend(mask, ft, ee_ftoiv(fs, n)); } \
    EE_FN ee_v4 ee_vitof##n(int mask, ee_v4 fs, ee_v4 ft) { return ee_blend(mask, ft, ee_itofv(fs, n)); }
EE_VCVT(0) EE_VCVT(4) EE_VCVT(12) EE_VCVT(15)
#undef EE_VCVT
// These return Q.
EE_FN float ee_vdiv(ee_v4 fs, int fsf, ee_v4 ft, int ftf) { return ee_div1(ee_field(fs, fsf), ee_field(ft, ftf)); }
EE_FN float ee_vsqrt(ee_v4 ft, int ftf) { return ee_sqrt1(ee_field(ft, ftf)); }
EE_FN float ee_vrsqrt(ee_v4 fs, int fsf, ee_v4 ft, int ftf) { return ee_rsqrt1(ee_field(fs, fsf), ee_field(ft, ftf)); }

// R: 23 bits. The random numbers are 1.0 to 2.0.
EE_FN uint32_t ee_vrinit(float f) { return ee_bits(f) & 0x7FFFFFu; }
EE_FN uint32_t ee_vrxor(uint32_t r, float f) { return (r ^ ee_bits(f)) & 0x7FFFFFu; }
EE_FN uint32_t ee_vrstep(uint32_t r) { return ((r << 1) | (((r >> 4) ^ (r >> 22)) & 1u)) & 0x7FFFFFu; }
EE_FN ee_v4 ee_vrget(int mask, uint32_t r, ee_v4 ft) { return ee_blend(mask, ft, ee_splat(ee_float(r | 0x3F800000u))); }
// Advances R, then reads it.
EE_FN ee_v4 ee_vrnext(int mask, uint32_t &r, ee_v4 ft) { r = ee_vrstep(r); return ee_vrget(mask, r, ft); }

// Clip flags: the last four judgements, 6 bits each (+x -x +y -y +z -z), the newest lowest. w = ft.w
EE_FN uint32_t ee_vclip(uint32_t flags, ee_v4 fs, ee_v4 ft)
{
    const ee_u4 a = (ee_u4)fs;
    const auto size = [](uint32_t u) { return (u & 0x7F800000u) ? u & 0x7FFFFFFFu : 0u; };
    const uint32_t w = size(((ee_u4)ft)[3]);
    uint32_t bits = 0;
    for (int i = 0; i < 3; i++)
        if (size(a[i]) > w)
            bits |= ((a[i] >> 31) ? 2u : 1u) << (2 * i);
    return ((flags << 6) | bits) & 0xFFFFFFu;
}

// MAC flags of add, sub, mul, madd, msub: Z in bits 0-3, S 4-7, U 8-11, O 12-15, each in the order w z y x.
enum { EE_OP_ADD, EE_OP_SUB, EE_OP_MUL, EE_OP_MADD, EE_OP_MSUB };
EE_FN uint32_t ee_vmac_flags(int op, int mask, ee_v4 acc, ee_v4 fs, ee_v4 ft)
{
    uint32_t mac = 0;
#if defined(EE_EXACT) && !defined(EE_SOFT)
    ps2x_exact::Flags f;
    const __m128 a = (__m128)fs, b = (__m128)ft, c = (__m128)acc;
    if (op == EE_OP_ADD) ps2x_exact::add(a, b, f);
    else if (op == EE_OP_SUB) ps2x_exact::sub(a, b, f);
    else if (op == EE_OP_MUL) ps2x_exact::mul(a, b, f);
    else if (op == EE_OP_MADD) ps2x_exact::madd(c, a, b, f);
    else ps2x_exact::msub(c, a, b, f);
    for (int i = 0; i < 4; i++)
        if (mask >> i & 1) mac |= ((f.zero >> i & 1) | (f.sign >> i & 1) << 4 | (f.under >> i & 1) << 8 | (f.over >> i & 1) << 12) << (3 - i);
#elif defined(EE_EXACT)
    const ee_u4 c = (ee_u4)acc, x = (ee_u4)fs, y = (ee_u4)ft;
    for (int i = 0; i < 4; i++) {
        if (!(mask >> i & 1)) continue;
        const uint64_t r = op == EE_OP_ADD ? ps2f_add(x[i], y[i]) : op == EE_OP_SUB ? ps2f_sub(x[i], y[i])
            : op == EE_OP_MUL ? ps2f_mul(x[i], y[i]) : op == EE_OP_MADD ? ps2f_madd(c[i], x[i], y[i], 0) : ps2f_msub(c[i], x[i], y[i], 0);
        const uint32_t one = 8u >> i, bits = ps2f_raw(r);
        if ((bits & 0x7FFFFFFFu) == 0) mac |= one;
        if (bits >> 31) mac |= one << 4;
        if (r & PS2F_UF) mac |= one << 8;
        if (r & PS2F_OF) mac |= one << 12;
    }
#else // U is not seen here, and O also for a result that is exactly the largest number
    const ee_u4 r = (ee_u4)(op == EE_OP_ADD ? ee_addv(fs, ft) : op == EE_OP_SUB ? ee_subv(fs, ft) : op == EE_OP_MUL ? ee_mulv(fs, ft)
        : op == EE_OP_MADD ? ee_maddv(acc, fs, ft) : ee_msubv(acc, fs, ft));
    for (int i = 0; i < 4; i++) {
        if (!(mask >> i & 1)) continue;
        const uint32_t one = 8u >> i, size = r[i] & 0x7FFFFFFFu;
        if (size == 0) mac |= one;
        if (r[i] >> 31) mac |= one << 4;
        if (size == 0x7FFFFFFFu) mac |= one << 12;
    }
#endif
    return mac;
}
// Status: Z S U O I D of the last instruction in bits 0-5, their sticky copies in 6-11.
EE_FN uint32_t ee_vstatus(uint32_t status, uint32_t mac)
{
    const uint32_t now = (uint32_t)((mac & 0xF) != 0) | (uint32_t)((mac & 0xF0) != 0) << 1 | (uint32_t)((mac & 0xF00) != 0) << 2 | (uint32_t)((mac & 0xF000) != 0) << 3;
    return (status & 0xFF0u) | now | now << 6;
}
EE_FN uint32_t ee_ctc2_status(uint32_t status, uint32_t value) { return (status & 0x3Fu) | (value & 0xFC0u); } // only the sticky bits

// ---------------------------------------------------------------- 128-bit integers (MMI)
// rs, rt as in the instruction; the first word of the result comes from rt.

#define EE_SHUF __builtin_shufflevector
EE_FN ee_v4 ee_ppacw(ee_v4 rs, ee_v4 rt) { return EE_SHUF(rt, rs, 0, 2, 4, 6); }
EE_FN ee_v4 ee_ppach(ee_v4 rs, ee_v4 rt) { return (ee_v4)EE_SHUF((ee_h8)rt, (ee_h8)rs, 0, 2, 4, 6, 8, 10, 12, 14); }
EE_FN ee_v4 ee_ppacb(ee_v4 rs, ee_v4 rt) { return (ee_v4)EE_SHUF((ee_b16)rt, (ee_b16)rs, 0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30); }
EE_FN ee_v4 ee_pextlw(ee_v4 rs, ee_v4 rt) { return EE_SHUF(rt, rs, 0, 4, 1, 5); }
EE_FN ee_v4 ee_pextuw(ee_v4 rs, ee_v4 rt) { return EE_SHUF(rt, rs, 2, 6, 3, 7); }
EE_FN ee_v4 ee_pextlh(ee_v4 rs, ee_v4 rt) { return (ee_v4)_mm_unpacklo_epi16((__m128i)rt, (__m128i)rs); }
EE_FN ee_v4 ee_pextuh(ee_v4 rs, ee_v4 rt) { return (ee_v4)_mm_unpackhi_epi16((__m128i)rt, (__m128i)rs); }
EE_FN ee_v4 ee_pextlb(ee_v4 rs, ee_v4 rt) { return (ee_v4)_mm_unpacklo_epi8((__m128i)rt, (__m128i)rs); }
EE_FN ee_v4 ee_pextub(ee_v4 rs, ee_v4 rt) { return (ee_v4)_mm_unpackhi_epi8((__m128i)rt, (__m128i)rs); }
EE_FN ee_v4 ee_pcpyld(ee_v4 rs, ee_v4 rt) { return EE_SHUF(rt, rs, 0, 1, 4, 5); }
EE_FN ee_v4 ee_pcpyud(ee_v4 rs, ee_v4 rt) { return EE_SHUF(rs, rt, 2, 3, 6, 7); } // here rs is the low half
EE_FN ee_v4 ee_pcpyh(ee_v4 rt) { return (ee_v4)EE_SHUF((ee_h8)rt, (ee_h8)rt, 0, 0, 0, 0, 4, 4, 4, 4); }
EE_FN ee_v4 ee_pinteh(ee_v4 rs, ee_v4 rt) { return (ee_v4)EE_SHUF((ee_h8)rt, (ee_h8)rs, 0, 8, 2, 10, 4, 12, 6, 14); }
EE_FN ee_v4 ee_prot3w(ee_v4 rt) { return EE_SHUF(rt, rt, 1, 2, 0, 3); }
EE_FN ee_v4 ee_pexcw(ee_v4 rt) { return EE_SHUF(rt, rt, 0, 2, 1, 3); }
EE_FN ee_v4 ee_pand(ee_v4 rs, ee_v4 rt) { return (ee_v4)((ee_ud2)rs & (ee_ud2)rt); }
EE_FN ee_v4 ee_por(ee_v4 rs, ee_v4 rt) { return (ee_v4)((ee_ud2)rs | (ee_ud2)rt); }
EE_FN ee_v4 ee_pxor(ee_v4 rs, ee_v4 rt) { return (ee_v4)((ee_ud2)rs ^ (ee_ud2)rt); }
EE_FN ee_v4 ee_pnor(ee_v4 rs, ee_v4 rt) { return (ee_v4) ~((ee_ud2)rs | (ee_ud2)rt); }
EE_FN ee_v4 ee_paddw(ee_v4 rs, ee_v4 rt) { return (ee_v4)((ee_u4)rs + (ee_u4)rt); }
EE_FN ee_v4 ee_paddh(ee_v4 rs, ee_v4 rt) { return (ee_v4)((ee_uh8)rs + (ee_uh8)rt); }
EE_FN ee_v4 ee_paddb(ee_v4 rs, ee_v4 rt) { return (ee_v4)((ee_ub16)rs + (ee_ub16)rt); }
EE_FN ee_v4 ee_psubw(ee_v4 rs, ee_v4 rt) { return (ee_v4)((ee_u4)rs - (ee_u4)rt); }
EE_FN ee_v4 ee_psubb(ee_v4 rs, ee_v4 rt) { return (ee_v4)((ee_ub16)rs - (ee_ub16)rt); }
EE_FN ee_v4 ee_pceqw(ee_v4 rs, ee_v4 rt) { return (ee_v4)_mm_cmpeq_epi32((__m128i)rs, (__m128i)rt); }
EE_FN ee_v4 ee_pceqb(ee_v4 rs, ee_v4 rt) { return (ee_v4)_mm_cmpeq_epi8((__m128i)rs, (__m128i)rt); }
EE_FN ee_v4 ee_pmaxw(ee_v4 rs, ee_v4 rt) { return (ee_v4)_mm_max_epi32((__m128i)rs, (__m128i)rt); }
EE_FN ee_v4 ee_pminw(ee_v4 rs, ee_v4 rt) { return (ee_v4)_mm_min_epi32((__m128i)rs, (__m128i)rt); }
EE_FN ee_v4 ee_pmaxh(ee_v4 rs, ee_v4 rt) { return (ee_v4)_mm_max_epi16((__m128i)rs, (__m128i)rt); }
EE_FN ee_v4 ee_pminh(ee_v4 rs, ee_v4 rt) { return (ee_v4)_mm_min_epi16((__m128i)rs, (__m128i)rt); }
EE_FN ee_v4 ee_psllw(ee_v4 rt, int sa) { return (ee_v4)_mm_slli_epi32((__m128i)rt, sa & 31); }
EE_FN ee_v4 ee_psraw(ee_v4 rt, int sa) { return (ee_v4)_mm_srai_epi32((__m128i)rt, sa & 31); }
// Counts the leading bits that equal the sign, without the sign itself, in both words of the low half.
EE_FN uint64_t ee_plzcw(uint64_t rs)
{
    const auto count = [](uint32_t w) { w ^= (uint32_t)((int32_t)w >> 31); return w ? (uint32_t)__builtin_clz(w) - 1u : 31u; };
    return (uint64_t)count((uint32_t)(rs >> 32)) << 32 | count((uint32_t)rs);
}
// Also replaces HI and LO: lo, hi = {LO, LO1}, {HI, HI1}.
EE_FN ee_v4 ee_phmadh(ee_v4 rs, ee_v4 rt, ee_v4 &lo, ee_v4 &hi)
{
    const ee_h8 a = (ee_h8)rs, b = (ee_h8)rt;
    ee_i4 odd = {}, sum = {};
    for (int i = 0; i < 4; i++) {
        odd[i] = a[2 * i + 1] * b[2 * i + 1];
        sum[i] = (int32_t)((uint32_t)odd[i] + (uint32_t)(a[2 * i] * b[2 * i]));
    }
    lo = (ee_v4)ee_i4{sum[0], odd[0], sum[2], odd[2]};
    hi = (ee_v4)ee_i4{sum[1], odd[1], sum[3], odd[3]};
    return (ee_v4)sum;
}
// SA is kept as a number of bytes, 0 to 15.
EE_FN uint32_t ee_mtsa(uint64_t rs) { return (uint32_t)rs & 15u; }
EE_FN uint32_t ee_mtsab(uint64_t rs, int imm) { return ((uint32_t)rs ^ (uint32_t)imm) & 15u; }
EE_FN uint32_t ee_mtsah(uint64_t rs, int imm) { return (((uint32_t)rs ^ (uint32_t)imm) & 7u) * 2u; }
EE_FN uint64_t ee_mfsa(uint32_t sa) { return sa; }
EE_FN ee_v4 ee_qfsrv(ee_v4 rs, ee_v4 rt, uint32_t sa) // the 256 bits rs:rt, shifted right by SA bytes
{
    const uint32_t n = (sa & 15u) * 8u;
    const ee_u128 low = ee_gpr(rt);
    return n == 0 ? rt : ee_vec(low >> n | ee_gpr(rs) << (128u - n));
}

// ---------------------------------------------------------------- 32- and 64-bit integers (low halves of the registers)

EE_FN uint64_t ee_addu(uint64_t rs, uint64_t rt) { return ee_sx32((uint32_t)rs + (uint32_t)rt); }
EE_FN uint64_t ee_subu(uint64_t rs, uint64_t rt) { return ee_sx32((uint32_t)rs - (uint32_t)rt); }
EE_FN uint64_t ee_addiu(uint64_t rs, int32_t imm) { return ee_sx32((uint32_t)rs + (uint32_t)imm); }
EE_FN uint64_t ee_daddu(uint64_t rs, uint64_t rt) { return rs + rt; }
EE_FN uint64_t ee_daddiu(uint64_t rs, int32_t imm) { return rs + (uint64_t)(int64_t)imm; }
EE_FN uint64_t ee_and(uint64_t rs, uint64_t rt) { return rs & rt; }
EE_FN uint64_t ee_or(uint64_t rs, uint64_t rt) { return rs | rt; }
EE_FN uint64_t ee_xor(uint64_t rs, uint64_t rt) { return rs ^ rt; }
EE_FN uint64_t ee_nor(uint64_t rs, uint64_t rt) { return ~(rs | rt); }
EE_FN uint64_t ee_andi(uint64_t rs, uint32_t imm) { return rs & (imm & 0xFFFFu); }
EE_FN uint64_t ee_ori(uint64_t rs, uint32_t imm) { return rs | (imm & 0xFFFFu); }
EE_FN uint64_t ee_xori(uint64_t rs, uint32_t imm) { return rs ^ (imm & 0xFFFFu); }
EE_FN uint64_t ee_lui(uint32_t imm) { return ee_sx32(imm << 16); }
EE_FN uint64_t ee_sll(uint64_t rt, int sa) { return ee_sx32((uint32_t)rt << (sa & 31)); }
EE_FN uint64_t ee_srl(uint64_t rt, int sa) { return ee_sx32((uint32_t)rt >> (sa & 31)); }
EE_FN uint64_t ee_dsllv(uint64_t rt, uint64_t rs) { return rt << (rs & 63); }
EE_FN uint64_t ee_dsll32(uint64_t rt, int sa) { return rt << ((sa & 31) + 32); }
EE_FN uint64_t ee_dsrl32(uint64_t rt, int sa) { return rt >> ((sa & 31) + 32); }
EE_FN uint64_t ee_sltu(uint64_t rs, uint64_t rt) { return rs < rt; }
EE_FN uint64_t ee_sltiu(uint64_t rs, int32_t imm) { return rs < (uint64_t)(int64_t)imm; }
EE_FN void ee_mult(uint64_t rs, uint64_t rt, uint64_t &lo, uint64_t &hi)
{
    const int64_t p = (int64_t)(int32_t)rs * (int32_t)rt;
    lo = ee_sx32((uint32_t)p);
    hi = ee_sx32((uint32_t)((uint64_t)p >> 32));
}
// Division by zero does not stop the console: the remainder is the first number, the quotient 1 or -1 with the other sign.
EE_FN void ee_div(uint64_t rs, uint64_t rt, uint64_t &lo, uint64_t &hi)
{
    const int32_t a = (int32_t)rs, b = (int32_t)rt;
    const int64_t quotient = b ? (int64_t)a / b : a < 0 ? 1 : -1;
    lo = ee_sx32((uint32_t)quotient);
    hi = ee_sx32((uint32_t)(b ? (int64_t)a % b : a));
}

// ---------------------------------------------------------------- memory
// Addresses are the numbers in the registers. lq and sq ignore the low 4 bits.

template <class T> EE_FN T ee_load(uint64_t a) { T v; __builtin_memcpy(&v, (const void *)(uintptr_t)a, sizeof v); return v; }
template <class T> EE_FN void ee_store(uint64_t a, T v) { __builtin_memcpy((void *)(uintptr_t)a, &v, sizeof v); }
EE_FN ee_v4 ee_lq(uint64_t a) { return ee_load<ee_v4>(a & ~15ull); }
EE_FN void ee_sq(uint64_t a, ee_v4 v) { ee_store(a & ~15ull, v); }
// The lowest four bits of the address count as 0 here too: the influences of a model's bones have other things in them (vertex_skinning.c).
EE_FN ee_v4 ee_lqc2(uint64_t a) { return ee_load<ee_v4>(a & ~15ull); }
EE_FN void ee_sqc2(uint64_t a, ee_v4 v) { ee_store(a & ~15ull, v); }
EE_FN uint64_t ee_lb(uint64_t a) { return (uint64_t)(int64_t)ee_load<int8_t>(a); }
EE_FN uint64_t ee_lbu(uint64_t a) { return ee_load<uint8_t>(a); }
EE_FN uint64_t ee_lh(uint64_t a) { return (uint64_t)(int64_t)ee_load<int16_t>(a); }
EE_FN uint64_t ee_lhu(uint64_t a) { return ee_load<uint16_t>(a); }
EE_FN uint64_t ee_lw(uint64_t a) { return ee_sx32(ee_load<uint32_t>(a)); }
EE_FN uint64_t ee_lwu(uint64_t a) { return ee_load<uint32_t>(a); }
EE_FN uint64_t ee_ld(uint64_t a) { return ee_load<uint64_t>(a); }
EE_FN void ee_sb(uint64_t a, uint64_t v) { ee_store(a, (uint8_t)v); }
EE_FN void ee_sh(uint64_t a, uint64_t v) { ee_store(a, (uint16_t)v); }
// The two that the statements use for registers of the hardware as well. Each access counts there, and a loop that reads one is not empty: without
// `volatile` the compiler takes the wait for the DMA controller away.
EE_FN uint64_t ee_register(uint64_t a) { return ee_sx32(*(volatile uint32_t *)(uintptr_t)a); }
EE_FN void ee_sw(uint64_t a, uint64_t v) { *(volatile uint32_t *)(uintptr_t)a = (uint32_t)v; }
EE_FN void ee_sd(uint64_t a, uint64_t v) { ee_store(a, v); }
EE_FN float ee_lwc1(uint64_t a) { return ee_load<float>(a); }
EE_FN void ee_swc1(uint64_t a, float v) { ee_store(a, v); }
// Unaligned words in two parts: the left one ends at the address, the right one begins there.
EE_FN uint64_t ee_lwl(uint64_t a, uint64_t rt)
{
    const uint32_t m = ee_load<uint32_t>(a & ~3ull), s = (3u - ((uint32_t)a & 3u)) * 8u;
    return ee_sx32(m << s | ((uint32_t)rt & ((1u << s) - 1u)));
}
EE_FN uint64_t ee_lwr(uint64_t a, uint64_t rt)
{
    const uint32_t m = ee_load<uint32_t>(a & ~3ull), s = ((uint32_t)a & 3u) * 8u;
    if (s == 0) return ee_sx32(m);
    // The upper half of the register keeps its value: only an aligned address loads the sign.
    return (rt & 0xFFFFFFFF00000000ull) | (m >> s | ((uint32_t)rt & ~(0xFFFFFFFFu >> s)));
}
EE_FN void ee_swl(uint64_t a, uint64_t rt)
{
    const uint32_t s = (3u - ((uint32_t)a & 3u)) * 8u, w = ee_load<uint32_t>(a & ~3ull);
    ee_store<uint32_t>(a & ~3ull, (uint32_t)rt >> s | (w & ~(0xFFFFFFFFu >> s)));
}
EE_FN void ee_swr(uint64_t a, uint64_t rt)
{
    const uint32_t s = ((uint32_t)a & 3u) * 8u, w = ee_load<uint32_t>(a & ~3ull);
    ee_store<uint32_t>(a & ~3ull, (uint32_t)rt << s | (w & ((1u << s) - 1u)));
}

#endif
