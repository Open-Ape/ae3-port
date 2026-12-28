// A tiny game for the tests of the kernel, built like game.c. The thread and interrupt tests are those of ps2autotests (see the folder
// of this name), in short form and with the same output, which was recorded on a real console. The others are our own.
typedef unsigned int u32;
typedef unsigned long long u64;

typedef struct { int status; u32 function, stack; int stack_size; u32 global; int first_priority, priority; u32 attributes, option; int wait, wait_for, wakeups; } Thread;
typedef struct { int count, most, first, waiting; u32 attributes, option; } Semaphore;

// Kernel calls at their PS2 addresses
extern int c_004357C0(int, u32, int), c_004357D0(int, u32, int, u32), c_004357E0(int, int), c_004357F0(int, u32, int), c_00435810(int, int);
extern int c_00435820(int), c_00435830(int), c_00435840(int), c_00435850(int);
extern int c_004358E0(Thread *), c_004358F0(int), c_00435900(int, u64), c_00435930(int), c_00435970(int, int), c_00435990(int), c_004359D0(void);
extern int c_00435A20(int), c_00435A60(int);
extern int c_004359B0(int), c_004359E0(int, Thread *), c_00435A00(void), c_00435A10(int), c_00435A30(int), c_00435A50(int), c_00435A70(int);
extern void c_00435910(void), c_00435920(void), c_00435700(int);
extern int c_00435AE0(Semaphore *), c_00435AF0(int), c_00435B00(int), c_00435B10(int), c_00435B20(int), c_00435B30(int), c_00435B50(int, Semaphore *);
extern int c_00435EA0(void *, int), c_00435EE0(u32, u32), c_00435EF0(u32), c_00435F10(int, void *);
extern void c_00435EC0(void);
#define AddIntcHandler c_004357C0
#define AddIntcHandler2 c_004357D0
#define RemoveIntcHandler c_004357E0
#define AddDmacHandler c_004357F0
#define RemoveDmacHandler c_00435810
#define EnableIntc c_00435820
#define DisableIntc c_00435830
#define EnableDmac c_00435840
#define DisableDmac c_00435850
#define CreateThread c_004358E0
#define DeleteThread c_004358F0
#define StartThread c_00435900
#define ExitThread c_00435910
#define ExitDeleteThread c_00435920
#define TerminateThread c_00435930
#define ChangeThreadPriority c_00435970
#define RotateThreadReadyQueue c_00435990
#define GetThreadId c_004359D0
#define ReleaseWaitThread c_004359B0
#define ReferThreadStatus c_004359E0
#define SleepThread c_00435A00
#define WakeupThread c_00435A10
#define iWakeupThread c_00435A20
#define iSuspendThread c_00435A60
#define CancelWakeupThread c_00435A30
#define SuspendThread c_00435A50
#define ResumeThread c_00435A70
#define CreateSema c_00435AE0
#define DeleteSema c_00435AF0
#define SignalSema c_00435B00
#define iSignalSema c_00435B10
#define WaitSema c_00435B20
#define PollSema c_00435B30
#define ReferSemaStatus c_00435B50
#define sceSifSetDma c_00435EA0
#define sceSifSetReg c_00435EE0
#define sceSifGetReg c_00435EF0
#define sceSifSetDChain c_00435EC0
#define Deci2Call c_00435F10
#define reg(address) (*(volatile u32 *)(address))

extern void runtime_print(const char *format, ...); // knows %d, %02x, %08x and %s
#define print runtime_print
#define OK_OR(id, result) ((result) == (id) ? "thread id" : "something else")

_Alignas(16) char ee_state[720]; // as in the real image

// printf waits for the second processor on the console. Here the next picture is waited for.
static int printed, prints;
int f_00100000(int cause) // interrupt 2
{
    if (prints) {
        prints = 0;
        iSignalSema(printed);
    }
    return 0;
}
static void flush(void) { prints = 1; WaitSema(printed); }

static int semaphore(int first) { Semaphore s = {0, 1, first, 0, 0, 0}; return CreateSema(&s); }
static int thread(u32 function, int priority)
{
    Thread t = {.function = function, .stack = 0x00300000, .stack_size = 0x8000, .first_priority = priority};
    return CreateThread(&t);
}
static int priority(int id) { Thread t = {0}; ReferThreadStatus(id, &t); return t.priority; }

// The threads of the tests: nothing, sleeping, waiting for a semaphore that nobody signals
void f_00100010(u32 argument) {}
void f_00100018(u32 argument) { SleepThread(); }
void f_00100020(u32 argument) { WaitSema(semaphore(0)); }
enum { nothing = 0x00100010, sleeping = 0x00100018, waiting = 0x00100020 };

static void state(int id)
{
    Thread t = {0};
    const int result = ReferThreadStatus(id, &t);
    print("result: %02x, init prio: %02x, current prio: %02x, status: %02x\n", result, t.first_priority, t.priority, t.status);
}

// ---- delete
static void delete_it(int id)
{
    const int result = DeleteThread(id);
    if (result >= 0) print("succeeded -> result: %s\n", OK_OR(id, result)); else print("failed -> result: %d\n", result);
}
void f_00100100(void)
{
    const int own = priority(GetThreadId());
    print("self thread:\n  delete (with current tid): "); delete_it(GetThreadId()); flush();
    print("worse prio thread:\n");
    int id = thread(nothing, own + 0x10);
    print("  delete before start: "); delete_it(id);
    print("  delete after delete: "); delete_it(id);
    id = thread(nothing, own + 0x10);
    StartThread(id, 0);
    print("  delete after start: "); delete_it(id);
    SuspendThread(id);
    print("  delete after suspend: "); delete_it(id);
    ResumeThread(id);
    print("  delete after resume: "); delete_it(id);
    TerminateThread(id);
    print("  delete after terminate: "); delete_it(id); flush();
    for (int i = 0; i < 2; i++) {
        print(i ? "waiting thread:\n" : "sleeping thread:\n");
        id = thread(i ? waiting : sleeping, own - 0x10);
        StartThread(id, 0);
        print("  delete after start: "); delete_it(id);
        SuspendThread(id);
        print("  delete after suspend: "); delete_it(id);
        ResumeThread(id);
        print("  delete after resume: "); delete_it(id);
        TerminateThread(id);
        DeleteThread(id); flush();
    }
    print("corner cases:\n  delete with invalid tid: "); delete_it(~0); flush();
}

// ---- exit
void f_00100030(u32 argument) { ExitThread(); SleepThread(); }
void f_00100038(u32 to)
{
    ChangeThreadPriority(GetThreadId(), (int)to);
    print("  stat after changing priority -> "); state(GetThreadId());
    ExitThread();
    SleepThread();
}
void f_00100048(u32 argument) { ExitDeleteThread(); SleepThread(); }
static void returned(int id, int result) { if (id == result) print("returned thread id\n"); else print("returned %d\n", result); }
void f_00100110(void)
{
    print("exit thread:\n");
    int id = thread(0x00100030, 0x30);
    StartThread(id, 0);
    int result = StartThread(id, 0);
    print("  start after thread exited -> "); returned(id, result);
    result = DeleteThread(id);
    print("  delete after thread exited -> "); returned(id, result); flush();
    print("exit thread (priority change):\n");
    id = thread(0x00100038, 0x30);
    StartThread(id, 0x20);
    print("  stat after thread exited -> "); state(id); flush();
    print("exit delete thread:\n");
    id = thread(0x00100048, 0x30);
    StartThread(id, 0);
    result = StartThread(id, 0);
    print("  start after thread exited -> "); returned(id, result);
    result = DeleteThread(id);
    print("  delete after thread exited -> "); returned(id, result); flush();
}

