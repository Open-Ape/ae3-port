#include "log.h"

#include "clock.h"

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <iterator>
#include <share.h>
#include <stdexcept>
#include <string>

namespace ae3 {

static std::FILE *log_file;
static std::atomic<bool> whole{true};
static thread_local bool owns_log = false;
static std::atomic<std::uint64_t> last_cycle{0};

// Other threads can log between fields, while the game is advancing the clock.
std::uint64_t publish_log_time()
{
    const auto now = console_time.now();
    last_cycle.store(now, std::memory_order_relaxed);
    return now;
}

void open_log(const std::filesystem::path &file)
{
    log_file = _wfsopen(file.c_str(), L"wb", _SH_DENYWR); // others may read it while the game runs
    if (!log_file)
        throw std::runtime_error("Cannot write " + file.string() + ".");
    owns_log = true;
    publish_log_time();
}

void close_log()
{
    if (log_file)
        std::fclose(log_file);
    log_file = nullptr;
    owns_log = false;
}

void tell(const char *format, ...)
{
    if (!log_file)
        return;
    // In whole numbers: a line can come from the exception handler, and there floats are rounded as the game wants it.
    constexpr std::uint64_t second = Clock::cycles_per_second, parts = 1'000'000;
    const std::uint64_t now = owns_log ? publish_log_time() : last_cycle.load(std::memory_order_relaxed);
    const std::uint64_t time = now / second * parts + (now % second * parts + second / 2) / second;
    char head[48];
    std::snprintf(head, sizeof head, "%4llu.%06llu  ", static_cast<unsigned long long>(time / parts), static_cast<unsigned long long>(time % parts));
    va_list rest, again;
    va_start(rest, format);
    va_copy(again, rest);
    std::string line(static_cast<std::size_t>(std::max(0, std::vsnprintf(nullptr, 0, format, rest))) + 1, '\0');
    std::vsnprintf(line.data(), line.size(), format, again);
    va_end(again);
    va_end(rest);
    line.back() = '\n';
    line.insert(0, head);
    const bool written = std::fwrite(line.data(), 1, line.size(), log_file) == line.size(); // in one piece: the drawing thread has something to tell as well
    if (std::fflush(log_file) != 0 || !written) // at once: the last line counts most when a program ends in an unexpected way
        whole = false;
}

struct Remembered {
    std::uint64_t time;
    const char *what;
    std::uint32_t numbers[4];
};
static Remembered last_calls[200];
static std::uint64_t calls_so_far;

void remember(const char *what, std::uint64_t a, std::uint64_t b, std::uint64_t c, std::uint64_t d)
{
    last_calls[calls_so_far++ % std::size(last_calls)] = {console_time.now(), what, {static_cast<std::uint32_t>(a), static_cast<std::uint32_t>(b), static_cast<std::uint32_t>(c), static_cast<std::uint32_t>(d)}};
}

void tell_remembered()
{
    tell("The last calls of the kernel and of the second processor, the newest at the end:");
    for (std::uint64_t i = calls_so_far > std::size(last_calls) ? calls_so_far - std::size(last_calls) : 0; i < calls_so_far; i++) {
        const Remembered &r = last_calls[i % std::size(last_calls)];
        tell("  %llu.%06llu  %s(%X, %X, %X, %X)", static_cast<unsigned long long>(r.time / Clock::cycles_per_second),
             static_cast<unsigned long long>(r.time % Clock::cycles_per_second * 1'000'000 / Clock::cycles_per_second), r.what, r.numbers[0], r.numbers[1], r.numbers[2], r.numbers[3]);
    }
}

bool log_is_whole() { return whole; }

} // namespace ae3
