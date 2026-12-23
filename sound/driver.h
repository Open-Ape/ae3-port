// The game's own driver for the IOP (`sg2iopm1.irx`). The music engine on the main processor sends it lists of commands,
// one RPC call per frame; the driver sets the sound chip and answers with what the engine must know about the voices.
// It also plays "streams": voices whose sound data is refilled from a buffer in the IOP's memory while they play.
//
// The commands, the life of a stream and the timing are described in README.md. A comment that begins with "Quirk"
// marks something that looks wrong but is what the original does.
#pragma once

#include "libsd.h"
#include "machine.h"
#include "task.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace sound {

struct Command {
    std::uint32_t number;
    std::int32_t a, b, c;
};

class Driver {
public:
    static constexpr std::uint32_t service = 0x11223344; // the number the engine binds its RPC client to
    static constexpr unsigned voice_count = 48;          // 24 for each of the two cores
    static constexpr unsigned command_count = 36;

    // What a call gives back. The engine asks for 0x1C0 bytes, 0x30 more than the original's buffer has, and so gets
    // the beginning of its list of streams as well.
    struct Answer {
        std::array<std::uint32_t, voice_count> envelope;        // ENVX of each voice: how loud its envelope is
        std::array<std::uint32_t, voice_count> stream_position; // in the stream's buffer in IOP memory, in bytes
        std::uint32_t input_position;                           // the same for the sound input
        std::uint32_t transferring;                             // 1 while a transfer of commands 19 or 20 is not done
        std::array<std::uint32_t, 2> unused;
        std::array<std::uint32_t, 12> behind;
    };
    static_assert(sizeof(Answer) == 0x1C0);

    explicit Driver(Machine& machine);
    Driver(const Driver&) = delete;
    Driver& operator=(const Driver&) = delete;

    // An RPC call. Function 0 takes a list of commands; every other function does nothing. Only command 12 with its
    // "clear" flag can make a call wait for a transfer; then calling() stays true until run_waiting() has finished it.
    // No second call may come before that. A command the original would have crashed on throws std::runtime_error.
    void call(std::uint32_t function, std::span<const std::uint8_t> data);
    [[nodiscard]] bool calling() const { return call_.running(); }
    // The answer of the last call. The original gives none for a function other than 0; the engine then reads back
    // what it sent.
    [[nodiscard]] const Answer& answer() const { return answer_; }

    // The interrupt at the end of a DMA transfer.
    void transfer_done(unsigned core) { library_.transfer_done(core); }
    // Lets a thread that has something to do again go on until it waits. False if there was none. Call it in a loop
    // after call() and after transfer_done(); the caller decides when, because the original's threads are only as fast
    // as its processor.
    bool run_waiting();

    // The thread that run_waiting() would take. For tests.
    enum class Thread : std::uint8_t { none, call, transfers };
    [[nodiscard]] Thread next_thread() const {
        return call_waiter_.ready ? Thread::call : transfer_waiter_.ready ? Thread::transfers : Thread::none;
    }

    // How far the driver is: where the queues are read and written, and the state of the two kinds of transfers. For tests.
    struct Progress {
        std::uint32_t jobs_done;
        std::uint32_t transfer_state;
        std::uint32_t stream_state;
        std::uint32_t stream_jobs_done;
        std::uint32_t stream_jobs_ordered;
        friend bool operator==(const Progress&, const Progress&) = default;
    };
    [[nodiscard]] Progress progress() const {
        return {job_read_, static_cast<std::uint32_t>(transfer_state_), static_cast<std::uint32_t>(stream_state_), stream_read_,
                stream_write_};
    }

private:
    enum class Transfer : std::uint32_t { idle = 0, running = 1, finished = 2 };

    struct Job {
        enum Kind : std::uint32_t { none = 0, send = 1, receive = 2, change_effect = 4, refill_stream = 8 };
        Kind kind = none;
        std::uint32_t a = 0; // the address in IOP memory, or the core
        std::uint32_t address = 0;
        std::uint32_t size = 0;
    };

