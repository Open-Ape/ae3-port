#pragma once
// What the person in front of the screen gets besides picture and sound: a sentence when something is wrong, and an end when the game stands still.
#include <cstdint>
#include <functional>
#include <limits>
#include <string>

namespace ae3 {

// A window with this text and a button. Waits until it is closed. UTF-8.
void show_message(const std::string &text);
bool ask(const std::string &question); // the same with Yes and No

// Before anything else: no windows of the C runtime or of Windows, neither for a failed assertion nor for a crash. What ends the program unexpectedly
// is handed to `last_words`, as one sentence, and then the program ends.
void no_silent_end(void (*last_words)(const std::string &sentence));

// How long the game has stood still, for somebody who looks four times a second.
class Stillness {
public:
    // While the game waits for something outside of it: for the player, for a drive that is starting up, for a new graphics card. The console would wait as
    // long, so this time never counts, and not afterwards either.
    static constexpr double for_ever = std::numeric_limits<double>::infinity();

    enum class Verdict { fine, too_long, hopeless }; // hopeless: five seconds later still
    Verdict look(double now, std::uint64_t field, double patience); // in seconds
    void forget() { still_ = 0; }

private:
    double last_ = 0, still_ = 0, patience_ = -1;
    std::uint64_t field_ = ~0ull;
};

// Looks from a thread of its own whether the game still comes to the end of its fields. Standing still for longer than `patience`, in seconds of this PC,
// ends the game with a report. If this program itself is what stands still, `hopeless` is called with a sentence, and then the program ends.
class Watchdog {
public:
    Watchdog(std::function<double()> patience, std::function<void(const std::string &)> hopeless); // both are called on that thread
    ~Watchdog();

private:
    struct Parts;
    Parts *parts_;
};

} // namespace ae3
