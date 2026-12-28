#include "loops.h"

#include "instruction.h"
#include "memory.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <stdexcept>

namespace ae3 {

volatile std::uint64_t crossings;

namespace {

constexpr DWORD single_steps = 0x100;  // in the flags
constexpr std::uint32_t longest_loop = 4000; // instructions
// Each step is an exception. A long calculation, for example a whole stage on a slow PC, would lose milliseconds with every look into it. So the first look is a short
// one: the loops of this game that wait have a few instructions. Each further look at the same stretch goes further.
constexpr std::uint32_t first_look = 250;
constexpr LONGLONG between_looks = 20'000;   // 2 ms

HANDLE game_thread;
std::atomic<bool> watching;
std::map<Address, std::uint64_t> found;
std::uint64_t writes;
LoopCost cost;

struct {
    std::atomic<bool> active{false};
    bool has_start = false, proven = false; // proven: it is a loop, and it is interrupted at `first`
    CONTEXT start, first; // first: of all its places the one with the lowest address
    std::uint32_t steps = 0, most_steps = longest_loop;
    std::map<std::uint64_t, std::uint64_t> stack; // since the start: what has changed on the stack, and what was there
    std::uint64_t below = 0, was_below = 0;       // the place below the top of the stack before the last instruction
} loop;

void begin(std::uint32_t most_steps)
{
    loop.most_steps = most_steps;
    loop.has_start = loop.proven = false;
    loop.steps = 0;
    loop.below = 0;
    loop.active = true;
}

// A tight wait can spend most of its time at the jump into the function it polls.
// Only the plain jumps written by write_jump go straight back into the game.
// follow_loop still has to prove that the registers, stack and memory repeat.
bool can_follow(std::uint64_t pc)
{
    if (image_range.contains(pc))
        return true;
    if (!ram.contains(pc) || pc > ram.end - 5 || *at(pc) != 0xE9)
        return false;
    std::int32_t distance;
    std::memcpy(&distance, at(pc + 1), sizeof distance);
    return image_range.contains(static_cast<Address>(pc + 5) + static_cast<Address>(distance));
}

DWORD WINAPI watch(void *)
{
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    std::uint64_t seen = 0;
    int same = 0, patience = 2; // looks
    std::uint32_t steps = first_look;
    while (watching) {
        LARGE_INTEGER due;
        due.QuadPart = -between_looks;
        SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
        WaitForSingleObject(timer, INFINITE);
        const std::uint64_t now = crossings;
        same = now == seen ? same + 1 : 0;
        if (now != seen)
            patience = 2, steps = first_look;
        seen = now;
        if (same < patience || loop.active)
            continue;
        same = 0;
        patience = patience < 64 ? patience * 2 : 64; // a calculation is not asked again and again
        if (SuspendThread(game_thread) == static_cast<DWORD>(-1))
            continue;
        CONTEXT c;
        c.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(game_thread, &c) && now == crossings && can_follow(c.Rip)) {
            begin(steps);
            steps = std::min(steps * 2, longest_loop);
            cost.looks++;
            c.EFlags |= single_steps;
            SetThreadContext(game_thread, &c);
        }
        ResumeThread(game_thread);
    }
    CloseHandle(timer);
    return 0;
}

// Does this instruction change memory, other than by putting something on the stack?
bool changes_memory(const std::uint8_t *code)
{
    Instruction i;
    if (decode(code, i))
        return i.stores;
    std::uint32_t n = 0;
    bool alone = false; // lock: only for instructions that change memory
    for (; code[n] == 0x66 || code[n] == 0x67 || code[n] == 0xF0 || code[n] == 0xF2 || code[n] == 0xF3 || (code[n] & 0xF0) == 0x40; n++)
        alone |= code[n] == 0xF0;
    const std::uint8_t opcode = code[n], second = opcode == 0x0F ? code[n + 1] : 0, form = code[n + 1 + (opcode == 0x0F)];
    const bool rare = (opcode >= 0xD8 && opcode <= 0xDF) || second == 0xAE || second == 0xB0 || second == 0xC0 || second == 0xC7;
    return alone || opcode == 0xA4 || opcode == 0xA5 || opcode == 0xAA || opcode == 0xAB || // movs, stos
           (rare && form < 0xC0); // the old FPU, states of the processor, exchanges: some only read, but no loop that waits has them
}

// A call or push that puts there what is there already changes nothing. Two calls of one function with the same arguments look the same
// from inside; only the place to return to is another one.
void look_at_stack(const CONTEXT &c)
{
    if (c.Rsp == loop.below && *at<std::uint64_t>(c.Rsp) != loop.was_below)
        loop.stack.try_emplace(c.Rsp, loop.was_below);
    loop.below = c.Rsp - 8;
    loop.was_below = *at<std::uint64_t>(loop.below);
}

bool same_stack()
{
    return std::all_of(loop.stack.begin(), loop.stack.end(), [](const auto &s) { return *at<std::uint64_t>(s.first) == s.second; });
}

constexpr DWORD results = 0xCD5; // the flags that instructions leave for the next ones

int compare(const CONTEXT &a, const CONTEXT &b)
{
    if (a.Rip != b.Rip)
        return a.Rip < b.Rip ? -1 : 1;
    if (const int registers = std::memcmp(&a.Rax, &b.Rax, 16 * sizeof(DWORD64)))
        return registers;
    if (const int vectors = std::memcmp(&a.Xmm0, &b.Xmm0, 16 * sizeof(M128A)))
        return vectors;
    return static_cast<int>(a.EFlags & results) - static_cast<int>(b.EFlags & results);
}

} // namespace

