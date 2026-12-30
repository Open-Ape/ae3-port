// When the next field of the television is due, on a screen with any rate of its own.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>

namespace renderer {

class Pacer {
public:
    static constexpr double field = 1001.0 / 60000.0; // seconds; 59.94 fields a second on an American or a Japanese television
    // `interval`: seconds per field. A European television shows 50 fields in a second.
    explicit Pacer(double interval = field) : usual_(interval), field_(interval) {}

    // Game thread. Only the time between fields on this PC changes. Unlimited runs bypass the pacer.
    void set_speed(unsigned percent) {
        const double interval = percent == 100 ? usual_ : usual_ * 100 / std::clamp(percent, 25u, 400u);
        if (interval != field_) field_ = interval, restart();
    }

    // Call it once for each refresh of the screen, with the time in seconds and the time between two refreshes. Returns how
    // many fields to run now: 0 (the last picture stays), 1, or more if the screen is slower than the television or a refresh
    // was missed. Over time it is exactly the television's rate. After a stop of a tenth of a second it does not catch up: a PC that is too slow would only fall behind further.
    [[nodiscard]] unsigned due(double now, double refresh);
    // Whether a field gets a picture, if `more` fields are due behind it. Ask for each field, when the game is done with it. `waits`: the picture before
    // is not on its way to the screen yet, so this one would hold the game up until the next refresh. Then it is left out, and the game gets ahead by
    // one. `since`: seconds since the refresh for which they are due. If the next field is done before the next refresh as well, only that newer one
    // is shown: a screen slower than the television always asks for some fields more than it can show. `took`: seconds that the game has needed for this
    // field, for a guess at the next one. In any other case it gains nothing to leave one out: a PC that is too slow for the game would only show
    // less of it. On a screen much faster than the television nothing waits for long.
    [[nodiscard]] bool shows(unsigned more, double refresh, bool waits, double since, double took);
    struct Pictures {
        unsigned count = 1, slots = 1; // including the true picture, always first
        double refresh = 0;
        double since = 0; // the refresh for which the field is due
        unsigned slot(unsigned i) const { return (i * slots + count / 2) / count; } // so many refreshes behind the true one
        float share(unsigned i) const { return static_cast<float>(slot(i)) / slots; } // as far as the game would be then: 120 pictures do not lie evenly on 144 refreshes
    };
    // Call once per field, after due(). A limit of zero means the screen's own rate.
    [[nodiscard]] Pictures pictures(double since, double refresh, unsigned limit);
    void restart() { running_ = false; credit_ = 0; } // the next field is due at once: after a pause

private:
    static constexpr double longest = 0.1;
    const double usual_;
    double field_;
    bool running_ = false;
    bool early_ = false;  // the last field was shown before its time
    bool behind_ = false; // the next one was already due then
    double next_ = 0;
    double before_ = 0; // seconds that the last field has taken
    double credit_ = 0;
};

// A PC that can usually make one picture in between but only sometimes two
// gives steadier motion with one every time. Try the full rate again after
// two seconds. The screen's own short fields (e.g. 239 Hz) are not misses.
class ExtraRate {
public:
    // Leave enough time for all the pictures the player and screen ask for.
    static unsigned budget(double refresh, unsigned limit) {
        if (!(refresh > 0)) return 1;
        const double rate = std::min(1.0 / refresh, limit ? double(limit) : 240.0);
        return rate >= 210 ? 4 : rate >= 170 ? 3 : rate >= 110 ? 2 : 1;
    }
    [[nodiscard]] bool limited(std::uint64_t field) const { return field < retry_; }
    // Game thread, before any vector work is scheduled.
    void limit(Pacer::Pictures& plan, std::uint64_t field) const {
        if (limited(field)) plan.count = std::min(plan.count, 2u);
    }
    // Drawing thread. Count only fields asking for more than one extra.
    void shown(std::uint64_t field, unsigned wanted, unsigned made) {
        if (wanted <= 2 || field < retry_) return;
        if (field > last_ + 12) trouble_ = 0;
        last_ = field;
        if (made + 1 < wanted) trouble_ += 3;
        else if (trouble_) --trouble_;
        if (trouble_ >= 18) {
            retry_ = field + 120;
            trouble_ = 0;
        }
    }
private:
    std::atomic<std::uint64_t> retry_ = 0;
    std::uint64_t last_ = 0;
    unsigned trouble_ = 0;
};

// Leave one late picture out immediately. Stop collecting lists only after a
// second miss nearby or a failed trial. A busy loading screen must not turn
// off the smoother pictures for minutes after play resumes.
class ExtraPause {
public:
    bool ready(std::uint64_t field) const { return field >= retry_; }
    bool miss(std::uint64_t field, bool failed) {
        const bool pair = missed_ && field - last_ <= 12;
        last_ = field;
        missed_ = !failed && !pair;
        if (missed_) return false;
        wait_ = field < retry_ + 300 ? std::min(480u, wait_ * 2) : 60u;
        retry_ = field + wait_;
        return true;
    }
private:
    bool missed_ = false;
    unsigned wait_ = 30;
    std::uint64_t last_ = 0, retry_ = 0;
};

// The queue in front of the screen. After a late picture the ones behind it wait for each other, each until the screen has taken the one before, and from then on
// all of them are seen a refresh later than they could be. For a PC that needs nearly all of its time that is a good thing: the next late one is not seen. A PC
// with time to spare would only answer the buttons later. There one picture is left out, and the queue is empty again.
class Reserve {
public:
    // For each picture, from the thread that draws: how long it had to wait for the one before, and how long the card has worked for the last field that it has told
    // the time of. One that did not have to wait would have been late without the queue. One that waited for longer than the card works would have been in time.
    // Between the two nobody knows, because the card does a part of its work while the processor does its own: that takes back what two pictures in time have said.
    // One with little time to spare says less than one with much: it can be the only one of its kind, for example because a thread has woken up late, and must
    // not hide what the others say.
    void waited(double seconds, double card, double refresh) {
        if (seconds <= 0) {
            spare_ = 0, too_much_ = false;
            return;
        }
        const double left = seconds - card;
        spare_ = left <= 0 ? std::max(0.0, spare_ - 2 * refresh) : spare_ + (left > refresh / 3 ? refresh : refresh / 4);
        if (spare_ > 2) too_much_ = true, spare_ = 0; // one late picture in these seconds, and the queue was good for something
    }
    // For each picture that would be shown, from the game's thread: whether it is this one that is left out.
    [[nodiscard]] bool takes_one() { return too_much_.exchange(false); }

private:
    double spare_ = 0; // so many seconds of pictures that did not need the queue, without one that did
    std::atomic<bool> too_much_ = false;
};

// When the screen begins its refreshes, for a thread that waits for them. Tells the waits from those that end at once, because the screen
// is switched off, and knows which refresh a thread has missed.
class Refreshes {
public:
    // After each wait. Returns the seconds a timer has to sleep in its place, or 0. `waited`: there is a screen to wait for.
    [[nodiscard]] double missing(double now, bool waited, double refresh);
    void begin(double now, double refresh); // the wait is over, or the sleeping
    // Before each wait: the time of the last refresh that has begun since the one of begin() or of this, or 0 if none has. Then the thread was
    // busy for longer than that, and there is nothing to wait for: what it would have done at that refresh, it does best at once. If it waited for
    // the next one, a field that takes a little too long would cost a whole refresh, and the two fields that are due after it as well, if they
    // do not fit into one refresh together. A PC that needs more than half of a refresh for a field would show only every second one from then on.
    // `taken`: when the screen has last taken a picture for which the next one had to wait, or 0. It does that at a refresh. The thread often comes from
    // the wait for that very picture, some hundredths of a millisecond later, and its own clock is not so exact: Windows says 59 for 59.94 a second.
    [[nodiscard]] double passed(double now, double refresh, double taken);

private:
    void begun(double now, double refresh, double longest); // the screen has just begun a refresh, or a little before
    double last_ = 0;    // the last refresh
    double woken_ = 0;   // the end of the last wait. That can be a good while after the refresh
    bool known_ = false; // a refresh has been seen: until then the clock says nothing about them
    bool early_ = false; // the last wait was too short
    bool slept_ = false; // a timer took its place
};

} // namespace renderer