// ---- resume, suspend, terminate, wakeup: the same call at different times, and the state after it
static int action(int which, int id) { return which == 0 ? ResumeThread(id) : which == 1 ? SuspendThread(id) : which == 2 ? TerminateThread(id) : WakeupThread(id); }
static void act(const char *when, int which, int id)
{
    print("  %s", when);
    const int result = action(which, id);
    if (result < 0) { print("failed -> result: %d\n", result); return; }
    Thread t = {0};
    const int status = ReferThreadStatus(id, &t);
    print("succeeded -> result: %s, status -> result: %02x, init prio: %02x, current prio: ", OK_OR(id, result), status, t.first_priority);
    print("%02x, status: %02x", t.priority, t.status);
    if (which == 3) print(", wait type: %d, wakeup count: %d", t.wait, t.wakeups);
    print("\n");
}
void f_00100120(void)
{
    const int own = priority(GetThreadId());
    print("self thread:\n"); act("resume (with current tid): ", 0, GetThreadId()); flush();
    print("worse prio thread:\n");
    int id = thread(nothing, own + 0x10);
    act("resume before start: ", 0, id);
    StartThread(id, 0); act("resume after start: ", 0, id);
    SuspendThread(id); act("resume after suspend: ", 0, id);
    TerminateThread(id); act("resume after terminate: ", 0, id);
    DeleteThread(id); flush();
    for (int i = 0; i < 2; i++) {
        print(i ? "waiting thread:\n" : "sleeping thread:\n");
        id = thread(i ? waiting : sleeping, own - 0x10);
        StartThread(id, 0); act("resume after start: ", 0, id);
        SuspendThread(id); act("resume after suspend: ", 0, id);
        TerminateThread(id); DeleteThread(id); flush();
    }
    print("corner cases:\n"); act("resume with invalid tid: ", 0, ~0); flush();
}
void f_00100130(void)
{
    const int own = priority(GetThreadId());
    print("self thread:\n"); act("suspend (with current tid): ", 1, GetThreadId()); flush();
    print("  self thread status after rescheduling: "); state(GetThreadId()); flush();
    print("worse prio thread:\n");
    int id = thread(nothing, own + 0x10);
    act("suspend before start: ", 1, id);
    StartThread(id, 0); act("suspend after start: ", 1, id); ResumeThread(id);
    SuspendThread(id); act("suspend after suspend: ", 1, id); ResumeThread(id);
    TerminateThread(id); act("suspend after terminate: ", 1, id);
    DeleteThread(id); flush();
    for (int i = 0; i < 2; i++) {
        print(i ? "waiting thread:\n" : "sleeping thread:\n");
        id = thread(i ? waiting : sleeping, own - 0x10);
        StartThread(id, 0); act("suspend after start: ", 1, id); ResumeThread(id);
        SuspendThread(id); act("suspend after suspend: ", 1, id); ResumeThread(id);
        TerminateThread(id); DeleteThread(id); flush();
    }
    print("corner cases:\n"); act("suspend with invalid tid: ", 1, ~0); flush();
}
void f_00100140(void)
{
    const int own = priority(GetThreadId());
    print("self thread:\n"); act("terminate (with current tid): ", 2, GetThreadId()); flush();
    print("worse prio thread:\n");
    int id = thread(nothing, own + 0x10), result;
    act("terminate before start: ", 2, id);
    StartThread(id, 0); act("terminate after start: ", 2, id);
    print("  start after terminate: "); result = StartThread(id, 0);
    if (result >= 0) print("succeeded -> result: %s\n", OK_OR(id, result)); else print("failed -> result: %d\n", result);
    SuspendThread(id); act("terminate after suspend: ", 2, id);
    StartThread(id, 0); ChangeThreadPriority(id, own + 0x20);
    print("  status after changing priority: "); state(id);
    act("terminate after changing priority: ", 2, id);
    StartThread(id, 0); TerminateThread(id); act("terminate after terminate: ", 2, id);
    DeleteThread(id); flush();
    for (int i = 0; i < 2; i++) {
        print(i ? "waiting thread:\n" : "sleeping thread:\n");
        id = thread(i ? waiting : sleeping, own - 0x10);
        StartThread(id, 0); act("terminate after start: ", 2, id);
        StartThread(id, 0); SuspendThread(id); act("terminate after suspend: ", 2, id);
        DeleteThread(id); flush();
    }
    print("corner cases:\n"); act("terminate with invalid tid: ", 2, ~0); flush();
}
void f_00100150(void)
{
    const int own = priority(GetThreadId());
    print("self thread:\n"); act("wakeup (with tid 0): ", 3, 0); act("wakeup (with current tid): ", 3, GetThreadId()); flush();
    print("worse prio thread:\n");
    int id = thread(nothing, own + 0x10);
    act("wakeup before start: ", 3, id);
    StartThread(id, 0); act("wakeup after start: ", 3, id);
    SuspendThread(id); act("wakeup after suspend: ", 3, id);
    TerminateThread(id); act("wakeup after terminate: ", 3, id);
    DeleteThread(id); flush();
    print("sleeping thread:\n");
    id = thread(sleeping, own - 0x10);
    StartThread(id, 0); act("wakeup after start: ", 3, id);
    StartThread(id, 0); SuspendThread(id); act("wakeup after suspend: ", 3, id);
    TerminateThread(id); DeleteThread(id); flush();
    print("waiting thread:\n");
    id = thread(waiting, own - 0x10);
    StartThread(id, 0); act("wakeup after start: ", 3, id);
    SuspendThread(id); act("wakeup after suspend: ", 3, id);
    TerminateThread(id); DeleteThread(id); flush();
    print("corner cases:\n"); act("wakeup with invalid tid: ", 3, ~0); flush();
}

// ---- sleep
static volatile int slept;
void f_00100050(u32 argument) { slept = SleepThread(); }
void f_00100058(u32 wait) { WaitSema((int)wait); slept = SleepThread(); }
void f_00100160(void)
{
    for (int i = 0; i < 2; i++) {
        slept = 0;
        const int wait = semaphore(0), id = thread(i ? 0x00100058 : 0x00100050, 0x30);
        StartThread(id, (u64)wait);
        WakeupThread(id);
        if (i) { WakeupThread(id); SignalSema(wait); }
        TerminateThread(id); DeleteThread(id);
        print(i ? "sleep result (wakeupCount > 0): " : "sleep result (wakeupCount == 0): ");
        if (slept == id) print("thread id\n"); else print("something else (%d)\n", slept);
        flush();
        DeleteSema(wait);
    }
}

// ---- stat
static void stat(const char *when, int id)
{
    Thread t = {0};
    const int result = ReferThreadStatus(id, &t);
    print("  %s", when);
    if (result < 0) { print("failed -> result: %d\n", result); return; }
    print("succeeded -> result: %02x, init prio: %02x, current prio: %02x, ", result, t.first_priority, t.priority);
    print("status: %02x, wait type: %d\n", t.status, t.wait);
}
void f_00100170(void)
{
    print("self thread:\n"); stat("stat (with tid 0): ", 0); stat("stat (with current tid): ", GetThreadId()); flush();
    for (int i = 0; i < 3; i++) {
        print(i == 0 ? "low prio thread:\n" : i == 1 ? "sleeping thread:\n" : "waiting thread:\n");
        const int id = thread(i == 0 ? nothing : i == 1 ? sleeping : waiting, i ? 0x30 : 0x50);
        if (!i) stat("stat before start: ", id);
        StartThread(id, 0); stat("stat after start: ", id);
        SuspendThread(id); stat("stat after suspend: ", id);
        ResumeThread(id); stat("stat after resume: ", id);
        TerminateThread(id);
        if (!i) stat("stat after terminate: ", id);
        DeleteThread(id); flush();
    }
    print("corner cases:\n"); stat("thread stat with invalid tid: ", ~0);
    print("  self thread stat with null struct: %02x\n", ReferThreadStatus(0, 0));
    Thread *t = (Thread *)0x70000000;
    const int result = ReferThreadStatus(0, t);
    print("  self thread stat with struct in spr -> result: %02x, status: %02x\n", result, t->status); flush();
}

