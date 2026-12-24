#include "pacer.h"

#include <algorithm>
#include <cmath>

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
    for (next_ += field; now - next_ > (behind_ ? 0.65 : 0.35) * field; next_ += field) ++fields;
    behind_ = now > next_;
    return fields;
}

double Refreshes::missing(double now, bool waited, double refresh) {
    // One short wait only means that this thread was woken late the time before. A timer would then keep it beside the
    // refreshes. A real screen cannot give two of them in a row.
    const bool early = now - woken_ < refresh * 0.25, off = early && early_;
    early_ = early;
    return !waited || off ? std::clamp(last_ + refresh - now, 0.001, refresh) : 0;
}

void Refreshes::begin(double now, double refresh) { woken_ = now, begun(now, refresh); }

void Refreshes::begun(double now, double refresh) {
    // A thread is woken late now and then, but never early. So a refresh is where the one before lets expect it, unless this one was there sooner.
    last_ = std::min(now, last_ + std::max(0.0, std::round((now - last_) / refresh)) * refresh);
}

double Refreshes::passed(double now, double refresh, double taken) {
    const bool counts = taken > last_ + refresh / 2; // else it is the refresh that is known already
    if (counts) begun(taken, refresh);
    const double since = std::floor((now - last_) / refresh);
    return since >= 1 ? last_ += since * refresh : counts ? taken : 0;
}

} // namespace renderer
