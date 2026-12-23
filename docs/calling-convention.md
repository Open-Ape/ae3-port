# How functions are called

The game's sources were matched against machine code, so they say what is in the registers, not always what the types are.
On the PS2 that is enough: a call works if both sides use the same registers. This page says which registers these are, how
that was found out, and how the port keeps it. The code is `tools/gamebuild/convention.py`, `signatures.py` and `calls.py`.

## 1. The PS2's rules

Found by experiment: small functions compiled with the compilers that built the game, and the machine code read. The compilers
are Sony's EE GCC 3.2 (builds 040921 for the game, 030926 for the middleware), 2.96 and 2.9-991111 (Sony's libraries). The
two builds of 3.2 agree in everything. The older ones differ for some structures, see "Results". C and C++ follow the same rules.
Checked a second time with a script: 80 types, each alone, before an int, before a float, as the ninth and tenth argument and as
a result, 480 functions for each compiler, compared with what `convention.py` says.

### Arguments

There are two rows of registers. Every argument takes the next free register of its row; the other row does not move.

| Row | Registers | What |
|---|---|---|
| integers | a0, a1, a2, a3, t0, t1, t2, t3 | integers, pointers, `double` (64 bits, software arithmetic), 128-bit integers and vectors (one register, all 128 bits), structures (see below) |
| floats | f12 to f19 | `float` |

What finds no register goes to the stack, in slots of 8 bytes from `sp + 0`, both rows mixed, in the order of the arguments. A
128-bit value takes two slots and starts at a multiple of 16.

    int mix(int a, float f, i128 b, float g, v4sf c, double d, long long e, float h, int i)
            a0     f12      a1      f13      a2      a3        t0           f14      t1

| Case | What happens | Evidence |
|---|---|---|
| `char`, `short`, `bool` | Passed as an int of 32 bits. The caller converts, and the function extends again: it does not trust the caller | `sll 24`, `sra 24` or `andi 0xff` on both sides |
| `unsigned` in a 64-bit register | Extended with its sign, like every 32-bit value | `dsll 32`, `dsra 32` for `return (unsigned)x` |
| `...` | Like all other arguments; `float` becomes `double` and so goes to the integer row. The function stores its remaining integer registers in front of the stack arguments, and `va_list` is a plain pointer over slots of 8 bytes | `sd a1,8(sp)` ... `sd t3,56(sp)` in a frame of 64 bytes |
| Function without a prototype | The same; `float` becomes `double`, `char` becomes `int` | |
| Pointer to a member function | A structure of 8 bytes, see below | `sd a1,0(sp)` |

### Structures

GCC gives a structure a *mode*: the mode of its only member if that fills it, otherwise that of an integer of the same size (1,
2, 4 or 8 bytes), if the structure is aligned like one. All others have none ("BLK").

| Structure | Mode | As an argument | As a result |
|---|---|---|---|
| `{ int }`, `{ void * }`, `{ int a : 8, b : 24; }`, `{ char }`, `union { float; }`, `{ float a[1]; }` | integer | integer register | v0 |
| `{ float }`, also wrapped or inherited | float | **float register** | **f0** |
| `{ i128 }`, `{ v4sf }` | 128 bits | integer register, all 128 bits | v0, all 128 bits |
| `{ double }`, `{ long long }`, `{ float x, y; }` aligned to 8 | 64 bits | integer register | v0 |
| `{ int a, b; }`, `{ float x, y; }`, `{ short a, b; }`, `{ char a[4]; }` | none, up to 8 bytes | integer register, the bytes from the lowest on | hidden pointer; in v0 with 2.9x |
| everything larger, also `{ float x, y, z, w; }` aligned to 16 | none | address in an integer register | hidden pointer |
| class with a copy constructor (own or implied, for example by a virtual function) | does not matter | address of a copy made by the caller | hidden pointer |
| class that has only a destructor | as above | as above, no address | as above, no hidden pointer |
| empty class | integer | takes a register, content does not matter | v0 |

- **Structures passed by address are not copied by the caller.** It passes the address of the object itself, and the function
  makes a copy if it changes it. (A class with a copy constructor is the exception.)
- **Hidden pointer:** the first integer register, before `this`. The function returns it in v0.
- The caller destroys arguments and results, as today.

### Pointers to member functions

Two words, in tables, objects and registers alike:

| | First word | Second word |
|---|---|---|
| ordinary function | its address | 2 * distance |
| virtual function | place in the table of virtual functions, in bytes | 2 * distance + 1 |
| null | 0 | 0 |

`distance` is what is added to `this` (0 without multiple inheritance). A call looks at the lowest bit of the second word. Whether a
pointer is null depends on the first word alone, so a pointer to the first virtual function of a class counts as null. PC compilers
put the mark into the first word instead; `tools/gamebuild/members.py` changes that, because the game's tables and its functions in C
use this form.

### Results

`float` in f0, everything else in v0, 128-bit values with all bits. `char`, `short` and `bool` are extended by the function, and
**the caller trusts that**: it uses the whole register. So a function that is declared `u8 f()` but returns a pointer still hands
the pointer on. Some sources use this on purpose.

The older compilers, 2.96 and 2.9-991111, return every structure of up to 8 bytes in v0, also those without a mode. And 2.96 has
no float or 128-bit mode for structures: `{ float }` travels in an integer register and comes back in v0, `{ i128 }` goes by address
and comes back through a hidden pointer. The build does not follow the last two points, because no source for 2.96 passes a
structure by value.

## 2. The same places on the PC

