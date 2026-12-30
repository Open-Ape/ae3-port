#pragma once
// How long this PC needs for the fields of the game, without the time that it waits for the next one. Goes into the log, so that a report about a slow
// place has numbers.
#include "drawing_cost.h"
#include <atomic>
#include <cstdint>
#include <optional>

namespace ae3 {

class Speed {
public:
    // From the function for the start of a field: when the game has finished one, when its picture is on its way, and when the game goes on
    void field_ends();
    void menu(bool opened); // the player's time in the menu is not the cost of showing the field
    void shown(bool has_picture = true, std::optional<bool> late = {}); // no picture: it is left out. Without a word about `late` it is what takes longer than a field
    // Since the start of the program: how long the thread that runs the lists and the one that draws have worked, and how often that one had to
    // wait for something from the card
    void other_threads(std::int64_t lists, std::int64_t drawing, std::uint64_t read_backs);
    void field_starts();
    void step(const char *name);
    void drawing(std::uint64_t field, const renderer::DrawingCost &cost, bool standalone, unsigned mark);
    void refresh_delay(std::uint64_t field, double ms);
    void watch_drawing() { renderer::DrawingStep::watch(drawing_step_); }
    void waiting_for(const char *stage) { stage_.store(stage, std::memory_order_relaxed); } // string literals only
    void stopped() const; // watchdog thread

    double recent() const { return recent_; } // milliseconds for a field, a mean over about a second
    void into_log(bool on) { into_log_ = on; } // otherwise to the standard output: the log of a test has to be the same each time
    void tell_all(); // the table for the whole run, at its end

private:
    struct Part { // half a minute of the game, less in a test
        std::uint64_t first = 0, fields = 0, late = 0, left_out = 0, accesses = 0;
        double work = 0, show = 0, longest = 0, lists = 0, beside = 0, drawing = 0; // beside: lists on their own thread
        std::uint64_t read_backs = 0;
        std::uint64_t cycles = 0; // of the processor, that the thread really had: less than `work` when other programs take turns with it
    };
    void next_part();
    void display_times(std::uint64_t picture, const renderer::DrawingCost &cost, bool standalone);
    void delay(std::uint64_t field, const char *where, double ms, std::uint64_t picture, const renderer::DrawingCost &cost);

    struct Delay {
        std::uint64_t field, picture;
        const char *where;
        double ms;
        renderer::DrawingCost cost;
    };
    std::optional<Delay> last_delay_;
    // The watchdog cannot wait for a drawing ticket or inspect live renderer objects.
    std::atomic<const char *> stage_{"starting"};
    std::atomic<unsigned> drawing_step_{renderer::DrawingCost::count};
    std::atomic<std::size_t> store_bytes_{0};
    std::atomic<double> queue_ms_{0};
    void tell_part(const char *what, const Part &part) const;

    Part part_, all_;
    std::uint64_t picture_ = 0;
    renderer::DrawingCost cost_;
    const char *slowest_ = "none";
    std::int64_t since_ = 0, longest_ = 0;
    std::int64_t began_ = 0, ended_ = 0;
    std::int64_t paused_ = 0, menu_began_ = 0;
    double recent_ = 0, show_ = 0;
    bool has_picture_ = true;
    std::optional<bool> late_;
    std::uint64_t accesses_ = 0, cycles_ = 0, cycles_at_end_ = 0;
    std::int64_t lists_ = 0, beside_ = 0, beside_now_ = 0, drawing_ = 0, drawing_now_ = 0;
    std::uint64_t read_backs_ = 0, read_backs_now_ = 0;
    bool into_log_ = false;
};
extern Speed speed;

} // namespace ae3
