#pragma once

#include "screen.h"
#include "between.h"
#include "card_load.h"
#include "drawing_thread.h"
#include "window/pacer.h"
#include "window/presenter.h"

#include <atomic>

namespace ae3 {

// The game chooses the instants. Only the drawing thread keeps copies and replays lists.
struct Screen::ExtraPictures {
    Parts &p;
    explicit ExtraPictures(Parts &parts) : p(parts) {}
    void start(const Options &options);
    void report() const;
    void plan(Screen &screen, std::uint64_t field, renderer::Form form, bool shows, bool late, const renderer::Overlay &overlay);
    void queue();
    void true_picture();

    renderer::ExtraRate extra_rate;
    std::optional<CardLoad> test_load;
    std::unique_ptr<Between> between;
    unsigned limit = 0;
    std::uint64_t extras = 0, measured = 0;
    double extra_time = 0, extra_card = 0, estimate = 0, saved_cost = 0;
    bool saved = false;
    std::atomic<bool> warned = false, extra_failed = false;
    bool no_room = false;  // the card was full while it had the copies for the pictures in between
    unsigned failures = 0; // of pictures in between on this device
    unsigned unused = 0;   // so many true pictures in a row had none in between
    std::uint64_t retry_at = 0; // game thread
    std::atomic<std::uint64_t> newest = 0;
    unsigned waits = 0; // so many true pictures in a row had to wait for the extra one before them
    // Many PCs manage the pictures in between in one place and not in the next. Each attempt can cost a picture of the game, so the pause after one that did not
    // hold for some seconds is longer than the one before.
    static constexpr unsigned trial = 60; // fields
    unsigned tried = 0, without = 0; // of the last attempt: fields that should have got some, and those that did not
    std::atomic<bool> gives_up = false;
    double pause = 1; // seconds, game thread

    void tried_one(bool got_some);
    void under_load();
    void leave_out(const std::exception &problem);
    void save_for_extras(std::uint64_t number);
    void draw_between(const DrawingThread::Replay &replay, const std::array<std::uint64_t, 15> &r,
                      bool second, renderer::Form shape, const std::filesystem::path &file,
                      renderer::Pacer::Pictures plan, const renderer::Overlay &overlay, std::uint64_t number);
};

} // namespace ae3