    struct Stream {
        std::uint32_t playing = 0; // 0, or 2 after key-on
        std::uint32_t channels = 0; // that share the buffer in IOP memory, 0x800 / channels bytes in turn
        std::uint32_t address = 0;  // of its loop in sound memory
        std::uint32_t loop_size = 0;
        std::uint32_t buffer = 0; // in IOP memory
        std::uint32_t buffer_size = 0;
        std::uint32_t position = 0; // of the next refill in the buffer
        std::uint32_t half = 0;     // of the loop that plays now: 1 or 2
        std::uint32_t half_refilled = 0; // the value of `half` for which the other half was refilled last
    };

    struct StreamJob {
        enum Kind : std::uint32_t { none = 0, refill = 1, key_on = 2, key_off = 3 };
        Kind kind = none;
        std::uint32_t voice = 0; // key_on and key_off: the voices of core 0, one bit each
        std::uint32_t half = 0;  // key_on and key_off: the voices of core 1
        std::uint32_t channels = 0;
        std::uint32_t source = 0;
        std::uint32_t address = 0;
        std::uint32_t size = 0;
    };

    struct Input {
        bool first_block = false;
        std::uint32_t buffer = 0;
        std::int32_t buffer_size = 0;
        std::int32_t position = 0;
        std::uint16_t volume_left = 0;
        std::uint16_t volume_right = 0;
    };

    // Waits until there is a job. A job that came while the thread was busy counts too.
    struct Sleep {
        Driver& driver;
        [[nodiscard]] bool await_ready() const;
        void await_suspend(std::coroutine_handle<> thread);
        void await_resume();
    };

    Task<void> execute_call(std::vector<Command> commands);
    Task<void> work_off_transfers();
    void after_commands();

    // The commands, in the order of their numbers.
    Task<void> execute(Command command);
    void set_volume(const Command&);
    void set_envelope(const Command&);
    void set_start_address(const Command&);
    void set_pitch(const Command&);
    void set_core_attribute(const Command&);
    void set_master_volume(const Command&);
    void key_on(const Command&);
    void key_off(const Command&);
    void set_effect_voices(const Command&);
    void set_noise_voices(const Command&);
    void set_effect_end(const Command&);
    void set_effect_type_and_clear(const Command&);
    void init(const Command&);
    void quit();
    void send_or_receive(Job::Kind kind, const Command&);
    void set_effect_volume(const Command&);
    void init_streams();
    void open_stream(const Command&);
    void close_stream(const Command&);
    void set_stream_volume(const Command&);
    void set_stream_pitch(const Command&);
    void play_streams(const Command&);
    void stop_streams(const Command&);
    void init_input();
    void start_input(const Command&);
    void stop_input();
    void set_input_volume(const Command&);
    void set_input_effect(const Command&);

    void add_job(Job job);
    Task<void> change_effect(std::uint32_t core, Libsd::Waiter& waiter);

    void look_at_streams();
    void work_off_streams();
    void add_stream_job(const StreamJob& job);
    void forget_stream_jobs(std::uint32_t voice);
    void refill_stream(const StreamJob& job);
    void key_on_streams(const StreamJob& job);
    void key_off_streams(const StreamJob& job);
    void count_refill();
    void refill_input(unsigned channel);

    [[nodiscard]] EffectAttributes& effect(std::int32_t core);
    [[nodiscard]] Stream& stream(std::uint32_t voice) { return streams_[voice]; }

    Machine& machine_;
    Libsd library_;

    Answer answer_{};
    std::array<EffectAttributes, 2> effects_{};

    std::array<Job, 64> jobs_{};
    std::uint32_t job_write_ = 0;
    std::uint32_t job_read_ = 0;
    std::uint32_t wake_ups_ = 0;
    bool sleeping_ = false;
    Transfer transfer_state_ = Transfer::idle; // of commands 19 and 20

    std::array<Stream, voice_count> streams_{};
    std::array<StreamJob, 128> stream_jobs_{};
    std::uint32_t stream_write_ = 0;
    std::uint32_t stream_read_ = 0;
    std::uint32_t refilling_ = 0; // the voice whose half is on its way, plus 0x10000; 0 for none
    Transfer stream_state_ = Transfer::idle;
    std::vector<std::uint8_t> refill_buffer_;

    Input input_;
    std::vector<std::uint8_t> input_buffer_;

    // The threads. Declared last: they hold references to everything above.
    Libsd::Waiter call_waiter_;
    Libsd::Waiter transfer_waiter_;
    Task<void> call_;
    Task<void> transfers_;
};

} // namespace sound
