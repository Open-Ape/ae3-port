// The functions that were built into the old compiler, under their own names, with the types of ee_shim.h.
// Argument order, mask and field were read from the code Sony's compiler (3.2 build 040921) makes of each:
// mask x = 1, y = 2, z = 4, w = 8; a broadcast or source field is one of the same four bits.
// Also defines the register state.
#include "ee_state.h"

extern "C" {

EeState ee_state = {{{0.0f, 0.0f, 0.0f, 1.0f}}, {}, {}, 0, 0, 0, 0, 0, 0, 0, 0, {}, {}, 0x00010001, {}, {}, {}}; // interrupts on

typedef float f4 __attribute__((vector_size(16)));
typedef int i4 __attribute__((vector_size(16)));
typedef short h8 __attribute__((vector_size(16)));
typedef signed char b16 __attribute__((vector_size(16)));
typedef long long d2 __attribute__((vector_size(16)));

#define B(n) __builtin_mips5900_##n

#define THREE(n) f4 B(n)(int mask, f4 fs, f4 ft, f4 fd) { return ee_##n(mask, fs, ft, fd); }
THREE(vadd) THREE(vsub) THREE(vmul) THREE(vmax) THREE(vmini)
#define BROADCAST(n) f4 B(n)(int mask, f4 fs, f4 ft, int bc, f4 fd) { return ee_##n(mask, fs, ft, bc, fd); }
BROADCAST(vaddbc) BROADCAST(vsubbc) BROADCAST(vmulbc)
#define MULADD(n) f4 B(n)(int mask, f4 acc, f4 fs, f4 ft, int bc, f4 fd) { return ee_##n(mask, acc, fs, ft, bc, fd); }
MULADD(vmaddbc) MULADD(vmsubbc)
#define SCALAR(n) f4 B(n)(int mask, f4 fs, float ft, f4 fd) { return ee_##n(mask, fs, ft, fd); }
SCALAR(vmulf) SCALAR(vaddf)
#define TWO(n) f4 B(n)(int mask, f4 fs, f4 ft) { return ee_##n(mask, fs, ft); }
TWO(vmove) TWO(vabs) TWO(vftoi0) TWO(vftoi4) TWO(vitof0) TWO(vitof4) TWO(vmr32)

// The instructions leave w alone, and the builtins have no argument for it: 0 here.
f4 B(vopmula)(f4 fs, f4 ft) { return ee_vopmula(fs, ft, f4{}); }
f4 B(vopmsub)(f4 acc, f4 fs, f4 ft) { return ee_vopmsub(acc, fs, ft, f4{}); }

float B(vdiv)(f4 fs, int fsf, f4 ft, int ftf) { return ee_vdiv(fs, fsf, ft, ftf); }
float B(vrsqrt)(f4 fs, int fsf, f4 ft, int ftf) { return ee_vrsqrt(fs, fsf, ft, ftf); }
float B(vwaitq)(float q) { return q; }
f4 B(vpromotef)(float f) { return f4{f, 0.0f, 0.0f, 0.0f}; } // mfc1, qmtc2: y is the sign, z and w are whatever was there; 0 here
// x is a move; the compiler reads the other lanes with "vadd? vf, vf0, fs?", which turns a denormal or -0 into 0.
float B(vgetf)(f4 fs, int field)
{
    return field == EE_X || field == 0 ? fs[0] : ee_getx(ee_vaddbc(EE_XYZW, ee_vf0(), fs, field, f4{}));
}
// The second argument names the register R itself. Its value is ee_state.r.
f4 B(vrnext)(int mask, int, f4 ft) { return ee_vrnext(mask, ee_state.r, ft); }

#define MMI(n, T) T B(n)(T rs, T rt) { return (T)ee_##n((ee_v4)rs, (ee_v4)rt); }
MMI(ppacw, i4) MMI(ppach, h8) MMI(pceqw, i4) MMI(pceqb, b16)
MMI(pextlw, i4) MMI(pextuw, i4) MMI(pextlh, h8) MMI(pextuh, h8) MMI(pextlb, b16) MMI(pextub, b16)
MMI(paddw, i4) MMI(paddh, h8) MMI(paddb, b16)
MMI(pand, d2) MMI(por, d2) MMI(pnor, d2) MMI(pcpyld, d2) MMI(pcpyud, d2)
i4 B(prot3w)(i4 rt) { return (i4)ee_prot3w((ee_v4)rt); }
}