// ---- The order of interrupt handlers. Each one notes its number and gives a signal; the first nine count.
static int signalled, notes, note[9], handlers[10], handler_count, dma;
static int note_down(int number, int result)
{
    if (notes < 9) { iSignalSema(signalled); note[notes++] = number; }
    return result;
}
int f_00100060(int cause) { return note_down(1, 0); }
int f_00100068(int cause) { return note_down(2, 0); }
int f_00100070(int cause) { return note_down(3, 0); }
int f_00100078(int cause) { return note_down(4, 0); }
int f_00100080(int cause) { return note_down(2, -1); }
int f_00100088(int cause) { return note_down(1, 0x01234567); }
int f_00100090(int cause) { return note_down(2, 0x76543210); }
int f_00100098(int cause) { return note_down(3, (int)0x89ABCDEF); }
int f_001000A0(int cause) { return note_down(4, (int)0xDEADBEEF); }
int f_001000A8(int cause, int number) { return note_down(number, number == 1 ? 0x01234567 : number == 2 ? 0x76543210 : number == 3 ? (int)0x89ABCDEF : (int)0xDEADBEEF); }
enum { one = 0x00100060, two = 0x00100068, three = 0x00100070, four = 0x00100078, cancels = 0x00100080 };

static void begin(const char *name)
{
    print("%s: ", name);
    notes = handler_count = 0;
    signalled = semaphore(0);
}
static void add(u32 function, int next) { handlers[handler_count++] = dma ? AddDmacHandler(9, function, next) : AddIntcHandler(2, function, next); }
static void end(void)
{
    if (dma) EnableDmac(9); else EnableIntc(2);
    for (int i = 0; i < 9; i++) {
        if (dma) {
            reg(0x1000D410) = 0x00500000;
            reg(0x1000D480) = 0;
            reg(0x1000D420) = 1;
            reg(0x1000D400) = 0x100;
            while (reg(0x1000D400) & 0x100)
                ;
        }
        WaitSema(signalled);
    }
    if (dma) DisableDmac(9); else DisableIntc(2);
    for (int i = 0; i < 9; i++) print(i ? ", %d" : "%d", note[i]);
    print("\n");
    for (int i = 0; i < handler_count; i++) { if (dma) RemoveDmacHandler(9, handlers[i]); else RemoveIntcHandler(2, handlers[i]); }
    DeleteSema(signalled);
}
static void order(void)
{
    begin("push back"); add(one, -1); add(two, -1); add(three, -1); end();
    begin("push front"); add(one, 0); add(two, 0); add(three, 0); end();
    begin("mixed front back"); add(one, -1); add(two, 0); add(three, -1); add(four, 0); end();
    begin("relative"); add(one, -1); add(two, -1); add(three, -1); add(four, handlers[1]); end();
    begin("remove"); add(one, -1); add(two, -1); add(three, -1);
    if (dma) RemoveDmacHandler(9, handlers[1]); else RemoveIntcHandler(2, handlers[1]);
    handlers[1] = handlers[2]; handler_count = 2; end();
    begin("cancel"); add(one, -1); add(cancels, -1); add(three, -1); end();
    begin("return value"); add(0x00100088, -1); add(0x00100090, -1); add(0x00100098, -1); add(0x001000A0, -1); end();
}
void f_00100180(void) { dma = 1; reg(0x1000E000) = 1; order(); }
void f_00100190(void)
{
    dma = 0;
    order();
    begin("return value (using AddIntcHandler2)");
    for (int i = 1; i <= 4; i++) handlers[handler_count++] = AddIntcHandler2(2, 0x001000A8, -1, (u32)i);
    end();
}

// ---- Our own tests
#define CHECK(condition) do { if (!(condition)) print("line %d: %s\n", __LINE__, #condition); } while (0)
static char trace[64];
static int traced;
static void mark(char c) { trace[traced++] = c; trace[traced] = 0; }
static int same(const char *text) { int i = 0; while (text[i] && text[i] == trace[i]) i++; const int equal = text[i] == trace[i]; traced = trace[0] = 0; return equal; }

static int turn;
void f_001001A8(u64 name) { mark((char)name); WaitSema(turn); mark((char)name); }
void f_001001B0(u64 name) { mark((char)name); RotateThreadReadyQueue(0x50); mark((char)name); }
void f_001001A0(void) // who is next
{
    turn = semaphore(0);
    int id[3];
    // The longest waiting one is woken first, whatever its priority
    for (int i = 0; i < 3; i++) StartThread(id[i] = thread(0x001001A8, 0x38 - i), (u64)('a' + i));
    CHECK(same("abc"));
    for (int i = 0; i < 3; i++) SignalSema(turn);
    CHECK(same("abc"));
    for (int i = 0; i < 3; i++) CHECK(DeleteThread(id[i]) == id[i]);
    // Equal priorities: in the order of their start, and a rotation lets the next one go on
    for (int i = 0; i < 3; i++) StartThread(id[i] = thread(0x001001B0, 0x50), (u64)('a' + i));
    CHECK(same(""));
    ChangeThreadPriority(GetThreadId(), 0x60);
    CHECK(same("abcabc"));
    ChangeThreadPriority(GetThreadId(), 0x40);
    for (int i = 0; i < 3; i++) DeleteThread(id[i]);
    CHECK(PollSema(turn) == -1);
    SignalSema(turn); SignalSema(turn);
    Semaphore s;
    CHECK(ReferSemaStatus(turn, &s) == turn && s.count == 2 && s.waiting == 0); // more than the most: the kernel does not mind
    CHECK(PollSema(turn) == turn && WaitSema(turn) == turn && PollSema(turn) == -1);
    CHECK(DeleteSema(turn) == turn && DeleteSema(turn) == -1 && WaitSema(turn) == -1 && SignalSema(turn) == -1);
}

static volatile int result, ready;
void f_001001C8(u64 wait) { result = WaitSema((int)wait); }
void f_001001C0(void) // the end of waiting without a signal
{
    int wait = semaphore(0), id = thread(0x001001C8, 0x30);
    StartThread(id, (u64)wait);
    result = 5;
    CHECK(DeleteSema(wait) == wait && result == -1);
    wait = semaphore(0);
    StartThread(id, (u64)wait);
    result = 5;
    CHECK(ReleaseWaitThread(id) == id && result == -1 && ReleaseWaitThread(id) == -1);
    StartThread(id, (u64)wait);
    WakeupThread(id); WakeupThread(id);
    CHECK(CancelWakeupThread(id) == 2 && CancelWakeupThread(id) == 0);
}

// Two of these calls, one behind the other, look the same from inside. Only the place to return to is another one.
static __attribute__((noinline)) void calculate(u32 a)
{
    for (int i = 0; i < 40; i++)
        __asm__ volatile("imull $5, %0" : "+r"(a));
}

int f_001001D8(int cause) { ready++; return 0; }
int f_001001E0(int cause) { reg(0x10001010) = 0x583; ready++; return 0; } // takes the flag back
void f_001001D0(void) // loops that only an interrupt ends, and a timer
{
    const int handler = AddIntcHandler(3, 0x001001D8, -1);
    CHECK(EnableIntc(3) == 1 && EnableIntc(3) == 0);
    ready = 0;
    while (!ready)
        ;
    while (ready < 5)
        ;
    CHECK(ready == 5);
    for (u32 i = 0; i < 1000000; i++) { // a calculation is not a wait: it takes no time, so there is no interrupt
        calculate(1);
        calculate(1);
        calculate(1);
    }
    CHECK(ready == 5);
    CHECK(DisableIntc(3) == 1 && RemoveIntcHandler(3, handler) >= 0);
    reg(0x1000F000) = 4; // the wait for a picture in Sony's library: the request, without an interrupt
    while (!(reg(0x1000F000) & 4))
        ;
    // Timer 2 with a tick every 512 cycles. It compares with 100 and starts again, 1,000 ticks are 10 interrupts.
    AddIntcHandler(11, 0x001001E0, -1);
    EnableIntc(11);
    reg(0x10001000) = 0;
    reg(0x10001020) = 100;
    ready = 0;
    reg(0x10001010) = 0x5C2;
    while (ready < 1)
        ;
    CHECK(ready == 1 && !(reg(0x10001010) & 0x400));
}

// The test of a bit through a pointer with which the library waits for the DMA: each time for another channel, or even in ordinary memory
static __attribute__((noinline)) int busy(u32 address)
{
    unsigned char bit;
    __asm__ volatile("testl $0x100, (%%ebx); setnz %0" : "=q"(bit) : "b"(address) : "cc", "memory");
    return bit;
}

