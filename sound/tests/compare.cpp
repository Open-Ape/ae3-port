// usage: compare <recording>...
//
// Repeats a recorded session on the original modules (interpreter), gives the same input to sound::Driver, and compares
// everything both do. Two passes:
//
// 1. In step. The driver runs on a machine that knows what the original did. Each access of the driver must be the next
//    one of the same thread of the original: same register, same value written, same data sent. A read gives what the
//    original read. Then the driver's writes go to sound::Spu2, each at the time of its counterpart, and the chip must give
//    the same value for every read and the same samples, bit for bit.
//    The times are taken over because they are a property of the processor: the original needs some thousand instructions
//    for a call. Between threads the order is the original's too; within a thread it is the driver's own.
// 2. Alone. sound::System gets only the calls and their times, and runs by itself. Compared are the order of the register
//    writes and the answers; the samples can only be similar.
#include "driver.h"
#include "session.h"
#include "spu2.h"
#include "system.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using session::Access;
using session::Session;
using session::Thread;

constexpr std::size_t none = ~std::size_t{0};

class Report {
public:
    void differ(const char* what, const std::string& text) {
        ++counts_[what];
        if (printed_++ < 25) std::printf("    DIFFERENT %s: %s\n", what, text.c_str());
    }
    [[nodiscard]] std::uint64_t total() const {
        std::uint64_t sum = 0;
        for (const auto& [what, count] : counts_) sum += count;
        return sum;
    }

private:
    std::map<std::string, std::uint64_t> counts_;
    int printed_ = 0;
};

std::string text(const Access& a) {
    char buffer[120];
    std::snprintf(buffer, sizeof(buffer), "%s %03x value %x (thread %s, cycle %llu)", session::kind_names[a.kind], a.place,
                  a.value, session::thread_names[static_cast<int>(a.thread)], static_cast<unsigned long long>(a.cycle));
    return buffer;
}

// The IOP's memory as far as the recording shows it.
class Memory {
public:
    Memory() : bytes_(0x200000) {}
    void write(std::uint32_t address, std::span<const std::uint8_t> data) {
        address &= 0x1FFFFF;
        std::ranges::copy(data.first(std::min<std::size_t>(data.size(), bytes_.size() - address)), bytes_.begin() + address);
    }
    [[nodiscard]] std::span<std::uint8_t> all() { return bytes_; }

private:
    std::vector<std::uint8_t> bytes_;
};

class InStep final : private sound::Machine {
public:
    InStep(const Session& s, Report& report) : s_(s), report_(report), made_(s.accesses.size()) {
        for (std::size_t i = 0; i < s.accesses.size(); ++i) queues_[index(s.accesses[i].thread)].entries.push_back(i);
    }

    void run() {
        advance(Thread::stranger, none);
        for (const Thread thread : {Thread::call, Thread::interrupt, Thread::transfers})
            if (const std::size_t left = next(thread); left != none && !given_up_)
                report_.differ("missing access", "the driver never did: " + text(s_.accesses[left]));
        if (next_call_ != s_.calls.size() && !given_up_) report_.differ("missing call", std::to_string(s_.calls.size() - next_call_));
    }

    // The driver's accesses in the order of the original's; what no counterpart was found for is not in it.
    [[nodiscard]] const std::vector<Access>& made() const { return made_; }
    [[nodiscard]] const std::vector<sound::Command>& commands() const { return commands_; }
    [[nodiscard]] std::uint64_t matched(Thread thread) const { return queues_[index(thread)].at; }

private:
    struct Queue {
        std::vector<std::size_t> entries;
        std::size_t at = 0;
    };

    static std::size_t index(Thread thread) { return static_cast<std::size_t>(thread); }
    [[nodiscard]] std::size_t next(Thread thread) const {
        const Queue& queue = queues_[index(thread)];
        return queue.at < queue.entries.size() ? queue.entries[queue.at] : none;
    }

    // Lets everything happen that the original did before the access `at` of `thread`. The threads interrupt each other
    // only downwards: an interrupt comes at any time, a call comes and goes on also while the transfer thread works. So
    // what interrupts can run to its next pause inside the access of the one that is interrupted. With `stranger` nothing
    // is running, and the transfer thread gets its turns as well.
    void advance(Thread thread, std::size_t at) {
        while (!given_up_) {
            const std::size_t interrupt = next(Thread::interrupt);
            const bool may_call = thread != Thread::call && thread != Thread::interrupt;
            const std::size_t going_on = may_call && driver_.calling() ? next(Thread::call) : none;
            // A call that came when `first` accesses had happened comes before the access with the number `first`.
            const std::size_t coming = may_call && !driver_.calling() && next_call_ < s_.calls.size() ? s_.calls[next_call_].first : none;
            const std::size_t transfers = thread == Thread::stranger ? next(Thread::transfers) : none;
            const std::size_t first = std::min({interrupt, going_on, coming, transfers});
            if (first == none || first > at || (first == at && first != coming)) return;
            if (coming == first) start_call(thread == Thread::stranger);
            else if (interrupt == first) deliver(interrupt);
            else go_on(going_on == first ? Thread::call : Thread::transfers, first);
        }
    }

