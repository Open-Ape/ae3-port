// Tests of the runtime with a tiny game (game.c). Each case runs in a process of its own: tests <case> <game.elf>
#include "call.h"
#include "check.h"
#include "faults.h"
#include "image.h"
#include "json.h"
#include "jumps.h"
#include "loops.cpp" // for one function inside of it
#include "oddities.h" // common/

#include <windows.h>

#include <atomic>
#include <bit>
#include <climits>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

using namespace ae3;

namespace {

GameMap map;
GameStack *stack;
Fault last;
std::atomic<int> faults;

int twice(int value) // called by the game, through service()
{
    // The stack has to be the one of this thread, with the right limits: Windows checks them when it grows or an exception occurs.
    ULONG_PTR low, high;
    GetCurrentThreadStackLimits(&low, &high);
    const auto here = reinterpret_cast<ULONG_PTR>(&low);
    CHECK(here > low && here < high && !stack_range.contains(low));
    volatile char large[1 << 20]; // a megabyte: the stack has to grow, and to be larger than what Windows gives without a wish
    for (std::size_t i = 0; i < sizeof large; i += 4096)
        large[i] = 1;
    try {
        throw 1;
    } catch (int) {
    }
    volatile float one = 1.0f, three = 3.0f;
    CHECK(std::bit_cast<std::uint32_t>(one / three) == 0x3EAAAAAB); // rounded to nearest, unlike in the game
    return value * 2;
}

void service(GameCall &call)
{
    const int value = twice(static_cast<int>(call.integers[0]));
    Registers inner; // back into the game, while the first call still runs
    inner.integers[0] = 50;
    inner.integers[1] = 8;
    CHECK(call_game(map.find(0x00100000)->at, inner, *stack) && static_cast<int>(inner.rax) == 42);
    call.rax = static_cast<std::uint64_t>(value) + inner.rax;
}

void missing(GameCall &call)
{
    stop_game(call, Fault::Kind::missing_piece, "needs " + std::string(at<const char>(call.integers[0])));
}

void many(GameCall &call) // gets arguments in every place, and uses every vector register
{
    for (std::uint32_t i = 0; i < 8; i++) {
        CHECK((i < 6 ? call.integers[i] : call.stack[i - 6]) << 32 == std::uint64_t{i + 1} << 32);
        CHECK(call.vectors[i].lane[0] == std::bit_cast<std::uint32_t>(static_cast<float>(i) + 1.5f));
    }
    CHECK(reinterpret_cast<std::uintptr_t>(call.vectors) % 16 == 0);
    __m128 values[24]; // more than there are registers, all in use at the same time
    for (int i = 0; i < 24; i++)
        values[i] = _mm_set1_ps(static_cast<float>(i));
    __asm__ volatile("" : : : "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13",
                     "xmm14", "xmm15", "rax", "rbx", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15");
    __m128 sum = _mm_setzero_ps();
    for (const __m128 &value : values)
        sum = _mm_add_ps(sum, value);
    CHECK(_mm_cvtss_f32(sum) == 276.0f);
    call.rax = 9;
}

void fails(GameCall &) { throw std::runtime_error("there is no such file"); }

// The registers that a Windows function has to leave as they were: rbx rbp rsi rdi r12 to r15, xmm6 to xmm15
struct alignas(16) Kept {
    std::uint64_t whole[8];
    std::uint64_t vectors[10][2];
};
extern "C" void with_registers(Kept *registers, void (*action)()); // fills them, calls the action, and reads them again
__asm__(R"(
.intel_syntax noprefix
.globl with_registers
with_registers:
    push rbx
    push rbp
    push rsi
    push rdi
    push r12
    push r13
    push r14
    push r15
    sub rsp, 216
    mov [rsp + 192], rcx
.irp n, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    movaps [rsp + 32 + (\n - 6) * 16], xmm\n
    movaps xmm\n, [rcx + 64 + (\n - 6) * 16]
.endr
    mov rbx, [rcx]
    mov rbp, [rcx + 8]
    mov rsi, [rcx + 16]
    mov rdi, [rcx + 24]
    mov r12, [rcx + 32]
    mov r13, [rcx + 40]
    mov r14, [rcx + 48]
    mov r15, [rcx + 56]
    call rdx
    mov rcx, [rsp + 192]
    mov [rcx], rbx
    mov [rcx + 8], rbp
    mov [rcx + 16], rsi
    mov [rcx + 24], rdi
    mov [rcx + 32], r12
    mov [rcx + 40], r13
    mov [rcx + 48], r14
    mov [rcx + 56], r15
.irp n, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    movaps [rcx + 64 + (\n - 6) * 16], xmm\n
    movaps xmm\n, [rsp + 32 + (\n - 6) * 16]
.endr
    add rsp, 216
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    ret
.att_syntax
)");

void start(const char *elf)
{
    claim_address_space();
    load_image(elf, map);
    for (const auto &symbol : map.symbols)
        if (symbol.name.starts_with("f_")) {
            Function f;
            f.address = static_cast<Address>(parse_hex(std::string_view(symbol.name).substr(2)));
            f.at = symbol.start;
            f.size = symbol.size;
            f.name = "example_" + symbol.name.substr(2);
            f.source = "tests/game.c";
            map.functions.push_back(f);
        }
    map.sort();
    CHECK(map.functions.size() == 43);
    clear_code(map);
    Jumps(map).write_all();
    CHECK(add_entry(missing) == 0x06000000 && add_entry(service) == 0x06000010 && add_entry(many) == 0x06000020 && add_entry(fails) == 0x06000030);
    watch_faults(map);
    on_fault([](const Fault &f) {
        last = f;
        faults++;
    });
    stack = &make_stack(0x10000);
}

std::uint64_t call(Address function, std::initializer_list<std::uint64_t> integers = {}, bool *returned = nullptr)
{
    Registers r;
    std::copy(integers.begin(), integers.end(), r.integers);
    const bool ok = call_game(map.find(function)->at, r, *stack);
    if (returned)
        *returned = ok;
    else
        CHECK(ok);
    return r.rax;
}

DWORD protection(Address address)
{
    MEMORY_BASIC_INFORMATION info{};
    VirtualQuery(at<void>(address), &info, sizeof info);
    return info.State == MEM_COMMIT ? info.Protect : 0;
}

void address_space()
{
    *at<int>(0x20123450) = 0x12345678;
    CHECK(*at<int>(0x00123450 + 0) == 0x12345678 || protection(0x00123450) != PAGE_READWRITE);
    *at<int>(0x31FFFFFC) = 77;
    CHECK(*at<int>(0x01FFFFFC) == 77 && *at<int>(0x21FFFFFC) == 77);
    *at<int>(0x70003FFC) = 5;
    CHECK(protection(0x00100000) == PAGE_EXECUTE_READ && protection(0x20100000) == PAGE_READONLY && protection(0x30100000) == PAGE_READONLY);
    CHECK(protection(0x00200000) == PAGE_READWRITE && protection(0x20200000) == PAGE_READWRITE);
    CHECK(protection(map.find(0x00100000)->at) == PAGE_EXECUTE_READ && protection(0x06000000) == PAGE_EXECUTE_READ);
    const auto bottom = static_cast<Address>(stack->bottom), limit = static_cast<Address>(stack->limit);
    CHECK(protection(bottom) == PAGE_READWRITE && protection(bottom - 1) == (PAGE_READWRITE | PAGE_GUARD) && !protection(limit - 1));
}

void restart() // main() has put something in the way
{
    BOOL bound = FALSE;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    CHECK(IsProcessInJob(GetCurrentProcess(), nullptr, &bound) && bound); // this process ends when the first one does
    CHECK(QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &limit, sizeof limit, nullptr));
    if (!GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version")) // under Wine this asks another job than ours; there it was tried by killing the first process
        CHECK(limit.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE);
    CHECK(protection(0x01000000) == PAGE_READWRITE);
    *at<int>(0x01000000) = 1;
    CHECK(*at<int>(0x21000000) == 1);
}

void crossing()
{
    CHECK(static_cast<int>(call(0x00100000, {5, 7})) == -2);
    Registers r;
    r.integers[0] = 1;                // a
    r.vectors[0].lane[0] = std::bit_cast<std::uint32_t>(2.0f); // b
    r.integers[1] = 0;                // c, low and high
    r.integers[2] = 3;
    r.vectors[1].lane[3] = std::bit_cast<std::uint32_t>(4.0f); // d
    r.integers[3] = 5;                // e
    r.integers[4] = 6;                // f
    r.integers[5] = 7;                // g
    const std::uint64_t more[1] = {8}; // h
    r.stack = more;
    r.stack_count = 1;
    const auto nine = std::bit_cast<std::uint64_t>(9.0);
    std::memcpy(&r.vectors[2], &nine, 8); // i
    CHECK(call_game(map.find(0x00100010)->at, r, *stack) && r.rax == 987654321);

    Registers v;
    for (std::uint32_t &lane : v.vectors[0].lane)
        lane = std::bit_cast<std::uint32_t>(1.5f);
    v.vectors[1].lane[0] = std::bit_cast<std::uint32_t>(2.0f);
    CHECK(call_game(map.find(0x00100020)->at, v, *stack) && v.xmm0.lane[3] == std::bit_cast<std::uint32_t>(3.0f));

    // The game's float mode truncates and has no denormals; Windows code keeps its own.
    Registers q;
    q.vectors[0].lane[0] = std::bit_cast<std::uint32_t>(1.0f);
    q.vectors[1].lane[0] = std::bit_cast<std::uint32_t>(3.0f);
    CHECK(call_game(map.find(0x00100028)->at, q, *stack) && q.xmm0.lane[0] == 0x3EAAAAAA);
    q.vectors[0].lane[0] = 0x00800000;
    CHECK(call_game(map.find(0x00100028)->at, q, *stack) && q.xmm0.lane[0] == 0);

    CHECK(static_cast<int>(call(0x00100030, {11})) == 20);
    *at<Address>(0x00200000) = 0x00100000;
    CHECK(static_cast<int>(call(0x00100040, {12})) == 30);

    CHECK(call(0x00100048, {21}) == 42 + 42 + 1); // into Windows and, from there, into the game again
    CHECK(stack->game_sp == reinterpret_cast<std::uint64_t>(stack) - 0x100 && stack->host_sp == 0);
}

void registers()
{
    Kept kept, before;
    for (std::size_t i = 0; i < sizeof kept / 8; i++)
        kept.whole[i] = 0x1111111111111111 * (i % 15 + 1);
    before = kept;
    with_registers(&kept, [] {
        CHECK(call(0x001000D8) == 0); // the game sees nothing of them
        CHECK(call(0x00100048, {21}) == 42 + 42 + 1);
        Registers r;
        for (std::uint64_t i = 0; i < 6; i++)
            r.integers[i] = i + 1;
        r.vectors[0].lane[0] = std::bit_cast<std::uint32_t>(7.0f);
        CHECK(call_game(map.find(0x001000C8)->at, r, *stack) && static_cast<int>(r.rax) == 76543219);
    });
    CHECK(std::memcmp(&kept, &before, sizeof kept) == 0);
    bool returned = true;
    static bool *result;
    result = &returned;
    with_registers(&kept, [] { call(0x00100080, {}, result); }); // also when the call ends with a fault
    CHECK(!returned && std::memcmp(&kept, &before, sizeof kept) == 0);
}

void failing_service() // an exception that leaves a function behind an entry point
{
    bool returned = true;
    call(0x001000D0, {}, &returned);
    CHECK(!returned && faults == 1 && last.kind == Fault::Kind::service);
    CHECK(last.report.find("failed: there is no such file") != std::string::npos);
    CHECK(last.report.find("Function: 001000D0 example_001000D0") != std::string::npos);
    CHECK(static_cast<int>(call(0x00100000, {5, 3})) == 2);
}

// The functions on the stack of the last fault
std::string stack_of_last()
{
    std::string result;
    for (const Fault::Call &one : last.stack)
        result += (map.containing(one.place) ? map.containing(one.place)->name : "none") + ".";
    return result;
}

void jumps_at_the_end() // the report still names the function that was called last
{
    bool returned = true;
    const auto says = [](const char *text) { return last.report.find(text) != std::string::npos; };
    call(0x001000E0, {0x00200000}, &returned);
    CHECK(!returned && last.kind == Fault::Kind::jump && says("Function: 001000E0 example_001000E0 (tests/game.c) +0x0, or one that it ends with"));
    call(0x001000E8, {0x00200000}, &returned);
    CHECK(!returned && says("Function: 001000E0 example_001000E0") && says("    001000E8 example_001000E8"));
    CHECK(last.place == 0 && stack_of_last() == "example_001000E0.example_001000E8.");
    CHECK(last.stack[0].function == 0 && last.stack[1].function == 0x001000E0); // the second one says whom it had called
    call(0x001000F0, {0}, &returned);
    CHECK(!returned && says("needs ee_at_the_end") && says("Function: 001000F0 example_001000F0"));
}

// Functions of a mod, put together byte by byte at the start of their room: in front of the first one there is no memory to look at.
void code_of_mods()
{
    constexpr Range room{mods_range.start, mods_range.start + 0x1000};
    constexpr Address calls = room.start, reads = room.start + 3, never_comes_back = room.start + 6, behind = room.start + 12, writes = room.start + 13, stops_itself = room.start + 16,
                      breaks = room.start + 18, nowhere = room.start + 0x800;
    std::uint8_t code[] = {0xFF, 0xD7, 0xC3,                   // call rdi; ret
                           0x8B, 0x07, 0xC3,                   // mov eax, [rdi]; ret
                           0x50, 0xE8, 0x00, 0x00, 0x00, 0x00, // push rax; a call of fails(), and nothing behind it
                           0xC3,                               // ret
                           0x89, 0x07, 0xC3,                   // mov [rdi], eax; ret
                           0x0F, 0x0B,                         // ud2
                           0xCC};                              // int3, as everywhere behind it
    constexpr Address distance = 0x06000030 - behind;
    std::memcpy(code + (behind - 4 - room.start), &distance, 4);
    commit(room, Access::read_write);
    std::memset(at(room.start), 0xCC, room.size());
    std::memcpy(at(room.start), code, sizeof code);
    protect(room, Access::execute);
    std::vector<Function> functions;
    for (const auto &[start, size, name] : {std::tuple{behind, 1u, "behind"}, {never_comes_back, 6u, "never_comes_back"}, {reads, 3u, "reads"}, {calls, 3u, "calls"},
                                            {writes, 3u, "writes"}, {stops_itself, 2u, "stops_itself"}, {breaks, 1u, "breaks"}}) {
        Function f;
        f.at = start, f.size = size, f.name = name, f.source = "mod moon-jump";
        functions.push_back(f);
    }
    map.add_functions_of_mods(functions);
    CHECK(map.containing(behind)->name == "behind" && !map.containing(breaks + 1) && !map.containing(mods_range.end));
    const auto stops = [](Address function, std::uint64_t argument, Fault::Kind kind, Address place, const char *text, const char *functions_on_stack) {
        Registers r;
        r.integers[0] = argument;
        const int before = faults;
        CHECK(!call_game(function, r, *stack) && faults == before + 1 && last.kind == kind && last.place == place);
        CHECK(last.report.find(text) != std::string::npos && stack_of_last() == functions_on_stack);
    };
    stops(calls, 0x00200000, Fault::Kind::jump, calls + 1, "Function: calls (mod moon-jump) +0x2", "calls.");
    stops(reads, 0x10003020, Fault::Kind::read, reads, "Function: reads (mod moon-jump) +0x0", "");
    stops(reads, mods_range.end - 4, Fault::Kind::read, reads, "reads 0x047FFFFC, which is no memory of the game.", "");
    stops(writes, room.start, Fault::Kind::write, writes, "writes to 0x04000000, which is the code or a constant of a mod.\n  Function: writes (mod moon-jump)", "");
    for (const Address one : {stops_itself, breaks})
        stops(one, 0, Fault::Kind::instruction, one, "It reaches a place where the mod stops by itself, or that its compiler held for unreachable.\n  Function: ", "");
    stops(calls, nowhere, Fault::Kind::jump, calls + 1, "jumps to 0x04000800, where no function starts.\n  Function: calls (mod moon-jump) +0x2", "calls.");
    const Address game = map.find(0x00100070)->at; // calls the function that it gets
    stops(game, never_comes_back, Fault::Kind::service, behind - 1, "Function: never_comes_back (mod moon-jump) +0x5", "never_comes_back.example_00100070.");
}

// A function of this program gets a wrong address and uses it. That ends the program, and the sentence about it says who had called: a mod, for example.
void given_a_wrong_address()
{
    constexpr Range room{mods_range.start, mods_range.start + 0x1000};
    const Address reads = add_entry([](GameCall &call) { call.rax = *at<volatile std::uint8_t>(call.integers[0]); });
    std::uint8_t code[] = {0x50, 0xE8, 0, 0, 0, 0, 0x59, 0xC3}; // push rax; a call of it; pop rcx; ret
    const Address distance = reads - (room.start + 6);
    std::memcpy(code + 2, &distance, 4);
    commit(room, Access::read_write);
    std::memcpy(at(room.start), code, sizeof code);
    protect(room, Access::execute);
    Function hands_on;
    hands_on.at = room.start, hands_on.size = sizeof code, hands_on.name = "hands_on", hands_on.source = "mod moon-jump";
    map.add_functions_of_mods({hands_on});
    Registers r;
    r.integers[0] = 0x12345678;
    call_game(room.start, r, *stack);
}

void stack_used_up()
{
    static int (*deeper)(int) = [](int n) -> int {
        volatile char room[100000];
        room[0] = static_cast<char>(n);
        return deeper(n + 1) + room[0];
    };
    deeper(0);
}

void null_pointers()
{
    static std::vector<std::string> lines;
    bool returned = true;
    call(0x00100060, {0x40}, &returned); // a test ends with it
    CHECK(!returned && faults == 1 && last.kind == Fault::Kind::read && last.report.find("reads 0x00000040 through a null pointer") != std::string::npos);
    oddities.go_on([](const std::string &line) { lines.push_back(line); }); // a player's game goes on
    CHECK(static_cast<int>(call(0x00100050, {0})) == 100); // every read gives 0, also behind a write
    CHECK(lines.size() == 1 && null_use_count() >= 10 && oddities.count() == null_use_count());
    CHECK(lines[0].find("null pointer") != std::string::npos && lines[0].find("in 00100050 example_00100050 (tests/game.c)") != std::string::npos);
    std::memset(at(0x00200000), 9, 16);
    call(0x00100058, {0x00200000, 0x100, 8});
    CHECK(*at<std::uint64_t>(0x00200000) == 0 && *at(0x00200008) == 9);
    call(0x00100058, {0x100, 0x00200000, 8}); // the write is dropped
    CHECK(static_cast<int>(call(0x00100060, {0x40})) == 1);
    CHECK(faults == 1);
    // Memory of the console below the program: in all three views the same, up to its end
    for (const std::uint64_t address : {0x00012340ull, 0x00080000ull, 0x000FFFFCull, 0x200FFFF0ull, 0x30000000ull}) {
        const std::size_t before = lines.size();
        CHECK(static_cast<int>(call(0x00100060, {address})) == 1);
        call(0x00100068, {address});
        CHECK(static_cast<int>(call(0x00100060, {address})) == 1 && lines.size() == before + 2); // one for the read and one for the write
    }
    *at<int>(0x00200000) = 41;
    CHECK(static_cast<int>(call(0x00100060, {0x00200000})) == 42);
    call(0x00100058, {0x00200000, 0x000FFFF8, 16}); // half of it is the program's own code
    CHECK(*at<std::uint64_t>(0x00200000) == 0 && *at<std::uint64_t>(0x00200008) == *at<std::uint64_t>(0x00100000));
    CHECK(faults == 1);
    bool jumps = true; // where nothing is, nothing can be carried out
    call(0x00100070, {0}, &jumps);
    CHECK(!jumps && faults == 2 && last.kind == Fault::Kind::jump);
    oddities.be_strict();
    allow_null_pointers(); // for the test board: only these
    CHECK(static_cast<int>(call(0x00100060, {0x40})) == 1);
    call(0x00100060, {0x00080000}, &returned);
    CHECK(!returned && faults == 3);
}

// 16 bytes at an address that is no multiple of 16
void rounded_addresses()
{
    static std::vector<std::string> lines;
    float *const from = at<float>(0x00200000), *const to = at<float>(0x00200100);
    for (int i = 0; i < 16; i++)
        from[i] = static_cast<float>(i), to[i] = 99;
    bool returned = true;
    call(0x00100140, {0x00200108, 0x00200004}, &returned); // a test ends with it
    CHECK(!returned && faults == 1 && last.report.find("uses 16 bytes at 0x00200004, which is no multiple of 16") != std::string::npos);
    oddities.go_on([](const std::string &line) { lines.push_back(line); });
    call(0x00100140, {0x00200108, 0x00200004});
    for (int i = 0; i < 16; i++)
        CHECK(to[i] == (i < 4 ? static_cast<float>(i + i + 4) : 99));
    CHECK(lines.size() == 1 && lines[0].find("no multiple of 16") != std::string::npos && lines[0].find("example_00100140") != std::string::npos);
    for (std::uint64_t i = 0; i < 3; i++)
        CHECK(static_cast<int>(call(0x00100148, {0x0020000C, i})) == static_cast<int>(i * 8 + 11));
    CHECK(static_cast<int>(call(0x00100148, {0x24, 1})) == 0); // through a null pointer as well
    CHECK(faults == 1);
    call(0x00100148, {0x02000008, 0}, &returned); // no memory at all
    CHECK(!returned && faults == 2);
    CHECK(static_cast<int>(call(0x00100000, {5, 3})) == 2);
}

void divisions()
{
    int *const rest = at<int>(0x00200000), *const divisor = at<int>(0x00200010);
    const auto divide = [&](Address function, int a, std::uint64_t b) {
        *rest = 77;
        return static_cast<int>(call(function, {static_cast<std::uint32_t>(a), b, 0x00200000}));
    };
    CHECK(divide(0x00100150, 7, static_cast<std::uint32_t>(-2)) == -3 && *rest == 1);
    CHECK(divide(0x00100150, INT_MIN, static_cast<std::uint32_t>(-1)) == INT_MIN && *rest == 0);
    *divisor = -1;
    CHECK(divide(0x00100158, INT_MIN, 0x00200010) == INT_MIN && *rest == 0);
    CHECK(call(0x00100160, {0x8000000000000000, ~0ull}) == 0x8000000000000000);
    CHECK(faults == 0);
    bool returned = true;
    call(0x00100150, {5, 0, 0x00200000}, &returned); // the original has a check for this one, and stops
    CHECK(!returned && faults == 1 && last.report.find("divides by zero") != std::string::npos);
}

void wrong_accesses()
{
    const auto fails = [](Address function, std::uint64_t argument, Fault::Kind kind, const char *text) {
        bool returned = true;
        const int before = faults;
        call(function, {argument}, &returned);
        CHECK(!returned && faults == before + 1 && last.kind == kind);
        if (last.report.find(text) == std::string::npos) {
            std::fprintf(stderr, "\"%s\" is not in:\n%s", text, last.report.c_str());
            std::exit(1);
        }
    };
    fails(0x00100060, 0x10003020, Fault::Kind::read, "reads 0x10003020, which is a register of the PS2's hardware");
    CHECK(last.report.find("00100060 example_00100060 (tests/game.c)") != std::string::npos && map.containing(last.place) == map.find(0x00100060) && last.stack.empty());
    fails(0x00100060, 0x00080000, Fault::Kind::read, "memory of the PS2's kernel");
    fails(0x00100060, drawing_range.start, Fault::Kind::read, "outside the room for the drawing commands");
    fails(0x00100068, drawing_third.end - 4, Fault::Kind::write, "outside the room for the drawing commands");
    fails(0x00100068, 0x00100000, Fault::Kind::write, "the place of its own code");
    fails(0x00100068, 0x20100000, Fault::Kind::write, "the place of its own code");
    fails(0x00100070, 0x00200000, Fault::Kind::jump, "jumps to 0x00200000, which is not code");
    CHECK(last.report.find("    00100070 example_00100070 (tests/game.c)") != std::string::npos); // found on the stack
    fails(0x00100070, 0, Fault::Kind::jump, "jumps to 0x00000000");
    fails(0x00100070, 0x00100004, Fault::Kind::jump, "jumps to 0x00100004");
    fails(0x00100078, 0, Fault::Kind::write, "the end of the game's stack");
    for (std::uint64_t i = 0; i < 512; i += 32) { // again, with the stack pointer at every distance from the end when it happens
        static const std::uint64_t nothing[512]{};
        Registers r;
        r.stack = nothing;
        r.stack_count = i;
        const int before = faults;
        CHECK(!call_game(map.find(0x00100078)->at, r, *stack) && faults == before + 1 && last.kind == Fault::Kind::write);
    }
    fails(0x00100080, 0, Fault::Kind::instruction, "the compiler held for unreachable");
    fails(0x00100090, 0, Fault::Kind::missing_piece, "needs ee_example");
    CHECK(last.report.find("00100090 example_00100090") != std::string::npos);
    CHECK(static_cast<int>(call(0x00100000, {5, 3})) == 2); // and the game still runs
}

void endless()
{
    oddities.go_on({}); // the second one waits at a null pointer
    HANDLE thread;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    for (const Address function : {0x00100088, 0x00100098}) {
        const int before = faults;
        HANDLE other = CreateThread(nullptr, 0, [](void *t) -> DWORD {
            for (int seen = faults; faults == seen; Sleep(20))
                interrupt_game(t, "runs too long");
            return 0;
        }, thread, 0, nullptr);
        bool returned = true;
        call(function, {}, &returned);
        CHECK(!returned && faults == before + 1 && last.kind == Fault::Kind::interrupted);
        CHECK(last.report.find("runs too long") != std::string::npos);
        WaitForSingleObject(other, INFINITE);
    }
}

bool refused(const std::function<void()> &action, const char *text)
{
    try {
        action();
    } catch (const std::runtime_error &problem) {
        if (std::string(problem.what()).find(text) != std::string::npos)
            return true;
        std::fprintf(stderr, "%s\n", problem.what());
    }
    return false;
}

void loader(const std::string &elf)
{
    const std::string file = "loader-test.tmp";
    const auto write = [&](std::string bytes) { std::ofstream(file, std::ios::binary) << bytes; };
    std::string image = read_file(elf);
    GameMap other;
    write("no image");
    CHECK(refused([&] { load_image(file, other); }, "is not a game image"));
    CHECK(refused([&] { load_program(elf); }, "is not a PlayStation 2 program"));
    write(image.substr(0, 400));
    CHECK(refused([&] { load_image(file, other); }, "ends too early"));
    Function wrong;
    wrong.address = 0x00100000;
    wrong.at = 0x03000000;
    wrong.name = "wrong";
    other.functions.push_back(wrong);
    CHECK(refused([&] { load_image(elf, other); }, "does not belong to its game.json"));
    other = map; // of another build: the right names, but one of them at another place
    std::swap(other.functions[1].at, other.functions[2].at);
    other.sort();
    CHECK(refused([&] { load_image(elf, other); }, "does not belong to its game.json"));

    write(R"json({"image_base": "03000000", "runtime_missing": "06000000", "arithmetic": "exact", "link": "board", "functions": {
        "00100010": {"at": "03001000", "name": "b", "size": 4, "source": "b.c", "type": "i32 (ptr)", "in": ["a0"], "out": "v0",
        "missing": ["c_00100000"]},
        "00100000": {"at": "03002000", "name": "a", "size": 4, "source": "a.c", "type": "void ()"}},
        "missing": {"f_00100020": {"at": "03003000", "reason": "assembly", "used_by": 0}, "f_00000000": {"at": "03003010"}},
        "constants": [["0070F7C8", "0070F7CC"], ["0070F87C", "0070F884"]]})json");
    const GameMap read = read_map(file);
    CHECK(read.constants.size() == 2 && read.constants[1].start == 0x0070F87C && read.constants[1].end == 0x0070F884 && map.constants.empty());
    CHECK(read.functions.size() == 3 && read.find(0x00100000)->name == "a" && read.find(0x00100010)->missing.size() == 1);
    CHECK(read.find(0x00100010)->has_places && read.find(0x00100010)->in[0] == "a0" && !read.find(0x00100000)->has_places);
    CHECK(read.containing(0x03001003)->name == "b" && !read.containing(0x03001004) && read.find(0x00100020)->type.empty());
    write(R"({"image_base": "03000000", "runtime_missing": "05000000", "functions": {}})");
    CHECK(refused([&] { read_map(file); }, "another runtime"));
    write(R"({"image_base": "03000000", "runtime_missing": "06000000", "functions": {}, "constants": [["0070F7C8"]]})");
    CHECK(refused([&] { read_map(file); }, "not pairs"));
    write(R"({"image_base": "0300)");
    CHECK(refused([&] { read_map(file); }, "loader-test.tmp cannot be used: JSON"));

