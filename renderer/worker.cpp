#include "worker.h"

#include <xmmintrin.h>

namespace renderer {

Worker::~Worker() {
    {
        const std::lock_guard hold(lock_);
        ends_ = true;
    }
    work_.notify_one();
    if (thread_.joinable()) thread_.join();
}

Worker::Ticket Worker::post(Job job, std::size_t bytes) {
    Hold hold(lock_);
    const auto room = [&] {
        return waiting_.empty() || (waiting_.size() < options_.most_jobs && bytes_ + bytes <= options_.most_bytes);
    };
    if (options_.at_once) run_here(hold); // what has waited behind a failure
    done_.wait(hold, [&] { return room() || failure_; });
    if (!room()) deliver(hold);
    if (!options_.at_once && !thread_.joinable()) thread_ = std::thread([this] { run(); }); // may throw: then the job was not taken
    constexpr unsigned flags = 0x3F; // of what has happened: not a part of the mode
    waiting_.push_back({std::move(job), bytes, _mm_getcsr() & ~flags});
    bytes_ += bytes;
    ++posted_;
    if (options_.at_once) {
        run_here(hold);
    } else {
        hold.unlock();
        work_.notify_one();
    }
    return posted_;
}

void Worker::wait(Ticket ticket) {
    Hold hold(lock_);
    if (options_.at_once) run_here(hold);
    done_.wait(hold, [&] { return finished_ >= ticket || failure_; });
    if (failure_ && finished_ <= ticket) deliver(hold);
}

void Worker::deliver(Hold& hold) {
    const auto failure = std::exchange(failure_, nullptr);
    hold.unlock();
    work_.notify_one();
    std::rethrow_exception(failure);
}

void Worker::run() {
    Hold hold(lock_);
    for (;;) {
        work_.wait(hold, [&] { return ends_ || (!waiting_.empty() && !failure_); });
        if (ends_) return;
        run_first(hold);
    }
}

void Worker::run_here(Hold& hold) {
    const auto mode = _mm_getcsr();
    while (!waiting_.empty() && !failure_) run_first(hold);
    _mm_setcsr(mode);
}

void Worker::run_first(Hold& hold) {
    auto entry = std::move(waiting_.front());
    waiting_.pop_front();
    done_.notify_one(); // there is room again
    hold.unlock();
    std::exception_ptr failure;
    _mm_setcsr(entry.float_mode);
    try {
        if (options_.around) options_.around();
        entry.job();
        if (options_.around) options_.around();
    } catch (...) {
        failure = std::current_exception();
    }
    entry.job = nullptr; // what it holds goes before anybody hears that it is done
    hold.lock();
    bytes_ -= entry.bytes;
    ++finished_;
    failure_ = std::move(failure);
    done_.notify_one();
}

} // namespace renderer
