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
    // Whether a field gets a picture, if `more` fields are due behind it. `waits`: the picture before is not on its way to the screen yet, so
    // this one would hold the game up until the next refresh. Then it is left out, and the game gets ahead by one. In any other case that gains
    // nothing: a PC that is too slow for the game would only show less of it. On a screen much faster than the television nothing waits for long.
    [[nodiscard]] static constexpr bool shows(unsigned more, double refresh, bool waits) { return !more || !waits || refresh < 0.6 * field; }
    void restart() { running_ = false; } // the next field is due at once: after a pause

private:
    static constexpr double longest = 0.1;
    bool running_ = false;
    bool early_ = false;  // the last field was shown before its time
    bool behind_ = false; // the next one was already due then
    double next_ = 0;
};

// When the screen begins its refreshes, for a thread that waits for them. Tells the waits from those that end at once, because the screen
// is switched off, and knows which refresh a thread has missed.
class Refreshes {
public:
    // After each wait. Returns the seconds a timer has to sleep in its place, or 0. `waited`: there is a screen to wait for.
    [[nodiscard]] double missing(double now, bool waited, double refresh);
    void begin(double now, double refresh); // the sleeping is over
    // Before each wait: the time of the last refresh that has begun since the one of begin() or of this, or 0 if none has. Then the thread was
    // busy for longer than that, and there is nothing to wait for: what it would have done at that refresh, it does best at once. If it waited for
    // the next one, a field that takes a little too long would cost a whole refresh, and the two fields that are due after it as well, if they
    // do not fit into one refresh together. A PC that needs more than half of a refresh for a field would show only every second one from then on.
    // `taken`: when the screen has last taken a picture for which the next one had to wait, or 0. It does that at a refresh. The thread often comes from
    // the wait for that very picture, some hundredths of a millisecond later, and its own clock is not so exact: Windows says 59 for 59.94 a second.
    [[nodiscard]] double passed(double now, double refresh, double taken);

private:
    void begun(double now, double refresh); // the screen has just begun a refresh, or a little before
    double last_ = 0;    // the last refresh
    double woken_ = 0;   // the end of the last wait. That can be a good while after the refresh
    bool early_ = false; // the last wait was too short
};

} // namespace renderer
