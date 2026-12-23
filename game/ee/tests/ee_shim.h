/* Declares what EE GCC 3.2 has built in and a PC compiler does not. For the tests; included in front of everything with -include. */
#ifndef EE_SHIM_H
#define EE_SHIM_H
typedef float __ee_f4 __attribute__((vector_size(16)));
typedef int __ee_i4 __attribute__((vector_size(16)));
typedef short __ee_h8 __attribute__((vector_size(16)));
typedef signed char __ee_b16 __attribute__((vector_size(16)));
typedef long long __ee_d2 __attribute__((vector_size(16)));
#ifdef __cplusplus
extern "C" {
#endif
#define EE4(n) __ee_f4 __builtin_mips5900_##n(int, __ee_f4, __ee_f4, __ee_f4);
EE4(vadd) EE4(vsub) EE4(vmul) EE4(vmax) EE4(vmini)
#define EEB(n) __ee_f4 __builtin_mips5900_##n(int, __ee_f4, __ee_f4, int, __ee_f4);
EEB(vaddbc) EEB(vsubbc) EEB(vmulbc) EEB(vmaxbc) EEB(vminibc)
#define EEM(n) __ee_f4 __builtin_mips5900_##n(int, __ee_f4, __ee_f4, __ee_f4, int, __ee_f4);
EEM(vmaddbc) EEM(vmsubbc)
#define EEMV(n) __ee_f4 __builtin_mips5900_##n(int, __ee_f4, __ee_f4, __ee_f4, __ee_f4);
EEMV(vmadd) EEMV(vmsub)
#define EEF(n) __ee_f4 __builtin_mips5900_##n(int, __ee_f4, float, __ee_f4);
EEF(vmulf) EEF(vaddf) EEF(vsubf) EEF(vmaxf) EEF(vminif)
#define EE2(n) __ee_f4 __builtin_mips5900_##n(int, __ee_f4, __ee_f4);
EE2(vmove) EE2(vabs) EE2(vftoi0) EE2(vftoi4) EE2(vftoi12) EE2(vftoi15) EE2(vitof0) EE2(vitof4) EE2(vitof12) EE2(vitof15) EE2(vmr32)
__ee_f4 __builtin_mips5900_vopmula(__ee_f4, __ee_f4);
__ee_f4 __builtin_mips5900_vopmsub(__ee_f4, __ee_f4, __ee_f4);
float __builtin_mips5900_vwaitq(float);
float __builtin_mips5900_vrsqrt(__ee_f4, int, __ee_f4, int);
float __builtin_mips5900_vdiv(__ee_f4, int, __ee_f4, int);
float __builtin_mips5900_vsqrt(__ee_f4, int);
float __builtin_mips5900_vgetf(__ee_f4, int);
__ee_f4 __builtin_mips5900_vpromotef(float);
int __builtin_mips5900_vrinit(float); 
__ee_f4 __builtin_mips5900_vrnext(int, int, __ee_f4);
__ee_f4 __builtin_mips5900_vrget(int, int, __ee_f4);
#define EEI2(n,T,R) R __builtin_mips5900_##n(T, T);
EEI2(ppacw,__ee_i4,__ee_i4) EEI2(ppach,__ee_h8,__ee_h8) EEI2(ppacb,__ee_b16,__ee_b16)
EEI2(pceqw,__ee_i4,__ee_i4) EEI2(pceqh,__ee_h8,__ee_h8) EEI2(pceqb,__ee_b16,__ee_b16)
EEI2(pcgtw,__ee_i4,__ee_i4) EEI2(pcgth,__ee_h8,__ee_h8) EEI2(pcgtb,__ee_b16,__ee_b16)
EEI2(pextlw,__ee_i4,__ee_i4) EEI2(pextuw,__ee_i4,__ee_i4) EEI2(pextlh,__ee_h8,__ee_h8) EEI2(pextuh,__ee_h8,__ee_h8)
EEI2(pextlb,__ee_b16,__ee_b16) EEI2(pextub,__ee_b16,__ee_b16)
EEI2(paddw,__ee_i4,__ee_i4) EEI2(psubw,__ee_i4,__ee_i4) EEI2(paddh,__ee_h8,__ee_h8) EEI2(psubh,__ee_h8,__ee_h8)
EEI2(pmaxw,__ee_i4,__ee_i4) EEI2(pminw,__ee_i4,__ee_i4) EEI2(pmaxh,__ee_h8,__ee_h8) EEI2(pminh,__ee_h8,__ee_h8)
EEI2(pand,__ee_d2,__ee_d2) EEI2(por,__ee_d2,__ee_d2) EEI2(pnor,__ee_d2,__ee_d2) EEI2(pxor,__ee_d2,__ee_d2)
EEI2(pcpyld,__ee_d2,__ee_d2) EEI2(pcpyud,__ee_d2,__ee_d2)
__ee_i4 __builtin_mips5900_prot3w(__ee_i4);
__ee_i4 __builtin_mips5900_pexcw(__ee_i4); __ee_i4 __builtin_mips5900_pexew(__ee_i4);
__ee_h8 __builtin_mips5900_pcpyh(__ee_h8);
#ifdef __cplusplus
}
#endif
#ifdef __cplusplus
/* GCC's minimum/maximum operators a <? b and a >? b, rewritten to a <<__ee_mn<< b */
struct __ee_mn_t{}; struct __ee_mx_t{}; static __ee_mn_t __ee_mn; static __ee_mx_t __ee_mx;
template<class T> struct __ee_mnp{T v;}; template<class T> struct __ee_mxp{T v;};
template<class T> static inline __ee_mnp<T> operator<<(T a,__ee_mn_t){__ee_mnp<T> p={a};return p;}
template<class T> static inline __ee_mxp<T> operator<<(T a,__ee_mx_t){__ee_mxp<T> p={a};return p;}
template<class T,class U> static inline T operator<<(__ee_mnp<T> a,U b){return a.v<b?a.v:(T)b;}
template<class T,class U> static inline T operator<<(__ee_mxp<T> a,U b){return a.v>b?a.v:(T)b;}
#endif
/* vf0 = {0,0,0,1}: the rewrite turns `register v4sf z asm("vf0")` into a use of this constant. */
#endif
