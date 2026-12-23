// A thread that does jobs one after another, in the order in which they were posted. The renderer runs its lists on it while the
// game calculates.
#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace renderer {

// All calls come from one thread, and none from inside a job.
class Worker {
public:
    using Job = std::function<void()>;
    using Ticket = std::uint64_t; // the number of a job, counted from 1

    struct Options {
        bool at_once = false; // every job runs inside post(), without a thread: for comparing, and for looking for a mistake
        std::size_t most_jobs = 4096, most_bytes = std::size_t{256} << 20; // that may wait. A larger job waits alone
        std::function<void()> around; // for tests: is called before and after each job, where the job runs
    };
    Worker() : Worker(Options{}) {}
    explicit Worker(Options options) : options_(std::move(options)) {}
    ~Worker(); // the running job ends, those that wait are dropped
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    // The job calculates with the float mode (rounding, denormal numbers) of the caller. Blocks while too much waits; `bytes` is
    // what the job holds until it has run.
    Ticket post(Job job, std::size_t bytes = 0);
    [[nodiscard]] Ticket posted() const { return posted_; } // the last one; the next will be this + 1

    // Blocks until this job and all before it are done. If one of them has thrown, its exception comes out here, and only here: when
    // it comes does not depend on how fast the thread is. The jobs behind it have not run and go on after that, so whoever catches
    // it can wait again. Only a post() that finds no room behind such a job throws as well, and does not take its job.
    void wait(Ticket ticket);
    void wait() { wait(posted_); }

private:
    struct Entry {
        Job job;
        std::size_t bytes;
        unsigned float_mode;
    };
    using Hold = std::unique_lock<std::mutex>;
    void run();
    void run_first(Hold& hold);
    void run_here(Hold& hold);
    [[noreturn]] void deliver(Hold& hold);

    const Options options_;
    Ticket posted_ = 0; // only the caller's thread uses it
    std::mutex lock_;
    std::condition_variable work_, done_; // for the thread, for the caller
    std::deque<Entry> waiting_;
    std::size_t bytes_ = 0; // of the waiting jobs and the running one
    Ticket finished_ = 0;
    std::exception_ptr failure_; // of job `finished_`. Nothing runs until it has been delivered
    bool ends_ = false;
    std::thread thread_; // begins with the first job
};

// Objects that one thread fills and another gives back, to be filled again with the storage they have. It has to live longer than
// the worker whose jobs use it: what a dropped job has not given back is freed here.
template <class T>
class Pool {
public:
    struct GiveBack {
        Pool* pool;
        void operator()(T* object) const { pool->give(object); }
    };
    using Taken = std::unique_ptr<T, GiveBack>; // for a job: release() it, and hold() it in the job

    [[nodiscard]] Taken take() {
        const std::lock_guard hold(lock_);
        if (free_.empty()) {
            free_.reserve(all_.size() + 1); // so that give() needs no memory
            all_.push_back(std::make_unique<T>());
            return {all_.back().get(), {this}};
        }
        auto* const object = free_.back();
        free_.pop_back();
        return {object, {this}};
    }
    [[nodiscard]] Taken hold(T* object) { return {object, {this}}; }

private:
    void give(T* object) {
        const std::lock_guard hold(lock_);
        free_.push_back(object);
    }
    std::mutex lock_;
    std::vector<std::unique_ptr<T>> all_;
    std::vector<T*> free_;
};

} // namespace renderer
