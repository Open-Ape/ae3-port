#include "pacer.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace renderer {

unsigned Pacer::due(double now, double refresh) {
    // Also when the clock has jumped back: otherwise the picture would stand still until it is where it was.
    if (!running_ || std::abs(now - next_) > longest) running_ = true, early_ = behind_ = false, next_ = now;
    const double late = now - next_;
    // The nearest refresh would be the one at most half a refresh early. Where the times of screen and fields slide past each
    // other slowly (60, 120 Hz), small errors of the clock would then change the decision to and fro for seconds, visible as
    // trembling. So the side it is on has to be left by some distance.
    if (late < (early_ ? -0.65 : -0.35) * refresh) return 0;
    early_ = late < 0;
    unsigned fields = 1;
    // On a screen slower than the television, the same distance keeps the number of fields for each picture from trembling.
    for (next_ += field_; now - next_ > (behind_ ? 0.65 : 0.35) * field_; next_ += field_) ++fields;
    behind_ = now > next_;
    return fields;
}

bool Pacer::shows(unsigned more, double refresh, bool waits, double since, double took) {
    // A game often does most of its work in every second field. So the next one takes as long as the one before this did.
    const double next = std::exchange(before_, took);
    return !more || !(waits || since + next < refresh) || refresh < 0.6 * field_;
}

Pacer::Pictures Pacer::pictures(double since, double refresh, unsigned limit) {
    if (!running_ || !(refresh > 0 && refresh < 1.0 / 60) || (limit && limit <= 60) || field_ != usual_) {
        credit_ = 0;
        return {};
    }
    // Predict the first refresh that due() will give to the following field,
    // using its actual phase. With 90 Hz this gives alternating pairs and singles.
    const auto until = std::ceil((next_ - since) / refresh - (early_ ? 0.65 : 0.35) - 1e-8);
    const auto slots = static_cast<unsigned>(std::clamp(until, 1.0, 64.0));
    if (!limit || limit * refresh >= 1) {
        credit_ = 0;
        return {slots, slots, refresh, since};
    }
    // Keep the remainder if the player chose a lower rate. Missed time never
    // becomes a burst of pictures after a pause or a change of monitor.
    credit_ += limit * field_ - 1;
    const auto extras = std::min(slots - 1, static_cast<unsigned>(std::max(0.0, credit_)));
    credit_ = std::clamp(credit_ - extras, 0.0, 2.0);
    return {1 + extras, slots, refresh, since};
}

double Refreshes::missing(double now, bool waited, double refresh) {
    // One short wait only means that this thread was woken late the time before. A timer would then keep it beside the
    // refreshes. A real screen cannot give two of them in a row.
    const bool early = now - woken_ < refresh * 0.25, off = early && early_;
    early_ = early, slept_ = !waited || off;
    return slept_ ? std::clamp(last_ + refresh - now, 0.001, refresh) : 0;
}

// Windows gives the rate as a whole number, and 60 can mean 59.94 or 59.79. So the real time between two refreshes may be a little longer than `refresh`. Without
// room for that, this clock would get ahead of the screen by a millisecond in a second. A timer keeps to what it is told.
void Refreshes::begin(double now, double refresh) { woken_ = now, begun(now, refresh, slept_ ? refresh : 1.02 * refresh); }

void Refreshes::begun(double now, double refresh, double longest) {
    // A thread is woken late now and then, but never early. So a refresh is where the one before lets expect it, unless this one was there sooner.
    last_ = known_ ? std::min(now, last_ + std::max(0.0, std::round((now - last_) / refresh)) * longest) : now;
    known_ = true;
}

double Refreshes::passed(double now, double refresh, double taken) {
    const bool counts = taken > last_ + refresh / 2; // else it is the refresh that is known already
    if (counts) begun(taken, refresh, 1.02 * refresh);
    if (!known_) return 0;
    const double since = std::floor((now - last_) / refresh);
    return since >= 1 ? last_ += since * refresh : counts ? taken : 0;
}

} // namespace renderer
