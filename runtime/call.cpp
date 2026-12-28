#include "call.h"

#include "faults.h"
#include "loops.h"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <map>
#include <stdexcept>
#include <utility>

extern "C" {
void ae3_enter_game(ae3::Registers *, ae3::GameStack *);
void ae3_leave_to_windows();
ae3::GameCall *ae3_from_game(ae3::GameCall *);
}

namespace ae3 {

static_assert(offsetof(GameStack, game_sp) == 32 && offsetof(GameStack, bottom) == 40 && offsetof(GameStack, game_mxcsr) == 52 && offsetof(GameStack, limit) == 56);
static_assert(offsetof(Registers, stack) == 176 && offsetof(Registers, left) == 200 && offsetof(Registers, leftover) == 256);
static_assert(offsetof(GameCall, rax) == 176 && offsetof(GameCall, next) == 224 && offsetof(GameCall, game_stack) == 240);
static_assert(offsetof(GameCall, mxcsr) == 256 && offsetof(GameCall, leftover) == 264 && offsetof(GameCall, slot) == 320);
static_assert(offsetof(GameCall, rbp) == 272 && offsetof(Interrupted, flags) == 120 && offsetof(Interrupted, rip) == 128);

namespace {

constexpr std::uint32_t page = 0x1000;
// All entry points call way_out, where a jump to call.S stands: that lies too far away for a direct call. The first ones are enough for a game
// without mods. The page of way_out comes next, then those that mods need as well, and behind these lie pages of faults.cpp.
constexpr std::uint32_t entry_size = 16;
constexpr Address way_out = entry_range.start + 0x4000;
constexpr Range first_entries{entry_range.start, way_out}, more_entries{way_out + page, entry_range.start + 0x20000};
constexpr std::uint32_t game_mxcsr = 0xFFC0; // truncate, denormals are zero in both directions, nothing is reported

Entry entries[(more_entries.end - entry_range.start) / entry_size]; // those of the page between them stay empty
Address next_entry = first_entries.start;
Entry watcher;                    // of nearly all watched places
std::map<Address, Entry> watchers; // of the others
Address stacks_used = stack_range.start;
GameCall *next_call; // null: the one that came in
bool given_up;       // the one that came in is not there any more
thread_local const GameCall *in_progress;

void write_code(Address where, std::uint8_t opcode, Address to)
{
    std::uint32_t distance = to - (where + 5);
    std::uint8_t code[5] = {opcode};
    std::memcpy(code + 1, &distance, 4);
    std::memcpy(at(where), code, 5);
}

void open_way_out()
{
    const Range code{way_out, way_out + page};
    commit(code, Access::read_write);
    const std::uint8_t far_jump[6] = {0xFF, 0x25, 0, 0, 0, 0}; // jmp [the 8 bytes behind it]
    std::memcpy(at(way_out), far_jump, 6);
    void (*target)() = ae3_leave_to_windows;
    std::memcpy(at(way_out + 6), &target, 8);
    protect(code, Access::execute);
}

void open_entries(Range code)
{
    commit(code, Access::read_write);
    for (Address entry = code.start; entry < code.end; entry += entry_size) {
        write_code(entry, 0xE8, way_out);
        *at(entry + return_door) = 0x50; // push rax
        write_code(entry + return_door + 1, 0xE8, way_out);
    }
    protect(code, Access::execute);
}

} // namespace

GameStack &make_stack(std::uint32_t size)
{
    size = (size + page - 1) & ~(page - 1);
    Range all{stacks_used + page, stacks_used + page + stack_reserve + stack_guard + size}; // the page before it stays closed
    if (all.end > stack_range.end)
        throw std::runtime_error("There is no room for another game stack.");
    commit(all, Access::read_write);
    stacks_used = all.end;
    // Between the description and the first frame lie zeros: a function that looks for arguments nobody passed finds these.
    GameStack *stack = new (at(all.end - sizeof(GameStack))) GameStack{};
    stack->game_sp = all.end - sizeof(GameStack) - 0x100;
    stack->bottom = all.end - size;
    stack->limit = all.start;
    stack->game_mxcsr = game_mxcsr;
    guard_stack(*stack);
    return *stack;
}

void guard_stack(const GameStack &stack)
{
    DWORD before;
    VirtualProtect(at<void>(stack.bottom - stack_guard), stack_guard, PAGE_READWRITE | PAGE_GUARD, &before);
}

Address add_entry(Entry function)
{
    if (next_entry == first_entries.start) {
        open_way_out();
        open_entries(first_entries);
    } else if (next_entry == first_entries.end) {
        open_entries(more_entries);
        next_entry = more_entries.start;
    }
    if (next_entry == more_entries.end)
        throw std::runtime_error("There are no entry points left.");
    entries[(next_entry - entry_range.start) / entry_size] = function;
    return std::exchange(next_entry, next_entry + entry_size);
}

void write_jump(Address where, Address to) { write_code(where, 0xE9, to); }

void write_watch(Address where, Entry function)
{
    if (!watcher)
        watcher = function;
    if (watcher == function)
        watchers.erase(where);
    else
        watchers[where] = function;
    write_code(where, 0xE8, way_out);
}

void continue_with(GameCall &call) { next_call = &call; }
const GameCall *call_in_progress() { return in_progress; }

Return return_of(const GameCall &call)
{
    return {call.rbx, call.rbp, call.r12, call.r13, call.r14, call.r15, reinterpret_cast<std::uint64_t>(&call.return_address) + 8, call.return_address};
}

void go_on_from(GameCall &call, const Return &where, std::uint64_t result)
{
    GameCall next = call; // the new one can lie over the old one
    next.rax = result;
    next.rbx = where.rbx;
    next.rbp = where.rbp;
    next.r12 = where.r12;
    next.r13 = where.r13;
    next.r14 = where.r14;
    next.r15 = where.r15;
    next.next = GameCall::go_back;
    next.return_address = where.place;
    auto *to = at<GameCall>(where.sp - 8 - offsetof(GameCall, return_address));
    std::memmove(static_cast<void *>(to), &next, offsetof(GameCall, stack));
    next_call = to;
    given_up = true;
}

GameCall &prepare_call(GameStack &stack, Address function, std::initializer_list<std::uint64_t> arguments, Address back)
{
    stack.game_sp = reinterpret_cast<std::uint64_t>(&stack) - 0x100;
    stack.function = function;
    // The stack pointer at the start of a function is 8 below a multiple of 16: there lies the return address.
    auto *call = new (at(stack.game_sp - sizeof(GameCall))) GameCall{};
    static_assert(offsetof(GameCall, return_address) == sizeof(GameCall) - 24 && sizeof(GameCall) % 16 == 0);
    std::copy(arguments.begin(), arguments.end(), call->integers);
    call->next = function;
    call->outer_sp = stack.game_sp;
    call->game_stack = &stack;
    call->mxcsr = game_mxcsr;
    call->return_address = back + return_door;
    return *call;
}

bool call_game(Address function, Registers &registers, GameStack &stack)
{
    registers.function = function;
    const Address outer = std::exchange(stack.function, function);
    ae3_enter_game(&registers, &stack);
    forget_interruption();
    if (registers.left)
        report_pending_fault();
    stack.function = outer;
    return !registers.left;
}

} // namespace ae3

