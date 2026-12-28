/* Included before every source of the decompilation. Declares what EE GCC 3.2 had built in and a PC compiler has not.
   The functions themselves are in game/ee/. Every type here was checked against the original compiler: a declaration that
   differs from its own gives "conflicting types for built-in function". */
#ifndef EE_SHIM_H
#define EE_SHIM_H

#include "ee_macros.h"

/* What the game's start code (src/asm/crt0.S) puts into the register gp; no other code changes it. For another version than the
   American one the build says its number (gamebuild/sources.py). */
#ifndef __EE_GP
#define __EE_GP 0x00734070
#endif

typedef float __ee_f4 __attribute__((vector_size(16)));
typedef int __ee_i4 __attribute__((vector_size(16)));
typedef short __ee_h8 __attribute__((vector_size(16)));
typedef signed char __ee_b16 __attribute__((vector_size(16)));
typedef long long __ee_d2 __attribute__((vector_size(16)));

#ifdef __cplusplus
extern "C" {
#endif

/* VU0. The first number is the mask of the lanes to write (x = 1, y = 2, z = 4, w = 8), the last vector gives the lanes
   that are not written. In the ...bc forms the number behind the operand names the lane that is used for all. */
#define EE_BUILTIN(result, name, parameters) result __builtin_mips5900_##name parameters;
#define EE_VU(name) EE_BUILTIN(__ee_f4, name, (int, __ee_f4, __ee_f4, __ee_f4))
EE_VU(vadd) EE_VU(vsub) EE_VU(vmul) EE_VU(vmax) EE_VU(vmini)
#define EE_VU_LANE(name) EE_BUILTIN(__ee_f4, name, (int, __ee_f4, __ee_f4, int, __ee_f4))
EE_VU_LANE(vaddbc) EE_VU_LANE(vsubbc) EE_VU_LANE(vmulbc) EE_VU_LANE(vmaxbc) EE_VU_LANE(vminibc)
#define EE_VU_SUM_LANE(name) EE_BUILTIN(__ee_f4, name, (int, __ee_f4, __ee_f4, __ee_f4, int, __ee_f4))
EE_VU_SUM_LANE(vmaddbc) EE_VU_SUM_LANE(vmsubbc)
#define EE_VU_SUM(name) EE_BUILTIN(__ee_f4, name, (int, __ee_f4, __ee_f4, __ee_f4, __ee_f4))
EE_VU_SUM(vmadd) EE_VU_SUM(vmsub)
#define EE_VU_SCALAR(name) EE_BUILTIN(__ee_f4, name, (int, __ee_f4, float, __ee_f4))
EE_VU_SCALAR(vmulf) EE_VU_SCALAR(vaddf) EE_VU_SCALAR(vsubf) EE_VU_SCALAR(vmaxf) EE_VU_SCALAR(vminif)
#define EE_VU_ONE(name) EE_BUILTIN(__ee_f4, name, (int, __ee_f4, __ee_f4))
EE_VU_ONE(vmove) EE_VU_ONE(vabs) EE_VU_ONE(vmr32)
EE_VU_ONE(vftoi0) EE_VU_ONE(vftoi4) EE_VU_ONE(vftoi12) EE_VU_ONE(vftoi15)
EE_VU_ONE(vitof0) EE_VU_ONE(vitof4) EE_VU_ONE(vitof12) EE_VU_ONE(vitof15)
EE_BUILTIN(__ee_f4, vopmula, (__ee_f4, __ee_f4))
EE_BUILTIN(__ee_f4, vopmsub, (__ee_f4, __ee_f4, __ee_f4))
EE_BUILTIN(float, vwaitq, (float))
EE_BUILTIN(float, vrsqrt, (__ee_f4, int, __ee_f4, int))
EE_BUILTIN(float, vdiv, (__ee_f4, int, __ee_f4, int))
EE_BUILTIN(float, vsqrt, (__ee_f4, int))
EE_BUILTIN(float, vgetf, (__ee_f4, int))
EE_BUILTIN(__ee_f4, vpromotef, (float))
/* The random number register R travels as a float. */
EE_BUILTIN(float, vrinit, (__ee_f4, int))
EE_BUILTIN(__ee_f4, vrnext, (int, float, __ee_f4))
EE_BUILTIN(__ee_f4, vrget, (int, float, __ee_f4))

/* Packed integers in the 128-bit registers */
#define EE_PACKED(name, type) EE_BUILTIN(type, name, (type, type))
EE_PACKED(ppacw, __ee_i4) EE_PACKED(ppach, __ee_h8) EE_PACKED(ppacb, __ee_b16)
EE_PACKED(pceqw, __ee_i4) EE_PACKED(pceqh, __ee_h8) EE_PACKED(pceqb, __ee_b16)
EE_PACKED(pcgtw, __ee_i4) EE_PACKED(pcgth, __ee_h8) EE_PACKED(pcgtb, __ee_b16)
EE_PACKED(pextlw, __ee_i4) EE_PACKED(pextlh, __ee_h8) EE_PACKED(pextlb, __ee_b16)
EE_PACKED(pextuw, __ee_i4) EE_PACKED(pextuh, __ee_h8) EE_PACKED(pextub, __ee_b16)
EE_PACKED(paddw, __ee_i4) EE_PACKED(paddh, __ee_h8) EE_PACKED(paddb, __ee_b16)
EE_PACKED(psubw, __ee_i4) EE_PACKED(psubh, __ee_h8) EE_PACKED(psubb, __ee_b16)
EE_PACKED(pmaxw, __ee_i4) EE_PACKED(pmaxh, __ee_h8) EE_PACKED(pminw, __ee_i4) EE_PACKED(pminh, __ee_h8)
EE_PACKED(pand, __ee_d2) EE_PACKED(por, __ee_d2) EE_PACKED(pnor, __ee_d2) EE_PACKED(pxor, __ee_d2)
EE_PACKED(pcpyld, __ee_d2) EE_PACKED(pcpyud, __ee_d2)
EE_BUILTIN(__ee_i4, prot3w, (__ee_i4))
EE_BUILTIN(__ee_i4, pexcw, (__ee_i4))
EE_BUILTIN(__ee_i4, pexew, (__ee_i4))
EE_BUILTIN(__ee_h8, pcpyh, (__ee_h8))
EE_BUILTIN(__ee_i4, psllw, (__ee_i4, int))
EE_BUILTIN(__ee_i4, psraw, (__ee_i4, int))

/* Single instructions of the PS2's FPU. The asm labels keep these names apart from functions of the sources. */
float __ee_sqrt_s(float) __asm__("ee.sqrt_s");
float __ee_min_s(float, float) __asm__("ee.min_s");
float __ee_max_s(float, float) __asm__("ee.max_s");
#define __builtin_sqrtf(value) __ee_sqrt_s(value)

/* The SDK's kernel_printf and its relatives read their variable arguments from a row of 8-byte slots, as the PS2 saves its
   registers. This is what va_list points to here as well (tools/gamebuild/calls.py). */
#define EE_VA_START_SLOTS(ap, last) __builtin_va_start(*(__builtin_va_list *)&(ap), last)

/* The original's unwinder asks the compiler for a table with the sizes of all registers. Nothing throws in the game (docs/ARCHITECTURE.md), so this
   function does not exist: it is a missing piece, and stops the program with its name. */
#define __builtin_init_dwarf_reg_size_table(table) __ee_init_dwarf_reg_size_table(table)
void __ee_init_dwarf_reg_size_table(void *table);

#ifdef __cplusplus
}