// Every kind of instruction that compilers use for a value in memory, on a register that keeps what is written (D_PCR)
void f_00100220(void)
{
    typedef u32 v4 __attribute__((vector_size(16)));
    volatile u32 *r = (volatile u32 *)0x1000E020;
    u32 a = 0;
    u64 b = 0;
    unsigned char c = 0;
    v4 v = {1, 2, 3, 4};
    *r = 0x100;
    reg(0x1000E030) = 0;
    for (int i = 0; i < 32; i++)
        CHECK(busy((u32)r) == 1);
    CHECK(!busy(0x1000E030) && busy(0xB000E020));
    CHECK(!busy((u32)&a));
    a = 0x100;
    CHECK(busy((u32)&a) && busy((u32)r));
    *r = 0x12345678;
    __asm__("movzbl %1, %0" : "=r"(a) : "m"(*r)); CHECK(a == 0x78);
    __asm__("movswl 2+%1, %0" : "=r"(a) : "m"(*r)); CHECK(a == 0x1234);
    __asm__("orl %1, %0" : "+m"(*r) : "r"(0x80000001)); CHECK(*r == 0x92345679);
    __asm__("addl $7, %0" : "+m"(*r)); CHECK(*r == 0x92345680);
    __asm__("andb $0x7F, 3+%0" : "+m"(*r)); CHECK(*r == 0x12345680);
    __asm__("shll $4, %0" : "+m"(*r)); CHECK(*r == 0x23456800);
    __asm__("cmpl $0x23456800, %1; sete %0" : "=q"(c) : "m"(*r) : "cc"); CHECK(c == 1);
    __asm__("btl $11, %1; setc %0" : "=q"(c) : "m"(*r) : "cc"); CHECK(c == 1);
    __asm__("movslq %1, %0" : "=r"(b) : "m"(*r)); CHECK(b == 0x23456800);
    __asm__("movq %1, %0" : "=r"(b) : "m"(*r)); CHECK(b == 0x23456800);
    // Also with the registers from r8 on. Loading 32 bits clears the upper half.
    __asm__ volatile("movq $-1, %%r10; movl %1, %%r10d; movq %%r10, %0" : "=r"(b) : "m"(*r) : "r10");
    CHECK(b == 0x23456800);
    *r = 0;
    __asm__ volatile("movq %1, %%r12; movq %%r12, %0" : "=m"(*(volatile u64 *)r) : "r"(b) : "r12");
    CHECK(*r == 0x23456800);
    a = 0xF1;
    __asm__("xchgl %0, %1" : "+r"(a), "+m"(*r)); CHECK(a == 0x23456800 && *r == 0xF1);
    __asm__("movups %1, %0" : "=x"(v) : "m"(*r)); CHECK(v[0] == 0xF1 && v[1] == 0 && v[3] == 0);
    __asm__("pinsrd $2, %1, %0" : "+x"(v) : "m"(*r)); CHECK(v[2] == 0xF1 && v[0] == 0xF1);
    v[0] = 0x55;
    __asm__("movss %1, %0" : "=m"(*r) : "x"(v)); CHECK(*r == 0x55);
    __asm__("movl $0x1234, %0" : "=m"(*r)); CHECK(*r == 0x1234);
    __asm__("imull $3, %1, %0" : "=r"(a) : "m"(*r)); CHECK(a == 0x369C);
    __asm__("notl %0" : "+m"(*r)); CHECK(*r == ~0x1234u);
    // The same register through the view of the kernel, and with the registers r8 to r15 in the address
    CHECK(*(volatile u32 *)0xB000E020 == ~0x1234u);
    __asm__("movl $0x1000E000, %%r13d; movl $8, %%r12d; movl 0x10(%%r13,%%r12,2), %0" : "=r"(a) : : "r12", "r13"); CHECK(a == ~0x1234u);
}

// setjmp and longjmp, also from a function that was called directly, and with values that have to survive in registers
extern int c_0042B920(void *) __attribute__((returns_twice)), c_0042B978(void *, int) __attribute__((noreturn));
#define setjmp c_0042B920
#define longjmp c_0042B978
static u64 buffer[26];
static __attribute__((noinline)) int deeper(int n) { volatile char room[200]; room[n] = 1; if (!n) longjmp(buffer, 5); return deeper(n - 1) + room[n]; }
void f_00100240(void)
{
    const int kept = GetThreadId() + 1000;
    volatile int turns = 0;
    int value = setjmp(buffer);
    CHECK(value == 0 || value == 5 || value == 1);
    CHECK(kept == GetThreadId() + 1000 && value == (turns == 0 ? 0 : turns == 1 ? 5 : 1));
    if (turns++ == 0) deeper(20);
    if (turns == 2) longjmp(buffer, 0);
    CHECK(turns == 3);
}

// For measuring, by hand: a million accesses to a register, and a million kernel calls
void f_00100230(void) { for (int i = 0; i < 1000000; i++) reg(0x1000E030) = (u32)i; }
void f_00100238(void) { for (int i = 0; i < 1000000; i++) GetThreadId(); }

// ---- The second processor: Sony's library in a few lines. A packet has 16 bytes in front: size, address of data, command, option.
static u32 received[4][16], count;
int f_001001F8(int channel)
{
    volatile u32 *from = (volatile u32 *)0x20500100;
    if (!(from[0] & 0xFF)) return 0;
    for (int i = 0; i < 16; i++) received[count & 3][i] = from[i];
    from[0] = 0;
    c_00435EC0();
    count++;
    return 0;
}
static u32 *send(u32 command, u32 option, const u32 *words, int n, u32 data, u32 to, u32 size)
{
    u32 *packet = (u32 *)0x00500200;
    packet[0] = (u32)(16 + n * 4) | size << 8; packet[1] = to; packet[2] = command; packet[3] = option;
    for (int i = 0; i < n; i++) packet[4 + i] = words[i];
    u32 transfers[8] = {data, to, size, 0, 0x00500200, sceSifGetReg(2), (u32)(16 + n * 4), 0x44};
    const u32 before = count;
    CHECK(sceSifSetDma(size ? transfers : transfers + 4, size ? 2 : 1) != 0);
    while (*(volatile u32 *)&count == before)
        ;
    return received[before & 3];
}
void f_001001F0(void)
{
    AddDmacHandler(5, 0x001001F8, 0);
    EnableDmac(5);
    sceSifSetDChain();
    CHECK(sceSifGetReg(4) & 0x20000);
    const u32 buffer = 0x00500100, zero[1] = {0};
    const u32 packet[4] = {0x24 | 0, 0, 0x80000002, 0};
    for (int i = 0; i < 4; i++) ((u32 *)0x00500200)[i] = packet[i];
    ((u32 *)0x00500200)[4] = buffer;
    u32 transfer[4] = {0x00500200, sceSifGetReg(2), 20, 0x44};
    sceSifSetDma(transfer, 1);
    u32 *answer = send(0x80000002, 1, zero, 0, 0, 0, 0); // the part for calls is ready: register 0 gets a 1
    CHECK(answer[2] == 0x80000001 && answer[4] == 0 && answer[5] == 1);
    const u32 unknown[5] = {5, 0x00500300, 1, 0x00500400, 0x12345678};
    answer = send(0x80000009, 0, unknown, 5, 0, 0, 0);
    CHECK(answer[2] == 0x80000008 && answer[7] == 0x00500400 && answer[8] == 0x80000009 && answer[9] == 0);
    const u32 bind[5] = {5, 0x00500300, 2, 0x00500400, 0x80000042};
    answer = send(0x80000009, 0, bind, 5, 0, 0, 0);
    CHECK(answer[9] != 0 && answer[10] != 0);
    const u32 server = answer[9], there = answer[10];
    ((u32 *)0x00500500)[0] = 30; ((u32 *)0x00500500)[1] = 12;
    const u32 call[10] = {5, 0x00500300, 3, 0x00500400, 7, 8, 0x00500600, 4, 1, server};
    answer = send(0x8000000A, 0, call, 10, 0x00500500, there, 8);
    CHECK(answer[2] == 0x80000008 && answer[8] == 0x8000000A && answer[7] == 0x00500400 && *(u32 *)0x00500600 == 42);
    // Without a function at the end and without waiting: only the packet is marked as free
    const u32 quiet[10] = {5, 0x00500300, 4, 0x00500400, 7, 8, 0x00500604, 4, 0, server};
    *(volatile u32 *)0x00500310 = 5;
    u32 *p = (u32 *)0x00500200;
    p[0] = 56 | 8 << 8; p[1] = there; p[2] = 0x8000000A; p[3] = 0;
    for (int i = 0; i < 10; i++) p[4 + i] = quiet[i];
    u32 two_parts[8] = {0x00500500, there, 8, 0, 0x00500200, sceSifGetReg(2), 56, 0x44};
    const u32 before = count;
    sceSifSetDma(two_parts, 2);
    while (*(volatile u32 *)0x00500310 & 1)
        ;
    CHECK(count == before && *(u32 *)0x00500604 == 42);
    // Data of the second processor
    const u32 other[7] = {5, 0x00500300, 5, 0x00500400, 0x1000, 0x00500700, 16};
    answer = send(0x8000000C, 0, other, 7, 0, 0, 0);
    CHECK(answer[8] == 0x8000000C && *(u32 *)0x00500700 == 0x11223344);
}