extern "C" ae3::GameCall *ae3_from_game(ae3::GameCall *call)
{
    using namespace ae3;
    next_call = nullptr;
    given_up = false;
    crossings = crossings + 1;
    const GameStack &left = *call->game_stack;
    Address from = call->address();
    const GameCall *const outer = std::exchange(in_progress, call); // an interrupt handler of the game can lead out once more
    try { // The game's frames cannot be unwound, so an exception has to end here.
        if (entry_range.contains(from))
            entries[(from - entry_range.start) / entry_size](*call);
        else if (const auto other = watchers.find(from); other != watchers.end())
            other->second(*call);
        else
            watcher(*call);
    } catch (const std::exception &problem) {
        stop_game(*call, Fault::Kind::service, "called a function of this program that failed: " + std::string(problem.what()));
    } catch (...) {
        stop_game(*call, Fault::Kind::service, "called a function of this program that failed");
    }
    in_progress = outer;
    if (!given_up) {
        interrupt_if_wanted(*call);
        if (!next_call || next_call == call || call->next == GameCall::leave_game)
            return call;
    }
    // The Windows side is the same for all threads of the game: it waits at the same place, whichever of them goes on.
    GameStack &entered = *next_call->game_stack;
    entered.host_sp = left.host_sp;
    entered.host_base = left.host_base;
    entered.host_limit = left.host_limit;
    entered.host_bottom = left.host_bottom;
    entered.host_mxcsr = left.host_mxcsr;
    return next_call;
}