The compiler for the PC (clang, target `x86_64-pc-linux-gnux32`) has other rules. A structure of 4 bytes comes back in a register
although the function was written with a hidden pointer; a vector travels in another row than a 128-bit integer. So the build
does not leave the choice to it. Each PS2 register has one fixed counterpart, and every definition and every call of the image is
written for these, whatever its source believes:

| PS2 | PC |
|---|---|
| a0, a1, a2, a3, t0, t1 | rdi, rsi, rdx, rcx, r8, r9, all 64 bits |
| t2, t3 | first and second slot on the stack: `[rsp + 8]`, `[rsp + 16]` when the function starts |
| stack slot n | the slots behind them: `[rsp + 24 + 8 n]` |
| f12 to f19 | lowest float of xmm0 to xmm7 |
| bits 64 to 127 of a0 ... t3 | bits 64 to 127 of xmm0 ... xmm7 |
| v0 | rax, all 64 bits |
| f0 | lowest float of xmm0 |
| bits 64 to 127 of v0 | bits 64 to 127 of xmm0 |

These are the places where the PC's own convention puts the 64-bit integers and floats of a function, so it stays an ordinary
function for debuggers and for code in C++. Of a 128-bit argument both parts are always passed. A 32-bit value is extended with
its sign.

What this gives:

- A call through a pointer or a function table fits by itself, although nobody can compare its types.
- Recordings can be replayed without knowing the types: the registers go one to one.
- No function needs an adapter.

The functions of `game/ee/` (`ee_...`, `__builtin_mips5900_...`) are ordinary C++ functions and do not follow this.

`game.json` names the places for each function: `"in": ["a0", "a1:128", "a2:unused", "f12"], "out": "v0"`. `:64` and `:128` mean that
the function looks at so many bits, `:copy` the address of a structure that the function copies, `:result` the address for the
result, `:structure` the bytes of a small structure, `:unused` a register that the function never looks at. `out` is what a caller finds: for
a function that declares no result and ends with a call, that is the result of the called function. `"left"` means that the function has no
result of its own and leaves v0 and f0 as the last call on its way has left them; whether that is worth something, nobody can say in advance.

Two things for code that calls game functions, or is called by them:

- A function with `...` copies 32 slots of the stack above its return address. The first function of a thread therefore needs
  256 readable bytes above it.
- `va_list` is a pointer to slots of 8 bytes. A `double` lies in one slot, an `int` in the lower half of one.

## 3. What a call leaves out

The build compares every direct call with the definition. If the call does not set a register that the function reads:

1. **As long as a function has not called anything,** the registers still hold what it got itself, on every way through it that
   has no call. On the PS2 the next function sees that. The build passes it on, also through several functions, also the upper 64
   bits of an argument that the source calls an int, and also through a pointer. What a function behind a pointer wants is not
   known, so there everything goes on that the call does not set.
2. Otherwise the register is 0. On the PS2 it held something by chance.

An argument that goes on unchanged is always handed on as the whole register, all 64 bits, even if the source calls it an int: a
function that says `s32` for a vector would otherwise cut its second number off. The same is true for a result that goes into the
next call or back to the caller, straight or through a variable that is written only once.

Between two asm statements it is the same. A comparison of 128 bits ends in 64 (`ppach` leaves 16 bits for each word), and 28 sources keep
that in an `int`. The original looks at the whole register afterwards, so the build hands all 64 bits on: to the next statement, to a
comparison with a number, and out of an inline function (`tools/gamebuild/wide.py`). Otherwise two names that differ only behind
their eighth letter would be equal.

And for results:

3. A function without a result leaves v0 and f0 as the last call on its way has left them, on each way through it. Some of these results
   are wanted: 0036C778 says that it returns nothing, and it is the `zalloc` of zlib. A function whose last action is a call hands
   on what the call returned, also if the source declares a narrower result.
4. A function without a result that calls nothing leaves v0 and f0 alone. A caller that wants a result from it gets what its own last
   call before has left, as on the PS2 (00362C94: `result = close(find(handle))`, where close returns nothing). If there was none, it is 0.
   Each of these places is a mistake in the source.

All these places are in the report `calls.txt`. They are mistakes in the source or tricks for the old compiler, and should be
corrected in the decompilation where all versions still match.

## 4. What comes first

C does not say whether `f(g(), h())` calls g or h first, or whether `a->b = f()` looks up `a` before or after the call. The game was made with the
order of its compiler, and it shows: random numbers, memory requests and drawing commands come in that order. So the build keeps
it. `tools/gamebuild/order.py` has the rules, found by experiment with x040921 and explained by its source text:

- An assignment finds its place first and then works out the value. If the left side is only an address (`*p`, `p[i]`) and the right side only
  a call, the call comes first.
- Arguments go from left to right. But at a call that could become a jump, those that contain the code of an inline function come
  before all others, the last one first.

## 5. How the build sees structures

clang takes structures apart while it writes its intermediate form, by the rules of its target. For x86-64 a class of 4 bytes is
an `i32` there, and the build could not know any more what it was. So the front end runs for 32-bit SPARC (`sparcel`), whose rules
keep every structure visible (`byval`, `sret`). Sizes and alignments of all types are the same on both. The intermediate form is
then compiled for x86-64.

One thing is not visible: whether a small class has a copy constructor. For the sources where it matters clang runs a second time
for 64-bit MIPS, which returns small classes in registers with exactly this exception.

Not covered: a small class with a destructor but without a copy constructor is treated as if it had both.
