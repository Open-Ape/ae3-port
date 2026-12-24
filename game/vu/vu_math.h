// The arithmetic of the vector programs. This header is the only place that decides how it is done:
//
//   (nothing)         fast:  SSE, through ee.h. The caller has set MXCSR to truncate and flush denormals.
//   EE_EXACT          exact: bit for bit like the console, through ee.h.
//   VU_AS_RECORDED    for the tests only: like the interpreter that made the recorded runs. It differs from the
//                     console; README.md says how. The caller has set MXCSR to truncate, without flushing.
//
// Vectors are ee_v4, lane 0 = x. A scalar operand is a vector with four equal lanes: xxxx(v), all(1.0f) ...
#ifndef VU_MATH_H
#define VU_MATH_H

#include "ee.h"

namespace vu {

typedef ee_v4 v4;

static inline v4 all(float f) { return ee_splat(f); }
static inline v4 xxxx(v4 v) { return ee_bc(v, EE_X); }
static inline v4 yyyy(v4 v) { return ee_bc(v, EE_Y); }
static inline v4 zzzz(v4 v) { return ee_bc(v, EE_Z); }
static inline v4 wwww(v4 v) { return ee_bc(v, EE_W); }
static inline v4 rotate(v4 v) { return ee_vmr32(EE_XYZW, v, v); }           // y z w x
static inline v4 yzx(v4 v) { return ee_yzx(v); }
static inline v4 zxy(v4 v) { return ee_zxy(v); }
// Lanes of the mask from b, the others from a.
static inline v4 blend(int mask, v4 a, v4 b) { return ee_blend(mask, a, b); }
static inline v4 with_w(v4 v, v4 w) { return ee_blend(EE_W, v, w); }
static inline uint32_t bits_of(v4 v, int lane) { return ((ee_u4)v)[lane]; }
static inline bool sign_of(v4 v, int lane) { return bits_of(v, lane) >> 31; } // also of -0
static inline bool is_zero(v4 v, int lane) { return (bits_of(v, lane) << 1) == 0; }
static inline v4 to_int(v4 v) { return ee_ftoiv(v, 0); }                    // truncates, saturates
static inline v4 to_int4(v4 v) { return ee_ftoiv(v, 4); }                   // 28.4 fixed point
static inline v4 from_int(v4 v) { return ee_itofv(v, 0); }
static inline v4 from_int4(v4 v) { return ee_itofv(v, 4); }

#ifndef VU_AS_RECORDED

static inline v4 add(v4 a, v4 b) { return ee_addv(a, b); }
static inline v4 sub(v4 a, v4 b) { return ee_subv(a, b); }
static inline v4 mul(v4 a, v4 b) { return ee_mulv(a, b); }
static inline v4 madd(v4 sum, v4 a, v4 b) { return ee_maddv(sum, a, b); }   // sum + a * b
static inline v4 msub(v4 sum, v4 a, v4 b) { return ee_msubv(sum, a, b); }   // sum - a * b
// Bit i: is lane i of madd or msub negative for the unit's flags?
static inline int madd_signs(v4 sum, v4 a, v4 b) { return _mm_movemask_ps((__m128)madd(sum, a, b)); }
static inline int msub_signs(v4 sum, v4 a, v4 b) { return _mm_movemask_ps((__m128)msub(sum, a, b)); }
static inline v4 maximum(v4 a, v4 b) { return ee_maxv(a, b); }
static inline v4 minimum(v4 a, v4 b) { return ee_minv(a, b); }
static inline v4 absolute(v4 a) { return ee_absv(a); }
static inline v4 divide(v4 a, int la, v4 b, int lb) { return all(ee_div_s(a[la], b[lb])); }
static inline v4 square_root(v4 a, int lane) { return all(ee_sqrt_s(a[lane])); }
static inline v4 inverse_root(v4 a, int lane) { return all(ee_rsqrt_s(1.0f, a[lane])); }
// 1 / length of x y z, from the unit's separate function block.
static inline v4 inverse_length(v4 v)
{
    const v4 s = mul(v, v);
    return inverse_root(add(add(s, yyyy(s)), zzzz(s)), 0);
}

#else

// Operands: denormals are zero, exponent 255 is limited to 7F7FFFFF.
static inline __m128 limited(v4 v)
{
    const __m128i b = (__m128i)v, sign = _mm_and_si128(b, _mm_set1_epi32((int)0x80000000u));
    const __m128i size = _mm_min_epi32(_mm_andnot_si128(sign, b), _mm_set1_epi32(0x7F7FFFFF));
    const __m128i normal = _mm_cmpgt_epi32(size, _mm_set1_epi32(0x007FFFFF));
    return (__m128)_mm_or_si128(sign, _mm_and_si128(size, normal));
}
struct Pair { __m128d low, high; };
static inline Pair wide(__m128 v) { return {_mm_cvtps_pd(v), _mm_cvtps_pd(_mm_movehl_ps(v, v))}; }
static inline int signs(Pair p) { return _mm_movemask_pd(p.low) | _mm_movemask_pd(p.high) << 2; }
// The value comes from float operations, but whether it is zero, too large or too small from one calculation in double.
static inline v4 settle(__m128 value, Pair exact)
{
    const __m128d size = _mm_castsi128_pd(_mm_set1_epi64x(0x7FFFFFFFFFFFFFFFll));
    const __m128d low = _mm_and_pd(exact.low, size), high = _mm_and_pd(exact.high, size);
    const auto join = [](__m128d a, __m128d b) { return _mm_shuffle_ps(_mm_castpd_ps(a), _mm_castpd_ps(b), _MM_SHUFFLE(3, 1, 3, 1)); };
    const __m128 sign = _mm_and_ps(join(exact.low, exact.high), (__m128)_mm_set1_epi32((int)0x80000000u));
    const __m128d most = _mm_set1_pd(3.4028234663852886e38), least = _mm_set1_pd(1.1754943508222875e-38);
    const __m128 over = join(_mm_cmpgt_pd(low, most), _mm_cmpgt_pd(high, most)), under = join(_mm_cmplt_pd(low, least), _mm_cmplt_pd(high, least));
    __m128 r = _mm_blendv_ps(value, sign, under);
    return (v4)_mm_blendv_ps(r, _mm_or_ps(sign, (__m128)_mm_set1_epi32(0x7F7FFFFF)), over);
}
static inline v4 add(v4 a, v4 b)
{
    const __m128 x = limited(a), y = limited(b);
    const Pair p = wide(x), q = wide(y);
    return settle(_mm_add_ps(x, y), {_mm_add_pd(p.low, q.low), _mm_add_pd(p.high, q.high)});
}
static inline v4 sub(v4 a, v4 b)
{
    const __m128 x = limited(a), y = limited(b);
    const Pair p = wide(x), q = wide(y);
    return settle(_mm_sub_ps(x, y), {_mm_sub_pd(p.low, q.low), _mm_sub_pd(p.high, q.high)});
}
static inline v4 mul(v4 a, v4 b)
{
    const __m128 x = limited(a), y = limited(b);
    const Pair p = wide(x), q = wide(y);
    return settle(_mm_mul_ps(x, y), {_mm_mul_pd(p.low, q.low), _mm_mul_pd(p.high, q.high)});
}
static inline Pair exact_madd(v4 sum, v4 a, v4 b)
{
    const Pair s = wide(limited(sum)), p = wide(limited(a)), q = wide(limited(b));
    return {_mm_add_pd(s.low, _mm_mul_pd(p.low, q.low)), _mm_add_pd(s.high, _mm_mul_pd(p.high, q.high))};
}
static inline Pair exact_msub(v4 sum, v4 a, v4 b)
{
    const Pair s = wide(limited(sum)), p = wide(limited(a)), q = wide(limited(b));
    return {_mm_sub_pd(s.low, _mm_mul_pd(p.low, q.low)), _mm_sub_pd(s.high, _mm_mul_pd(p.high, q.high))};
}
static inline v4 madd(v4 sum, v4 a, v4 b) { return settle(_mm_add_ps(limited(sum), _mm_mul_ps(limited(a), limited(b))), exact_madd(sum, a, b)); }
static inline v4 msub(v4 sum, v4 a, v4 b) { return settle(_mm_sub_ps(limited(sum), _mm_mul_ps(limited(a), limited(b))), exact_msub(sum, a, b)); }
static inline int madd_signs(v4 sum, v4 a, v4 b) { return signs(exact_madd(sum, a, b)); }
static inline int msub_signs(v4 sum, v4 a, v4 b) { return signs(exact_msub(sum, a, b)); }
static inline v4 maximum(v4 a, v4 b) { const __m128 x = limited(a), y = limited(b); return (v4)_mm_max_ps(x, y); }
static inline v4 minimum(v4 a, v4 b) { const __m128 x = limited(a), y = limited(b); return (v4)_mm_min_ps(x, y); }
static inline v4 absolute(v4 a) { return ee_absv((v4)limited(a)); }
static inline float settle1(float f)
{
    const uint32_t u = ee_bits(f), e = (u >> 23) & 255;
    return ee_float(e == 0 ? u & 0x80000000u : e == 255 ? (u & 0x80000000u) | 0x7F7FFFFFu : u);
}
static inline v4 quotient(float a, float b)
{
    if (b == 0.0f) return all(ee_float(((ee_bits(a) ^ ee_bits(b)) & 0x80000000u) | 0x7F7FFFFFu));
    return all(settle1(_mm_cvtss_f32(_mm_div_ss(_mm_set_ss(a), _mm_set_ss(b)))));
}
static inline v4 divide(v4 a, int la, v4 b, int lb) { return quotient(((v4)limited(a))[la], ((v4)limited(b))[lb]); }
static inline float root(float a) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(a))); }
static inline v4 square_root(v4 a, int lane) { return all(root(((v4)limited(ee_absv(a)))[lane])); }
static inline v4 inverse_root(v4 a, int lane) { return quotient(1.0f, root(((v4)limited(ee_absv(a)))[lane])); }
static inline v4 inverse_length(v4 v)
{
    const __m128 a = limited(v), s = _mm_mul_ps(a, a);
    const float n = root(((v4)_mm_add_ss(_mm_add_ss(s, _mm_shuffle_ps(s, s, 0x55)), _mm_shuffle_ps(s, s, 0xAA)))[0]);
    return all(n != 0.0f ? _mm_cvtss_f32(_mm_div_ss(_mm_set_ss(1.0f), _mm_set_ss(n))) : n);
}