    void go_on(Thread thread, std::size_t at) {
        const auto wanted = thread == Thread::call ? sound::Driver::Thread::call : sound::Driver::Thread::transfers;
        if (driver_.next_thread() != wanted) {
            report_.differ("missing access", "the driver waits, but the original did: " + text(s_.accesses[at]));
            given_up_ = true;
            return;
        }
        run_waiting();
    }

    bool run_waiting() {
        const auto next = driver_.next_thread();
        if (next == sound::Driver::Thread::none) return false;
        const Thread before = std::exchange(thread_, next == sound::Driver::Thread::call ? Thread::call : Thread::transfers);
        driver_.run_waiting();
        thread_ = before;
        if (next == sound::Driver::Thread::call) after_call_ran();
        return true;
    }

    // While a call waits, the processor is free, and the transfer thread gets on with what it can do.
    void after_call_ran() {
        if (!driver_.calling()) return finish_call();
        while (!given_up_ && driver_.calling() && driver_.next_thread() == sound::Driver::Thread::transfers) run_waiting();
    }

    void start_call(bool transfers_wait) {
        const std::size_t number = next_call_;
        const session::Call& call = s_.calls[number];
        // The original's transfer thread may have been about to note the end of its job when the call came.
        const auto& b = call.before;
        const sound::Driver::Progress wanted{b.jobs_done, b.transfer_state, b.stream_state, b.stream_jobs_done, b.stream_jobs_ordered};
        while (!(driver_.progress() == wanted)) {
            if (transfers_wait) {
                const bool ran = run_waiting();
                if (next_call_ != number) return; // the thread went on into its next job, and the call came there
                if (ran) continue;
            }
            auto have = driver_.progress();
            // A job that touches neither the chip nor memory (an effect mode that does not exist) leaves no trace in the
            // recording. Our thread may be done with it where the original's was held up just before its end.
            if (const std::uint32_t ahead = (have.jobs_done - wanted.jobs_done) % 64; ahead != 0 && ahead < 8) {
                have.jobs_done = wanted.jobs_done;
                if (have == wanted) {
                    ++jobs_ahead;
                    break;
                }
            }
            report_.differ("progress", "call " + std::to_string(number) + ": jobs " + std::to_string(have.jobs_done) + "/" +
                                           std::to_string(wanted.jobs_done) + " state " + std::to_string(have.transfer_state) +
                                           "/" + std::to_string(wanted.transfer_state) + " streams " +
                                           std::to_string(have.stream_state) + "/" + std::to_string(wanted.stream_state) +
                                           " stream jobs done " + std::to_string(have.stream_jobs_done) + "/" + std::to_string(wanted.stream_jobs_done) +
                                           " ordered " + std::to_string(have.stream_jobs_ordered) + "/" + std::to_string(wanted.stream_jobs_ordered));
            break;
        }
        write_memory(call.first);

        ++next_call_;
        call_ = &call;
        const std::size_t count = call.commands.size() / sizeof(sound::Command), old = commands_.size();
        commands_.resize(old + count);
        if (count) std::memcpy(&commands_[old], call.commands.data(), count * sizeof(sound::Command));
        const Thread before = std::exchange(thread_, Thread::call);
        driver_.call(call.function, call.commands);
        thread_ = before;
        after_call_ran();
    }

    void finish_call() {
        const session::Call& call = *call_;
        const std::string name = "call " + std::to_string(next_call_ - 1);
        if (const std::size_t left = next(Thread::call); left < call.last)
            report_.differ("missing access", name + ": the original also did " + text(s_.accesses[left]));
        if (call.function != 0) return;
        const auto* answer = reinterpret_cast<const std::uint8_t*>(&driver_.answer());
        const std::size_t size = std::min(call.answer.size(), sizeof(sound::Driver::Answer));
        for (std::size_t i = 0; i + 4 <= size; i += 4)
            if (std::memcmp(answer + i, call.answer.data() + i, 4) != 0) {
                std::uint32_t have, want;
                std::memcpy(&have, answer + i, 4);
                std::memcpy(&want, call.answer.data() + i, 4);
                report_.differ("answer", name + " offset " + std::to_string(i) + ": " + std::to_string(have) + ", original " +
                                             std::to_string(want));
            }
        ++answers;
        answer_bytes += size;
    }

