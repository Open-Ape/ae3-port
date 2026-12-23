// A tiny game for the tests, built like the real image: 64-bit code with 4-byte pointers and the Linux calling convention.
// f_X is the function with the PS2 address X. The linker gives c_X the value X, so a call to it passes the jump there.
typedef unsigned int u32;
typedef unsigned long long u64;
typedef unsigned __int128 u128;
typedef float v4 __attribute__((vector_size(16)));
extern char ps2[];                       // address 0
extern int c_00100000(int, int);
extern int runtime_service(int);         // the second entry point of the runtime
extern int runtime_missing(const char *); // the first one
extern int runtime_many(int, int, int, int, int, int, int, int, float, float, float, float, float, float, float, float); // the third one
extern int runtime_fails(void);          // the fourth one: throws an exception
extern int c_001000E0(int *);
_Alignas(16) char ee_state[720] = {1};   // the register file of the real image

long long f_00100000(int a, int b) { return a - b; } // the real build extends numbers of 32 bits to the whole register as well

// Every kind of argument, and more than fit into the registers
u64 f_00100010(int a, float b, u128 c, v4 d, u64 e, int f, int g, int h, double i)
{
    return a + (u64)b * 10 + (u64)(c >> 64) * 100 + (u64)d[3] * 1000 + e * 10000 + f * 100000 + g * 1000000ull + h * 10000000ull +
           (u64)i * 100000000ull;
}
v4 f_00100020(v4 a, float b) { return a * (v4){b, b, b, b}; }
float f_00100028(float a, float b) { return a / b; }

// Calls through the jump at a PS2 address, and through an address that stands in the game's data
int f_00100030(int a) { return c_00100000(a, 1) * 2; }
int f_00100040(int a) { return (*(int (**)(int, int))(ps2 + 0x00200000))(a, 2) * 3; }
int f_00100048(int a) { return runtime_service(a) + 1; }

// Null pointers: every kind of access that compilers make
struct Thing { int number; float real; unsigned char byte; v4 vector; int list[4]; };
int f_00100050(volatile struct Thing *t)
{
    t->number = 5;
    t->number += 3;
    t->real = 1.5f;
    t->byte = 7;
    struct Thing copy = *(struct Thing *)t;
    return t->number + (int)t->real + t->byte + (int)t->vector[1] + (t->list[2] == 0 ? 100 : 0) + copy.list[1] + (int)copy.vector[2];
}
void f_00100058(char *to, char *from, u64 size) { __asm__("rep movsb" : "+D"(to), "+S"(from), "+c"(size) : : "memory"); }

// Faults
int f_00100060(int *p) { return *p + 1; }
void f_00100068(int *p) { *p = 1; }
int f_00100070(int (*p)(void)) { return p() + 1; }
int f_00100078(int depth) // calls itself until the stack is full
{
    volatile char room[4000];
    if (depth < 0)
        return 0;
    room[depth % 8] = (char)depth; // an index that the compiler does not know: it has to keep the whole room
    return f_00100078(depth + 1) + room[depth % 8];
}
void f_00100080(void) { __builtin_trap(); }
int f_00100088(void)
{
    for (volatile int i = 0;; i++)
        ;
}
int f_00100098(volatile int *p) // the same, but most of the time is spent on the null pointer
{
    while (!*p)
        ;
    return 1;
}
// The smallest number divided by -1: the divisor in a register and in memory, 32 and 64 bits
int f_00100150(int a, int b, int *rest) { int c; __asm__("cltd; idivl %3" : "=a"(c), "=&d"(*rest) : "0"(a), "r"(b)); return c; }
int f_00100158(int a, volatile int *b, int *rest) { int c; __asm__("cltd; idivl %3" : "=a"(c), "=&d"(*rest) : "0"(a), "m"(*b)); return c; }
long long f_00100160(long long a, long long b) { long long c, d; __asm__("cqto; idivq %3" : "=a"(c), "=&d"(d) : "0"(a), "r"(b)); return c + d; }
int f_00100090(void) { return runtime_missing("ee_example"); }