#endif

// ---------------------------------------------------------------- what all programs do

static inline v4 zero() { return v4{}; }
static inline v4 clamp(v4 v, float low, float high) { return minimum(maximum(v, all(low)), all(high)); }

struct Matrix { v4 x, y, z, w; }; // the columns

// Two ways to calculate, for the loops that take the most time. They are chosen anew for each vertex, and their results are the same
// to the last bit wherever Ordinary may be used.
//
// General is what stands above. In the fast form each of its operations limits its operands and its result, because the console has
// neither infinity nor NaN. All of that has an effect only on numbers of 2^127 and more. Ordinary leaves it out, and so it is allowed
// if every number that goes into a formula is ordinary(), below 2^30: no formula that uses it multiplies more than four of them.
struct General {
    static v4 from_int(v4 v) { return vu::from_int(v); }
    static v4 add(v4 a, v4 b) { return vu::add(a, b); }
    static v4 mul(v4 a, v4 b) { return vu::mul(a, b); }
    static v4 madd(v4 sum, v4 a, v4 b) { return vu::madd(sum, a, b); }
    static v4 msub(v4 sum, v4 a, v4 b) { return vu::msub(sum, a, b); }
    static v4 one_by_w(v4 v) { return divide(all(1.0f), 0, v, 3); }
    // Of results of the operations above
    static v4 at_most(v4 v, float high) { return minimum(v, all(high)); }
    static v4 at_least_zero(v4 v) { return maximum(v, zero()); }
};
#if defined(VU_AS_RECORDED) || defined(EE_EXACT)
typedef General Ordinary;
template <class... V> static inline bool ordinary(V...) { return false; }
static inline bool ordinary_divisor(v4) { return false; }
#else
struct Ordinary {
    static v4 from_int(v4 v) { return (v4)_mm_cvtepi32_ps((__m128i)v); } // truncates, because the caller has set MXCSR so
    static v4 add(v4 a, v4 b) { return (v4)_mm_add_ps((__m128)a, (__m128)b); }
    static v4 mul(v4 a, v4 b) { return (v4)_mm_mul_ps((__m128)a, (__m128)b); }
    static v4 madd(v4 sum, v4 a, v4 b) { return add(sum, mul(a, b)); }
    static v4 msub(v4 sum, v4 a, v4 b) { return (v4)_mm_sub_ps((__m128)sum, (__m128)mul(a, b)); }
    static v4 one_by_w(v4 v) { return (v4)_mm_div_ps((__m128)all(1.0f), (__m128)wwww(v)); }
    // Of two equal numbers, 0 and -0 among them, these return the second.
    static v4 at_most(v4 v, float high) { return (v4)_mm_min_ps((__m128)v, (__m128)all(high)); }
    static v4 at_least_zero(v4 v) { return (v4)_mm_max_ps((__m128)v, (__m128)zero()); }
};
template <class... V> static inline bool ordinary(V... v) // every lane of all of them
{
    __m128i size = _mm_setzero_si128();
    ((size = _mm_max_epi32(size, _mm_and_si128((__m128i)v, _mm_set1_epi32(0x7FFFFFFF)))), ...);
    return _mm_movemask_epi8(_mm_cmpgt_epi32(size, _mm_set1_epi32(0x4E7FFFFF))) == 0;
}
static inline bool ordinary_divisor(v4 v) { return (bits_of(v, 3) & 0x7FFFFFFFu) > 0x30800000u; } // w: more than 2^-30
#endif