void watch_loops()
{
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &game_thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    watching = true;
    HANDLE thread = CreateThread(nullptr, 0, watch, nullptr, 0, nullptr);
    if (!thread)
        throw std::runtime_error("Windows did not start a thread, error " + std::to_string(GetLastError()) + ".");
    CloseHandle(thread);
}

void stop_watching_loops() { watching = false; }

LoopStep follow_loop(CONTEXT &c)
{
    if (!loop.active)
        return LoopStep::not_ours;
    const bool in_game = image_range.contains(c.Rip) || ram.contains(c.Rip); // the second: a jump at the PS2 address of a function
    cost.steps++;
    if (!in_game || ++loop.steps > loop.most_steps || c.Rsp % 0x1000 == 0) { // the last: below it may be the end of the stack
        forget_loop(c);
        return LoopStep::go_on;
    }
    look_at_stack(c);
    if (loop.has_start && !loop.proven && compare(c, loop.start) == 0) {
        loop.proven = loop.has_start = same_stack();
        loop.steps = 0; // once more around, to the first place
    }
    if (loop.proven) {
        if (compare(c, loop.first) == 0) {
            forget_loop(c);
            found[static_cast<Address>(c.Rip)]++;
            return LoopStep::waits;
        }
        c.EFlags |= single_steps;
        return LoopStep::go_on;
    }
    if (loop.has_start && image_range.contains(c.Rip) && (!image_range.contains(loop.first.Rip) || compare(c, loop.first) < 0))
        loop.first = c;
    // The first place is only a start: an instruction that writes begins the search again behind it.
    if (!loop.has_start || loop.steps == 64 || loop.steps == 512) { // the loop may begin later than where it was found
        loop.start = loop.first = c;
        loop.has_start = true;
        loop.stack.clear();
    }
    if (changes_memory(at<const std::uint8_t>(c.Rip))) {
        loop.has_start = false;
        writes++;
    }
    c.EFlags |= single_steps;
    return LoopStep::go_on;
}

void forget_loop(CONTEXT &c)
{
    loop.active = false;
    c.EFlags &= ~single_steps;
}

void follow_again(Interrupted &registers)
{
    begin(longest_loop);
    registers.flags |= single_steps;
}

std::uint64_t writes_on_the_way() { return writes; }
LoopCost cost_of_loops() { return cost; }

std::vector<Loop> loops()
{
    std::vector<Loop> result;
    for (const auto &[place, count] : found)
        result.push_back({place, count});
    return result;
}

} // namespace ae3