// Two packets come at the same time, and the second one ends the wait of the thread. As long as the handler has the first, the second has to stay outside: so it is late already when
// nobody can run any more.
static int both_there;
int f_00100378(int channel)
{
    f_001001F8(channel);
    if (count % 2 == 0) iSignalSema(both_there);
    return 0;
}
void f_00100370(void)
{
    both_there = semaphore(0);
    AddDmacHandler(5, 0x00100378, 0);
    EnableDmac(5);
    sceSifSetDChain();
    u32 *packet = (u32 *)0x00500200, transfers[8] = {0x00500200, sceSifGetReg(2), 20, 0x44, 0x00500200, sceSifGetReg(2), 20, 0x44};
    packet[0] = 20; packet[1] = 0; packet[2] = 0x80000002; packet[3] = 0; packet[4] = 0x00500100;
    sceSifSetDma(transfers, 1);
    packet[3] = 1; // the part for calls is ready: there is an answer to each of these after a tenth of a millisecond
    reg(0x10001010) = 0x80; // a timer counts all the time, as in the real game
    for (int calls = 0; calls < 100; calls++) { // the thread waits from long before that on, from right then, and from long behind it
        sceSifSetDma(transfers, 2);
        for (int i = 0; i < calls; i++) GetThreadId();
        WaitSema(both_there);
        CHECK(count == 2 * (u32)calls + 2);
    }
}

// ---- The DMA controller. The five tests with a recorded result are those of ps2autotests (dma/spr, dma/dmac, gs), in short form.
enum { from_scratchpad = 0x1000D000, to_scratchpad = 0x1000D400, to_gs = 0x1000A000, madr = 0x10, qwc = 0x20, tadr = 0x30, sadr = 0x80 };
#define memory ((volatile u32 *)0x00600000)
#define tags ((volatile u32 *)0x00610000)
static void fill(u32 value, int words) { for (int i = 0; i < words; i++) memory[i] = value; }
static void first_words(u32 a, u32 b, u32 c, u32 d) { memory[0] = a; memory[1] = b; memory[2] = c; memory[3] = d; }
static void numbers(void) // each word of 16 KB another one
{
    for (u32 i = 0; i < 4096; i++) memory[i] = (i & 0xFF) * 0x01010101 | (i > 256 ? 0xFF000000 : 0);
}
static void line(const char *text, int i) { print("  %s: %08x %08x %08x ", text, memory[i], memory[i + 1], memory[i + 2]); print("%08x\n", memory[i + 3]); }
static void send_simple(u32 channel, u32 data, u32 size)
{
    reg(0x1000E000) = 1;
    reg(channel + madr) = data;
    reg(channel + qwc) = size / 16;
    reg(channel + tadr) = 0;
    if (reg(channel + madr) != data) print("WARNING: DMA transfer did not accept MADR: %08x\n", reg(channel + madr) ^ data);
    const u32 start = reg(channel + madr);
    reg(channel) |= 0x101;
    while (reg(channel) & 0x100)
        ;
    if (reg(channel + madr) != start + size) print("WARNING: DMA transfer MADR did not increase as expected: %08x\n", reg(channel + madr) - start);
}
static void send_chain(u32 channel, u32 tag)
{
    reg(channel + madr) = 0;
    reg(channel + qwc) = 0;
    reg(channel + tadr) = tag;
    reg(channel) = (reg(channel) & ~0xCu) | 0x104;
    while (reg(channel) & 0x100)
        ;
    reg(channel) &= ~0xCu;
}
static void tag(int i, u32 kind, u32 address, u32 size, int asks) { tags[i * 4] = size | kind << 28 | (u32)asks << 31; tags[i * 4 + 1] = address; tags[i * 4 + 2] = tags[i * 4 + 3] = 0; }
enum { all = 16 * 1024, refe = 0, ref = 3, last = 7 };
static void clear_scratchpad(void) { fill(0, 4096); reg(to_scratchpad + sadr) = 0; send_simple(to_scratchpad, (u32)memory, all); }
static void with_place(u32 channel, const char *text, u32 data, u32 size)
{
    print("  %s: %08x -> ", text, reg(channel + sadr));
    send_simple(channel, data, size);
    print("%08x\n", reg(channel + sadr));
}
void f_00100250(void)
{
    const u32 there = (u32)memory;
    clear_scratchpad();
    print("SADR offsets:\n");
    first_words(0x01234567, 0x89ABCDEF, 0xDEADBEEF, 0x1337C0DE);
    reg(to_scratchpad + sadr) = 0x20; with_place(to_scratchpad, "toSPR SADR (0x10)", there, 16);
    reg(from_scratchpad + sadr) = 0x10; with_place(from_scratchpad, "fromSPR SADR (0x20)", there, 32);
    line("SADR +0x10", 0); line("SADR +0x20", 4); print("\n");
    fill(0xCCCCCCCC, 4096);
    reg(from_scratchpad + sadr) = 0x14; with_place(from_scratchpad, "fromSPR SADR (0x20)", there, 32);
    line("SADR +0x14", 0); line("SADR +0x24", 4); print("\n");
    clear_scratchpad();
    print("SADR high bits:\n");
    first_words(0x01234567, 0x89ABCDEF, 0xDEADBEEF, 0x1337C0DE);
    reg(to_scratchpad + sadr) = 0x81234028; with_place(to_scratchpad, "toSPR SADR (0x10)", there, 16);
    fill(0, 4);
    reg(from_scratchpad + sadr) = 0x20; with_place(from_scratchpad, "fromSPR SADR (0x10)", there, 16);
    line("SADR send with ignored bits", 0); print("\n");
    fill(0, 4);
    reg(from_scratchpad + sadr) = 0x6703802C; with_place(from_scratchpad, "fromSPR SADR (0x10)", there, 16);
    line("SADR receive with ignored bits", 0); print("\n");
    clear_scratchpad();
    print("MADR with high bit:\n");
    first_words(0x01234567, 0x89ABCDEF, 0xDEADBEEF, 0x1337C0DE);
    reg(to_scratchpad + sadr) = 0; send_simple(to_scratchpad, there | 0x80000000, 16);
    print("  toSPR MADR: high bit set? %s\n", reg(to_scratchpad + madr) >> 31 ? "yes" : "no");
    fill(0, 4);
    reg(from_scratchpad + sadr) = 0; send_simple(from_scratchpad, there, 16);
    line("MADR send with SPR bit", 0); print("\n");
    first_words(0x01234567, 0x89ABCDEF, 0xDEADBEEF, 0x1337C0DE);
    reg(to_scratchpad + sadr) = 0x100; send_simple(to_scratchpad, there, 16);
    fill(0, 4);
    reg(from_scratchpad + sadr) = 0x100; send_simple(from_scratchpad, there | 0x80000000, 16);
    print("  fromSPR MADR: high bit set? %s\n", reg(from_scratchpad + madr) >> 31 ? "yes" : "no");
    line("MADR receive with SPR bit", 0); print("\n");
    clear_scratchpad();
    print("Near end (wrapping):\n");
    for (int turn = 0; turn < 2; turn++) {
        if (turn) clear_scratchpad();
        numbers();
        reg(to_scratchpad + sadr) = turn ? 0x3FF0 : 0; send_simple(to_scratchpad, there, all);
        fill(0xCCCCCCCC, 4096);
        reg(from_scratchpad + sadr) = turn ? 0 : 0x3FF0; send_simple(from_scratchpad, there, all);
        print("  SADR updated: to=%08x, from=%08x\n", reg(to_scratchpad + sadr), reg(from_scratchpad + sadr));
        line(turn ? "Read near end 0x0000" : "Send near end 0x0000", 0); line(turn ? "Read near end 0x0010" : "Send near end 0x0010", 4);
    }
}
static void updated(void) { print("  SADR updated: to=%08x, from=%08x\n", reg(to_scratchpad + sadr), reg(from_scratchpad + sadr)); }
static void updated_too(void) { updated(); print("  Tag data updated: MADR=+%08x, TADR=+%08x\n", reg(to_scratchpad + madr) - (u32)memory, reg(to_scratchpad + tadr) - (u32)tags); }
void f_00100258(void)
{
    const u32 there = (u32)memory;
    clear_scratchpad();
    print("SADR offsets:\n");
    first_words(0x01234567, 0x89ABCDEF, 0xDEADBEEF, 0x1337C0DE);
    tag(0, refe, there, 1, 0);
    reg(to_scratchpad + sadr) = 0x20; send_chain(to_scratchpad, (u32)tags);
    reg(from_scratchpad + sadr) = 0x10; send_simple(from_scratchpad, there, 32);
    updated_too(); line("SADR +0x10", 0); line("SADR +0x20", 4); print("\n");
    fill(0xCCCCCCCC, 4096);
    first_words(0xDEADBEEF, 0x89ABCDEF, 0x01234567, 0x1337C0DE);
    reg(to_scratchpad + sadr) = 0x14; send_chain(to_scratchpad, (u32)tags);
    fill(0xCCCCCCCC, 4096);
    reg(from_scratchpad + sadr) = 0x10; send_simple(from_scratchpad, there, 32);
    updated_too(); line("SADR +0x14", 0); line("SADR +0x24", 4); print("\n");
    clear_scratchpad();
    print("SADR high bits:\n");
    first_words(0x01234567, 0x89ABCDEF, 0xDEADBEEF, 0x1337C0DE);
    tag(0, refe, there, 16, 0);
    reg(to_scratchpad + sadr) = 0x81234028; send_chain(to_scratchpad, (u32)tags);
    fill(0, 4);
    reg(from_scratchpad + sadr) = 0x20; send_simple(from_scratchpad, there, 16);
    updated_too(); line("SADR send with ignored bits", 0); print("\n");
    fill(0, 4);
    reg(from_scratchpad + sadr) = 0x6703802C; send_simple(from_scratchpad, there, 16);
    updated(); line("SADR receive with ignored bits", 0); print("\n");
    clear_scratchpad();
    print("Size zero:\n");
    fill(0xDDDDDDDD, 4096);
    first_words(0x01234567, 0x89ABCDEF, 0xDEADBEEF, 0x1337C0DE);
    tag(0, refe, there, 0, 0);
    reg(to_scratchpad + sadr) = 0; send_chain(to_scratchpad, (u32)tags);
    fill(0xCCCCCCCC, 4096);
    reg(from_scratchpad + sadr) = 0; send_simple(from_scratchpad, there, all);
    updated(); line("Send zero 0x0000", 0); line("Send zero 0x0010", 4);
}