// For the test board: a variable of its own that another function fills, a call as the last thing, floats, and an object in memory
extern int c_001000A8(int *);
int f_001000A0(void)
{
    int value = 1;
    int result = c_001000A8(&value);
    return value * 10 + result;
}
int f_001000A8(int *to) { *to = 4; return 2; }
int f_001000B0(int a) { return c_00100000(a, 3); }
float f_001000B8(float a) { return a * 1.1f; }
void f_001000C0(int *p, int a) { p[c_00100000(a, 1)] = a; }

// Values that have to survive a call out of the game that uses every register: in registers and on the stack
int f_001000C8(int a, int b, int c, int d, int e, int f, float g)
{
    const int result = runtime_many(1, 2, 3, 4, 5, 6, 7, 8, 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f, 7.5f, 8.5f);
    return result + a * 10 + b * 100 + c * 1000 + d * 10000 + e * 100000 + f * 1000000 + (int)g * 10000000;
}
int f_001000D0(void) { return runtime_fails() + 1; }

// What is in the registers that nobody has set
u64 f_001000D8(void)
{
    u64 all;
    __asm__("mov %%rbx, %0; or %%r10, %0; or %%r12, %0; or %%r13, %0; or %%r14, %0; or %%r15, %0; movq %%xmm8, %%rcx; or %%rcx, %0;"
            "movq %%xmm15, %%rcx; or %%rcx, %0" : "=&a"(all) : : "rcx");
    return all;
}

// A jump to another function at the end leaves no trace of the function that made it
int f_001000E0(int *p) { __attribute__((musttail)) return ((int (*)(int *))p)(p); }
int f_001000E8(int *p) { return c_001000E0(p) + 1; }
int f_001000F0(int *p) { __attribute__((musttail)) return ((int (*)(int *))runtime_missing)((int *)"ee_at_the_end"); }

// For the test board: a register of the vector unit that the source names (x of vf5), before and after a call; a variable that
// only the image has; and the content of a variable of its own, which only the called function uses
#define VF5 (((volatile float *)ee_state)[5 * 4])
extern int c_00100118(int *);
void f_00100100(float *p)
{
    VF5 = p[0] + 3.0f;
    c_00100000(1, 2);
    p[1] = VF5;
}
volatile int image_variable;
void f_00100108(void) { image_variable++; }
int f_00100110(void)
{
    int value = 5;
    c_00100118(&value);
    return 7;
}
int f_00100118(int *p) { return *(int *)(ps2 + 0x00200000) = *p; }

// Variable arguments, and an argument that the called function never looks at
extern int c_00100128(const char *, ...);
extern int c_00100138(int, int);
int f_00100120(int a) { return c_00100128(ps2 + 0x00101000, a, (long long)a << 32); }
int f_00100128(const char *text, ...) { return text[0]; }
int f_00100130(int a) { return c_00100138(a, 3); }
int f_00100138(int a, int b) { return a; }

// An address that is no multiple of 16. The console ignores the lowest four bits when it moves 16 bytes
void f_00100140(v4 *to, const v4 *from) { *to = *from + *(from + 1); }
int f_00100148(const v4 *all, int i) // the address is calculated from two registers and a number
{
    v4 value;
    __asm__("movaps 16(%q1,%q2,8), %0" : "=x"(value) : "r"((u64)(u32)all), "r"((u64)i * 2) : "memory");
    return (int)(value[0] + value[3]);
}

// More arguments than the PS2 has registers for: the ninth lies on the stack of the caller, here behind the two that take the places of t2 and t3
extern int c_00100170(int, int, int, int, int, int, long long, long long, long long);
int f_00100168(int a) { return c_00100170(1, 2, 3, 4, 5, 6, 7, 8, a) + 1; }
int f_00100170(int a, int b, int c, int d, int e, int f, long long g, long long h, long long i) { return (int)i * 2; }
