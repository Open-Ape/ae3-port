#include "faults.h"

#include "instruction.h"
#include "loops.h"

#include "oddities.h" // common/

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

extern "C" void ae3_leave_game();
extern "C" void ae3_game_returned();
extern "C" void ae3_interrupted();
extern "C" std::uint64_t ae3_interrupted_entry, ae3_replaced_entry;

namespace ae3 {
namespace {

// Two places behind the entry points: 64 KB of zeros with room for the longest access at their end, and one page for the copy
// of an instruction.
constexpr Range zeros{0x06020000, 0x06031000};
constexpr Range copy_page{0x06031000, 0x06032000};

const GameMap *game;
void (*fault_handler)(const Fault &);
std::uint64_t null_count;
bool null_pointers_allowed;

struct Pending {
    bool set = false;
    const GameStack *stack;
    CONTEXT registers;
    bool behind_call; // the instruction pointer stands behind the call of a function of this program, and not at an instruction
    Fault::Kind kind;
    std::uint64_t address;
    std::string sentence;
} pending;

// An interruption that has to wait until the game enters code of ours
std::atomic<bool> interruption_waits;
std::string interruption;

HardwareAccess access_now;

// The instruction that is being repeated with another address
struct Step {
    bool running = false;
    std::uint64_t original;  // its address
    std::uint32_t operand;   // length of its memory operand
    std::uint32_t used;      // the other address
} step;

// Where the game has no memory of its own: below the program, in all three views of the main memory
bool nothing_there(std::uint64_t address)
{
    return address < 0x40000000 && address >> 28 != 1 && (address & 0x0FFFFFFF) < ram.start;
}
std::uint64_t end_of_nothing(std::uint64_t address) { return (address & 0xF0000000) + ram.start; }
constexpr Address zeros_for(std::uint64_t address) { return zeros.start + static_cast<Address>(address & 0xFFFF); }

GameStack *stack_in_use() // null while Windows code runs
{
    auto base = reinterpret_cast<std::uint64_t>(reinterpret_cast<NT_TIB *>(NtCurrentTeb())->StackBase);
    return stack_range.contains(base) ? at<GameStack>(base) : nullptr;
}

std::string hex(std::uint64_t value)
{
    char text[24];
    std::snprintf(text, sizeof text, "0x%08llX", static_cast<unsigned long long>(value));
    return text;
}

bool usable(std::uint64_t address, std::uint64_t size) // may it be written?
{
    MEMORY_BASIC_INFORMATION info{};
    return VirtualQuery(at<void>(address), &info, sizeof info) && info.State == MEM_COMMIT && info.Protect == PAGE_READWRITE &&
           address + size <= reinterpret_cast<std::uint64_t>(info.BaseAddress) + info.RegionSize;
}

// rep movs and rep stos name no operand, so they are carried out here, as far as they stay where nothing is.
bool string_instruction(CONTEXT &c, std::uint8_t opcode, bool repeated, bool wide, bool narrow_addresses, std::uint32_t length)
{
    const bool copies = opcode == 0xA4 || opcode == 0xA5;
    if (!copies && opcode != 0xAA && opcode != 0xAB)
        return false;
    const std::uint64_t mask = narrow_addresses ? 0xFFFFFFFF : ~0ull;
    const std::uint32_t size = !(opcode & 1) ? 1 : wide ? 8 : 4;
    std::uint64_t left = repeated ? c.Rcx & mask : 1, from = c.Rsi & mask, to = c.Rdi & mask;
    const bool from_null = copies && nothing_there(from), to_null = nothing_there(to);
    std::uint64_t count = left;
    if (from_null)
        count = std::min(count, (end_of_nothing(from) - from + size - 1) / size);
    if (to_null)
        count = std::min(count, (end_of_nothing(to) - to + size - 1) / size);
    if (!to_null) {
        if (!usable(to, count * size))
            return false;
        std::memset(at(to), 0, count * size);
    }
    c.Rdi = to + count * size;
    if (copies)
        c.Rsi = from + count * size;
    if (repeated)
        c.Rcx = left - count;
    if (!repeated || left == count)
        c.Rip += length;
    return true;
}

// Lets the processor carry out the instruction somewhere else: a copy of it, whose memory operand is replaced by another address.
// So every kind of instruction works, and the registers and flags come out right.
bool repeat_at(CONTEXT &c, Address target)
{
    const auto *code = at<const std::uint8_t>(c.Rip);
    std::uint8_t copy[32];
    std::uint32_t n = 0, rex_at = 0;
    bool repeated = false, half = false, narrow_addresses = false;
    for (;; n++) {
        const std::uint8_t b = code[n];
        if (b == 0xF2 || b == 0xF3)
            repeated = true;
        else if (b == 0x66)
            half = true;
        else if (b == 0x67)
            narrow_addresses = true;
        else
            break;
        if (n == 4)
            return false;
    }
    bool wide = false;
    if ((code[n] & 0xF0) == 0x40) {
        rex_at = n + 1;
        wide = code[n] & 8;
        n++;
    }
    const std::uint8_t opcode = code[n++];
    if (opcode >= 0xA4 && opcode <= 0xAF)
        return !half && string_instruction(c, opcode, repeated, wide, narrow_addresses, n);
    if (opcode == 0x0F) {
        if (code[n] == 0x38 || code[n] == 0x3A)
            n++;
        n++;
    } else if (!((opcode < 0x40 && (opcode & 7) < 4) || opcode == 0x63 || opcode == 0x69 || opcode == 0x6B ||
                 (opcode >= 0x80 && opcode <= 0x8F) || opcode == 0xC0 || opcode == 0xC1 || opcode == 0xC6 || opcode == 0xC7 ||
                 (opcode >= 0xD0 && opcode <= 0xD3) || opcode == 0xF6 || opcode == 0xF7 || opcode >= 0xFE)) {
        return false;
    }
    const std::uint8_t form = code[n], mode = form >> 6, base = form & 7;
    if (mode == 3 || (opcode == 0xFF && ((form >> 3) & 7) >= 2 && ((form >> 3) & 7) <= 5)) // a call through a null pointer
        return false;
    std::uint32_t operand = 1 + (base == 4) + (mode == 1 ? 1 : mode == 2 ? 4 : 0);
    if (mode == 0 && (base == 5 || (base == 4 && (code[n + 1] & 7) == 5)))
        operand += 4;

    std::memcpy(copy, code, n);
    if (rex_at)
        copy[rex_at - 1] &= 0xFC; // no registers in the address any more
    std::uint32_t used = n;
    copy[used++] = static_cast<std::uint8_t>((form & 0x38) | 4);
    copy[used++] = 0x25; // an address without registers
    std::memcpy(copy + used, &target, 4);
    used += 4;
    std::memcpy(copy + used, code + n + operand, 8); // constants, if it has any
    protect(copy_page, Access::read_write);
    std::memcpy(at(copy_page.start), copy, used + 8);
    protect(copy_page, Access::execute);
    step = {true, c.Rip, operand, target};
    c.Rip = copy_page.start;
    c.EFlags |= 0x100; // stop after one instruction
    return true;
}

void finish_step(CONTEXT &c)
{
    if (zeros.contains(step.used))
        std::memset(at(step.used), 0, 64);
    c.Rip = step.original + (c.Rip - copy_page.start) - 6 + step.operand;
    c.EFlags &= ~0x100u;
    step.running = false;
}

// The address that the operand of this instruction names, or 0 if it counts from the instruction itself: the linker has made that one.
std::uint64_t address_in(const CONTEXT &c, const Instruction &i)
{
    const DWORD64 *const registers = &c.Rax; // in the order of their numbers: rax rcx rdx rbx rsp rbp rsi rdi r8 ...
    const auto *code = at<const std::uint8_t>(c.Rip);
    const std::uint8_t *form = code + i.start;
    std::uint32_t rex = 0;
    bool narrow = false;
    for (const std::uint8_t *p = code; p < form && *p != 0x0F; p++) {
        narrow |= *p == 0x67;
        if ((*p & 0xF0) == 0x40)
            rex = *p;
    }
    const std::uint32_t mode = *form >> 6, base = *form & 7;
    std::uint64_t sum = 0;
    const std::uint8_t *rest = form + 1;
    std::uint32_t first = base;
    if (base == 4) {
        const std::uint8_t both = *rest++;
        first = both & 7;
        if (const std::uint32_t index = (both >> 3 & 7) | (rex & 2) << 2; index != 4)
            sum = registers[index] << (both >> 6);
    } else if (base == 5 && mode == 0) {
        return 0;
    }
    std::int32_t distance = 0;
    if (mode == 1)
        distance = static_cast<std::int8_t>(*rest);
    else if (mode == 2 || (mode == 0 && first == 5))
        std::memcpy(&distance, rest, 4);
    if (mode != 0 || first != 5)
        sum += registers[first | (rex & 1) << 3];
    sum += static_cast<std::uint64_t>(std::int64_t{distance});
    return narrow ? sum & 0xFFFFFFFF : sum;
}

// One line in the log for each function: it can have many such instructions.
std::string function_at(std::uint64_t instruction)
{
    const Function *f = game->containing(static_cast<Address>(instruction));
    return game->describe(f ? f->at : static_cast<Address>(instruction));
}

bool use_zeros(CONTEXT &c, std::uint64_t address)
{
    const std::uint64_t instruction = c.Rip;
    if (!repeat_at(c, zeros_for(address)))
        return false;
    null_count++;
    if (!oddities.strict()) {
        const Address low = static_cast<Address>(address & 0x0FFFFFFF);
        oddities.meet(null_range.contains(address) ? "uses a null pointer and gets zeros, where the console should have stopped"
                      : low < 0x00080000           ? "uses the address " + hex(address) + ", where a program has no memory, and gets zeros"
                                                   : "uses the address " + hex(address) + ", memory below the program whose contents are not known, and gets zeros",
                      {function_at(instruction), {}});
    }
    return true;
}

// The smallest number divided by -1. A PC raises an exception, because the result does not fit; the PS2 leaves the number as it is, with the rest 0.
// For the processor this is the same exception as a division by zero. Windows looks at the divisor and gives the two different codes, Wine does not
// (dlls/ntdll/unix/signal_x86_64.c). So it is looked at here as well.
bool divide_by_minus_one(CONTEXT &c)
{
    const auto *code = at<const std::uint8_t>(c.Rip);
    std::uint32_t n = code[0] == 0x67;
    const std::uint8_t rex = (code[n] & 0xF0) == 0x40 ? code[n++] : std::uint8_t{0};
    if (code[n] != 0xF7 || (code[n + 1] >> 3 & 7) != 7) // idiv
        return false;
    Instruction i;
    if (code[n + 1] >> 6 == 3)
        i.start = n + 2; // the divisor is in a register
    else if (!decode(code, i))
        return false;
    std::uint64_t divisor = 0;
    if (code[n + 1] >> 6 == 3) {
        divisor = (&c.Rax)[(code[n + 1] & 7) | (rex & 1) << 3];
    } else {
        const std::uint64_t place = address_in(c, i);
        std::int32_t distance;
        std::memcpy(&distance, code + n + 2, 4);
        std::memcpy(&divisor, at(place ? place : c.Rip + i.length() + static_cast<std::uint64_t>(std::int64_t{distance})), rex & 8 ? 8 : 4);
    }
    if (!(rex & 8 ? divisor : divisor & 0xFFFFFFFF))
        return false;
    c.Rax = rex & 8 ? 0x8000000000000000 : 0x80000000;
    c.Rdx = 0;
    c.Rip += i.length();
    return true;
}

// An access that the console carries out, or that does no harm. False: it is a fault.
bool goes_on(CONTEXT &c, const EXCEPTION_RECORD &e)
{
    if ((e.ExceptionCode == EXCEPTION_INT_OVERFLOW || e.ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO) && image_range.contains(c.Rip))
        return divide_by_minus_one(c);
    if (e.ExceptionCode != EXCEPTION_ACCESS_VIOLATION || e.ExceptionInformation[0] == 8 || !image_range.contains(c.Rip))
        return false;
    const std::uint64_t address = e.ExceptionInformation[1];
    if (null_range.contains(address) ? null_pointers_allowed || !oddities.strict() : nothing_there(address) && !oddities.strict())
        return use_zeros(c, address);
    Instruction i;
    if (address != ~0ull || oddities.strict() || !decode(at<const std::uint8_t>(c.Rip), i) || i.size != 16)
        return false;
    const std::uint64_t wanted = address_in(c, i), instruction = c.Rip; // Windows does not say it
    if (wanted % 16 == 0 || wanted > 0x7FFFFFFF)
        return false;
    if (nothing_there(wanted))
        return use_zeros(c, wanted & ~15ull);
    if (!repeat_at(c, static_cast<Address>(wanted & ~15ull)))
        return false;
    oddities.meet("uses 16 bytes at an address that is no multiple of 16, and gets those of the multiple below it as on the console", {function_at(instruction), {}});
    return true;
}

} // namespace

const char *what_is_at(std::uint64_t a)
{
    if ((a >= 0x10000 && a < ram.start) || (a >= 0x80000000 && a < 0x82000000))
        return "memory of the PS2's kernel";
    if (a >= 0x0F000000 && a < 0x10000000)
        return "a piece of data that is missing in the game image";
    if ((a >= 0x10000000 && a < 0x20000000) || (a >= 0xA0000000 && a < 0xC0000000))
        return "a register of the PS2's hardware";
    if (drawing_range.contains(a) || drawing_third.contains(a))
        return "outside the room for the drawing commands";
    if (stack_range.contains(a))
        return "the end of the game's stack";
    if (MEMORY_BASIC_INFORMATION info{}; mods_range.contains(a) && VirtualQuery(at<void>(a), &info, sizeof info) && info.State == MEM_COMMIT)
        return "the code or a constant of a mod";
    return "no memory of the game";
}

namespace {

std::string tell(const EXCEPTION_RECORD &e, const CONTEXT &c, Fault::Kind &kind, std::uint64_t &address)
{
    address = e.NumberParameters > 1 ? e.ExceptionInformation[1] : 0;
    if (e.ExceptionCode == EXCEPTION_ACCESS_VIOLATION || e.ExceptionCode == EXCEPTION_GUARD_PAGE) {
        if (e.ExceptionInformation[0] == 8) {
            kind = Fault::Kind::jump;
            return "jumps to " + hex(address) + ", which is not code";
        }
        kind = e.ExceptionInformation[0] ? Fault::Kind::write : Fault::Kind::read;
        const char *verb = e.ExceptionInformation[0] ? "writes to " : "reads ";
        if (address == ~0ull) { // Windows does not say which: an address beyond 48 bits, or one that is not aligned
            Instruction i;
            if (image_range.contains(c.Rip) && decode(at<const std::uint8_t>(c.Rip), i) && i.size == 16 && address_in(c, i) % 16 != 0 && address_in(c, i) >> 32 == 0)
                return "uses 16 bytes at " + hex(address_in(c, i)) + ", which is no multiple of 16";
            return "uses a memory address that is not possible";
        }
        if (null_range.contains(address))
            return verb + hex(address) + " through a null pointer";
        if ((ram.contains(address) || ram_second.contains(address) || ram_third.contains(address)) && e.ExceptionInformation[0])
            return verb + hex(address) + ", the place of its own code";
        return verb + hex(address) + ", which is " + what_is_at(address);
    }
    kind = Fault::Kind::instruction;
    address = reinterpret_cast<std::uint64_t>(e.ExceptionAddress);
    const bool in_a_mod = mods_range.contains(address);
    if (e.ExceptionCode == EXCEPTION_BREAKPOINT && (ram.contains(address) || (in_a_mod && !game->containing(static_cast<Address>(address))))) {
        kind = Fault::Kind::jump;
        if (!in_a_mod)
            address &= ~3ull; // 4 bytes behind a start lies the last byte of the jump, which can be carried out before the stop
        return "jumps to " + hex(address) + ", where no function starts";
    }
    if (e.ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO) // the original has a check there and stops as well; where it has none, the image gives what the PS2 gives
        return "divides by zero";
    if (in_a_mod && (e.ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION || e.ExceptionCode == EXCEPTION_BREAKPOINT))
        return "reaches a place where the mod stops by itself, or that its compiler held for unreachable";
    if (e.ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION) // two such places are a `break` of the original, in its sound library
        return "reaches a place where the original stops by itself, or that the compiler held for unreachable";
    return "causes the Windows exception " + hex(e.ExceptionCode);
}

void enter_interrupted(CONTEXT &c)
{
    c.Rsp -= 8;
    *at<std::uint64_t>(c.Rsp) = c.Rip;
    c.Rip = reinterpret_cast<std::uint64_t>(&ae3_interrupted);
}

void (*own_fault_handler)(const std::string &, unsigned long);

// The handler ends the program. It comes back only while another thread still says why: then this one ends alone.
void tell_own_fault(const char *text) // the stack of this thread may be used up
{
    if (!own_fault_handler)
        return;
    struct Mistake { const char *text; DWORD thread; } mistake{text, GetCurrentThreadId()};
    const auto say = [](void *m) -> DWORD { own_fault_handler(static_cast<Mistake *>(m)->text, static_cast<Mistake *>(m)->thread); return 0; };
    if (const HANDLE thread = CreateThread(nullptr, 0, say, &mistake, 0, nullptr)) {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
        ExitThread(4);
    }
}

LONG CALLBACK handle(EXCEPTION_POINTERS *exception)
{
    CONTEXT &c = *exception->ContextRecord;
    const EXCEPTION_RECORD &e = *exception->ExceptionRecord;
    if (!stack_in_use()) { // Windows code. Only a wrong access in this program itself is ours; libraries may handle theirs.
        if (e.ExceptionCode == EXCEPTION_STACK_OVERFLOW) { // without this, Windows ends the program and nobody knows why
            static constexpr char text[] = "The game has stopped: this program has used up the stack of the Windows side.\n";
            DWORD count;
            WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, sizeof text - 1, &count, nullptr);
            tell_own_fault("The game has stopped: this program has used up the stack of the Windows side.");
            TerminateProcess(GetCurrentProcess(), 4);
        }
        HMODULE module = nullptr;
        if (e.ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               static_cast<const wchar_t *>(e.ExceptionAddress), &module) && module == GetModuleHandleW(nullptr)) {
            char text[160];
            const int length = std::snprintf(text, sizeof text, "The game has stopped: this program has a mistake: its code at +0x%llX used the address 0x%llX.",
                                             static_cast<unsigned long long>(c.Rip - reinterpret_cast<std::uint64_t>(module)),
                                             static_cast<unsigned long long>(e.ExceptionInformation[1]));
            DWORD count; // at once, because all that comes behind this needs the heap, and the mistake can have damaged that
            WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, static_cast<DWORD>(length), &count, nullptr);
            std::string calls;
            if (const auto [caller, others] = place_in_game(); !caller.empty()) // a mod can be among them
                calls = " It was answering a call of " + caller + others + ". The wrong address can come from there.";
            std::fprintf(stderr, "%s\n", calls.c_str());
            std::fflush(stderr);
            tell_own_fault((text + calls).c_str());
            ExitProcess(4);
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (pending.set && c.Rip == reinterpret_cast<std::uint64_t>(&ae3_leave_game)) // interrupt_game() came while Windows was preparing this exception
        return EXCEPTION_CONTINUE_EXECUTION;
    const bool interrupted = interruption_waits.exchange(false);
    if (!interrupted && !step.running && e.ExceptionCode == EXCEPTION_SINGLE_STEP) {
        const LoopStep loop = follow_loop(c);
        if (loop == LoopStep::waits) {
            access_now = {};
            enter_interrupted(c);
        }
        c.EFlags &= loop == LoopStep::not_ours ? ~0x100u : ~0u; // left over from a loop that something else has interrupted
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    forget_loop(c);
    if (step.running) {
        if (e.ExceptionCode == EXCEPTION_SINGLE_STEP) {
            finish_step(c);
            if (!interrupted)
                return EXCEPTION_CONTINUE_EXECUTION;
        } else {
            c.Rip = step.original; // the copy failed too, for another reason: the original gets the blame
            step.running = false;
        }
    } else if (!interrupted && goes_on(c, e)) {
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (!interrupted && ae3_interrupted_entry && e.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && e.ExceptionInformation[0] != 8 &&
        is_hardware(e.ExceptionInformation[1]) && image_range.contains(c.Rip)) {
        access_now = {static_cast<Address>(e.ExceptionInformation[1] & 0x1FFFFFFF), e.ExceptionInformation[0] == 1};
        enter_interrupted(c);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    pending.set = true;
    pending.stack = stack_in_use();
    pending.registers = c;
    pending.behind_call = false;
    if (interrupted) {
        pending.kind = Fault::Kind::interrupted;
        pending.address = 0;
        pending.sentence = interruption;
    } else {
        pending.sentence = tell(e, c, pending.kind, pending.address);
    }
    c.Rip = reinterpret_cast<std::uint64_t>(&ae3_leave_game);
    c.EFlags &= ~0x500u; // no single steps, string instructions go upwards
    return EXCEPTION_CONTINUE_EXECUTION;
}

// The function of the game or of a mod whose call has this return address. Null: it is none. The call can be the last thing in a function, if what it calls
// never comes back. Then another function begins at the return address, so the one that holds the byte before counts. Nothing in front of that function is
// read: in front of the first one of a mod there is no memory.
const Function *caller_before(std::uint64_t value)
{
    if (!image_range.contains(value))
        return nullptr;
    const auto a = static_cast<Address>(value);
    const Function *const f = game->containing(a - 1);
    const Address room = f ? a - f->at : 0;
    const auto *const p = at<const std::uint8_t>(a);
    if (room >= 5 && p[-5] == 0xE8)
        return f;
    for (const int length : {2, 3, 4, 6, 7}) // call through a register or memory
        if (room >= static_cast<Address>(length) && p[-length] == 0xFF && ((p[1 - length] >> 3) & 7) == 2)
            return f;
    return nullptr;
}

// The function that the call before this place goes to. Null: through a register or memory, so nobody can tell afterwards.
const Function *called_before(Address back, const Function &caller)
{
    if (back - caller.at < 5 || *at(back - 5) != 0xE8)
        return nullptr;
    std::int32_t distance;
    std::memcpy(&distance, at(back - 4), 4);
    const Address target = back + static_cast<Address>(distance);
    return ram.contains(target) ? game->find(target) : game->containing(target);
}

std::string describe_caller(Address back)
{
    return game->describe(game->containing(back) == game->containing(back - 1) ? back : back - 1);
}

// Which function did it? After a jump the processor stands at its target, and nothing says where it came from: a function that
// ends with a jump to another one leaves no trace. What is known then is the last call: the function that was called there
// did it, or one that this function ends with a jump to. The fault gets the place, or that function as the first on its stack.
std::string culprit(const CONTEXT &c, const GameStack *stack, Fault &fault)
{
    const auto place = static_cast<Address>(c.Rip);
    if (fault.kind != Fault::Kind::jump && fault.kind != Fault::Kind::missing_piece && image_range.contains(c.Rip)) {
        fault.place = pending.behind_call ? place - 1 : place;
        return pending.behind_call ? describe_caller(place) : game->describe(place);
    }
    const auto back = stack && c.Rsp % 8 == 0 && c.Rsp >= stack->bottom && c.Rsp < stack->game_sp ? *at<const std::uint64_t>(c.Rsp) : 0;
    const Function *called = nullptr;
    if (back == reinterpret_cast<std::uint64_t>(&ae3_game_returned)) {
        called = game->containing(stack->function);
    } else if (const Function *const caller = caller_before(back)) {
        called = called_before(static_cast<Address>(back), *caller);
        if (!called) { // it called the wrong address itself, or through a pointer
            fault.place = static_cast<Address>(back) - 1;
            return describe_caller(static_cast<Address>(back));
        }
    }
    if (!called)
        return "not known";
    fault.stack.push_back({called->at, 0});
    return game->describe(called->at) + ", or one that it ends with a jump to";
}

// The return addresses on the stack. The image has no information for unwinding, so each of them counts, also one that is
// left over from a call that is finished.
std::vector<Address> calls_on_stack(std::uint64_t from, std::uint64_t to, std::size_t most)
{
    std::vector<Address> result;
    for (std::uint64_t a = from & ~7ull; a + 8 <= to && result.size() < most; a += 8)
        if (const auto value = *at<const std::uint64_t>(a); caller_before(value))
            result.push_back(static_cast<Address>(value));
    return result;
}
constexpr std::size_t calls_in_report = 24;
std::string describe_calls(const std::vector<Address> &calls)
{
    std::string result;
    for (const Address back : calls)
        result += "    " + describe_caller(back) + "\n";
    return result.empty() ? "    none\n" : result;
}

std::string registers(const CONTEXT &c)
{
    const std::pair<const char *, DWORD64> all[] = {
        {"rax", c.Rax}, {"rbx", c.Rbx}, {"rcx", c.Rcx}, {"rdx", c.Rdx}, {"rsi", c.Rsi}, {"rdi", c.Rdi}, {"rbp", c.Rbp}, {"rsp", c.Rsp},
        {"r8 ", c.R8},  {"r9 ", c.R9},  {"r10", c.R10}, {"r11", c.R11}, {"r12", c.R12}, {"r13", c.R13}, {"r14", c.R14}, {"r15", c.R15}};
    std::string result;
    char text[40];
    int column = 0;
    for (const auto &[name, value] : all) {
        std::snprintf(text, sizeof text, "    %s %016llX%s", name, value, ++column % 4 ? "" : "\n");
        result += text;
    }
    return result;
}

void end_with_report(const Fault &fault)
{
    std::fprintf(stderr, "%s", fault.report.c_str());
    std::fflush(stderr);
    ExitProcess(3);
}

} // namespace

void watch_faults(const GameMap &map)
{
    game = &map;
    // Reporting that the stack of the Windows side is used up needs some of it, too. Windows keeps a few pages for that, and where the processor has wide
    // vector registers its copy of the registers alone is larger: the program would end without a word.
    ULONG room = 0x10000;
    SetThreadStackGuarantee(&room);
    static const bool installed = [] {
        // A mistake is told in words where the program was started, never in a window in front of whatever the player is doing.
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
        commit(zeros, Access::read_write);
        commit(copy_page, Access::execute);
        return AddVectoredExceptionHandler(1, handle) != nullptr;
    }();
    if (!installed)
        ExitProcess(3);
}

void on_fault(void (*handler)(const Fault &)) { fault_handler = handler; }
void on_own_fault(void (*handler)(const std::string &, unsigned long)) { own_fault_handler = handler; }
void allow_null_pointers() { null_pointers_allowed = true; }

std::uint64_t null_use_count() { return null_count; }

std::pair<std::string, std::string> place_in_game()
{
    const GameCall *call = call_in_progress();
    if (!call || !game)
        return {};
    std::uint64_t stack = reinterpret_cast<std::uint64_t>(&call->return_address);
    std::vector<std::string> places;
    if (const Address way = call->address(); way == ae3_interrupted_entry || way == ae3_replaced_entry) { // an access to the hardware
        places.push_back(game->describe(static_cast<Address>(at<const Interrupted>(call->integers[0])->rip)));
        stack = call->integers[0] + sizeof(Interrupted);
    }
    for (const Address back : calls_on_stack(stack, reinterpret_cast<std::uint64_t>(call->game_stack), 3 - places.size()))
        places.push_back(describe_caller(back));
    std::pair<std::string, std::string> result;
    for (const std::string &place : places)
        result.first.empty() ? result.first = place : result.second += ", called by " + place;
    return result;
}

void stop_game(GameCall &call, Fault::Kind kind, const std::string &sentence)
{
    pending.set = true;
    pending.stack = call.game_stack;
    pending.registers = {};
    pending.registers.Rip = call.return_address;
    pending.behind_call = true;
    pending.registers.Rsp = reinterpret_cast<std::uint64_t>(&call.return_address);
    pending.registers.Rdi = call.integers[0];
    pending.registers.Rsi = call.integers[1];
    pending.registers.Rdx = call.integers[2];
    pending.registers.Rcx = call.integers[3];
    pending.registers.R8 = call.integers[4];
    pending.registers.R9 = call.integers[5];
    pending.kind = kind;
    pending.address = 0;
    pending.sentence = sentence;
    call.leave();
}

std::string functions_on_stack(const GameCall &call)
{
    return describe_calls(calls_on_stack(reinterpret_cast<std::uint64_t>(&call.return_address), reinterpret_cast<std::uint64_t>(call.game_stack), calls_in_report));
}

void on_hardware(Entry function) { ae3_interrupted_entry = add_entry(function); }
HardwareAccess hardware_access() { return access_now; }

void stop_interrupted(GameCall &call, Fault::Kind kind, const std::string &sentence)
{
    stop_game(call, kind, sentence);
    const auto &i = *at<const Interrupted>(call.integers[0]);
    CONTEXT &c = pending.registers;
    c.Rax = i.rax; c.Rcx = i.rcx; c.Rdx = i.rdx; c.Rbx = i.rbx; c.Rbp = i.rbp; c.Rsi = i.rsi; c.Rdi = i.rdi;
    c.R8 = i.r8; c.R9 = i.r9; c.R10 = i.r10; c.R11 = i.r11; c.R12 = i.r12; c.R13 = i.r13; c.R14 = i.r14; c.R15 = i.r15;
    c.Rip = i.rip;
    c.Rsp = call.integers[0] + sizeof(Interrupted);
    pending.behind_call = false;
}

bool interrupt_game(void *thread, std::string sentence)
{
    if (SuspendThread(thread) == static_cast<DWORD>(-1))
        return false;
    CONTEXT c;
    c.ContextFlags = CONTEXT_ALL;
    // Only in the image: elsewhere the thread could hold a lock of Windows. Nothing here may allocate for the same reason.
    const bool possible = GetThreadContext(thread, &c) && image_range.contains(c.Rip) && !pending.set;
    if (!possible && !interruption_waits) {
        interruption.swap(sentence);
        interruption_waits = true;
    } else if (possible) {
        pending.set = true;
        pending.stack = nullptr;
        for (MEMORY_BASIC_INFORMATION info{}; stack_range.contains(c.Rsp) && !pending.stack && VirtualQuery(at<void>(c.Rsp), &info, sizeof info);)
            pending.stack = at<const GameStack>(reinterpret_cast<std::uint64_t>(info.BaseAddress) + info.RegionSize - sizeof(GameStack));
        pending.registers = c;
        pending.behind_call = false;
        pending.kind = Fault::Kind::interrupted;
        pending.address = 0;
        pending.sentence.swap(sentence);
        c.Rip = reinterpret_cast<std::uint64_t>(&ae3_leave_game);
        SetThreadContext(thread, &c);
    }
    ResumeThread(thread);
    return possible;
}

void interrupt_if_wanted(GameCall &call)
{
    if (interruption_waits.exchange(false))
        stop_game(call, Fault::Kind::interrupted, interruption);
}

void forget_interruption() { interruption_waits = false; }

void report_pending_fault()
{
    if (!pending.set)
        return;
    pending.set = false;
    const CONTEXT &c = pending.registers;
    Fault fault{pending.kind, pending.address, pending.sentence, {}, 0, {}};
    const std::string place = culprit(c, pending.stack, fault);
    const auto calls = calls_on_stack(c.Rsp, pending.stack ? reinterpret_cast<std::uint64_t>(pending.stack) : c.Rsp, calls_in_report);
    for (const Address back : calls) {
        const Function *const called = called_before(back, *caller_before(back));
        fault.stack.push_back({back - 1, called ? called->address : 0});
    }
    fault.report = "The game has stopped. It " + fault.sentence + (fault.sentence.ends_with('.') ? "" : ".") + "\n  Function: " + place + "\n  Registers:\n" + registers(c) +
                   "  Functions on the stack, the last call first (a line can be left over from an earlier call):\n" + describe_calls(calls);
    if (pending.stack)
        guard_stack(*pending.stack); // only now: when a stack is full, the stack pointer lies in this page
    (fault_handler ? fault_handler : end_with_report)(fault);
}

} // namespace ae3
