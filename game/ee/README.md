# PS2 instructions in C++

The recovered sources of the game contain `asm` statements and calls of functions that were built into the old compiler.
This folder makes C++ of both. Every instruction is a small function; a script joins them to one function per statement.

| File | What |
|---|---|
| `ee.h` | One `static inline` function per instruction: `ee_vadd`, `ee_vmaddbc`, `ee_ppacw`, `ee_qfsrv`, `ee_add_s` ... Also the functions for plain C arithmetic with `float` and `double` |
| `ee_state.h` | The registers that live from one statement to the next, as one object `ee_state` with a documented layout (720 bytes, no pointers) |
| `asm2cpp.py` | Reads the list of statements, writes `extern "C" RESULT ee_asm_<id>(OPERANDS)` for each, and a report |
| `ee_builtins.cpp` | The 46 `__builtin_mips5900_*` functions, and the definition of `ee_state` |
| `ps2float/` | Software arithmetic of the PS2's float units, by the PCSX2 Dev Team. Unmodified, LGPL-3.0-or-later |
| `tests/` | See below |

C++17 with SSE4.1. No exceptions, no library calls, no type punning through pointers.

    python3 asm2cpp.py signatures.json -o ee_asm.cpp -r report.json
    clang++ -std=c++17 -O2 -msse4.1 -ffp-contract=off [-DEE_EXACT] -c ee_asm.cpp ee_builtins.cpp
    clang++ -O2 -c ps2float/ps2float.c        (only for -DEE_EXACT)

`-ffp-contract=off` matters only if the build also allows FMA instructions: a fused multiply-add skips a rounding step.

## Two forms

**Exact** (`-DEE_EXACT`): the console's bits, calculated with integers. It does not depend on the rounding mode.

**Fast** (default): SSE. The caller has set MXCSR to truncate, flush to zero and denormals-are-zero (`mxcsr | 0xE040`).

- Differences are in the last bits, with three exceptions, all at the end of the range. An operand with exponent 255 counts
  as 7F7FFFFF, so a result made from it can be too small by a factor of 2 (4 in rare cases). A result that reaches 7F7FFFFF
  becomes 7FFFFFFF, the PS2's largest number, also if it is exactly 7F7FFFFF. In `madd` and `msub` such a product decides
  the result alone, even if the console would still have added the accumulator.
- There is never an infinity or a NaN. Division by zero gives 7FFFFFFF with the right sign.
- Comparison, minimum, maximum, absolute value, negation and all conversions between integer and float have the console's
  bits in this form too.
- MAC flags: S and Z come from the fast result, U is never set, O also for a result of exactly 7FFFFFFF.

Everything that is not float arithmetic is the same code in both forms.

## `double`

The PS2 has no unit for `double`. The game calls the routines of its own libgcc 3.2, and Sony built them for a machine that
truncates. So **`double` is not rounded to nearest**, as one would expect from software arithmetic:

- `+ - * /` truncate. There are no denormals: a result below the smallest normal number is 0, a denormal operand is 0.
- Infinity and NaN exist. A comparison with a NaN is "greater".
- `double` to `float` truncates; what is too large, infinity and NaN become 7FFFFFFF with the sign; what is too small is 0.
- `float` to `double` takes exponent 255 as an ordinary number.
- `double` to `int` truncates and saturates; NaN is 0.

This is what `ee_add_d`, `ee_mul_d`, `ee_cvt_s_d` ... do, with integers, in both forms, whatever MXCSR says.

## What the generated functions assume

`report.json` puts every statement into one of three lists.

- **translated.** `assumes` says where the statement uses something its operands do not have. The usual case is the upper half
  of a 128-bit register whose operand is a `float` or an `int`: it is 0 here; on the console it was what the register held.
- **needs_attention.** There is a function, and `why` says what to look at: a result that is never written (0), a named register
  that is read before it is written (0), an address taken from a name such as `D_006F6EF0`, Status and `ei`/`di` (only a bit
  in `ee_state.status0`), cache lines and performance counters (nothing happens).
- **not_possible.** There is no function, and `why` says what is missing.

A function made here is called with the C calling convention. Three things to know when the caller is made from the
compiler's intermediate form instead of C++:

- Several results are a C struct. `{ i32, i32 }` as a result in the intermediate form uses other registers than the C struct
  does. For these statements there is a second function `ee_asm_<id>_to(result *, operands...)`, which avoids the question.
- Clang expects that the caller has extended `bool`, `i8` and `i16` to 32 bits (`signext`/`zeroext` at the parameter).
- An `i128` that no longer fits into the registers lies on the stack as a whole.

## Known limits

- **Overflow of the accumulator.** The console remembers whether the accumulator overflowed, and a following `madd` then
  behaves differently. This memory is not modelled. It matters only after a result beyond 2^129. No recording covers it.
- **VU0 arithmetic.** There are recordings for the divider, root, `R`, clip flags, transfers and eight multiplications and
  additions with `I`. The other forms use the same arithmetic as the FPU, for which there are recordings, but were not
  themselves compared with a console. The MAC and status flags follow the documentation; no recording covers them.
- **Sticky status flags** (bits 6 to 11 of `vi16`) know only the statements that read flags themselves. All statements in use
  look at bit 1 or clear the sticky bits first.
- **Time.** An instruction is finished when the next one starts. A statement that uses `Q` before the division is finished, or
  reads a flag before it is there, would differ. The script reports a use of `Q` without `vwaitq` in the same statement; there is none.
- **Builtins.** `vopmula` and `vopmsub` leave w alone on the console, and the builtin does not say what was there: 0 here.
  `vmaddbc` and `vmsubbc` take the accumulator as it is; the old compiler sometimes moved it there with an addition of 0,
  which turns -0 into 0.
- `lqc2` and `sqc2` with an unaligned address stop the console. Here they work.

## Tests

    tests/run_tests.sh <ps2autotests>/tests [signatures.json] [<root of the decompilation>]

- `test_ee.cpp` reads the results that [ps2autotests](https://github.com/unknownbrackets/ps2autotests) recorded on real consoles (`*.expected`) and compares every instruction in
  use that is covered. Then it compares with a second, plain implementation: integer loops, and ps2float lane by lane, with
  edge and random values, masks and fields. It prints cases and failures per instruction. In the fast form float
  arithmetic is compared with a tolerance of 4 units in the last place, and with the exceptions named above.
- `check_asm.py` checks the generated functions. It assembles each statement with the GNU assembler for the R5900, disassembles it,
  and runs it in a small interpreter that shares no code with `ee.h`. Results, memory and registers have to be the same
  bits. It needs Linux and `mips-linux-gnu-as`.
- `test_double.cpp` compares with the game's libgcc, compiled from the decompilation. Two of its helpers are not there as
  source; they were written again from the machine code.
- `ee_shim.h` is a copy of the header with the declarations. `__builtin_mips5900_paddb` is used by the sources but missing in it.