/* An empty base for a plain structure: textrules.open_bases in tools/gamebuild/. Each structure has one of its own, so that two of them can lie at
   the same place. */
template<class T> struct __ee_open {};

/* GCC's minimum and maximum, a <? b and a >? b. The build writes them as a <<__ee_mn<< b and a <<__ee_mx<< b. */
struct __ee_mn_t {};
struct __ee_mx_t {};
static __ee_mn_t __ee_mn;
static __ee_mx_t __ee_mx;
template<class T> struct __ee_mnp { T v; };
template<class T> struct __ee_mxp { T v; };
template<class T> static inline __ee_mnp<T> operator<<(T a, __ee_mn_t) { __ee_mnp<T> p = {a}; return p; }
template<class T> static inline __ee_mxp<T> operator<<(T a, __ee_mx_t) { __ee_mxp<T> p = {a}; return p; }
/* The result has the type that both operands become in an expression, as with ?: */
#define EE_BOTH(T, U) __typeof__(1 ? *(T *)0 : *(U *)0)
template<class T, class U> static inline EE_BOTH(T, U) operator<<(__ee_mnp<T> a, U b) { return a.v < b ? a.v : b; }
template<class T, class U> static inline EE_BOTH(T, U) operator<<(__ee_mxp<T> a, U b) { return a.v > b ? a.v : b; }
static inline float operator<<(__ee_mnp<float> a, float b) { return __ee_min_s(a.v, b); }
static inline float operator<<(__ee_mxp<float> a, float b) { return __ee_max_s(a.v, b); }
#endif

/* Constant expressions are calculated with rounding towards zero, see tools/gamebuild/folding.py. */
#pragma STDC FENV_ROUND FE_TOWARDZERO

#endif
