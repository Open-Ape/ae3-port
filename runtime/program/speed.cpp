#include "speed.h"

#include "clock.h"
#include "graphics.h"
#include "hardware.h"
#include "log.h"

#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <cstdio>

namespace ae3 {

Speed speed;

namespace {

constexpr std::uint64_t part_in_test = 300; // fields
std::uint64_t part_in_log() { return PictureClock::fields_in_a_minute() / 2; }

std::int64_t now()
{
    LARGE_INTEGER count;
    QueryPerformanceCounter(&count);
    return count.QuadPart;
}

double milliseconds(std::int64_t ticks)
{
    static const double each = [] {
        LARGE_INTEGER second;
        QueryPerformanceFrequency(&second);
        return 1000.0 / static_cast<double>(second.QuadPart);
    }();
    return static_cast<double>(ticks) * each;
}

std::uint64_t cycles_of_thread()
{
    ULONG64 cycles = 0;
    QueryThreadCycleTime(GetCurrentThread(), &cycles);
    return cycles;
}

double cycles_in_a_millisecond() // the processor's counter against the clock of Windows
{
    static const std::int64_t began = now();
    static const std::uint64_t first = __rdtsc();
    const double time = milliseconds(now() - began);
    return time > 1 ? static_cast<double>(__rdtsc() - first) / time : 1e9;
}

} // namespace

void Speed::field_ends()
{
    ended_ = now();
    cycles_at_end_ = cycles_of_thread();
    since_ = ended_;
    longest_ = 0;
    slowest_ = "none";
    cost_ = {};
    picture_ = 0;
    show_ = 0;
    paused_ = 0;
}

void Speed::step(const char *name)
{
    if (!into_log_ || menu_began_) return;
    const auto current = now() - paused_;
    if (current - since_ > longest_) {
        longest_ = current - since_;
        slowest_ = name;
    }
    since_ = current;
}

void Speed::menu(bool opened)
{
    if (opened) menu_began_ = now();
    else if (menu_began_) {
        paused_ += now() - menu_began_;
        menu_began_ = 0;
    }
}

namespace {

void details(const char *reason, std::uint64_t picture, const renderer::DrawingCost &cost)
{
    using Cost = renderer::DrawingCost;
    const auto most = cost.longest();
    tell("%s picture %llu, longest draw step %s %.2f ms, texture %.2f ms, upload %.2f ms, "
         "texture store %s%zu entries, %zu bytes, %llu made, %llu dropped, queue wait %.2f ms, "
         "%u timeouts, %u extra misses, %u occluded presents",
         reason, static_cast<unsigned long long>(picture), Cost::names[most], cost.ms(most),
         cost.ms(Cost::texture), cost.ms(Cost::upload), cost.store.available ? "" : "unavailable, ",
         cost.store.count, cost.store.bytes, static_cast<unsigned long long>(cost.store.made),
         static_cast<unsigned long long>(cost.store.dropped), cost.queue_ms, cost.timeouts, cost.extra_misses, cost.occluded);
}

} // namespace

void Speed::stopped() const
{
    const auto active = drawing_step_.load(std::memory_order_relaxed);
    tell("Watchdog at %s, drawing thread in %s, last texture store %zu bytes, last queue wait %.2f ms",
         stage_.load(std::memory_order_relaxed),
         active < renderer::DrawingCost::count ? renderer::DrawingCost::names[active] : "between timed steps",
         store_bytes_.load(std::memory_order_relaxed), queue_ms_.load(std::memory_order_relaxed));
}

void Speed::delay(std::uint64_t field, const char *where, double ms, std::uint64_t picture, const renderer::DrawingCost &cost)
{
    // Keep the longest step when several parts of the same field were slow.
    if (!last_delay_ || last_delay_->field != field || ms > last_delay_->ms)
        last_delay_ = Delay{field, picture, where, ms, cost};
}

void Speed::refresh_delay(std::uint64_t field, double ms)
{
    if (!into_log_) return;
    delay(field, "refresh wait", ms, picture_, cost_);
    details("Refresh delay", picture_, cost_);
}

void Speed::drawing(std::uint64_t field, const renderer::DrawingCost &cost, bool standalone, unsigned mark)
{
    if (!into_log_) return;
    store_bytes_.store(cost.store.bytes, std::memory_order_relaxed);
    queue_ms_.store(cost.queue_ms, std::memory_order_relaxed);
    if (mark) {
        tell("F9 mark %u completed at picture %llu", mark, static_cast<unsigned long long>(field));
        details("Marked", field, cost);
        if (last_delay_) {
            const auto &last = *last_delay_;
            tell("Last delay before collecting mark %u, field %llu, %s %.2f ms",
                 mark, static_cast<unsigned long long>(last.field), last.where, last.ms);
            details("Delayed", last.picture, last.cost);
        }
    }
    // The pause menu and the last drain have no matching call to shown().
    if (standalone || menu_began_) return display_times(field, cost, true);
    picture_ = field;
    cost_ = cost;
}

void Speed::display_times(std::uint64_t picture, const renderer::DrawingCost &cost, bool standalone)
{
    using Cost = renderer::DrawingCost;
    Cost::Clock::duration total{};
    for (auto span : cost.times) total += span;
    if ((standalone || show_ < 50) && total < std::chrono::milliseconds(50)) return;
    const auto most = cost.longest();
    const bool handoff = !standalone && milliseconds(longest_) > cost.ms(most);
    delay(hardware.fields(), handoff ? slowest_ : Cost::names[most],
          handoff ? milliseconds(longest_) : cost.ms(most), picture, cost);
    details("Display delay", picture, cost);
    // These intervals are exclusive. GPU execution of the texture filters
    // is part of the card's overall time, not the CPU mip checks here.
    tell("Display timings field %llu, picture %llu (ms): handoff %.2f, longest %s %.2f, frame wait %.2f, "
         "resize %.2f, queue depth %.2f, GPU wait %.2f, prepare lists %.2f, submit %.2f, Present %.2f, "
         "pipeline %.2f, texture %.2f, sharpen mip checks %.2f, upload %.2f, extra pictures %.2f",
         hardware.fields(), static_cast<unsigned long long>(picture), standalone ? 0.0 : show_,
         standalone ? "separate picture" : slowest_, standalone ? 0.0 : milliseconds(longest_),
         cost.ms(Cost::wait), cost.ms(Cost::resize), cost.ms(Cost::latency), cost.ms(Cost::idle),
         cost.ms(Cost::prepare), cost.ms(Cost::submit), cost.ms(Cost::present), cost.ms(Cost::pipeline),
         cost.ms(Cost::texture), cost.ms(Cost::sharpening), cost.ms(Cost::upload), cost.ms(Cost::extra));
}

void Speed::other_threads(std::int64_t lists, std::int64_t drawing, std::uint64_t read_backs)
{
    beside_now_ = lists;
    drawing_now_ = drawing;
    read_backs_now_ = read_backs;
}

void Speed::shown(bool has_picture, std::optional<bool> late)
{
    show_ = milliseconds(now() - ended_ - paused_);
    has_picture_ = has_picture;
    late_ = late;
    if (into_log_) display_times(picture_, cost_, false);
}

void Speed::field_starts()
{
    waiting_for("game work");
    const std::int64_t last = began_;
    began_ = now();
    const std::uint64_t accesses = hardware.accesses();
    const std::int64_t lists = graphics.time();
    if (last) {
        const double work = milliseconds(ended_ - last), whole = work + show_, field_time = 1000 * PictureClock::seconds_of_a_field();
        // Keep individual overruns beside the archive opens in the play log.
        // Exclude pacing sleeps and keep wall time out of deterministic test logs.
        if (into_log_ && whole >= field_time) {
            const auto most = cost_.longest();
            tell("Slow field %llu: %.2f ms work, %.2f ms submitting lists, %.2f ms presenting, %llu GPU readbacks"
                 ", longest handoff %s %.2f ms, picture %llu longest %s %.2f ms (wait %.2f, resize %.2f, depth %.2f, present %.2f ms)",
                 hardware.fields(), work, milliseconds(lists - lists_), show_, read_backs_now_ - read_backs_,
                 slowest_, milliseconds(longest_), static_cast<unsigned long long>(picture_),
                 renderer::DrawingCost::names[most], cost_.ms(most), cost_.ms(renderer::DrawingCost::wait),
                 cost_.ms(renderer::DrawingCost::resize), cost_.ms(renderer::DrawingCost::latency), cost_.ms(renderer::DrawingCost::present));
        }
        if (into_log_ && whole >= 50) {
            // Work and handoff can both be slow, or neither alone may reach 50 ms.
            delay(hardware.fields(), "game work", work, picture_, cost_);
            delay(hardware.fields(), slowest_, milliseconds(longest_), picture_, cost_);
            if (show_ < 50) details("Field delay", picture_, cost_);
        }
        recent_ = recent_ == 0 ? whole : recent_ + (whole - recent_) / 40;
        for (Part *p : {&part_, &all_}) {
            p->fields++;
            p->work += work;
            p->show += show_;
            p->longest = std::max(p->longest, whole);
            p->late += late_.value_or(whole > field_time);
            p->left_out += !has_picture_;
            p->accesses += accesses - accesses_;
            p->lists += milliseconds(lists - lists_);
            p->cycles += cycles_at_end_ - cycles_;
            p->beside += milliseconds(beside_now_ - beside_);
            p->drawing += milliseconds(drawing_now_ - drawing_);
            p->read_backs += read_backs_now_ - read_backs_;
        }
        if (part_.fields == (into_log_ ? part_in_log() : part_in_test))
            next_part();
    }
    accesses_ = accesses;
    lists_ = lists;
    beside_ = beside_now_;
    drawing_ = drawing_now_;
    read_backs_ = read_backs_now_;
    cycles_ = cycles_of_thread();
    (void)cycles_in_a_millisecond(); // its clock starts with the first field
}

void Speed::tell_part(const char *what, const Part &p) const
{
    const auto fields = static_cast<double>(p.fields);
    char text[600];
    std::snprintf(text, sizeof text, "%s: %.2f ms for a field (%.2f of the processor), of it %.2f for handing over the drawing lists; %.2f beside it on the thread that runs them and %.2f on the one that draws (%.2f read backs from the card); %.2f waiting for that; the longest %.1f; %.1f %% were late, %.1f %% have not been shown; %.0f accesses to registers for a field",
                  what, p.work / fields, static_cast<double>(p.cycles) / cycles_in_a_millisecond() / fields, p.lists / fields, p.beside / fields, p.drawing / fields, static_cast<double>(p.read_backs) / fields, p.show / fields, p.longest, 100 * static_cast<double>(p.late) / fields, 100 * static_cast<double>(p.left_out) / fields, static_cast<double>(p.accesses) / fields);
    if (into_log_)
        return tell("%s", text);
    std::printf("%s\n", text);
    std::fflush(stdout);
}

void Speed::next_part()
{
    char what[64];
    std::snprintf(what, sizeof what, "Speed, fields %llu to %llu", static_cast<unsigned long long>(part_.first), static_cast<unsigned long long>(part_.first + part_.fields - 1));
    tell_part(what, part_);
    part_ = {};
    part_.first = hardware.fields();
}

void Speed::tell_all()
{
    if (part_.fields)
        next_part();
    if (all_.fields)
        tell_part("Speed of the whole run", all_);
}

} // namespace ae3
