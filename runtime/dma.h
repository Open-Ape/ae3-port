#pragma once
// The DMA controller: ten channels that copy memory without the processor. A transfer is carried out at the moment it starts; its
// end, with the interrupt, comes after the time that the bus needs for it.
#include "clock.h"

#include <array>
#include <cstdint>
#include <deque>
#include <optional>

namespace ae3 {

class Dma {
public:
    static constexpr std::uint32_t channel_count = 10;
    enum Channel : std::uint32_t { vif0, vif1, gif, from_ipu, to_ipu, from_second, to_second, both_second, from_scratchpad, to_scratchpad };
    enum Part : std::uint32_t { control, address, count, tag, stack_first, stack_second, scratchpad_address = 8 };

    std::uint32_t read(std::uint32_t channel, std::uint32_t part) const;
    void write(std::uint32_t channel, std::uint32_t part, std::uint32_t value);

    // D_CTRL, D_PCR, D_SQWC, D_RBSR, D_RBOR, D_STADR by the last digits of their address, 0x00 to 0x60; D_STAT belongs to Hardware
    std::uint32_t read_common(std::uint32_t offset) const { return common_[offset >> 4]; }
    void write_common(std::uint32_t offset, std::uint32_t value);
    std::uint32_t enabled() const { return 0x1201 | (held_ ? 0x10000 : 0); } // D_ENABLER
    bool scratchpad_idle() const;
    void hold(bool held);                                                  // D_ENABLEW

    // A command of a list can ask for an interrupt. The list then waits until the processor lets it go on (VIF1_FBRST, bit 3), but not
    // at the command MARK: this only leaves its number.
    void go_on_after_interrupt();
    void reset_vif1();
    std::uint32_t vif1_status() const; // VIF1_STAT, as far as lists change it
    std::uint32_t mark() const { return mark_; } // VIF1_MARK
    void set_mark(std::uint32_t value);

    std::uint32_t run_to(std::uint64_t cycle); // the channels that have finished, one bit each
    std::uint64_t next_event() const;

private:
    struct Registers {
        std::uint32_t control = 0, address = 0, count = 0, tag = 0, stack[2]{}, scratchpad = 0;
        std::uint64_t ends = Clock::never;
        bool waits = false; // started while the controller was held
    };
    void start(std::uint32_t channel);
    void take_command();
    bool runs(std::uint32_t channel) const { return channels_[channel].ends != Clock::never; }
    std::uint64_t copy_scratchpad(Registers &r, bool to_it);
    static void leave_registers(Registers &r);
    template <class Copy> static void chain_from_memory(Registers &r, const Copy &copy);
    template <class Copy> void chain_from_scratchpad(Registers &r, const Copy &copy);

    std::array<Registers, channel_count> channels_;
    std::array<std::uint32_t, 7> common_{};
    bool held_ = false;
    std::uint32_t mark_ = 0;
    struct Interrupt {
        std::uint32_t command;
        std::optional<std::uint32_t> mark; // that a MARK has left since the last one: the processor looks at it when the interrupt comes
    };
    std::deque<Interrupt> interrupts_; // of the list that runs, still to come
    std::uint64_t next_interrupt_ = Clock::never, between_interrupts_ = 0;
    std::uint64_t waits_since_ = Clock::never; // the list waits for the processor
    bool asked_ = false, marked_ = false;      // INT and MRK of VIF1_STAT
    std::optional<std::uint32_t> last_mark_;   // a MARK behind the last interrupt: seen when the list has ended
};

} // namespace ae3