    // Whatever is broken in an image: it is refused or loaded, but nothing else happens.
    GameMap nothing;
    for (std::size_t place = 0; place < 52 + 8 * 32 + 200; place += 3) {
        std::string broken = image;
        broken[place < 52 + 8 * 32 ? place : broken.size() - 1 - (place - 52 - 8 * 32)] ^= '\xFF'; // the headers lie at both ends
        write(broken);
        try {
            load_image(file, nothing);
        } catch (const std::runtime_error &) {
        }
    }
    std::filesystem::remove(file);
}

// What the program reads game.json and the recordings with
void json()
{
    const Json all = Json::read(" {\"a\" : [1, [2, {\"b\": [[]]}], -3 ],\r\n\t\"c\": {\"d\": {\"e\": \"text\"}}, \"none\": null, \"yes\": true, \"empty\": {}, \"\": \"\"} \n");
    CHECK(all.members().size() == 6 && all["a"].items().size() == 3 && all["a"].items()[0].number() == 1 && all["a"].items()[2].signed_number() == -3);
    CHECK(all["a"].items()[1].items()[1]["b"].items()[0].items().empty() && all["c"]["d"]["e"].text() == "text");
    CHECK(all["none"].is_null() && !all["yes"].is_null() && all["yes"].text() == "true" && !all["nothing"].is_null() && all["empty"].members().empty());
    CHECK(all.find("") && !all.find("nothing") && all["nothing"]["at all"].items().empty()); // what is not there is empty, at any depth
    // Escapes stay as they are written, and none of them ends the text
    const Json escapes = Json::read(R"({"a\"b": "c:\\d\"", "e": "\u00e4\n", "f": "\\"})");
    CHECK(escapes.members().size() == 3 && escapes[R"(a\"b)"].text() == R"(c:\\d\")" && escapes["e"].text() == R"(\u00e4\n)" && escapes["f"].text() == R"(\\)");
    CHECK(Json::read("\"0628a\"").hex() == 0x628A && Json::read("18446744073709551615").number() == ~0ull && Json::read("-9223372036854775808").signed_number() == INT64_MIN);
    for (const char *wrong : {"1.5", "\"\"", "-1", "1x", "18446744073709551616", "null", "true"})
        CHECK(refused([&] { static_cast<void>(Json::read(wrong).number()); }, "a number was expected"));
    CHECK(refused([] { static_cast<void>(Json::read("9223372036854775808").signed_number()); }, "a number was expected"));
    CHECK(refused([] { static_cast<void>(Json::read("\"12345678901234567\"").hex()); }, "a hexadecimal number was expected"));

    const std::string good = R"({"a": [1, "b\"", {"c": null}], "d": {"e": "f"}})";
    CHECK(Json::read(good).members().size() == 2);
    for (std::size_t size = 0; size < good.size(); size++) // cut off anywhere
        CHECK(refused([&] { Json::read(good.substr(0, size)); }, "JSON: "));
    for (const char *broken : {"{\"a\" 1}", "{\"a\": 1 \"b\": 2}", "[1, ]", "[1 2]", "{,}", "{a: 1}", "[1}", "{\"a\": }", "nothing at all", "'a'", "[\"a\\\"]", "{} {}", "1 2", "]"})
        CHECK(refused([&] { Json::read(broken); }, "JSON: "));
    CHECK(refused([] { Json::read(std::string(100000, '[')); }, "too many levels"));
    std::string deep = std::string(32, '[') + "1" + std::string(32, ']');
    CHECK(Json::read(deep).items().size() == 1 && refused([&] { Json::read('[' + deep + ']'); }, "too many levels"));
    for (std::size_t at = 0; at < good.size(); at++) // and whatever stands there: an answer, or a sentence
        for (int c = 0; c < 256; c++) {
            std::string other = good;
            other[at] = static_cast<char>(c);
            try {
                static_cast<void>(Json::read(other));
            } catch (const std::runtime_error &) {
            }
        }
}

