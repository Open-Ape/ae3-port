#include "dma.h"

#include "graphics.h"
#include "hardware.h"
#include "log.h"
#include "memory.h"
#include "sif.h"

#include "oddities.h" // common/

#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

namespace ae3 {
namespace {

constexpr std::uint32_t running = 0x100, runs_at_all = 1; // CHCR: STR; D_CTRL: DMAE
constexpr std::uint64_t cycles_per_quadword = 2 * Clock::per_bus_cycle; // the bus moves 16 bytes in a cycle, and is shared
constexpr std::uint64_t start_time = 64 * Clock::per_bus_cycle;

bool is_mark(std::uint32_t command) { return (command >> 24 & 0x7F) == 7; }

std::uint8_t *memory_at(std::uint32_t address) // as a channel writes it: bit 31 stands for the scratchpad
{
    if (address & 0x80000000)
        return at(scratchpad.start + (address & 0x3FF0));
    address &= 0x07FFFFF0;
    if (!ram.contains(address) && !stack_range.contains(address) && !drawing_memory().contains(address)) { // variables of a function lie on the game's stacks
        // The console reports a mistake of the bus and stops the channel. Here zeros come from there, and what goes there is gone.
        static std::uint8_t nowhere[16];
        odd("starts a transfer with an address where no memory is");
        std::memset(nowhere, 0, sizeof nowhere);
        return nowhere;
    }
    return at(address);
}

} // namespace

std::uint32_t Dma::read(std::uint32_t channel, std::uint32_t part) const
{
    const Registers &r = channels_[channel];
    switch (part) {
    case control: return channel == from_second ? (sif.receives() ? running : 0) : r.control;
    case address: return r.address;
    case count: return r.count;
    case tag: return r.tag;
    case stack_first: case stack_second: return r.stack[part - stack_first];
    case scratchpad_address: return r.scratchpad;
    default: odd("reads a register that the DMA controller does not have"); return 0;
    }
}

void Dma::write(std::uint32_t channel, std::uint32_t part, std::uint32_t value)
{
    Registers &r = channels_[channel];
    const bool scratchpads = channel == from_scratchpad || channel == to_scratchpad;
    if (runs(channel) && part == control && value == r.control) // the game sets a mode that is set already, then it waits for the end
        return;
    if (runs(channel)) { // the whole transfer has been carried out already, so stopping it by hand comes too late: it ends now, without an interrupt
        odd("changes a register of DMA channel " + std::to_string(channel) + " while it runs");
        if (part == control)
            r.ends = Clock::never;
    }
    switch (part) {
    case control:
        if (channel >= from_second && channel <= both_second && (value & running)) { // the game leaves these channels to the kernel, which is answered elsewhere (sif.h)
            odd("starts a transfer to or from the second processor without the kernel");
            value &= ~running;
        }
        r.control = value;
        r.waits = false;
        if (value & running)
            start(channel);
        return;
    case address: r.address = scratchpads ? value & 0x7FFFFFFF : value; return; // these two have no bit for the scratchpad
    case count: r.count = value & 0xFFFF; return;
    case tag: r.tag = value; return;
    case stack_first: case stack_second: r.stack[part - stack_first] = value; return;
    case scratchpad_address: r.scratchpad = value & 0x3FF0; return;
    default: return odd("writes a register that the DMA controller does not have");
    }
}

void Dma::write_common(std::uint32_t offset, std::uint32_t value)
{
    common_[offset >> 4] = value;
    if (offset == 0 && (value & runs_at_all) && (value & 0xFC)) // no channel is ever slower than another here, so none has to wait
        odd("lets DMA channels wait for each other (D_CTRL), which is not there yet");
    if (offset == 0)
        hold(held_);
}

void Dma::hold(bool held)
{
    held_ = held;
    for (std::uint32_t i = 0; i < channel_count; i++)
        if (channels_[i].waits)
            start(i);
}

bool Dma::scratchpad_idle() const
{
    return !held_ && (common_[0] & runs_at_all) &&
           !(channels_[from_scratchpad].control & running) && !(channels_[to_scratchpad].control & running);
}

void Dma::start(std::uint32_t channel)
{
    static bool seen[channel_count];
    Registers &r = channels_[channel];
    r.waits = held_ || !(common_[0] & runs_at_all);
    if (r.waits)
        return;
    const DmaStart registers{r.control, r.address, r.count, r.tag, {r.stack[0], r.stack[1]}};
    std::uint64_t bytes = 0;
    switch (channel) {
    case vif1: {
        if (!(r.control & 1)) { // from the GS
            if (!graphics.turned() || (r.control & 0xC)) // then zeros arrive
                odd("reads through DMA channel 1 in a way that is not there yet");
            for (; r.count; r.count--, r.address += 16, bytes += 16)
                graphics.read_picture(memory_at(r.address), 16);
            break;
        }
        if (graphics.turned()) // the list is carried out. What the console does is not known
            odd("starts a drawing list while VIF1 is turned round for reading");
        const Graphics::Done done = graphics.run_list(registers);
        hardware.take_messages();
        if (!seen[channel])
            tell("The first drawing list: %llu bytes", static_cast<unsigned long long>(done.bytes));
        bytes = done.bytes;
        interrupts_.clear();
        last_mark_.reset();
        for (const std::uint32_t command : done.noticed) {
            if (is_mark(command))
                last_mark_ = command & 0xFFFF;
            if (command >> 31)
                interrupts_.push_back({command, std::exchange(last_mark_, std::nullopt)});
        }
        // Where in the list they are is not known here, so they come at equal distances.
        between_interrupts_ = (start_time + bytes / 16 * cycles_per_quadword) / (interrupts_.size() + 1);
        next_interrupt_ = interrupts_.empty() ? Clock::never : console_time.now() + between_interrupts_;
        break;
    }
    case vif0:
        bytes = graphics.run_first_unit(registers).bytes;
        tell("The first vector unit gets %llu bytes of programs and data", static_cast<unsigned long long>(bytes));
        break;
    case gif:
        bytes = graphics.run_packets(registers).bytes;
        hardware.take_messages();
        if (!seen[channel])
            tell("The first packets for the GS: %llu bytes", static_cast<unsigned long long>(bytes));
        break;
    case from_scratchpad: case to_scratchpad: bytes = copy_scratchpad(r, channel == to_scratchpad); break;
    default: odd("starts DMA channel " + std::to_string(channel) + ", which is not there yet"); // it ends at once and has moved nothing
    }
    seen[channel] = true;
    if (channel <= gif && (r.control & 1))
        leave_registers(r);
    if ((channel == from_scratchpad || channel == to_scratchpad) && hardware.extra_scratchpad()) {
        // The copy has already happened. Complete just this channel, never
        // advance any other pending transfer to cover a display-only draw.
        r.ends = Clock::never;
        r.control &= ~running;
        r.count = 0;
        hardware.raise_dma(channel);
        return;
    }
    r.ends = console_time.now() + start_time + bytes / 16 * cycles_per_quadword;
}

// The next command that asks for an interrupt. Recorded on a console (ps2autotests, dma/vif/intstall): VIF1 stops at NOP and STMASK, and it goes
// on behind MARK, whose number the processor finds in VIF1_MARK.
void Dma::take_command()
{
    constexpr std::uint32_t cause_vif1 = 5;
    const auto [command, mark] = interrupts_.front();
    interrupts_.pop_front();
    asked_ = true;
    if (mark) {
        mark_ = *mark;
        marked_ = true;
    }
    if (!is_mark(command))
        waits_since_ = next_interrupt_;
    next_interrupt_ = interrupts_.empty() ? Clock::never : next_interrupt_ + between_interrupts_;
    hardware.raise(cause_vif1);
}

void Dma::go_on_after_interrupt()
{
    asked_ = false;
    if (waits_since_ == Clock::never)
        return;
    const std::uint64_t waited = console_time.now() - std::exchange(waits_since_, Clock::never);
    channels_[vif1].ends += waited;
    if (next_interrupt_ != Clock::never)
        next_interrupt_ += waited;
}

void Dma::reset_vif1()
{
    if (runs(vif1)) // the library does so when it has waited too long; the list has been carried out long before
        odd("resets VIF1 while it has a list, which is not there yet");
    asked_ = marked_ = false;
}

std::uint32_t Dma::vif1_status() const
{
    constexpr std::uint32_t waits = 0x402, asks = 0x800, has_mark = 0x40; // the same recording: 0xC02 at NOP, 0x840 behind MARK
    constexpr std::uint32_t from_graphics = 0x800000; // and in bits 24 to 28, how many quadwords wait in its FIFO of 16
    const auto waiting = static_cast<std::uint32_t>(std::min<std::size_t>(graphics.picture_left() / 16, 16));
    return (waits_since_ != Clock::never ? waits : 0) | (asked_ ? asks : 0) | (marked_ ? has_mark : 0) | (graphics.turned() ? from_graphics | waiting << 24 : 0);
}

void Dma::set_mark(std::uint32_t value)
{
    mark_ = value & 0xFFFF;
    marked_ = false;
}

namespace {
struct Tag {
    std::uint32_t count, kind, address, upper; // upper: what the channel keeps of it in the upper half of its CHCR
    bool interrupts;
    explicit Tag(const std::uint8_t *from)
    {
        std::uint32_t words[2];
        std::memcpy(words, from, 8);
        count = words[0] & 0xFFFF;
        kind = words[0] >> 28 & 7;
        interrupts = words[0] >> 31;
        upper = words[0] & 0xFFFF0000;
        address = words[1];
    }
};
} // namespace

// The tags lie in main memory. This is what every channel does that reads memory; drawing lists have it in renderer/list.cpp. At the end,
// TADR points behind the last tag, but to the tag itself if it was `end` or a `ret` without a caller.
template <class Copy> void Dma::chain_from_memory(Registers &r, const Copy &copy)
{
    std::uint32_t depth = r.control >> 4 & 3;
    for (int tags = 0; tags < 0x100000; tags++) {
        const Tag tag(memory_at(r.tag));
        const std::uint32_t behind = r.tag + 16;
        bool last = tag.interrupts && (r.control & 0x80);
        std::uint32_t data = behind, next = behind;
        switch (tag.kind) {
        case 0: data = tag.address; last = true; break;       // refe
        case 1: next = behind + tag.count * 16; break;        // cnt
        case 2: next = tag.address; break;                    // next
        case 3: case 4: data = tag.address; break;            // ref, refs
        case 5:                                               // call
            if (depth > 1) { // the channel keeps two. What the console does with a third is not known; here the chain ends
                odd("starts a chain of transfers with too many calls in each other");
                last = true;
                break;
            }
            r.stack[depth++] = behind + tag.count * 16;
            next = tag.address;
            break;
        case 6:                                               // ret
            if (depth)
                next = r.stack[--depth];
            else
                last = true, next = r.tag;
            break;
        default: last = true, next = r.tag; break;            // end
        }
        r.control = (r.control & 0xFFFF) | tag.upper;
        r.address = copy(data, tag.count);
        r.tag = next;
        if (last) {
            r.control = (r.control & ~0x30u) | depth << 4;
            return;
        }
    }
    odd("starts a chain of transfers that does not end"); // on the console neither
}

// After a list that the renderer has carried out: the channel's registers as the transfer leaves them
void Dma::leave_registers(Registers &r)
{
    const auto pass = [](std::uint32_t from, std::uint32_t quadwords) { return from + quadwords * 16; };
    r.address = pass(r.address, r.count);
    if ((r.control >> 2 & 3) == 1)
        chain_from_memory(r, pass);
}

// The tags lie in the scratchpad, each in front of its data, and say where these go.
template <class Copy> void Dma::chain_from_scratchpad(Registers &r, const Copy &copy)
{
    for (int tags = 0; tags < 0x400; tags++) {
        const Tag tag(at(scratchpad.start + r.scratchpad));
        r.control = (r.control & 0xFFFF) | tag.upper;
        r.scratchpad = (r.scratchpad + 16) & 0x3FF0;
        r.address = copy(tag.address, tag.count);
        if (tag.kind == 7 || (tag.interrupts && (r.control & 0x80))) // end
            return;
        if (tag.kind > 1) // what the console does is not known; here the chain ends
            return odd("starts a chain of transfers from the scratchpad with an unknown tag");
    }
    odd("starts a chain of transfers that does not end"); // on the console neither
}

// The scratchpad's own address goes up and starts again at 0 behind its end. Chains: the tags lie in main memory on the way to it,
// and in it on the way from it.
std::uint64_t Dma::copy_scratchpad(Registers &r, bool to_it)
{
    std::uint64_t bytes = 0;
    const auto copy = [&](std::uint32_t from, std::uint32_t quadwords) {
        if (from & 0x80000000) {
            odd("moves a part of the scratchpad to itself, which the console cannot do");
            return from;
        }
        for (; quadwords; quadwords--, from += 16, bytes += 16, r.scratchpad = (r.scratchpad + 16) & 0x3FF0) {
            std::uint8_t *here = at(scratchpad.start + r.scratchpad), *there = memory_at(from);
            std::memcpy(to_it ? here : there, to_it ? there : here, 16);
        }
        return from;
    };
    const std::uint32_t mode = r.control >> 2 & 3;
    if (mode == 0) {
        r.address = copy(r.address, r.count ? r.count : 0x10000);
    } else if (mode == 2) { // parts of main memory with gaps between them
        const std::uint32_t skipped = common_[3] & 0xFF, moved = common_[3] >> 16 & 0xFF;
        if (!moved || r.count % moved) {
            odd("starts a transfer in parts of " + std::to_string(moved) + " quadwords, " + std::to_string(r.count) + " in all, which does not end on the console");
            return 0;
        }
        for (std::uint32_t left = r.count; left; left -= moved)
            r.address = copy(r.address, moved) + skipped * 16;
    } else {
        if (mode != 1 || (r.control & 0x40)) {
            odd("starts a transfer with the scratchpad in a way that is not there yet");
            return 0;
        }
        if (r.count)
            r.address = copy(r.address, r.count);
        to_it ? chain_from_memory(r, copy) : chain_from_scratchpad(r, copy);
    }
    r.count = 0;
    return bytes;
}

std::uint32_t Dma::run_to(std::uint64_t cycle)
{
    std::uint32_t finished = 0;
    while (waits_since_ == Clock::never && next_interrupt_ <= cycle)
        take_command();
    for (std::uint32_t i = 0; i < channel_count; i++) {
        Registers &r = channels_[i];
        if (r.ends > cycle || (i == vif1 && waits_since_ != Clock::never))
            continue;
        if (i == vif1 && last_mark_) {
            mark_ = *last_mark_;
            marked_ = true;
        }
        r.ends = Clock::never;
        r.control &= ~running;
        r.count = 0;
        finished |= 1u << i;
    }
    return finished;
}

std::uint64_t Dma::next_event() const
{
    const bool waits = waits_since_ != Clock::never;
    std::uint64_t next = waits ? Clock::never : next_interrupt_;
    for (std::uint32_t i = 0; i < channel_count; i++)
        if (i != vif1 || !waits)
            next = std::min(next, channels_[i].ends);
    return next;
}

} // namespace ae3
