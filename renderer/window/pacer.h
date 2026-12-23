// When the next field of the television is due, on a screen with any rate of its own.
#pragma once

namespace renderer {

class Pacer {
public:
    static constexpr double field = 1001.0 / 60000.0; // seconds; 59.94 fields a second

    // Call it once for each refresh of the screen, with the time in seconds and the time between two refreshes. Returns how
    // many fields to run now: 0 (the last picture stays), 1, or more if the screen is slower than the television or a refresh
    // was missed. Over time it is exactly 59.94 a second. After a stop of a tenth of a second
    // it does not catch up: a PC that is too slow would only fall behind further.
    [[nodiscard]] unsigned due(double now, double refresh);
    void restart() { running_ = false; } // the next field is due at once: after a pause

private:
    static constexpr double longest = 0.1;
    bool running_ = false;
    bool early_ = false;  // the last field was shown before its time
    bool behind_ = false; // the next one was already due then
    double next_ = 0;
};

// Tells the waits for a refresh of the screen from those that end at once, because the screen is switched off.
class Refreshes {
public:
    // After each wait. Returns the seconds a timer has to sleep in its place, or 0. `waited`: there is a screen to wait for.
    [[nodiscard]] double missing(double now, bool waited, double refresh);
    void begin(double now) { last_ = now; } // the sleeping is over

private:
    double last_ = 0;
    bool early_ = false; // the last wait was too short
};

} // namespace renderer