constexpr const char *map_begins = R"("image_base": "03000000", "runtime_missing": "06000000", "arithmetic": "exact", "link": "game", "functions": {)";

// Where something lies in another release of the game
void other_places()
{
    Places american;
    CHECK(american.release == "SCUS_975.01" && american.here(0x00100000) == 0x00100000 && american.here(0x006AD4B0) == 0x006AD4B0);

    const std::string file = "places-test.tmp";
    const auto read = [&](const std::string &more) {
        std::ofstream(file, std::ios::binary) << "{" + more + map_begins + "}}";
        return read_map(file).places;
    };
    CHECK(read("").release == "SCUS_975.01" && read("").here(0x00200000) == 0x00200000); // an image from before there were several
    const Places p = read(R"("version": "SCES_536.42", "places": {"text": [["00100000", 0], ["00120000", null], ["00130000", 288], ["00200000", -32]],
                             "data": [["00628260", 848], ["0062BBF0", -1088], ["0062C000", null]], "single": {"00130010": "00100444", "00628300": "00600000", "00120008": "00120018"}}, )");
    CHECK(p.release == "SCES_536.42" && p.code.size() == 4 && p.data.size() == 3 && p.single.size() == 3);
    CHECK(p.here(0x00100000) == 0x00100000 && p.here(0x0011FFFF) == 0x0011FFFF);
    CHECK(p.here(0x00130000) == 0x00130120 && p.here(0x001FFFF8) == 0x00200118 && p.here(0x00200000) == 0x001FFFE0 && p.here(0x00628258) == 0x00628238);
    CHECK(p.here(0x00628260) == 0x006285B0 && p.here(0x0062BBEF) == 0x0062BF3F && p.here(0x0062BBF0) == 0x0062B7B0);
    CHECK(p.here(0x00130010) == 0x00100444 && p.here(0x00628300) == 0x00600000 && p.here(0x00120008) == 0x00120018); // these come first
    CHECK(p.here(0x00120000) == 0 && p.here(0x0012FFFF) == 0 && p.here(0x0062C000) == 0 && p.here(0x01000000) == 0); // it has nothing like it
    for (const auto &[wrong, sentence] : {std::pair{R"("places": {"text": [["00100000"]]}, )", "not pairs"}, {R"("places": {"text": [["00100000", "x"]]}, )", "a number was expected"},
                                          {R"("places": {"data": [["00200000", 1], ["00100000", 2]]}, )", "not in order"}, {R"("places": {"single": {"x": "00100000"}}, )", "hexadecimal"}})
        CHECK(refused([&] { read(wrong); }, sentence));
    std::filesystem::remove(file);
}

