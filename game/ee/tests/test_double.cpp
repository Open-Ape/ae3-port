// Compares the double functions of ee.h with the routines the game itself uses: libgcc 3.2 as Sony built it, whose
// source is in the decompilation (src/lib/libgcc-3.2). It is compiled here for the PC with the same settings.
//
// run_tests.sh builds it. __pack_f and __unpack_f are not in that source; the two functions here follow the game's
// machine code (00428A00, 00428720): exponent 255 is a number, nothing is rounded, the limit is 7FFFFFFF.
#include <cstdio>
#include "../ee.h"

extern "C" {
double dpadd(double, double);
double dpsub(double, double);
double dpmul(double, double);
double dpdiv(double, double);
int dpcmp(double, double);
double litodp(int);
int dptoli(double);
float dptofp(double);
double fptodp(float);

struct Number { uint32_t kind, sign; int32_t exp; uint32_t frac; }; // kind: 0, 1 NaN, 2 zero, 3 number, 4 infinity
void __unpack_f(const uint32_t *f, Number *n)
{
    n->sign = *f >> 31;
    const uint32_t e = (*f >> 23) & 0xFF;
    n->kind = e ? 3 : 2;
    if (e) { n->exp = (int32_t)e - 127; n->frac = (*f & 0x7FFFFF) << 7 | 0x40000000; }
}
float __pack_f(const Number *n)
{
    uint32_t e = 0, f = 0;
    if (n->kind < 2 || n->kind == 4 || (n->kind == 3 && n->frac && n->exp > 128)) { e = 255; f = 0x7FFFFF; }
    else if (n->kind == 3 && n->frac && n->exp >= -126) { e = (uint32_t)(n->exp + 127); f = n->frac >> 7; }
    return ee_float(n->sign << 31 | e << 23 | (f & 0x7FFFFF));
}
}

static uint64_t seed = 1;
static uint64_t rnd() { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static uint64_t value()
{
    static const uint64_t edge[] = {0, 1ull << 63, 1, 0x000FFFFFFFFFFFFFull, 0x0010000000000000ull, 0x3FF0000000000000ull, 0xBFF0000000000000ull, 0x3FEFFFFFFFFFFFFFull,
        0x7FEFFFFFFFFFFFFFull, 0xFFEFFFFFFFFFFFFFull, 0x7FF0000000000000ull, 0xFFF0000000000000ull, 0x7FF8000000000000ull, 0x7FF0000000000001ull, 0xFFF8000000000123ull,
        0x41DFFFFFFFC00000ull, 0x41E0000000000000ull, 0xC1E0000000000000ull, 0xC1E0000000200000ull, 0x47EFFFFFE0000000ull, 0x47FFFFFFFFFFFFFFull, 0x4800000000000000ull, 0x3810000000000000ull, 0x380FFFFFFFFFFFFFull};
    switch (rnd() % 8) {
    case 0: return edge[rnd() % (sizeof edge / sizeof *edge)];
    case 1: return rnd();
    case 2: return (rnd() & 0x800FFFFFFFFFFFFFull) | (0x37F + rnd() % 0x110) << 52;
    case 3: return (rnd() & 0x800FF00000000000ull) | (0x3FF - 34 + rnd() % 70) << 52;
    default: return (rnd() & 0x800FFFFFFFFFFFFFull) | (0x3FF - 34 + rnd() % 70) << 52; // sums that need alignment
    }
}
static int bad = 0;
static void check(const char *name, uint64_t a, uint64_t b, uint64_t got, uint64_t want)
{
    if (got != want && bad++ < 20)
        printf("FAILED %s %016llx %016llx: %016llx, libgcc %016llx\n", name, (unsigned long long)a, (unsigned long long)b, (unsigned long long)got, (unsigned long long)want);
}

int main()
{
    const int runs = 3000000;
    for (int k = 0; k < runs; k++) {
        const uint64_t a = value(), b = k % 16 ? value() : a ^ (rnd() & 0x8000000000000003ull); // also nearly equal ones
        const double x = ee_double(a), y = ee_double(b);
        check("add", a, b, ee_bits_d(ee_add_d(x, y)), ee_bits_d(dpadd(x, y)));
        check("sub", a, b, ee_bits_d(ee_sub_d(x, y)), ee_bits_d(dpsub(x, y)));
        check("mul", a, b, ee_bits_d(ee_mul_d(x, y)), ee_bits_d(dpmul(x, y)));
        check("div", a, b, ee_bits_d(ee_div_d(x, y)), ee_bits_d(dpdiv(x, y)));
        const int cmp = dpcmp(x, y);
        check("lt", a, b, ee_lt_d(x, y), cmp < 0);
        check("le", a, b, ee_le_d(x, y), cmp <= 0);
        check("eq", a, b, ee_eq_d(x, y), cmp == 0);
        check("gt", a, b, ee_gt_d(x, y), cmp > 0);
        check("ge", a, b, ee_ge_d(x, y), cmp >= 0);
        check("double to float", a, 0, ee_bits(ee_cvt_s_d(x)), ee_bits(dptofp(x)));
        check("double to int", a, 0, (uint32_t)ee_cvt_w_d(x), (uint32_t)dptoli(x));
        const uint32_t w = k % 8 ? (uint32_t)rnd() : (uint32_t)(0x7FFFFFFE + rnd() % 5);
        check("int to double", w, 0, ee_bits_d(ee_cvt_d_w((int32_t)w)), ee_bits_d(litodp((int32_t)w)));
        check("float to double", w, 0, ee_bits_d(ee_cvt_d_s(ee_float(w))), ee_bits_d(fptodp(ee_float(w))));
    }
    printf("double against the game's libgcc: %d pairs, 13 functions, %d differences\n", runs, bad);
    return bad != 0;
}