    // What the game wrote into the IOP's memory before the access `at`.
    void write_memory(std::size_t at) {
        for (; next_write_ < s_.writes.size() && s_.writes[next_write_].access <= at; ++next_write_)
            memory_.write(s_.writes[next_write_].address, s_.writes[next_write_].data);
    }

    void deliver(std::size_t first) {
        write_memory(first);
        const Access& access = s_.accesses[first];
        const unsigned core = access.kind >= Access::send ? access.place : access.place >= 0x400;
        const Thread before = std::exchange(thread_, Thread::interrupt);
        driver_.transfer_done(core);
        thread_ = before;
        ++interrupts;
        if (next(Thread::interrupt) == first) {
            report_.differ("missing access", "the driver did nothing in an interrupt; the original: " + text(access));
            given_up_ = true;
        }
    }

    const Access& access(Access::Kind kind, std::uint32_t place, std::uint32_t value) {
        const std::size_t at = next(thread_);
        if (at == none) throw std::runtime_error("the driver does more than the original did in the whole session");
        advance(thread_, at);
        write_memory(at);
        ++queues_[index(thread_)].at;
        const Access& original = s_.accesses[at];
        Access mine{original.cycle, place, value, kind, thread_};
        if (kind == Access::read) mine.value = original.value;
        made_[at] = mine;
        const bool same_value = kind != Access::write || value == original.value;
        if (kind != original.kind || place != original.place || !same_value) {
            report_.differ("access", "the driver: " + text(mine) + "; the original: " + text(original));
            if (++wrong_ > 25) throw std::runtime_error("too many differences, given up");
        }
        return original;
    }

    void interruption_point() override {
        // The original has these from its first access to the chip on.
        if (const std::size_t at = next(thread_); at != none && s_.accesses[at].kind == Access::point) access(Access::point, 0, 0);
    }
    std::uint16_t read(std::uint32_t offset) override { return static_cast<std::uint16_t>(access(Access::read, offset, 0).value); }
    void write(std::uint32_t offset, std::uint16_t value) override { access(Access::write, offset, value); }
    void send(unsigned core, std::span<const std::uint8_t> from) override {
        const auto& original = s_.data[access(Access::send, core, static_cast<std::uint32_t>(sent.size())).value];
        made_[queues_[index(thread_)].entries[queues_[index(thread_)].at - 1]].value = static_cast<std::uint32_t>(sent.size());
        if (!std::ranges::equal(from, original.data))
            report_.differ("data", "a transfer of " + std::to_string(from.size()) + " bytes, original " +
                                       std::to_string(original.data.size()) + " from " + std::to_string(original.source));
        sent.emplace_back(from.begin(), from.end());
        sent_bytes += from.size();
    }
    void receive(unsigned core, std::span<std::uint8_t>) override { access(Access::receive, core, 0); }

    std::span<std::uint8_t> memory(std::uint32_t address, std::uint32_t size) override {
        address &= 0x1FFFFFFF;
        if (address > 0x200000 || size > 0x200000 - address) throw std::out_of_range("memory");
        if (thread_ == Thread::transfers) {
            // The thread is about to send this. Other modules may have written it, so take what the original found there.
            const Queue& queue = queues_[index(thread_)];
            for (std::size_t i = queue.at; i < queue.entries.size() && i < queue.at + 12; ++i) {
                const Access& next = s_.accesses[queue.entries[i]];
                if (next.kind != Access::send) continue;
                const auto& data = s_.data[next.value];
                if (data.source == address && data.data.size() == size) memory_.write(address, data.data);
                break;
            }
        } else if (thread_ == Thread::call && call_->stream_data) {
            memory_.write(call_->stream_data->source, call_->stream_data->data);
        }
        return memory_.all().subspan(address, size);
    }

    const Session& s_;
    Report& report_;
    std::array<Queue, 4> queues_;
    std::vector<Access> made_;
    std::vector<sound::Command> commands_;
    Memory memory_;
    const session::Call* call_ = nullptr;
    std::size_t next_call_ = 0;
    std::size_t next_write_ = 0;
    Thread thread_ = Thread::transfers;
    int wrong_ = 0;
    bool given_up_ = false;
    sound::Driver driver_{*this};

public:
    std::vector<session::Bytes> sent;
    std::uint64_t jobs_ahead = 0; // calls before which our transfer thread had finished one job more, see start_call
    std::uint64_t answers = 0, answer_bytes = 0, interrupts = 0, sent_bytes = 0;
};