// Parts of main memory with gaps between them. Bits of the two numbers beyond the lowest eight do not count.
static void parts(int to_it, const char *title, u32 skip, u32 moved, u32 count, int gaps, int lines)
{
    const u32 there = (u32)memory, channel = to_it ? to_scratchpad : from_scratchpad;
    const char *name = to_it ? "Upload" : "Download";
    print("Interleave %s %s:\n", to_it ? "upload" : "download", title);
    if (gaps) reg(channel) |= 8;
    if (to_it) fill(0xCCCCCCCC, 4096); else numbers();
    // The original sets up the scratchpad through the same channel, with gaps of nothing and parts of nothing, or as a whole
    const u32 mode = reg(to_scratchpad);
    reg(to_scratchpad) = mode & ~0xCu;
    reg(to_scratchpad + sadr) = 0; send_simple(to_scratchpad, there, all);
    reg(to_scratchpad) = mode;
    if (to_it) numbers(); else fill(0xCCCCCCCC, 4096);
    reg(0x1000E030) = (skip & 0xFF) | (moved & 0xFF) << 16;
    reg(channel + sadr) = 0; send_simple(channel, there, count * 16);
    reg(0x1000E030) = 0;
    if (to_it) { fill(0xDDDDDDDD, 4096); reg(from_scratchpad + sadr) = 0; send_simple(from_scratchpad, there, all); }
    reg(channel) &= ~8u;
    print("  %s %s SADR: from=%08x, ", name, title, reg(from_scratchpad + sadr)); print("to=%08x\n", reg(to_scratchpad + sadr));
    for (int i = 0; lines && i < 64; i += 4) {
        print("  %s %s %02x: %08x ", name, title, i, memory[i]);
        print("%08x %08x %08x\n", memory[i + 1], memory[i + 2], memory[i + 3]);
    }
    print("\n");
}
static const struct { const char *up, *down; u32 skip, moved, count; int gaps, lines; } ways[] = {
    {"(disabled, count = 3)", "(disabled, count 3)", 1, 1, 3, 0, 3}, {"(skip 0, count = 3)", "(skip 0, count 3)", 0, 1, 3, 1, 3},
    {"(skip 1, count = 3)", "(skip 1, count 3)", 1, 1, 3, 1, 3}, {"(skip 2, count = 3)", "(skip 2, count 3)", 2, 1, 3, 1, 3},
    {"(skip 3, count = 3)", "(skip 3, count 3)", 3, 1, 3, 1, 3}, {"(transfer 1, count 3)", 0, 1, 1, 3, 1, 3},
    {"(transfer 2, count 4)", 0, 1, 2, 4, 1, 3}, {"(transfer 3, count 6)", 0, 1, 3, 6, 1, 3},
    {"(transfer 2, skip 2, count 6)", 0, 2, 2, 6, 1, 3}, {"(transfer 3, skip 3, count 9)", 0, 3, 3, 9, 1, 3},
    {"(transfer 1, skip 14, count 2)", 0, 14, 1, 2, 1, 3}, {"(transfer 1, skip 128, count 2)", 0, 128, 1, 2, 1, 1},
    {"(transfer 1, skip 256, count 2)", 0, 256, 1, 2, 1, 3}, {"(transfer 1, skip 257, count 2)", 0, 257, 1, 2, 1, 3},
    {"(transfer 128, skip 1, count 128)", 0, 1, 128, 128, 1, 1}, {"(transfer 257, skip 1, count 3)", 0, 1, 257, 3, 1, 3},
    {"(transfer 1, skip 255, count 4)", 0, 255, 1, 4, 1, 1}};
void f_00100260(void)
{
    for (int to_it = 1; to_it >= 0; to_it--) {
        clear_scratchpad();
        for (u32 i = 0; i < sizeof ways / sizeof *ways; i++)
            parts(to_it, to_it || !ways[i].down ? ways[i].up : ways[i].down, ways[i].skip, ways[i].moved, ways[i].count, ways[i].gaps, ways[i].lines >> !to_it & 1);
        if (to_it) print("\n");
    }
}
void f_00100268(void)
{
    first_words(0x01234567, 0x89ABCDEF, 0xDEADBEEF, 0x1337C0DE);
    reg(0x1000E000) = 1;
    for (int i = 0; i < 4; i++) {
        const int enabled = i < 2, asks = !(i & 1);
        reg(0x1000E010) = 0x200;
        tag(0, ref, (u32)memory, 1, asks); tag(1, ref, (u32)memory, 1, 0); tag(2, last, 0, 0, 0);
        if (enabled) reg(to_scratchpad) |= 0x80; else reg(to_scratchpad) &= ~0x80u;
        const u32 before = reg(0x1000E010) & 0x200;
        send_chain(to_scratchpad, (u32)tags);
        const u32 after = reg(0x1000E010) & 0x200;
        print("Tag interrupt %s, Tag IRQ %s:\n", enabled ? "enabled" : "disabled", asks ? "enabled" : "disabled");
        print("  CHCR(tag): %08x, TADR offset: %08x, CIS(before): %08x, CIS(after): %08x\n", reg(to_scratchpad) & 0xFFFF0000,
              reg(to_scratchpad + tadr) - (u32)tags, before, after);
    }
}