// The folder with an image for each release: the one for the player's disc is taken
void images()
{
    const auto folder = std::filesystem::temp_directory_path() / ("ae3-images-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::remove_all(folder);
    const auto write = [&](const std::filesystem::path &where, const std::string &release) {
        std::filesystem::create_directories(folder / where);
        std::ofstream(folder / where / "game.json", std::ios::binary) << "{" + (release.empty() ? "" : "\"version\": \"" + release + "\", ") + map_begins + "}}";
    };
    const char *const releases[] = {"SCUS_975.01", "SCES_536.42", "SCPS_150.96"};
    for (const char *release : releases)
        CHECK(!find_image(folder, release)); // not even a folder
    for (const char *release : releases)
        write(release, release);
    for (const char *release : releases) {
        const auto image = find_image(folder, release);
        CHECK(image && image->folder == folder / release && image->map.places.release == release);
    }
    std::filesystem::remove_all(folder / "SCES_536.42");
    CHECK(!find_image(folder, "SCES_536.42") && find_image(folder, "SCUS_975.01") && find_image(folder, "SCPS_150.96")); // one is missing
    write("SCES_536.42", "SCPS_150.96");
    CHECK(!find_image(folder, "SCES_536.42")); // that of another release under its name
    write("", ""); // a single one in the folder itself, from before there were several: the American one
    CHECK(find_image(folder, "SCUS_975.01")->folder == folder / "SCUS_975.01" && !find_image(folder, "SCES_536.42"));
    std::filesystem::remove_all(folder / "SCUS_975.01");
    CHECK(find_image(folder, "SCUS_975.01")->folder == folder);
    write("", "SCES_536.42");
    CHECK(find_image(folder, "SCES_536.42")->folder == folder && !find_image(folder, "SCUS_975.01"));
    std::ofstream(folder / "SCPS_150.96" / "game.json", std::ios::binary) << "{";
    CHECK(refused([&] { find_image(folder, "SCPS_150.96"); }, "cannot be used: JSON"));
    std::filesystem::remove_all(folder);
}

// A loop that asks a tiny function again and again is often found at the jump into it, and that is followed as well. If it were not, such a wait would stand still for up to a second.
void found_at_a_jump()
{
    const Address inside = map.find(0x00100000)->at;
    CHECK(can_follow(inside) && can_follow(0x00100000));
    CHECK(!can_follow(0x00100001) && !can_follow(0) && !can_follow(ram.end) && !can_follow(0x1'0010'0000) && !can_follow(reinterpret_cast<std::uint64_t>(&found_at_a_jump)));
    write_jump(0x00300000, inside);
    write_jump(0x00300008, 0x06000010); // leads out of the game: whoever answers there is not followed
    write_jump(0x00300018, mods_range.start + 0x20); // to a function of a mod
    CHECK(can_follow(0x00300000) && !can_follow(0x00300008) && !can_follow(0x00300010) && can_follow(0x00300018) && can_follow(mods_range.start + 0x20));
    write_jump(ram.end - 5, inside);
    CHECK(can_follow(ram.end - 5));
    *at(ram.end - 4) = 0xE9; // one that would go on behind the memory
    CHECK(!can_follow(ram.end - 4) && !can_follow(ram.end - 1));
}

} // namespace