template <class With = General> static inline v4 turn(const Matrix &m, v4 v) // without the offset
{
    return With::madd(With::madd(With::mul(m.x, xxxx(v)), m.y, yyyy(v)), m.z, zzzz(v));
}
template <class With = General> static inline v4 transform(const Matrix &m, v4 v) { return With::madd(turn<With>(m, v), m.w, wwww(v)); }
template <class With = General> static inline v4 transform_point(const Matrix &m, v4 v) // as if v.w = 1
{
    return With::madd(turn<With>(m, v), m.w, all(1.0f));
}
static inline bool ordinary(const Matrix &m) { return ordinary(m.x, m.y, m.z, m.w); }

// The programs add the three products of a dot product in three ways. They differ in the last bits.
template <class With = General> static inline v4 sum_plain(v4 t) { return With::add(With::add(xxxx(t), yyyy(t)), zzzz(t)); }
static inline v4 sum_ones(v4 t) { const v4 one = all(1.0f); return madd(madd(mul(one, xxxx(t)), one, yyyy(t)), one, zzzz(t)); }
static inline v4 sum_mixed(v4 t) { return madd(add(xxxx(t), yyyy(t)), all(1.0f), zzzz(t)); }

static inline v4 cross(v4 a, v4 b) { return msub(mul(yzx(a), zxy(b)), yzx(b), zxy(a)); }

} // namespace vu

#endif