// What packets tell the processor: SIGNAL and LABEL have a number with a mask for its bits, FINISH has nothing
#define wide(address) (*(volatile u64 *)(address))
static void tell_processor(u32 number, u32 value, u32 mask)
{
    volatile u64 *packet = (volatile u64 *)memory;
    packet[0] = 1 | 1 << 15 | 1ull << 60; packet[1] = 0xE; // one register, by its number
    packet[2] = value | (u64)mask << 32; packet[3] = number;
    send_simple(to_gs, (u32)memory, 32);
}
static void print_wide(u64 value) { print("%08x%08x\n", (u32)(value >> 32), (u32)value); }
void f_00100270(void)
{
    for (int i = 0; i < 2; i++) {
        wide(0x12001000) = 1;
        wide(0x12001080) = i ? 0x3333333333333333 : 0x7654321000000000;
        tell_processor(0x60, i ? 0 : 0xF0, 0xF0);
        print("%s signal bits -> CSR[SIGNAL] = ", i ? "Clear" : "Set"); print("%08x%08x, SIGLBLID: ", 0, (u32)wide(0x12001000) & 1); print_wide(wide(0x12001080));
    }
}
void f_00100278(void)
{
    for (int i = 0; i < 2; i++) {
        wide(0x12001080) = i ? 0x3333333333333333 : 0x76543210;
        tell_processor(0x62, i ? 0 : 0xF0, 0xF0);
        print("%s label bits -> SIGLBLID: ", i ? "Clear" : "Set"); print_wide(wide(0x12001080));
    }
}

static volatile int asked;
static volatile u32 seen[4];
int f_00100288(int cause) { seen[asked & 3] = reg(0x10003C00) << 16 | reg(0x10003C30); asked++; return 0; }
int f_00100298(int cause) { asked++; return 0; }
static void draw(const u32 *words, int count) // on channel 1; long enough for a handler to be done before the next command comes
{
    for (int i = 0; i < 8192; i++) memory[i] = i < count ? words[i] : 0;
    reg(0x10009010) = (u32)memory; reg(0x10009020) = 2048; reg(0x10009000) = 0x101;
}
// Interrupts of a list. Where VIF1 waits and what is in VIF1_STAT is what ps2autotests have recorded (dma/vif/intstall): 0C02 at NOP, 0840 behind MARK.
static const u32 both[] = {0x87001234, 0, 0x80000000, 0, 0x07004321}, plain[] = {0}, only_mark[] = {0x87000042}, mark_first[] = {0x07000055, 0x91000000};
void f_00100280(void)
{
    reg(0x1000E000) = 1;
    AddIntcHandler(5, 0x00100288, -1); EnableIntc(5);
    draw(both, 5);
    while (asked < 2)
        ;
    CHECK(seen[0] == 0x08401234 && seen[1] == 0x0C421234);
    flush(); flush();
    CHECK((reg(0x10009000) & 0x100) && asked == 2);
    reg(0x10003C10) = 8;
    CHECK(reg(0x10003C00) == 0x40);
    while (reg(0x10009000) & 0x100)
        ;
    CHECK(reg(0x10003C30) == 0x4321 && asked == 2);
    reg(0x10003C30) = 0;
    CHECK(reg(0x10003C00) == 0);
    draw(plain, 1);
    reg(0x10009000) |= 1; // what is there already: the channel goes on
    CHECK(reg(0x10009000) & 0x100);
    while (reg(0x10009000) & 0x100)
        ;
    CHECK(reg(0x10003C30) == 0); // not the mark of the list before
    draw(only_mark, 1);
    while (reg(0x10009000) & 0x100) // nobody lets it go on, and it ends
        ;
    CHECK(asked == 3 && seen[2] == 0x08400042);
    draw(mark_first, 2); // the handler of the second command sees the number of the first: so a list says who has to go on with it
    while (asked < 4)
        ;
    CHECK(seen[3] == 0x0C420055);
    reg(0x10003C10) = 8;
    while (reg(0x10009000) & 0x100)
        ;
    // FINISH, and an interrupt for it
    AddIntcHandler(0, 0x00100298, -1); EnableIntc(0);
    wide(0x12001010) = 0x7F00 & ~0x200u;
    wide(0x12001000) = 0xF;
    CHECK(!(wide(0x12001000) & 2));
    for (int i = 0; i < 2; i++) { tell_processor(0x61, 0, 0); CHECK(wide(0x12001000) & 2); wide(0x12001000) = 2; CHECK(!(wide(0x12001000) & 2)); }
    CHECK(asked == 6);
}

// ---- Interrupts at every moment at which one can come. The handler of a timer does what handlers do: it uses the registers that
// a thread has for itself, writes 16 bytes to a FIFO in two halves, wakes a thread, and gives a signal.
static volatile int storms, strong_turns;
static int strong, storm_signal, second_ones;
static void pattern(u32 value) { for (int i = 616; i < 656; i += 4) *(volatile u32 *)&ee_state[i] = value + (u32)i; }
static int is_pattern(u32 value) { for (int i = 616; i < 656; i += 4) if (*(volatile u32 *)&ee_state[i] != value + (u32)i) return 0; return 1; }
static void half_and_half(void) // an empty packet
{
    __asm__ volatile("movq %0, 0x10006000; movq %1, 0x10006008" : : "r"(0x8000ull), "r"(0ull));
}
int f_001002A0(int cause)
{
    reg(0x10001010) = 0x5C0; // takes the flag back
    pattern(0xAAAA0000);
    half_and_half();
    iWakeupThread(strong);
    iSignalSema(storm_signal);
    storms++;
    return 0;
}
void f_001002A8(u64 argument) { for (u32 i = 0;; i++) { pattern(i << 16); SleepThread(); strong_turns++; if (!is_pattern(i << 16)) second_ones++; } }
void f_001002B0(void)
{
    volatile u32 *status = (volatile u32 *)&ee_state[656];
    storm_signal = semaphore(0);
    strong = thread(0x001002A8, 0x20);
    StartThread(strong, 0);
    AddIntcHandler(11, 0x001002A0, -1); EnableIntc(11);
    reg(0x10001000) = 0; reg(0x10001020) = 1500; reg(0x10001010) = 0x5C0; // every 3,000 cycles: the handler takes half of them
    int wrong = 0, taken = 0;
    for (u32 i = 0; i < 4000; i++) {
        pattern(i);
        half_and_half();
        CHECK(is_pattern(i));
        reg(0x1000E020) = i;
        wrong += reg(0x1000E020) != i || GetThreadId() == strong || !is_pattern(i);
        while (PollSema(storm_signal) == storm_signal) taken++;
        if (i % 8 == 0) { // with interrupts off none comes, and none is lost
            *status &= ~0x10000u;
            const int before = storms;
            for (int k = 0; k < 30; k++) half_and_half();
            GetThreadId();
            wrong += storms != before;
            *status |= 0x10000u;
            GetThreadId();
            wrong += storms == before;
        }
        if (i % 16 == 0) { WaitSema(storm_signal); taken++; wrong += !is_pattern(i); }
    }
    DisableIntc(11);
    while (PollSema(storm_signal) == storm_signal) taken++;
    CHECK(wrong == 0 && second_ones == 0);
    CHECK(storms > 2000 && taken == storms && strong_turns > 2000);
}

