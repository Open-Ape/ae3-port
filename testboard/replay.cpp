#include "replay.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>
#include <stdexcept>

namespace board {
namespace {

using ae3::Function;
using ae3::GameCall;

constexpr std::uint32_t page_size = 4096, ram_pages = ae3::ram.end / page_size, no_block = ~0u;
// The start code of the game gives the first thread the last 384 KB of main memory as its stack.
constexpr ae3::Range main_stack{0x01FA0000, 0x02000000};
constexpr std::uint32_t replay_stack = 0x80000;
// What registers hold that have no value: the result of a function that returns none, and everything else that nobody set
constexpr std::uint64_t no_result = 0x7E57BAD07E57BAD0, not_set = 0x7E5ABADA7E5ABADA;
// The same for memory: what lies on the stack before anybody writes there, and in an image built with --unset mark every variable
// that its source does not set
constexpr std::uint8_t unset_byte = 0x7D;
constexpr std::uint64_t unset = 0x7D7D7D7D7D7D7D7D;
// The picture interrupt (0035F464) counts how often it came, how often it went through its table of 16 functions (003F6310), and in
// the table how often it called each of them. The timer's interrupt (cbTimerHandler) counts the overflows of the timer. The second
// processor sends the state of the controller to the two halves of a buffer in turn; the last word of each half is its counter.
constexpr Address table_of_interrupts = 0x00746E40; // 16 times the address of a function and its counter
constexpr auto counters = [] {
    std::array<Counter, 21> all{{{0x00697D68, 0x0035F464}, {0x0072C604, 0x003F6310}, {0x006A2E20, 0x00440A50}, {0x00784DBC, 0}, {0x00784E3C, 0}}};
    for (std::uint32_t i = 0; i < 16; i++)
        all[5 + i] = {table_of_interrupts + 8 * i + 4, 0x003F6310};
    return all;
}();
constexpr const char *uses_no_result = "uses the result of a function that returns none", *uses_not_set = "uses an argument that nobody passed",
                     *uses_unset = "depends on a variable that nobody set";

Board *running;
ae3::Fault fault;
bool faulted;

// Which replay is running, for the thread that watches the time. A number and not only a signal: that thread can be late, and
// must not take the end of one replay for the end of the next.
std::mutex watch_lock;
std::condition_variable watch_changed;
std::uint64_t replay_number;
bool replay_runs;

void tell_watch(bool runs)
{
    {
        std::lock_guard lock(watch_lock);
        replay_runs = runs;
        replay_number += runs;
        ae3::forget_interruption();
    }
    watch_changed.notify_one();
}

std::string hex(std::uint64_t value, int digits = 8)
{
    char text[24];
    std::snprintf(text, sizeof text, "%0*llX", digits, static_cast<unsigned long long>(value));
    return text;
}

std::string hex(Quad q) { return hex(q.high, 16) + hex(q.low, 16); }

Address address_of(std::uint32_t page)
{
    return page < ram_pages ? page * page_size : ae3::scratchpad.start + (page - ram_pages) * page_size;
}

Quad quad(const ae3::Vector &v)
{
    Quad q;
    std::memcpy(&q, &v, 16);
    return q;
}

ae3::Vector vector(Quad q)
{
    ae3::Vector v;
    std::memcpy(&v, &q, 16);
    return v;
}

int width(Kind kind) // of the part of a register that counts, in bits
{
    switch (kind) {
    case Kind::i1: case Kind::i8: return 8;
    case Kind::i16: return 16;
    case Kind::i32: case Kind::pointer: case Kind::f32: return 32;
    case Kind::i64: case Kind::f64: return 64;
    case Kind::i128: case Kind::vector: return 128;
    case Kind::nothing: case Kind::other: break;
    }
    return 0;
}

Quad cut(Kind kind, Quad q)
{
    const int bits = width(kind);
    if (bits < 128)
        q.high = 0;
    if (bits < 64)
        q.low &= (1ull << bits) - 1;
    return q;
}

// How much of a register counts. With fixed places a number of 32 bits fills it, extended with its sign, and code on the other
// side may use all 64 bits.
Kind counted(Kind kind, const Signature &s, Quad here, Quad recorded)
{
    return s.fixed_places && kind == Kind::i32 && static_cast<Address>(here.low) == static_cast<Address>(recorded.low) ? Kind::i64 : kind;
}

// Two numbers that differ only in the last bits, as after another rounding
bool close(std::uint32_t a, std::uint32_t b)
{
    const std::uint32_t exponent = (a >> 23) & 0xFF;
    const std::uint32_t distance = a > b ? a - b : b - a;
    return exponent > 32 && exponent < 224 && distance <= 64;
}

// Arithmetic that the PS2 has no instructions for, and copies of structures. Here there are instructions or code inside the function for
// it, so these calls are in the recording only.
constexpr Address helpers[] = {
    0x00423DC8, 0x00423E20, 0x00423E88, 0x004240D8, 0x00424228, // dpadd, dpsub, dpmul, dpdiv, dpcmp: double
    0x004243F8, 0x00423AC8, 0x00424328, 0x00424278, 0x00424450, 0x00423B08, // dptofp, fptodp, dptoli, litodp, dptoul, fptoui
    0x00421A80, 0x00421D78, 0x00422550, 0x00422D30, 0x004233F8, // __muldi3, __divdi3, __moddi3, __udivdi3, __umoddi3
    0x0042B16C, 0x0042B320, // memcpy, memset
    0x00406270, // _sceVu0ecossin: called with registers of its own choice, so its code is part of the caller here
};

} // namespace

std::span<const Counter> counters_of_the_game() { return counters; }
std::span<const Address> helpers_of_the_game() { return helpers; }

Board::Board(const ae3::GameMap &map, const Store &store, Mode mode)
    : map_(map), store_(store), mode_(mode), stack_(ae3::make_stack(replay_stack)),
      top_here_(static_cast<Address>(stack_.game_sp)), first_page_(ae3::jump_pages(map).end / page_size),
      loaded_(ram_pages + 4, no_block)
{
    for (const auto &s : map.symbols)
        if (s.name == "ee_state")
            state_ = ae3::at(s.start);
    if (!state_)
        throw std::runtime_error("The game image has no ee_state.");
    MEMORY_BASIC_INFORMATION pages{};
    for (std::uint64_t a = ae3::image_range.start; a < ae3::image_range.end && VirtualQuery(ae3::at(a), &pages, sizeof pages); a += pages.RegionSize)
        if (pages.State == MEM_COMMIT && pages.Protect == PAGE_READWRITE)
            image_data_.push_back({static_cast<Address>(a), {ae3::at(a), ae3::at(a) + pages.RegionSize}});
    if (mode_.nearest)
        stack_.game_mxcsr &= ~0x6000u;
    ae3::on_fault([](const ae3::Fault &f) {
        fault = f;
        faulted = true;
    });
}

std::string Board::name(Address address) const
{
    const Function *f = map_.find(address);
    return hex(address) + (f && f->name != "func_" + hex(address) ? " " + f->name : "");
}

void Board::decide(Outcome::Kind kind, std::string cause, std::string detail)
{
    if (decided_)
        return;
    decided_ = true;
    if (outcome_.inlined)
        detail += ". Before that it ran " + inlined_ + ", which is not in the recording";
    outcome_.kind = kind;
    outcome_.partly = false;
    outcome_.cause = std::move(cause);
    outcome_.detail = std::move(detail);
}

void Board::decide_partly(std::string cause, std::string detail)
{
    outcome_.partly = true;
    outcome_.cause = std::move(cause);
    outcome_.detail = std::move(detail);
}

std::uint32_t Board::original(Address address) const
{
    std::uint32_t word;
    std::memcpy(&word, store_.block(recording_->pages[address / page_size]) + address % page_size, 4);
    return word;
}

Address Board::code_end(const Function &f) const
{
    const Function *next = &f + 1;
    return next < map_.functions.data() + map_.functions.size() ? next->address : f.address + 8;
}

// Is a call of this function the next one in the recording? Calls of helpers before it are passed over.
bool Board::expect(Address target)
{
    for (std::size_t i = next_; i < recording_->calls.size(); i++) {
        if (recording_->calls[i].target == target) {
            outcome_.helpers += static_cast<std::uint32_t>(i - next_);
            next_ = i;
            return true;
        }
        if (!is_helper(recording_->calls[i].target))
            break;
    }
    return false;
}

bool Board::is_helper(Address target) const
{
    return std::find(mode_.helpers.begin(), mode_.helpers.end(), target) != mode_.helpers.end();
}

bool Board::only_helpers_left() const
{
    return std::all_of(recording_->calls.begin() + static_cast<std::ptrdiff_t>(next_), recording_->calls.end(),
                       [this](const Call &c) { return is_helper(c.target); });
}

// The recorder does not see a direct jump (j) at the end of a function: the code that it leads to counts as part of the
// function, and its calls follow in the list. Is this such a function?
bool Board::jumps_to(Address target) const
{
    if (next_ < recording_->calls.size()) {
        const Address source = recording_->calls[next_].source;
        if (source >= target && source < code_end(*map_.find(target)))
            return true;
    }
    for (const Body &b : body_)
        for (Address a = b.function->address; a < b.end; a += 4)
            if (const std::uint32_t word = original(a); word >> 26 == 2 && (word & 0x03FFFFFF) << 2 == target)
                return true;
    return false;
}

// The lowest address that belongs to the stack below the function: everything there is frames, of the function and of what
// it called. For the first thread that is its whole stack. Otherwise it reaches as far down as the recording shows changes
// without a gap of 1 KB.
Address Board::frame_start(const Recording &r) const
{
    if (main_stack.contains(r.stack - 1))
        return main_stack.start;
    std::vector<std::pair<Address, Address>> used;
    auto add = [&](const std::vector<Change> &changes) {
        for (const Change &c : changes)
            if (c.start < r.stack)
                used.emplace_back(c.start, std::min(c.end(), r.stack));
    };
    Address low = r.stack;
    add(r.changes);
    for (const Call &c : r.calls) {
        add(c.changes);
        low = std::min(low, c.stack);
    }
    std::sort(used.begin(), used.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
    for (const auto &[start, end] : used) {
        if (end + 0x400 < low)
            break;
        low = std::min(low, start);
    }
    return low;
}

Board::VectorUnit Board::vector_unit(const Registers &r)
{
    // The layout is described in game/ee/ee_state.h. What a recording does not have (I, the status and MAC flags, Status) is 0.
    VectorUnit unit{};
    std::uint8_t *state = unit.data();
    std::memcpy(state, r.vector, 512);
    std::memcpy(state + 512, &r.accumulator, 16);
    std::memcpy(state + 528, r.integer, 64);
    std::memcpy(state + 592, &r.quotient, 4);
    const std::uint32_t random = static_cast<std::uint32_t>(r.random.low) & 0x7FFFFF, shift = (r.shift / 8) & 15;
    std::memcpy(state + 600, &random, 4);
    std::memcpy(state + 612, &r.clip, 4);
    std::memcpy(state + 616, &shift, 4);
    std::memcpy(state + 620, &r.fpu_accumulator, 4);
    std::memcpy(state + 624, r.lo, 16);
    std::memcpy(state + 640, r.hi, 16);
    return unit;
}

// What a callee did to the registers of the vector unit. Only what it changed: the rest is what the function itself has
// calculated so far, and a mistake in it must not be covered by the recording.
void Board::change_vector_unit(const Call &c)
{
    const VectorUnit before = vector_unit(c.before), after = vector_unit(c.after);
    for (std::size_t i = 0; i < before.size(); i += 4)
        if (std::memcmp(&before[i], &after[i], 4)) {
            std::memcpy(state_ + i, &after[i], 4);
            std::memcpy(&given_[i], &after[i], 4);
        }
}

// Nobody saves the registers of the vector unit: some functions leave a matrix there for the next one. A register that the
// function names in its source is written here as well, and has to be the same. The others were chosen by the old compiler for
// vectors in between; here they are not touched, and nobody can tell what they were meant for.
void Board::check_vector_unit()
{
    struct Part {
        std::uint32_t at, size;
        const char *name;
    };
    static constexpr Part parts[] = {{0, 512, "vf"}, {512, 16, "ACC"}, {528, 64, "vi"}, {592, 4, "Q"}, {600, 4, "R"}, {612, 4, "the clip flags"}};
    const VectorUnit recorded = vector_unit(recording_->after);
    for (const Part &part : parts)
        for (std::uint32_t i = part.at; i < part.at + part.size && !decided_; i += 16) {
            const std::uint32_t size = std::min(part.size, 16u);
            if (std::memcmp(state_ + i, &recorded[i], size) == 0)
                continue;
            Quad h, w;
            std::memcpy(&h, state_ + i, size);
            std::memcpy(&w, &recorded[i], size);
            const std::string text = part.name + (part.at ? "" : std::to_string(i / 16)) + " of the vector unit is " + hex(h) + ", the recording has " + hex(w);
            // A number of 64 bits or less that goes into such a register: above it lies chance on the console and 0 here.
            const bool half = part.at == 0 && h.low == w.low && h.high == 0;
            // With compiled callees, what the old compiler left there in the callees is missing too, so a difference proves nothing.
            if (half) {
                if (!outcome_.partly)
                    decide_partly("the original leaves something above a number in the vector unit", text);
            } else if (!run_callees_ && std::memcmp(state_ + i, &given_[i], size))
                decide(Outcome::Kind::different, reason(Kind::vector, h, w, "leaves other values in the vector unit"), text);
            else if (!outcome_.partly)
                decide_partly("the original leaves values in the vector unit that are not there here", text);
        }
}

void Board::load(const Recording &r)
{
    for (std::uint32_t p = first_page_; p < loaded_.size(); p++) {
        const std::uint32_t wanted = p < ram_pages ? r.pages[p] : r.scratch[p - ram_pages];
        if (loaded_[p] == wanted)
            continue;
        std::memcpy(ae3::at(address_of(p)), store_.block(wanted), page_size);
        loaded_[p] = wanted;
    }
    for (const Data &data : image_data_)
        std::memcpy(ae3::at(data.start), data.bytes.data(), data.bytes.size());
    given_ = vector_unit(r.before);
    std::memcpy(state_, given_.data(), given_.size());
}

bool Board::same_pointer(Address here, Address recorded)
{
    if (here == recorded)
        return true;
    if (!own_recorded(recorded) || !own_here(here))
        return false;
    outcome_.passed_locals = true;
    passed_.push_back({recorded, here});
    bool known_here = false, known_recorded = false, fits = false;
    for (const Pair &p : pairs_) {
        if (p.here == here && p.recorded == recorded)
            return true;
        fits |= recorded - p.recorded == here - p.here; // another part of the same variable, or of one that lies the same way
        known_here |= p.here == here;
        known_recorded |= p.recorded == recorded;
    }
    if (known_here && known_recorded && !fits)
        return false; // both are known, but not as the same variable
    pairs_.push_back({recorded, here});
    return true;
}

bool Board::by_interrupt(Address where, std::uint32_t here, std::uint32_t recorded) const
{
    const auto counter = std::find_if(mode_.counters.begin(), mode_.counters.end(), [where](const Counter &c) { return c.at == where; });
    if (counter == mode_.counters.end() || recorded - here >= 16)
        return false;
    // If the function that counts is the one at test or is called by it, a wrong number is its own mistake.
    const auto counts = [counter](Address function) { return function == counter->by; };
    return !counts(recording_->function) && std::none_of(recording_->calls.begin(), recording_->calls.end(), [&](const Call &c) { return counts(c.target); });
}

const Board::Pair *Board::variable(Address recorded) const // the one that an address of the recording belongs to
{
    const Pair *best = nullptr;
    for (const Pair &p : pairs_)
        if (p.recorded <= recorded && (!best || p.recorded >= best->recorded))
            best = &p;
    return best;
}

Address Board::here_from(Address recorded) const
{
    const Pair *pair = variable(recorded);
    return pair ? pair->here + (recorded - pair->recorded) : 0;
}

bool Board::same(Kind kind, Quad here, Quad recorded)
{
    here = cut(kind, here);
    recorded = cut(kind, recorded);
    if (here.low == recorded.low && here.high == recorded.high)
        return true;
    return (kind == Kind::pointer || kind == Kind::i32) &&
           same_pointer(static_cast<Address>(here.low), static_cast<Address>(recorded.low));
}

// Why do two values differ? Names the patterns that point to one place in the way from the source to here.
std::string Board::reason(Kind kind, Quad here, Quad recorded, const char *otherwise) const
{
    const auto h = static_cast<std::uint32_t>(here.low), r = static_cast<std::uint32_t>(recorded.low);
    std::uint32_t words_here[4], words_recorded[4];
    std::memcpy(words_here, &here, 16);
    std::memcpy(words_recorded, &recorded, 16);
    bool rounded = kind == Kind::f32 || kind == Kind::vector || kind == Kind::i128;
    for (int i = 0; i < width(kind) / 32; i++)
        rounded = rounded && (words_here[i] == words_recorded[i] || close(words_here[i], words_recorded[i]));
    if (rounded)
        return "a float differs in the last bits";
    for (int i = 0; i < width(kind) / 32; i++) // one lane of a vector is enough
        if (words_here[i] != words_recorded[i] && words_here[i] == static_cast<std::uint32_t>(unset))
            return uses_unset;
    for (const auto &[pattern, cause] : {std::pair(no_result, uses_no_result), std::pair(not_set, uses_not_set), std::pair(unset, uses_unset)}) {
        const auto p32 = static_cast<std::uint32_t>(pattern), low16 = p32 & 0xFFFF, low8 = p32 & 0xFF;
        if (here.low == cut(kind, {pattern, pattern}).low || (width(kind) == 128 && (here.high == pattern || here.low == pattern)) ||
            (kind != Kind::f32 && (h == p32 || h == low16 || h == (low16 | 0xFFFF0000) || h == low8 || h == (low8 | 0xFFFFFF00))))
            return cause;
    }
    if (width(kind) <= 32 && kind != Kind::f32 && h != r) {
        for (const std::uint32_t part : {h & 0xFF, h & 0xFFFF}) // a narrow result, extended with zeros or with its sign
            if (h == part || h == static_cast<std::uint32_t>(static_cast<std::int8_t>(h)) || h == static_cast<std::uint32_t>(static_cast<std::int16_t>(h))) {
                if (h > 0xF && (part == (r & 0xFF) || (h > 0xFF && part == (r & 0xFFFF))))
                    return "loses the upper half of a register";
            }
    }
    if (width(kind) < 32 || kind == Kind::f32)
        return otherwise;
    if (ae3::image_range.contains(h) && ae3::ram.contains(r))
        return "uses data of the image instead of the game's own";
    if (width(kind) > 32 && h == r)
        return "loses the upper half of a register";
    if (other_place_)
        return "passes a structure at another place";
    if (r >= low_recorded_ && r < recording_->stack && kind != Kind::i64)
        return "a structure is not passed as the address of a copy";
    return otherwise;
}

void Board::check_arguments(const GameCall &call, const Call &c, const Signature &s, const Function &callee)
{
    for (std::size_t i = 0; i < s.arguments.size(); i++) {
        const Argument &a = s.arguments[i];
        if (!a.used || a.ps2 >= Argument::on_stack) // on the stack: in the frame of the caller, which is not in the recording at this
            continue;                               // moment. The compiled callee uses it, and what it does is compared
        Quad here{}, recorded = c.before.general[a.ps2 & 31];
        if (a.kind == Kind::f32)
            recorded = {c.before.real[a.ps2 & 31], 0};
        if (a.row == Argument::Row::real)
            here = quad(call.vectors[a.number]);
        else if (s.fixed_places)
            here = {a.number < 6 ? call.integers[a.number] : call.stack[a.number - 6], quad(call.vectors[a.number]).high};
        else {
            const std::uint64_t *from = a.row == Argument::Row::whole ? call.integers + a.number : call.stack + a.number;
            here.low = from[0];
            if (width(a.kind) == 128)
                here.high = from[1];
        }
        const Kind kind = counted(a.kind, s, here, recorded);
        if (same(kind, here, recorded))
            continue;
        const auto h32 = static_cast<Address>(here.low), r32 = static_cast<Address>(recorded.low);
        if (kind != Kind::f32 && width(kind) <= 64 && (own_here(h32) || own_recorded(r32)) && h32 && r32) {
            // Two compilers put structures together at different places: in x = f() one lets f write to x at once, the other to a place on
            // the stack and copies it; one passes the address of a copy, the other that of the original; and variables that are not
            // alive at the same time share a place. That is right if the content is, and the compiled callee uses the content.
            if (own_here(h32) != own_recorded(r32)) {
                other_place_ = true;
                elsewhere_.push_back({r32, h32});
            }
            outcome_.passed_locals = true;
            if (run_callees_)
                continue;
        }
        const Quad h = cut(kind, here), w = cut(kind, recorded);
        const int digits = std::min(width(kind) / 4, 16);
        bool other_row = false; // is the value there, but in the registers for the other kind of 128-bit types?
        for (int n = 0; n < 8 && width(kind) == 128 && !s.fixed_places; n++) {
            const Quad found = a.row == Argument::Row::real ? Quad{call.integers[std::min(n, 4)], call.integers[std::min(n, 4) + 1]} : quad(call.vectors[n]);
            other_row |= found.low == w.low && found.high == w.high && (w.low || w.high);
        }
        return decide(Outcome::Kind::different, other_row ? "a 128-bit value is in the wrong kind of register" : reason(kind, h, w, "passes another argument"),
                      "argument " + std::to_string(i + 1) + " of call " + std::to_string(next_ + 1) + ", to " + name(callee.address) +
                          ", is " + (width(kind) == 128 ? hex(h) : hex(h.low, digits)) + ", the recording has " +
                          (width(kind) == 128 ? hex(w) : hex(w.low, digits)));
    }
}

// What follows the named arguments of a function like printf. Its last named argument is the text that says how many there are.
void Board::check_variable_arguments(const GameCall &call, const Call &c, const Signature &s)
{
    const Argument last = s.arguments.empty() ? Argument{} : s.arguments.back();
    const auto format = static_cast<Address>(c.before.general[last.ps2 & 31].low);
    if (last.kind != (s.fixed_places ? Kind::i32 : Kind::pointer) || last.row != Argument::Row::whole || format < first_page_ * page_size ||
        format >= ae3::ram.end)
        return run_callees_ ? void() : decide(Outcome::Kind::not_run, "calls a function whose type is not understood", name(c.target) + " has variable arguments");
    std::size_t whole = last.number + 1u, real = 0, stack = 0, ps2 = last.ps2 + 1u, number = 0;
    for (const auto *p = ae3::at<const char>(format); *p; p++) {
        if (*p != '%' || *++p == '%')
            continue;
        const auto compare = [&](Kind kind) {
            Quad here{}, recorded{};
            if (kind == Kind::f64 && !s.fixed_places)
                here = quad(call.vectors[std::min<std::size_t>(real++, 7)]);
            else
                here.low = whole < 6 ? call.integers[whole++] : call.stack[stack++];
            if (ps2 > 11) // the rest lies in the caller's frame, which is not in the recording
                return run_callees_ ? void() : decide(Outcome::Kind::not_run, "calls a function whose type is not understood", name(c.target) + " gets arguments on the stack");
            recorded = c.before.general[ps2++];
            number++;
            if (!same(kind, here, recorded))
                decide(Outcome::Kind::different, reason(kind, cut(kind, here), cut(kind, recorded), "passes another argument"),
                       "variable argument " + std::to_string(number) + " of call " + std::to_string(next_ + 1) + ", to " + name(c.target) + ", is " +
                           hex(cut(kind, here).low) + ", the recording has " + hex(cut(kind, recorded).low));
        };
        for (; *p && !std::isalpha(static_cast<unsigned char>(*p)) && *p != '[' && !decided_; p++)
            if (*p == '*')
                compare(Kind::i32);
        bool is_long = false; // 64 bits on the PS2
        for (; *p == 'l' || *p == 'h'; p++)
            is_long = *p == 'l';
        if (decided_ || !*p)
            return;
        compare(scans(c.target) ? Kind::i32 : std::strchr("eEfgG", *p) ? Kind::f64 : is_long ? Kind::i64 : Kind::i32);
        if (decided_)
            return;
    }
}

bool Board::scans(Address target) const // like scanf: everything that follows is an address
{
    const Function *f = map_.find(target);
    return f && f->name.find("scanf") != std::string::npos;
}

// The function's own frame as the recording knows it: what lay there before, what callees changed so far, and the end.
void Board::start_frame(const Recording &r)
{
    frame_low_ = r.stack;
    for (const Call &c : r.calls)
        frame_low_ = std::min(frame_low_, std::max(c.stack, frame_start_));
    frame_now_.resize(r.stack - frame_low_);
    for (Address a = frame_low_; a < r.stack; a++)
        frame_now_[a - frame_low_] = store_.block(r.pages[a / page_size])[a % page_size];
    frame_end_ = frame_now_;
    for (const Change &c : r.changes)
        for (Address a = std::max(c.start, frame_low_); a < std::min(c.end(), r.stack); a++)
            frame_end_[a - frame_low_] = c.bytes[a - c.start];
}

// What a callee wrote into variables of the function. The recording has only the bytes that changed. If a pointer was stored
// where half of it was there already, by chance, from an earlier call, half of it is missing: here nothing was there. The end
// of the function shows such words whole.
void Board::fill_variables(const Call &c)
{
    struct Extent {
        const Pair *pair;
        Address low, high;
    };
    std::vector<Extent> extents;
    std::set<Address> changed;
    for (const Change &change : c.changes)
        for (Address a = std::max(change.start, c.stack); a < std::min(change.end(), recording_->stack); a++) {
            const Pair *pair = variable(a);
            if (!pair)
                return decide(Outcome::Kind::not_run, "a callee writes into a variable whose place is not known",
                              name(c.target) + " writes to " + hex(a) + " in the frame of its caller");
            const std::uint8_t byte = change.bytes[a - change.start];
            *ae3::at(pair->here + (a - pair->recorded)) = byte;
            frame_now_[a - frame_low_] = byte;
            changed.insert(a);
            if (extents.empty() || extents.back().pair != pair)
                extents.push_back({pair, a, a});
            extents.back().high = a;
        }
    for (const Extent &e : extents)
        for (Address w = e.low & ~3u; w <= e.high; w += 4) {
            bool touched = false, whole = true;
            for (Address a = w; a < w + 4; a++) {
                const bool same_byte = frame_now_[a - frame_low_] == frame_end_[a - frame_low_];
                touched |= changed.contains(a);
                whole &= same_byte || !changed.contains(a);
            }
            for (Address a = w; a < w + 4; a++) // an untouched word is known if it is at the end what it was before
                if (a >= e.pair->recorded && !changed.contains(a) &&
                    (touched ? whole : std::memcmp(&frame_now_[w - frame_low_], &frame_end_[w - frame_low_], 4) == 0))
                    *ae3::at(e.pair->here + (a - e.pair->recorded)) = frame_end_[a - frame_low_];
        }
    // What nobody has written here lies there as the recording has it: left by a function before, or written by this callee, which
    // the recorder does not see if it is the same. A variable ends where the next one begins, or somewhere before: run() tries sizes.
    for (const Pair &p : passed_) {
        Address end = p.recorded + variable_size_;
        for (const Extent &e : extents)
            if (e.pair->recorded == p.recorded)
                end = std::max(end, e.high + 1);
        for (const Pair &other : pairs_)
            if (other.recorded > p.recorded)
                end = std::min(end, other.recorded);
        end = std::min(end, recording_->stack);
        for (Address w = p.recorded & ~3u; w < end; w += 4) {
            std::uint8_t *here = ae3::at(p.here - (p.recorded - w));
            std::uint32_t word;
            std::memcpy(&word, here, 4);
            const bool touched = changed.contains(w) || changed.contains(w + 1) || changed.contains(w + 2) || changed.contains(w + 3);
            const bool nobody = word == static_cast<std::uint32_t>(unset) || word == static_cast<std::uint32_t>(not_set);
            for (Address a = std::max(w, p.recorded); a < w + 4 && a < end; a++)
                if (nobody || (touched && !changed.contains(a) && here[a - w] == unset_byte))
                    here[a - w] = frame_now_[a - frame_low_];
        }
    }
    for (const Pair &p : passed_) { // and a pointer or number that was there before as a whole: nothing changed, so nothing is recorded
        std::uint32_t now, end, here;
        if (p.recorded % 4 || p.recorded < frame_low_ || p.recorded + 4 > recording_->stack)
            continue;
        std::memcpy(&now, &frame_now_[p.recorded - frame_low_], 4);
        std::memcpy(&end, &frame_end_[p.recorded - frame_low_], 4);
        std::memcpy(&here, ae3::at(p.here), 4);
        if (here == 0 && now == end)
            std::memcpy(ae3::at(p.here), &now, 4);
    }
    for (const Extent &e : extents) // addresses of variables that were stored in variables
        for (Address w = std::max(e.low & ~3u, e.pair->recorded); w <= e.high; w += 4) {
            auto *word = ae3::at<Address>(e.pair->here + (w - e.pair->recorded));
            if (*word >= c.stack && *word < recording_->stack && here_from(*word))
                *word = here_from(*word);
        }
}

// The memory that the callee changed. Its own frame is not needed.
void Board::apply(const Call &c)
{
    fill_variables(c);
    for (const Change &change : c.changes) {
        for (Address a = change.start; a < change.end() && !decided_;) {
            Address end = change.end();
            if (a >= frame_start_ && a < recording_->stack) {
                a = std::min(end, recording_->stack);
                continue;
            }
            if (a < frame_start_)
                end = std::min(end, frame_start_);
            // Below the first page lie the kernel's memory and the code; neither exists here.
            if (ae3::scratchpad.contains(a) || (a >= first_page_ * page_size && a < ae3::ram.end))
                std::memcpy(ae3::at(a), change.bytes.data() + (a - change.start), end - a);
            for (Address w = (a + 3) & ~3u; w + 4 <= end && w >= first_page_ * page_size; w += 4) { // addresses of variables
                const Address value = *ae3::at<Address>(w);
                if (value >= c.stack && value < recording_->stack && here_from(value))
                    *ae3::at<Address>(w) = here_from(value);
            }
            a = end;
        }
    }
}

void Board::answer(GameCall &call, const Call &c, const Signature &s)
{
    apply(c);
    change_vector_unit(c);
    const Quad v0 = c.after.general[2];
    call.rax = no_result;
    call.xmm0 = vector({no_result, no_result});
    call.rdx = call.leftover = not_set;
    call.xmm1 = vector({not_set, not_set});
    switch (s.result) {
    case Kind::nothing: case Kind::other:
        if (s.leaves) { // the compiled function hands on what its last call has left, and so did the original
            call.rax = v0.low;
            call.xmm0 = vector({c.after.real[0], v0.high});
        }
        break;
    case Kind::f32: call.xmm0 = vector({c.after.real[0], s.fixed_places ? not_set : 0}); break;
    case Kind::f64: case Kind::vector: call.xmm0 = vector(v0); break;
    default:
        call.rax = v0.low;
        if (s.result == Kind::i128) {
            call.rdx = s.fixed_places ? not_set : v0.high;
            call.xmm0 = vector({not_set, v0.high});
        }
        if (s.result == Kind::pointer || s.result == Kind::i32)
            if (const auto address = static_cast<Address>(v0.low); address >= c.stack && address < recording_->stack && here_from(address))
                call.rax = here_from(address);
    }
}

// A structure that lies at another place here than in the recording: after the call the content has to be the same. Known of it are
// the bytes that the callee has changed, and in the game's memory also the rest; there the first word stands for it.
void Board::check_elsewhere(const Call &c, const Function &callee)
{
    for (const Pair &p : elsewhere_) {
        std::map<Address, std::uint8_t> known;
        if (!own_recorded(p.recorded))
            for (Address a = p.recorded; a < p.recorded + 4 && a >= first_page_ * page_size && a < ae3::ram.end; a++)
                known[a] = *ae3::at(a);
        for (const Change &change : c.changes)
            for (Address a = std::max(change.start, p.recorded); a < std::min(change.end(), p.recorded + 256); a++)
                known[a] = change.bytes[a - change.start];
        for (const auto &[a, byte] : known) {
            const Address there = a & ~3u, here = p.here + (there - p.recorded);
            if (*ae3::at(p.here + (a - p.recorded)) == byte)
                continue;
            std::uint32_t h, e = 0;
            std::memcpy(&h, ae3::at(here), 4);
            for (Address b = there; b < there + 4; b++)
                e |= std::uint32_t{known.contains(b) ? known[b] : *ae3::at(p.here + (b - p.recorded))} << 8 * (b - there);
            if (!same_pointer(h, e))
                return decide(Outcome::Kind::different, "passes another argument", "after the call of " + name(callee.address) + ", " +
                              hex(p.here) + " holds " + hex(h) + ", and " + hex(p.recorded) + " in the recording " + hex(e));
        }
    }
}

// Runs the compiled callee and checks that it does what the recording says: its result, and the memory outside of the stack.
void Board::run_callee(GameCall &call, const Call &c, const Signature &s, const Function &callee)
{
    ae3::Registers registers;
    std::copy(std::begin(call.integers), std::end(call.integers), registers.integers);
    std::copy(std::begin(call.vectors), std::end(call.vectors), registers.vectors);
    registers.stack = call.stack;
    const auto above = (top_here_ - reinterpret_cast<std::uint64_t>(call.stack)) / 8; // a function like printf takes what is there
    registers.stack_count = std::min<std::uint64_t>(above, s.variable ? 40 : 2 + s.ps2_stack);
    in_callee_ = true;
    const bool returned = ae3::call_game(callee.at, registers, *call.game_stack);
    in_callee_ = false;
    if (!returned)
        return call.leave();
    call.rax = registers.rax;
    call.rdx = registers.rdx;
    call.xmm0 = registers.xmm0;
    call.xmm1 = registers.xmm1;

    Quad here{registers.rax, quad(registers.xmm0).high}, recorded = c.after.general[2];
    if (s.result == Kind::f32) {
        here = quad(registers.xmm0);
        recorded = {c.after.real[0], 0};
    }
    if (other_place_)
        return check_elsewhere(c, callee);
    if (s.fixed_places && s.result != Kind::nothing && !same(counted(s.result, s, here, recorded), here, recorded))
        return decide(Outcome::Kind::different, "a compiled callee gives another result",
                      name(callee.address) + " returns " + hex(cut(s.result, here)) + ", the recording has " + hex(cut(s.result, recorded)));
    for (const Change &change : c.changes)
        for (Address w = (change.start + 3) & ~3u; w + 4 <= change.end() && !decided_; w += 4) {
            if ((w >= frame_start_ && w < recording_->stack) || !(ae3::scratchpad.contains(w) || (w >= first_page_ * page_size && w < ae3::ram.end)))
                continue;
            std::uint32_t h, e;
            std::memcpy(&h, ae3::at(w), 4);
            std::memcpy(&e, change.bytes.data() + (w - change.start), 4);
            if (h != e && !same_pointer(h, e) && !by_interrupt(w, h, e))
                decide(Outcome::Kind::different, "a compiled callee leaves other values in memory",
                       name(callee.address) + " leaves " + hex(h) + " at " + hex(w) + ", the recording has " + hex(e));
        }
}

void Board::called(GameCall &call)
{
    const Address target = call.address();
    const Function &callee = *map_.find(target);
    if (in_callee_) { // what a compiled callee calls is not in the recording
        call.next = callee.at;
        return;
    }
    const auto slot = reinterpret_cast<std::uint64_t>(&call.return_address);
    if (!expect(target)) {
        // Either the original goes on there with a jump, or it has the code of this function inside, or the call is wrong. In the
        // first two cases everything that follows is the same as in the recording; that is how the third one shows.
        if (callee.type.empty() || body_.size() == 1000) {
            decide(Outcome::Kind::different, "makes a call that the recording does not have", "calls " + name(target));
            return call.leave();
        }
        const bool inside = std::any_of(body_.begin(), body_.end(), [&](const Body &b) { return b.function == &callee; });
        if (!inside && !jumps_to(target) && !outcome_.inlined++)
            inlined_ = name(target);
        if (!inside)
            body_.push_back({&callee, code_end(callee)});
        call.next = callee.at;
        return;
    }
    const Call &c = recording_->calls[next_];
    low_here_ = static_cast<Address>(slot) + 8;
    low_recorded_ = c.stack;
    passed_.clear();
    other_place_ = false;
    elsewhere_.clear();
    const auto [found, added] = signatures_.try_emplace(target);
    if (added)
        found->second = read_signature(callee);
    const Signature &s = found->second;
    if (!s.understood)
        decide(Outcome::Kind::not_run, "calls a function whose type is not understood", name(target) + " is " + callee.type);
    if (s.ps2_stack && !run_callees_) // they lie in the frame of the function, and the recording does not have it at this moment
        decide(Outcome::Kind::not_run, "calls a function with arguments on the stack", name(target) + " is " + callee.type);
    if (!decided_)
        check_arguments(call, c, s, callee);
    if (!decided_ && s.variable)
        check_variable_arguments(call, c, s);
    if (!decided_) {
        next_++;
        outcome_.calls++;
        if (run_callees_)
            run_callee(call, c, s, callee);
        else
            answer(call, c, s);
    }
    if (decided_)
        call.leave();
}

void Board::called_by_game(GameCall &call) { running->called(call); }

void Board::take_fault()
{
    const std::uint64_t a = fault.address;
    const bool memory = fault.kind == ae3::Fault::Kind::read || fault.kind == ae3::Fault::Kind::write;
    std::string where = fault.report.substr(fault.report.find("Function: "));
    where = where.substr(0, where.find('\n'));
    if (fault.kind == ae3::Fault::Kind::interrupted) // which instruction of an endless loop it was is chance
        where = where.substr(0, where.rfind(" +0x"));
    const std::string detail = "It " + fault.sentence + ". " + where;
    if (fault.kind == ae3::Fault::Kind::missing_piece)
        decide(Outcome::Kind::not_run, "needs a missing piece", detail);
    else if (fault.kind == ae3::Fault::Kind::interrupted)
        decide(Outcome::Kind::not_run, "does not end", detail);
    else if (fault.kind == ae3::Fault::Kind::service) // this is called(): the board itself has failed, not the game
        decide(Outcome::Kind::not_run, "stops the test board", detail);
    else if (const std::string_view place = memory ? ae3::what_is_at(a) : ""; place.starts_with("a ") || place.starts_with("memory of"))
        decide(Outcome::Kind::not_run, "needs " + std::string(place), detail);
    else if (memory && a >> 16 == (no_result & 0xFFFFFFFF) >> 16)
        decide(Outcome::Kind::different, uses_no_result, detail);
    else if (memory && a >> 16 == (not_set & 0xFFFFFFFF) >> 16)
        decide(Outcome::Kind::different, uses_not_set, detail);
    else if (memory && a >> 16 == (unset & 0xFFFFFFFF) >> 16)
        decide(Outcome::Kind::different, uses_unset, detail);
    else
        decide(Outcome::Kind::different, memory ? "uses a wrong address" : fault.kind == ae3::Fault::Kind::jump ? "jumps to a wrong address"
                                                                                                                : "stops",
               detail);
}

void Board::check_result(const ae3::Registers &registers, const Signature &s)
{
    const Registers &after = recording_->after;
    Quad here{registers.rax, registers.rdx}, recorded = after.general[2];
    if (s.result == Kind::nothing)
        return;
    if (s.result == Kind::f32)
        recorded = {after.real[0], 0};
    if (s.result == Kind::f32 || s.result == Kind::f64 || s.result == Kind::vector)
        here = quad(registers.xmm0);
    else if (s.fixed_places)
        here.high = quad(registers.xmm0).high;
    const Kind kind = counted(s.result, s, here, recorded);
    if (same(kind, here, recorded))
        return;
    here = cut(kind, here);
    recorded = cut(kind, recorded);
    const int bits = width(kind);
    decide(Outcome::Kind::different, reason(kind, here, recorded, "returns another value"),
           "returns " + (bits == 128 ? hex(here) : hex(here.low, bits / 4)) + ", the recording has " +
               (bits == 128 ? hex(recorded) : hex(recorded.low, bits / 4)));
}

// Variables of the image are not the game's: the original has written to its own memory instead, and other functions look there.
void Board::check_image()
{
    for (const Data &data : image_data_)
        for (std::size_t i = 0; i < data.bytes.size() && !decided_; i++) {
            const Address a = data.start + static_cast<Address>(i);
            if (*ae3::at(a) == data.bytes[i] || (ae3::at(a) >= state_ && ae3::at(a) < state_ + given_.size()))
                continue;
            std::string which = hex(a);
            for (const auto &s : map_.symbols)
                if (s.start <= a && a < s.start + s.size)
                    which = s.name;
            decide(Outcome::Kind::different, "writes to a variable of the image instead of the game's own", "It changes " + which);
        }
}

// Below the game lies the kernel's memory, which does not exist here. What callees did there cannot matter to the function.
void Board::check_kernel()
{
    for (const Change &c : recording_->changes)
        for (Address a = c.start; a < std::min(c.end(), ae3::ram.start) && !decided_; a++) {
            const bool frame = a >= frame_start_ && a < recording_->stack;
            const std::uint8_t before = store_.block(recording_->pages[a / page_size])[a % page_size];
            const auto changes_it = [a](const Change &change) { return a >= change.start && a < change.end(); };
            const auto in_callee = [&](const Call &call) { return std::any_of(call.changes.begin(), call.changes.end(), changes_it); };
            if (!frame && before != c.bytes[a - c.start] && std::none_of(recording_->calls.begin(), recording_->calls.end(), in_callee))
                decide(Outcome::Kind::not_run, "changes memory of the PS2's kernel",
                       "The recording changes " + hex(a) + ", which does not exist here");
        }
}

// Compares all memory with the recording and notes which pages have to be loaded again.
void Board::check_memory()
{
    const Recording &r = *recording_;
    std::map<std::uint32_t, std::vector<std::uint8_t>> changed; // pages as they should be at the end
    for (const Change &c : r.changes)
        for (Address a = c.start; a < c.end(); a++) {
            const std::uint32_t p = ae3::scratchpad.contains(a) ? ram_pages + (a - ae3::scratchpad.start) / page_size : a / page_size;
            if (p < first_page_ || p >= loaded_.size() || (a >= frame_start_ && a < r.stack))
                continue;
            auto [page, added] = changed.try_emplace(p);
            if (added) {
                const std::uint8_t *before = store_.block(p < ram_pages ? r.pages[p] : r.scratch[p - ram_pages]);
                page->second.assign(before, before + page_size);
            }
            page->second[a % page_size] = c.bytes[a - c.start];
        }
    low_here_ = static_cast<Address>(stack_.bottom);
    low_recorded_ = frame_start_;
    std::uint32_t words = 0, rounded = 0, left_over = 0, marked = 0;
    Quad first_here, first_recorded;
    // What lay on the stack near the function: where a structure has gaps, the original copies such leftovers with it.
    std::set<std::uint32_t> leftovers;
    for (Address a = std::max(frame_start_, r.stack - page_size) & ~3u; a < r.stack && a >= first_page_ * page_size; a += 4)
        leftovers.insert(original(a));
    for (const Change &c : r.changes)
        for (Address a = (c.start + 3) & ~3u; a >= frame_start_ && a < r.stack && a + 4 <= c.end(); a += 4) {
            std::uint32_t w;
            std::memcpy(&w, c.bytes.data() + (a - c.start), 4);
            leftovers.insert(w);
        }
    std::string first;
    for (std::uint32_t p = first_page_; p < loaded_.size(); p++) {
        auto page = changed.find(p);
        const std::uint8_t *expected = page != changed.end() ? page->second.data() : store_.block(p < ram_pages ? r.pages[p] : r.scratch[p - ram_pages]);
        const auto *here = ae3::at<const std::uint8_t>(address_of(p));
        const bool equal = std::memcmp(here, expected, page_size) == 0;
        if (!equal || page != changed.end())
            loaded_[p] = no_block;
        if (equal || decided_)
            continue;
        for (std::uint32_t o = 0; o < page_size; o += 4) {
            std::uint32_t h, e;
            std::memcpy(&h, here + o, 4);
            std::memcpy(&e, expected + o, 4);
            if (h == e || same_pointer(h, e) || by_interrupt(address_of(p) + o, h, e))
                continue;
            const bool mark = h == static_cast<std::uint32_t>(unset);
            marked += mark;
            if (!words++ || (marked == words - 1 && !mark)) { // the first one that is no mark says more
                first_here = {h, 0};
                first_recorded = {e, 0};
                first = "memory at " + hex(address_of(p) + o) + " is " + hex(h) + ", the recording has " + hex(e);
            }
            rounded += close(h, e);
            std::uint32_t before;
            std::memcpy(&before, store_.block(p < ram_pages ? r.pages[p] : r.scratch[p - ram_pages]) + o, 4);
            left_over += h == before && leftovers.contains(e);
        }
    }
    if (words)
        decide(Outcome::Kind::different, rounded == words ? "a float differs in the last bits"
                                         : marked == words ? uses_unset
                                         : left_over == words ? "the original stores what was left on its stack" : reason(Kind::i32, first_here, first_recorded, "leaves other values in memory"),
               first + (words > 1 ? "; " + std::to_string(words) + " words differ" : ""));
}

// Every register goes to its fixed place, whether the function wants it or not: it may hand on more than it says.
void Board::fill_places(const Recording &r, const Signature &s, ae3::Registers &registers, std::uint64_t *stack) const
{
    for (std::uint32_t i = 0; i < 8; i++) {
        const Quad value = r.before.general[4 + i];
        (i < 6 ? registers.integers[i] : stack[i - 6]) = value.low;
        registers.vectors[i] = vector({r.before.real[12 + i], value.high});
    }
    for (std::uint32_t i = 0; i < s.ps2_stack; i++)
        std::memcpy(&stack[2 + i], ae3::at(r.stack + 8 * i), 8);
    registers.stack_count = 2 + s.ps2_stack;
}

void Board::fill_by_type(const Recording &r, const Signature &s, ae3::Registers &registers, std::uint64_t *stack) const
{
    for (std::uint64_t &r64 : registers.integers)
        r64 = not_set;
    for (ae3::Vector &v : registers.vectors)
        v = vector({not_set, not_set});
    for (const Argument &a : s.arguments) {
        Quad value{};
        if (a.ps2 >= Argument::on_stack)
            std::memcpy(&value.low, ae3::at(r.stack + 8 * (a.ps2 - Argument::on_stack)), 8);
        else
            value = a.kind == Kind::f32 ? Quad{r.before.real[a.ps2], 0} : r.before.general[a.ps2];
        const Quad v = cut(a.kind, value);
        if (a.row == Argument::Row::real) {
            registers.vectors[a.number] = vector(v);
            continue;
        }
        std::uint64_t *to = a.row == Argument::Row::whole ? registers.integers + a.number : stack + a.number;
        to[0] = v.low;
        if (width(a.kind) == 128)
            to[1] = v.high;
    }
    // Narrow numbers arrive extended to 32 bits, as the caller has to do it. The PS2 register holds them that way.
    for (const Argument &a : s.arguments)
        if (a.row == Argument::Row::whole && width(a.kind) < 32)
            registers.integers[a.number] = static_cast<std::uint32_t>(r.before.general[a.ps2 & 31].low);
    registers.stack_count = s.stack_words;
    if (s.variable) { // the rest of the PS2's registers, as whole numbers; a double among them would be missed, not hidden
        std::size_t whole = 0, ps2 = 4;
        for (const Argument &a : s.arguments)
            if (a.kind != Kind::f32) {
                ps2 = a.ps2 + 1u;
                whole += a.row == Argument::Row::whole ? (a.kind == Kind::i128 ? 2 : 1) : 0;
            }
        for (; ps2 < 12; ps2++)
            if (whole < 6)
                registers.integers[whole++] = r.before.general[ps2].low;
            else if (registers.stack_count < 8)
                stack[registers.stack_count++] = r.before.general[ps2].low;
    }
}

Outcome Board::run(const Recording &r)
{
    run_callees_ = mode_.run_callees;
    variable_size_ = 64;
    Outcome first = replay(r);
    for (const std::uint32_t size : {32u, 128u}) { // what the recording lacks can only be tried: one size has to lead to its end
        if (first.kind != Outcome::Kind::different || !first.passed_locals || run_callees_)
            break;
        variable_size_ = size;
        if (const Outcome other = replay(r); other.kind == Outcome::Kind::same)
            first = other;
    }
    // Arguments on the stack are not in the recording either. The compiled callee uses them.
    const bool stack = first.kind == Outcome::Kind::not_run && first.cause.starts_with("calls a function");
    if (run_callees_ || (!stack && (first.kind == Outcome::Kind::not_run || !first.passed_locals)))
        return first;
    run_callees_ = true;
    const Outcome again = replay(r);
    const std::string second = "With the compiled callees: " + again.cause + " (" + again.detail + ")";
    outcome_ = first;
    if (first.kind != Outcome::Kind::same) {
        const std::string alone = "With the answers of the recording: " + first.cause + " (" + first.detail + ")";
        if (stack && again.kind == Outcome::Kind::different) { // alone it was not compared at all, so this is the result
            outcome_ = again;
            return outcome_;
        }
        if (again.kind != Outcome::Kind::same) {
            outcome_.detail += ". " + second;
            return outcome_;
        }
        outcome_ = again;
        outcome_.with_callees = !again.partly;
        outcome_.detail = again.partly ? again.detail + ". " + alone : alone;
        return outcome_;
    }
    if (again.kind != Outcome::Kind::same) // a variable that is filled wrongly shows only here, so the two cases are kept apart
        decide_partly(again.kind == Outcome::Kind::not_run ? "what its own variables held is not known: the compiled callees do not run here"
                                                           : "what its own variables held is not known: with the compiled callees something differs", second);
    return outcome_;
}

Outcome Board::replay(const Recording &r)
{
    recording_ = &r;
    outcome_ = {};
    decided_ = faulted = false;
    next_ = 0;
    pairs_.clear();
    inlined_.clear();
    in_callee_ = other_place_ = false;
    const Function *f = map_.find(r.function);
    if (!f || f->type.empty()) {
        decide(Outcome::Kind::not_run, "is not in the game image", f ? f->source : hex(r.function));
        return outcome_;
    }
    const Signature s = read_signature(*f);
    if (!s.understood || s.stack_words > 6 || s.ps2_stack > 14) {
        decide(Outcome::Kind::not_run, "its type is not understood", f->type);
        return outcome_;
    }
    body_ = {{f, r.end}};
    frame_start_ = frame_start(r);
    start_frame(r);
    load(r);
    std::memset(ae3::at(stack_.bottom), unset_byte, replay_stack - sizeof(ae3::GameStack));

    ae3::Registers registers;
    std::uint64_t stack[16]{};
    registers.stack = stack;
    if (s.fixed_places)
        fill_places(r, s, registers, stack);
    else
        fill_by_type(r, s, registers, stack);

    running = this;
    const std::uint64_t null_pointers = ae3::null_use_count();
    tell_watch(true);
    const bool returned = ae3::call_game(f->at, registers, stack_);
    tell_watch(false);
    if (faulted)
        take_fault();
    if (returned && !decided_) {
        if (!only_helpers_left())
            decide(Outcome::Kind::different, "does not make a recorded call",
                   "returns after " + std::to_string(next_) + " calls, the recording goes on with " + name(r.calls[next_].target));
    }
    outcome_.null_pointers = ae3::null_use_count() != null_pointers;
    if (returned && !decided_) {
        outcome_.helpers += static_cast<std::uint32_t>(r.calls.size() - next_);
        low_here_ = static_cast<Address>(stack_.bottom);
        low_recorded_ = frame_start_;
        check_result(registers, s);
    }
    check_memory();
    check_vector_unit();
    check_image();
    check_kernel();
    if (!returned)
        decide(Outcome::Kind::not_run, "ends without a reason", "The call into the game was left");
    return outcome_;
}

void *watch_time(std::uint32_t milliseconds)
{
    static HANDLE thread;
    static std::uint32_t time_limit;
    time_limit = milliseconds;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    HANDLE watcher = CreateThread(nullptr, 0, [](void *) -> DWORD {
        for (std::unique_lock lock(watch_lock);;) {
            watch_changed.wait(lock, [] { return replay_runs; });
            const std::uint64_t number = replay_number;
            while (!watch_changed.wait_for(lock, std::chrono::milliseconds(time_limit), [number] { return !replay_runs || replay_number != number; }))
                ae3::interrupt_game(thread, "runs for more than " + std::to_string(time_limit) + " ms: it waits for something that does not come here");
        }
    }, nullptr, 0, nullptr);
    if (!watcher)
        throw std::runtime_error("Windows has no thread left to watch the time.");
    return watcher;
}

} // namespace board
