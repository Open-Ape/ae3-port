// The arithmetic of game/ee/ under plain names. tools/gamebuild/ turns the float and double operations of the sources into
// calls of these functions; in ee.h they are inline.
//
// The conversions with unsigned numbers are not single instructions of the PS2. They are written out here the way the old
// compiler did it.
#include "ee_state.h"

#define EXPORT(result, name, parameters, arguments)                 \
    extern "C" result port_##name parameters __asm__(#name);        \
    result port_##name parameters { return name arguments; }

EXPORT(float, ee_add_s, (float a, float b), (a, b))
EXPORT(float, ee_sub_s, (float a, float b), (a, b))
EXPORT(float, ee_mul_s, (float a, float b), (a, b))
EXPORT(float, ee_div_s, (float a, float b), (a, b))
EXPORT(float, ee_min_s, (float a, float b), (a, b))
EXPORT(float, ee_max_s, (float a, float b), (a, b))
EXPORT(float, ee_sqrt_s, (float a), (a))
EXPORT(float, ee_neg_s, (float a), (a))
EXPORT(float, ee_abs_s, (float a), (a))
EXPORT(bool, ee_lt_s, (float a, float b), (a, b))
EXPORT(bool, ee_le_s, (float a, float b), (a, b))
EXPORT(bool, ee_eq_s, (float a, float b), (a, b))
EXPORT(float, ee_cvt_s_w, (int32_t a), (a))
EXPORT(int32_t, ee_cvt_w_s, (float a), (a))

EXPORT(double, ee_add_d, (double a, double b), (a, b))
EXPORT(double, ee_sub_d, (double a, double b), (a, b))
EXPORT(double, ee_mul_d, (double a, double b), (a, b))
EXPORT(double, ee_div_d, (double a, double b), (a, b))
EXPORT(double, ee_neg_d, (double a), (a))
EXPORT(bool, ee_lt_d, (double a, double b), (a, b))
EXPORT(bool, ee_le_d, (double a, double b), (a, b))
EXPORT(bool, ee_eq_d, (double a, double b), (a, b))
EXPORT(float, ee_cvt_s_d, (double a), (a))
EXPORT(double, ee_cvt_d_s, (float a), (a))
EXPORT(double, ee_cvt_d_w, (int32_t a), (a))
EXPORT(int32_t, ee_cvt_w_d, (double a), (a))

extern "C" {

// A number with the top bit set is halved, keeping a lost bit, converted, and doubled.
float ee_cvt_s_uw(uint32_t a)
{
    if ((int32_t)a >= 0)
        return ee_cvt_s_w((int32_t)a);
    float half = ee_cvt_s_w((int32_t)(a >> 1 | (a & 1)));
    return ee_add_s(half, half);
}

double ee_cvt_d_uw(uint32_t a)
{
    double result = ee_cvt_d_w((int32_t)a);
    return (int32_t)a < 0 ? ee_add_d(result, 4294967296.0) : result;
}

// From 2^31 on, 2^31 is taken off before the conversion and put back as the top bit.
uint32_t ee_cvt_uw_s(float a)
{
    if (ee_lt_s(a, 2147483648.0f))
        return (uint32_t)ee_cvt_w_s(a);
    return (uint32_t)ee_cvt_w_s(ee_sub_s(a, 2147483648.0f)) ^ 0x80000000u;
}

// div and divu for divisors that nobody checks. By 0 the PS2 gives 1 or -1, and the dividend as the rest.
int32_t ee_div_w(int32_t a, int32_t b) { return b == 0 ? a < 0 ? 1 : -1 : b == -1 ? (int32_t)-(uint32_t)a : a / b; }
int32_t ee_rem_w(int32_t a, int32_t b) { return b == 0 ? a : b == -1 ? 0 : a % b; }
uint32_t ee_divu_w(uint32_t a, uint32_t b) { return b == 0 ? 0xFFFFFFFFu : a / b; }
uint32_t ee_remu_w(uint32_t a, uint32_t b) { return b == 0 ? a : a % b; }

// Conversions with 64 bits were calls into the old compiler's library, which is part of the game. c_X is the function with
// the PS2 address X. Functions of the game take and return a double in an integer register (docs/calling-convention.md), so
// it travels as int64_t here.
float floatdisf(int64_t) __asm__("c_00421B68");
int64_t floatdidf(int64_t) __asm__("c_00421AD0");
int64_t fixsfdi(float) __asm__("c_00421D38");
uint64_t fixunssfdi(float) __asm__("c_00421C30");
uint64_t fixunsdfdi(int64_t) __asm__("c_00441DD0");
int64_t fixdfdi(int64_t) __asm__("c_00441ED0");
int64_t dptoul(int64_t) __asm__("c_00424450");

static int64_t bits(double a) { return __builtin_bit_cast(int64_t, a); }
static double number(int64_t a) { return __builtin_bit_cast(double, a); }

float ee_cvt_s_l(int64_t a) { return floatdisf(a); }
double ee_cvt_d_l(int64_t a) { return number(floatdidf(a)); }
int64_t ee_cvt_l_s(float a) { return fixsfdi(a); }
uint64_t ee_cvt_ul_s(float a) { return fixunssfdi(a); }
uint64_t ee_cvt_ul_d(double a) { return fixunsdfdi(bits(a)); }
uint32_t ee_cvt_uw_d(double a) { return (uint32_t)dptoul(bits(a)); }
int64_t ee_cvt_l_d(double a) { return fixdfdi(bits(a)); }

float ee_cvt_s_ul(uint64_t a)
{
    if ((int64_t)a >= 0)
        return floatdisf((int64_t)a);
    float half = floatdisf((int64_t)(a >> 1 | (a & 1)));
    return ee_add_s(half, half);
}

double ee_cvt_d_ul(uint64_t a)
{
    if ((int64_t)a >= 0)
        return ee_cvt_d_l((int64_t)a);
    double half = ee_cvt_d_l((int64_t)(a >> 1 | (a & 1)));
    return ee_add_d(half, half);
}

// The random number register R travels as a float in the sources, but it exists only once: ee_state.r.
float ee_random_init(ee_v4 from, int field)
{
    ee_state.r = ee_vrinit(field == 1 ? from[0] : field == 2 ? from[1] : field == 4 ? from[2] : from[3]);
    return ee_float(ee_state.r);
}
ee_v4 ee_random_next(int mask, float, ee_v4 rest) { return ee_vrnext(mask, ee_state.r, rest); }
ee_v4 ee_random_get(int mask, float, ee_v4 rest) { return ee_vrget(mask, ee_state.r, rest); }

// Built-in functions that one source uses. Weak, so that a definition in game/ee/ wins.
__attribute__((weak)) ee_v4 __builtin_mips5900_vitof15(int mask, ee_v4 a, ee_v4 rest) { return ee_vitof15(mask, a, rest); }
__attribute__((weak)) ee_i4 __builtin_mips5900_psllw(ee_i4 a, int bits) { return (ee_i4)ee_psllw((ee_v4)a, bits); }
__attribute__((weak)) ee_i4 __builtin_mips5900_psraw(ee_i4 a, int bits) { return (ee_i4)ee_psraw((ee_v4)a, bits); }
}