// The driver's writes on our chip, at the original's times.
void chip_pass(const Session& s, const InStep& driver, Report& report, std::uint64_t& reads, std::uint64_t& equal_samples) {
    sound::Spu2 chip;
    for (std::size_t i = 0; i < s.accesses.size(); ++i) {
        const Access& original = s.accesses[i];
        const bool stranger = original.thread == Thread::stranger;
        const Access& a = stranger ? original : driver.made()[i];
        chip.run_to(original.cycle);
        switch (a.kind) {
        case Access::read:
            ++reads;
            if (const auto value = chip.read(a.place); value != original.value)
                report.differ("chip read", text(original) + ", our chip gives " + std::to_string(value));
            break;
        case Access::write: chip.write(a.place, static_cast<std::uint16_t>(a.value)); break;
        case Access::send:
            // Not feed(): the reference puts sound input into memory like any other data, and only that can be compared.
            chip.write_memory(a.place, stranger ? s.data[a.value].data : driver.sent[a.value]);
            chip.set_status(a.place, 0x80);
            break;
        case Access::receive: chip.set_status(a.place, 0x80); break;
        case Access::point: break;
        }
    }
    chip.run_to(s.end_cycle);
    const auto samples = chip.take_output();
    const std::size_t count = std::min(samples.size(), s.samples.size());
    if (samples.size() < s.samples.size()) report.differ("samples", "ours are fewer: " + std::to_string(samples.size()));
    for (std::size_t i = 0; i < count; ++i) {
        if (samples[i] == s.samples[i]) ++equal_samples;
        else report.differ("samples", "number " + std::to_string(i / 2) + ": " + std::to_string(samples[i]) + ", original " + std::to_string(s.samples[i]));
    }
}

double level(std::span<const std::int16_t> samples) {
    double sum = 0;
    for (const auto value : samples) sum += double{static_cast<double>(value)} * value;
    return samples.empty() ? 0 : std::sqrt(sum / static_cast<double>(samples.size()));
}

void alone(const Session& s) {
    std::vector<std::uint8_t> memory(0x200000);
    const auto put = [&](std::uint32_t address, std::span<const std::uint8_t> data) {
        address &= 0x1FFFFF;
        std::ranges::copy(data.first(std::min<std::size_t>(data.size(), memory.size() - address)), memory.begin() + address);
    };
    sound::System system(memory);
    std::size_t write = 0, data = 0;
    std::uint64_t words = 0, same = 0, envelope_off = 0, stream_off = 0, state_off = 0;
    std::vector<std::int16_t> samples;
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t number = 0; number < s.calls.size(); ++number) {
        const auto& call = s.calls[number];
        for (; write < s.writes.size() && s.writes[write].call <= number; ++write) put(s.writes[write].address, s.writes[write].data);
        // Data that other modules put into memory, for the transfers this call orders.
        for (std::size_t i = 0; i + 16 <= call.commands.size(); i += 16) {
            sound::Command command;
            std::memcpy(&command, &call.commands[i], 16);
            if (command.number != 19) continue;
            for (std::size_t k = data; k < s.data.size(); ++k)
                if (s.data[k].source == static_cast<std::uint32_t>(command.a)) {
                    put(s.data[k].source, s.data[k].data);
                    data = k + 1;
                    break;
                }
        }
        if (call.stream_data) put(call.stream_data->source, call.stream_data->data);
        system.run_to(call.cycle);
        system.call(call.function, call.commands);
        const auto part = system.take_output();
        samples.insert(samples.end(), part.begin(), part.end());
        if (call.function != 0) continue;
        const auto* answer = reinterpret_cast<const std::uint8_t*>(&system.driver().answer());
        for (std::size_t i = 0; i + 4 <= std::min<std::size_t>(call.answer.size(), 0x190); i += 4) {
            ++words;
            if (std::memcmp(answer + i, call.answer.data() + i, 4) == 0) ++same;
            else ++(i < 0xC0 ? envelope_off : i < 0x180 ? stream_off : state_off);
        }
    }
    system.run_to(s.end_cycle);
    const auto part = system.take_output();
    samples.insert(samples.end(), part.begin(), part.end());
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

    const std::size_t count = std::min(samples.size(), s.samples.size());
    std::vector<std::int16_t> difference(count);
    std::size_t equal = 0;
    for (std::size_t i = 0; i < count; ++i) {
        difference[i] = static_cast<std::int16_t>(std::clamp(samples[i] - s.samples[i], -32768, 32767));
        equal += difference[i] == 0;
    }
    std::printf("  alone: %zu calls, %.1f s of sound in %.2f s; answer words %llu, the same %llu (other: %llu envelopes, %llu stream positions, "
                "%llu states)\n", s.calls.size(), static_cast<double>(s.end_cycle) / 36864000.0, seconds, static_cast<unsigned long long>(words),
                static_cast<unsigned long long>(same), static_cast<unsigned long long>(envelope_off),
                static_cast<unsigned long long>(stream_off), static_cast<unsigned long long>(state_off));
    std::printf("  alone: samples %zu, the same %zu (%.2f %%); level original %.1f, ours %.1f, difference %.1f\n", count, equal,
                count ? 100.0 * static_cast<double>(equal) / static_cast<double>(count) : 0.0, level(std::span(s.samples).first(count)),
                level(std::span(samples).first(count)), level(difference));
}