int main(int count, char **words)
{
    CHECK(count == 3);
    const std::string name = words[1];
    if (name == "blocked_drawing" || name == "blocked_view") {
        CHECK(!GetEnvironmentVariableW(L"AE3_TEST_RESTARTED", nullptr, 0)); // this time no other process is needed
        SetEnvironmentVariableW(L"AE3_TEST_RESTARTED", L"1");
        const auto place = name == "blocked_drawing" ? drawing_range.start : drawing_third.start;
        auto *const owner = at<unsigned>(place + 0x10000);
        CHECK(VirtualAlloc(owner, 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == owner);
        *owner = 123;
        claim_address_space(); // the game itself needs neither of these two views
        CHECK(!make_drawing_room(0x200000) && !drawing_memory().size() && *owner == 123);
        *at<unsigned>(ram.start) = 456;
        CHECK(*at<unsigned>(ram_third.start) == 456);
        return 0;
    }
    if (name == "restart" && !GetEnvironmentVariableW(L"AE3_TEST_RESTARTED", nullptr, 0)) {
        SetEnvironmentVariableW(L"AE3_TEST_RESTARTED", L"1");
        MEMORY_BASIC_INFORMATION there{};
        if (!VirtualAlloc(at<void>(0x01000000), 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)) // Wine may have something there already
            CHECK(VirtualQuery(at<void>(0x01000000), &there, sizeof there) && there.State != MEM_FREE);
        claim_address_space(); // starts the program again and ends with its result
        CHECK(false);
    }
    start(words[2]);
    const std::map<std::string, std::function<void()>> cases = {
        {"address_space", address_space}, {"restart", restart}, {"crossing", crossing}, {"null_pointers", null_pointers},
        {"rounded_addresses", rounded_addresses}, {"divisions", divisions}, {"wrong_accesses", wrong_accesses}, {"endless", endless}, {"registers", registers}, {"failing_service", failing_service},
        {"jumps_at_the_end", jumps_at_the_end}, {"code_of_mods", code_of_mods}, {"given_a_wrong_address", given_a_wrong_address}, {"stack_used_up", stack_used_up}, {"json", json}, {"places", other_places}, {"images", images},
        {"found_at_a_jump", found_at_a_jump}, {"loader", [&] { loader(words[2]); }}};
    cases.at(name)();
}