// A loop that waits is interrupted at the same instruction every time, wherever it was found. The handler looks for this address on the stack.
extern char first_place[], last_place[];
static u64 *under;
static u32 places[12];
int f_001002C0(int cause)
{
    for (u64 *p = under; !places[ready] && p > under - 64; p--)
        if (*p >= (u32)first_place && *p < (u32)last_place) places[ready] = (u32)*p;
    ready = ready + 1;
    return 0;
}
static __attribute__((noinline)) void wait_long(int until)
{
    __asm__ volatile("movq %%rsp, %1; first_place: .rept 60; leal 1(%%rax), %%eax; .endr; .rept 60; leal -1(%%rax), %%eax; .endr; cmpl %2, %0; jl first_place; last_place:"
                     : "+m"(ready), "=m"(under) : "r"(until) : "rax", "cc", "memory");
}
void f_001002B8(void)
{
    AddIntcHandler(3, 0x001002C0, -1); EnableIntc(3);
    for (int i = 1; i <= 10; i++) { __asm__ volatile("xorl %%eax, %%eax" : : : "rax"); wait_long(i); }
    DisableIntc(3);
    for (int i = 0; i < 10; i++) CHECK(places[i] == (u32)first_place);
}

// What a handler does to the thread that it has interrupted, and to the other handlers
static int victim, removed;
static volatile int resumed;
int f_00100308(int cause) { iSuspendThread(victim); RemoveIntcHandler(3, removed); DisableIntc(3); return 0; }
int f_00100310(int cause) { ready = 1; return 0; }
void f_00100318(u64 argument) { resumed = 1; ResumeThread(victim); }
void f_00100300(void)
{
    victim = GetThreadId();
    AddIntcHandler(3, 0x00100308, -1);
    removed = AddIntcHandler(3, 0x00100310, -1);
    const int id = thread(0x00100318, 0x50); // weaker: it runs when this one is suspended
    StartThread(id, 0);
    EnableIntc(3);
    while (!resumed)
        reg(0x1000E020) = 0;
    CHECK(ready == 0 && GetThreadId() == victim);
    DeleteThread(id);
}

// A loop that waits again and again for more than a minute in all is not one that stands still
int f_00100328(int cause) { ready = 1; return 0; }
void f_00100320(void)
{
    AddIntcHandler(3, 0x00100328, -1); EnableIntc(3);
    for (int i = 0; i < 4000; i++) {
        while (!ready)
            ;
        ready = 0;
    }
}

// Most of this wait is spent on the way into a tiny function, through the jump at its PS2 address.
extern int c_00100368(void);
#define isReady c_00100368
int f_00100368(void) { return ready; }
void f_00100360(void)
{
    AddIntcHandler(3, 0x00100328, -1); EnableIntc(3);
    for (int i = 0; i < 300; i++) {
        while (!isReady())
            ;
        ready = 0;
    }
}

// ---- printf: the library opens a line to a developer's computer, hands over a packet and waits until it is gone
static struct { volatile int line, size, received, busy; char *packet; } text_line;
static char packet[] = "twelve bytesLife up!\n";
void f_00100330(void)
{
    u32 other[4] = {0x240, (u32)&text_line}, text[4] = {0x210, (u32)&text_line};
    int to[2] = {0, 'H'};
    CHECK(Deci2Call(3, to) < 0);    // no line yet
    CHECK(Deci2Call(1, other) < 0); // not for text
    CHECK((text_line.line = to[0] = Deci2Call(1, text)) >= 0);
    text_line.packet = packet; text_line.size = sizeof packet - 1; text_line.busy = 1;
    CHECK(Deci2Call(3, to) >= 0);
    while (text_line.busy)
        Deci2Call(4, to);
    CHECK(text_line.size == 0);
}

// ---- Things that this program does not know, or that the console answers by doing nothing. A test ends at the first of them; a player's game goes on
void f_00100340(void)
{
    CHECK(reg(0x10003040) == 0);        // GIF_TAG0, which is not modelled
    reg(0x10003040) = 5;
    reg(0x10003000) = 8;                // stops the transfers, which are over already
    reg(0x10003010) = 1;
    reg(0x10003C00) = 1;                // only the direction can be written
    CHECK(reg(0x10003C00) == 0);
    reg(0x10003C10) = 2;
    wide(0x12001040) = 2;
    reg(0x1000E000) = 1 | 0x40; reg(0x1000E000) = 1;
    reg(0x10000810) = 4;                // a timer with a gate
    CHECK(sceSifGetReg(9) == 0); sceSifSetReg(9, 1);
    const u32 strange[4] = {16, 0, 0x80000077, 0};
    for (int i = 0; i < 4; i++) ((u32 *)0x00500200)[i] = strange[i];
    u32 transfers[8] = {0x00500200, sceSifGetReg(2), 16, 0x44, 0x00500200, 0x00700000, 16, 0}; // the second one goes behind the memory over there
    CHECK(sceSifSetDma(transfers, 2) != 0);
    // A list that leads out of the memory, and one with a command that does not exist: they end like others, and what stands before the mistake is done
    reg(0x10009010) = 0x02000000; reg(0x10009020) = 4; reg(0x10009000) = 0x101;
    while (reg(0x10009000) & 0x100)
        ;
    static const u32 wrong[] = {0x07000033, 0, 0x40000000};
    draw(wrong, 3);
    while (reg(0x10009000) & 0x100)
        ;
    // Chains to the scratchpad: with a third call, and with an address where nothing is
    reg(0x1000E010) = 0x200;
    tag(0, 5, (u32)&tags[4], 0, 0); tag(1, 5, (u32)&tags[8], 0, 0); tag(2, 5, (u32)&tags[12], 0, 0); tag(3, last, 0, 0, 0);
    send_chain(to_scratchpad, (u32)tags);
    *(volatile u32 *)0x70000000 = 7;
    send_simple(to_scratchpad, 0x06100000, 16);
    CHECK(*(volatile u32 *)0x70000000 == 0);
    // A channel that is stopped by hand
    draw(plain, 1);
    reg(0x10009000) = 0;
    CHECK(!(reg(0x10009000) & 0x100));
    // And after all that, everything works
    draw(only_mark, 1);
    while (reg(0x10009000) & 0x100)
        ;
    CHECK(reg(0x10003C30) == 0x42);
    first_words(1, 2, 3, 4);
    reg(to_scratchpad + sadr) = 0;
    send_simple(to_scratchpad, (u32)memory, 16);
    CHECK(*(volatile u32 *)0x70000004 == 2);
    // The serial line of the kernel library is there
    for (const char *p = "Life up!\n"; *p; p++) {
        while (reg(0x1000F130) & 0x8000)
            ;
        *(volatile char *)0x1000F180 = *p;
    }
}
// Sony's library counts its rounds, says that the channel does not end, and goes on
void f_00100348(void)
{
    u32 rounds = 0;
    while (!(reg(0x1000F000) & 0x20))
        if (rounds++ > 0x1000000)
            break;
    CHECK(rounds > 0x1000000);
}
// The first thread waits for a signal that nobody gives, while others keep the time going
void f_00100350(void)
{
    for (;;) flush();
}

// ---- What never comes has to end the game with a sentence, not to let it stand still
void f_001002C8(void) { SleepThread(); }
void f_001002D0(void)
{
    while (!(reg(0x1000F000) & 0x20))
        ;
}
void f_001002D8(void)
{
    while (!ready)
        ;
}
int f_001002E8(int cause) { WaitSema(turn); return 0; }
void f_001002E0(void) { turn = semaphore(0); AddIntcHandler(3, 0x001002E8, -1); EnableIntc(3); SleepThread(); }
int f_001002F8(int cause)
{
    while (!ready)
        ;
    return 0;
}
void f_001002F0(void) { AddIntcHandler(3, 0x001002F8, -1); EnableIntc(3); SleepThread(); }

// ---- The start: this is the first thread. It makes the one that does the test, with the priority that the console's loader gives.
enum { is_recorded = 1, without_pictures = 2, first_waits = 8 }; // a line at both ends as in the recorded output; the test needs interrupt 2 for itself; see above
static u64 kind;
void f_00100200(u64 test)
{
    if (kind & is_recorded) print("-- TEST BEGIN\n");
    ((void (*)(void))(u32)test)();
    if (kind & is_recorded) print("-- TEST END\n");
    c_00435700(7);
}
void f_00100210(u64 test, u64 how)
{
    kind = how;
    printed = semaphore(0);
    AddIntcHandler(2, 0x00100000, -1);
    if (!(how & without_pictures)) EnableIntc(2);
    StartThread(thread(0x00100200, 0x40), test);
    if (how & first_waits) WaitSema(semaphore(0));
    SleepThread();
}
