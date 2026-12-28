#pragma once
// The part of the PS2's kernel that programs see: threads, semaphores, interrupt handlers, and who runs next.
//
// Sony's library functions run as they are. Only the small functions that hand a number to the kernel are answered here
// (kernel_calls.cpp). One thread of Windows runs all threads of the game, one at a time: a thread goes on until it waits, until a
// kernel call makes a more important one ready, or until an interrupt does. Interrupts come at kernel calls, at accesses to the
// hardware, and while all threads wait.
#include "call.h"
#include "image.h"

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace ae3 {

struct Thread {
    // The numbers that programs get from ReferThreadStatus
    enum Status : std::int32_t { unused = 0, running = 1, ready = 2, waiting = 4, suspended = 8, waiting_suspended = 12, dormant = 16 };
    enum Wait : std::int32_t { nothing = 0, sleep = 1, semaphore = 2 };

    std::int32_t id = 0;
    std::int32_t status = unused, wait = nothing, wait_for = 0, wakeups = 0;
    std::int32_t first_priority = 0, priority = 0;
    Address function = 0, stack = 0, stack_size = 0, global = 0;
    std::uint32_t attributes = 0, option = 0;
    GameStack *game_stack = nullptr; // the real one; `stack` is only what the program asked for
    GameCall *goes_on = nullptr;     // while it does not run
    std::array<std::uint8_t, 44> registers{}; // of its own in the image: SA, the FPU's accumulator, LO, HI, Status
    // For waits_too_long(): its ways out of the game so far, and the last wait
    std::uint64_t ways_out = 0, last_way_out = 0, waits_since = 0, waits_at = 0, waits_with = 0;
    std::uint64_t semaphore_since = 0; // when it began to wait for the semaphore that it waits for
};

struct Semaphore {
    bool used = false;
    std::int32_t count = 0, most = 0, first = 0;
    std::uint32_t attributes = 0, option = 0;
    std::deque<std::int32_t> waiting; // threads, the first one gets the next signal
};

struct Handler {
    std::int32_t id;
    Address function, argument;
};

class Kernel {
public:
    static constexpr std::int32_t thread_count = 256, semaphore_count = 256, priority_count = 128;

    // Puts the kernel behind the game's kernel calls. Before Jumps::write_all().
    void install(const GameMap &map);

    // The first thread carries out these calls in their order. Returns when one of them ends the program: false, if it was a fault.
    struct Step {
        Address function;
        std::vector<std::uint64_t> arguments;
        const char *done;           // for the log
        bool takes_result = false;  // of the step before, as its first argument
    };
    bool run(std::vector<Step> steps, std::uint32_t stack_size);

    // Kernel calls. They return what the console returns; -1 is a refusal. The ones for interrupt handlers do not switch threads, so
    // both kinds are the same function here: the switch happens on the way back to the game.
    std::int32_t create_thread(Address parameters);
    std::int32_t start_thread(std::int32_t id, std::uint64_t argument);
    std::int32_t delete_thread(std::int32_t id);
    std::int32_t terminate_thread(std::int32_t id);
    void exit_thread(bool deletes);
    std::int32_t change_priority(std::int32_t id, std::int32_t priority);
    std::int32_t rotate_ready_queue(std::int32_t priority);
    std::int32_t release_wait(std::int32_t id);
    std::int32_t current_thread() const { return current_; }
    std::int32_t refer_thread(std::int32_t id, Address to);
    std::int32_t sleep_thread();
    std::int32_t wake_thread(std::int32_t id);
    std::int32_t cancel_wakeups(std::int32_t id);
    std::int32_t suspend_thread(std::int32_t id);
    std::int32_t resume_thread(std::int32_t id);

    std::int32_t create_semaphore(Address parameters);
    std::int32_t delete_semaphore(std::int32_t id);
    std::int32_t signal_semaphore(std::int32_t id);
    std::int32_t wait_semaphore(std::int32_t id);
    std::int32_t poll_semaphore(std::int32_t id);
    std::int32_t refer_semaphore(std::int32_t id, Address to);

    // Interrupts: cause 0 to 15 of the interrupt controller (first = false), channel 0 to 15 of the DMA controller (true).
    std::int32_t add_handler(bool dma, std::uint32_t number, Address function, std::int32_t next, Address argument);
    std::int32_t remove_handler(bool dma, std::uint32_t number, std::int32_t id);
    bool in_interrupt() const { return in_interrupt_; }

    // Every function behind an entry point ends with this if the game may be interrupted there. With `switches`, it has changed who
    // is ready, so that another thread may be next.
    void go_on(GameCall &call, bool switches);
    void end(GameCall &call, std::int32_t result); // the program ends itself
    std::int32_t ended_with() const { return ended_with_; }

    // The running thread is at this place again with the same value. True: it has been so for ten seconds of the console's time, and the
    // thread has done nothing else. Then what it waits for does not come any more, and the game would stand still without a word.
    bool waits_too_long(std::uint64_t place, std::uint64_t value);

    bool still_waits(std::uint64_t place); // after that: the thread has done nothing but come back to this place

    // Once in every field. The first thread draws the pictures. If it waits for a signal that never comes, the others keep the console's time going, and
    // the picture stands still without a word: after half a minute of its time that goes into the log, and after a minute the game ends with a report. The
    // console would wait for ever; its own memory card and disc need some seconds at the most.
    void look_at_first_thread();

    // For the log and for reports
    std::string describe_threads() const;
    const GameMap &map() const { return *map_; }
    void on_step(std::function<void(const Step &)> action) { step_done_ = std::move(action); }

private:
    Thread *find(std::int32_t id);
    void make_ready(Thread &thread);
    void leave_queue(Thread &thread);
    void stop_waiting(Thread &thread, std::int64_t result);
    void end_thread(Thread &thread);
    void next_step(GameCall &call);
    bool take_interrupts(); // true: there was one
    void call_handlers(std::vector<Handler> &handlers, std::uint32_t number);
    Thread *best();
    void keep_registers(Thread &thread);
    void give_registers(const Thread &thread);
    std::uint32_t &system_status() { return *reinterpret_cast<std::uint32_t *>(own_registers_ + 40); }

    const GameMap *map_ = nullptr;
    std::uint8_t *own_registers_ = nullptr; // in the image: ee_state from SA to Status (game/ee/ee_state.h)
    std::array<Thread, thread_count> threads_;
    std::array<Semaphore, semaphore_count> semaphores_;
    std::vector<std::int32_t> free_semaphores_;
    std::deque<std::int32_t> free_threads_;
    std::array<std::deque<std::int32_t>, priority_count> ready_; // the running thread stays at the front of its queue
    std::vector<Handler> handlers_[2][16];
    std::int32_t next_handler_ = 0;
    std::int32_t current_ = 0;
    bool in_interrupt_ = false, stopped_ = false, ended_ = false;
    GameStack *interrupt_stack_ = nullptr;
    std::vector<GameStack *> free_stacks_;
    std::vector<Step> steps_;
    std::size_t step_ = 0;
    std::function<void(const Step &)> step_done_;
    Address thread_ends_ = 0, step_ends_ = 0;
    std::uint64_t long_wait_told_ = 0; // semaphore_since of the wait that the log knows
    std::int32_t ended_with_ = 0;
};
extern Kernel kernel;

} // namespace ae3