bool compare(const std::string& path) {
    std::printf("%s\n", path.c_str());
    const Session s = session::play(path);
    std::uint64_t kinds[5] = {}, threads[4] = {};
    std::uint64_t longest = 0;
    for (const auto& a : s.accesses) { ++kinds[a.kind]; ++threads[static_cast<int>(a.thread)]; }
    for (const auto& c : s.calls) longest = std::max(longest, c.end_cycle - c.cycle);
    std::printf("  original: %s, %.1f s, %zu calls of the driver (longest %.0f samples), chip: %llu reads %llu writes %llu sends %llu receives; "
                "threads: call %llu transfers %llu interrupt %llu stranger %llu\n", s.complete ? "whole recording" : "recording is cut off",
                static_cast<double>(s.end_cycle) / 36864000.0, s.calls.size(), static_cast<double>(longest) / 768.0,
                static_cast<unsigned long long>(kinds[0]), static_cast<unsigned long long>(kinds[1]), static_cast<unsigned long long>(kinds[2]),
                static_cast<unsigned long long>(kinds[3]), static_cast<unsigned long long>(threads[0]), static_cast<unsigned long long>(threads[1]),
                static_cast<unsigned long long>(threads[2]), static_cast<unsigned long long>(threads[3]));
    Report report;
    InStep driver(s, report);
    try {
        driver.run();
    } catch (const std::exception& e) {
        report.differ("stopped", e.what());
    }
    std::map<std::uint32_t, std::uint64_t> used;
    for (const auto& command : driver.commands()) ++used[command.number];
    std::printf("  commands %zu, kinds %zu:", driver.commands().size(), used.size());
    for (const auto& [number, count] : used) std::printf(" %u(%llu)", number, static_cast<unsigned long long>(count));
    std::printf("\n");
    std::uint64_t reads = 0, equal = 0;
    if (report.total() == 0) chip_pass(s, driver, report, reads, equal);
    std::printf("  in step: %llu accesses compared (call %llu, transfers %llu, interrupt %llu in %llu interrupts), %llu bytes sent, "
                "%llu answers with %llu bytes, %llu chip reads, %llu of %zu sample values the same, %llu times a job ahead\n"
                "  DIFFERENCES: %llu\n",
                static_cast<unsigned long long>(driver.matched(Thread::call) + driver.matched(Thread::transfers) + driver.matched(Thread::interrupt)),
                static_cast<unsigned long long>(driver.matched(Thread::call)), static_cast<unsigned long long>(driver.matched(Thread::transfers)),
                static_cast<unsigned long long>(driver.matched(Thread::interrupt)), static_cast<unsigned long long>(driver.interrupts),
                static_cast<unsigned long long>(driver.sent_bytes), static_cast<unsigned long long>(driver.answers),
                static_cast<unsigned long long>(driver.answer_bytes), static_cast<unsigned long long>(reads),
                static_cast<unsigned long long>(equal), s.samples.size(), static_cast<unsigned long long>(driver.jobs_ahead),
                static_cast<unsigned long long>(report.total()));
    try {
        alone(s);
    } catch (const std::exception& e) {
        std::printf("  alone: stopped: %s\n", e.what());
        return false;
    }
    return report.total() == 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: compare <recording>...\n");
        return 2;
    }
    int bad = 0;
    for (int i = 1; i < argc; ++i) {
        try {
            bad += !compare(argv[i]);
        } catch (const std::exception& e) {
            std::printf("  STOPPED: %s\n", e.what());
            ++bad;
        }
    }
    std::printf("%d of %d recordings with differences\n", bad, argc - 1);
    return bad != 0;
}
