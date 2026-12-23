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
    const double left = last_ + refresh - now;
    const bool early = left > refresh * 0.75, off = early && early_;
    early_ = early;
    return !waited || off ? std::clamp(left, 0.001, refresh) : 0;
}

} // namespace renderer
