// The 13 functions of Sony's sound library that the game's driver uses, with the same register accesses in the same
// order as `libsd.irx`. The library is thin: most functions turn an "entry" into one register address.
//
// An entry is what the library calls a register: bits 8 to 15 choose it, bit 0 is the core and bits 1 to 5 the voice.
//
// Not here, because the driver never asks for it: transfers without DMA, transfers with a callback of the caller,
// a start address inside a loop, and the functions that are not declared below. Asking for one of them throws.
#pragma once

#include "machine.h"
#include "task.h"

#include <array>
#include <coroutine>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace sound {

// The effect of one core, as the library takes it. `mode` is a number from 0 to 9 and may carry two flags.
struct EffectAttributes {
    static constexpr std::uint32_t clear_memory = 0x100;       // silence the effect's memory before and after
    static constexpr std::uint32_t clear_over_channel_1 = 0x200; // with the DMA channel of core 1

    std::uint32_t mode = 0;
    std::uint16_t depth_left = 0;
    std::uint16_t depth_right = 0;
    std::uint32_t delay = 0;    // modes 7 and 8 only
    std::uint32_t feedback = 0; // modes 7 and 8 only
};

class Libsd {
public:
    // Results below 0 are errors of the library. The driver ignores them all.
    enum Error : int { wrong_argument = -100, busy = -201, channel_busy = -210 };

    static constexpr unsigned core_count = 2;
    static constexpr std::uint32_t second_half = 0x01000000; // in the result of block_transfer_status

    // A thread that waits for the end of a transfer. The owner resumes it when `ready`.
    struct Waiter {
        std::coroutine_handle<> at;
        int core = -1; // the transfer it waits for, -1 when it does not wait
        bool ready = false;
    };

    explicit Libsd(Machine& machine) : machine_(machine) {}

    void init(std::uint32_t warm);                              // sceSdInit; 0 also resets the chip
    void set_register(std::uint32_t entry, std::uint16_t value); // sceSdSetParam
    [[nodiscard]] std::uint16_t get_register(std::uint32_t entry); // sceSdGetParam
    void set_voices(std::uint32_t entry, std::uint32_t voices);  // sceSdSetSwitch: one bit per voice
    void set_address(std::uint32_t entry, std::uint32_t bytes);  // sceSdSetAddr
    [[nodiscard]] std::uint32_t get_address(std::uint32_t entry); // sceSdGetAddr
    void set_core_attribute(std::uint32_t entry, std::uint16_t value); // sceSdSetCoreAttr

    // sceSdVoiceTrans over DMA: between `memory` and sound memory at `address`. Gives the bytes that go, or an error.
    int send_to_voices(unsigned channel, std::span<const std::uint8_t> memory, std::uint32_t address);
    int receive_from_voices(unsigned channel, std::span<std::uint8_t> memory, std::uint32_t address);

    // sceSdVoiceTransStatus with "wait". `waiter` belongs to the thread that calls.
    class Done {
    public:
        Done(Libsd& library, unsigned channel, Waiter& waiter) : library_(library), channel_(channel), waiter_(waiter) {}
        [[nodiscard]] bool await_ready();
        void await_suspend(std::coroutine_handle<> thread);
        void await_resume();

    private:
        Libsd& library_;
        unsigned channel_;
        Waiter& waiter_;
        bool nothing_to_wait_for_ = false;
    };
    [[nodiscard]] Done transfer_end(unsigned channel, Waiter& waiter) { return {*this, channel, waiter}; }

    // sceSdBlockTrans: sound for the core's input. `loop` plays the two halves of `memory` in turn until it is stopped;
    // otherwise the memory goes once.
    int send_to_input(unsigned channel, std::span<const std::uint8_t> memory, bool loop);
    void stop_input(unsigned channel);
    [[nodiscard]] std::uint32_t block_transfer_status(unsigned channel); // only `second_half` has a meaning here

    // sceSdSetTransIntrHandler: is called at the end of each transfer of the channel.
    using Handler = std::function<void(unsigned channel)>;
    void set_transfer_handler(unsigned channel, Handler handler);

    // sceSdSetEffectAttr. Looks at `attributes` again after each wait: a call that comes meanwhile can still change them.
    Task<int> set_effect(unsigned core, const EffectAttributes& attributes, Waiter& waiter);

    // The interrupt of a DMA channel. Wakes nobody by itself: it sets `ready` in the waiters.
    void transfer_done(unsigned channel);

private:
    enum class Use : std::uint8_t { nothing, send, receive, input, input_loop };

    struct Channel {
        Use use = Use::nothing;
        bool idle = true;      // no transfer, or its end was seen by someone
        bool finished = false; // the transfer ended, nobody has seen it
        bool signal = false;   // what a waiting thread waits for; false until init has run, like the event flag
        Handler handler;
        std::span<const std::uint8_t> memory; // of an input loop
        unsigned half = 0;
    };

    [[nodiscard]] bool channel_free(unsigned channel);
    int begin_voice_transfer(unsigned channel, std::uint32_t size, std::uint32_t address);
    void change_attribute(unsigned core, std::uint16_t clear, std::uint16_t set);
    void end_input(unsigned channel);
    void set_transfer_bits_off(unsigned core);
    void reset_chip();
    void set_up_voices();
    void set_up_mixer(bool warm);
    void set_digital_output(std::uint16_t value);
    [[nodiscard]] std::uint32_t find_effect_start(unsigned core, std::uint32_t mode);
    void write_effect(unsigned core, const std::array<std::uint16_t, 32>& values);
    Task<int> clear_effect_memory(unsigned core, unsigned channel, std::uint32_t mode, Waiter& waiter);
    void notify(unsigned channel);

    Machine& machine_;
    bool started_ = false;
    std::array<Channel, core_count> channels_{};
    std::array<std::uint32_t, core_count> effect_mode_{};
    std::array<std::uint32_t, core_count> effect_start_{}; // the original's threads share it, so it is not a local variable
    std::vector<Waiter*> waiters_;
};

} // namespace sound
