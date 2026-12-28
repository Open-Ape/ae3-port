#include "sound_stream.h"

#include <xmmintrin.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace platform {
namespace {

constexpr double too_much = 0.100; // over the target: only after a stop of this program, or while the game runs too fast

// For once_more(), in pairs at 48,000 a second. Going back by 8 to 20 ms: every tone above 50 Hz has a whole number of waves in there,
// and the ear does not hear two beats yet.
constexpr std::size_t least_back = 384, most_back = 960;
constexpr std::size_t compared = 480;
constexpr std::size_t longest_change = 240, shortest_change = 64; // the fade from one place into the other
constexpr std::size_t past = most_back + compared;
constexpr std::size_t shortest_silence = 96; // 2 ms: no wave that can be heard stays near its zero for so long

// For stretch(), in pairs at 48,000 a second: a piece, the fade into the next one, and how much later than it should a piece may begin
constexpr std::size_t hop = 960, join = 480, search = 960;

double bessel(double x) { // I0
    double sum = 1, term = 1;
    for (int k = 1; term > sum * 1e-12; ++k) term *= x * x / (4.0 * k * k), sum += term;
    return sum;
}

// How alike two pieces are: 1 is the same, 0 has nothing in common, or is silent on one side only.
float alike(const float* a, const float* b, std::size_t samples) {
    __m128 both = _mm_setzero_ps(), alone = both;
    for (std::size_t i = 0; i < samples; i += 4) {
        const __m128 x = _mm_loadu_ps(a + i), y = _mm_loadu_ps(b + i);
        both = _mm_add_ps(both, _mm_mul_ps(x, y));
        alone = _mm_add_ps(alone, _mm_add_ps(_mm_mul_ps(x, x), _mm_mul_ps(y, y)));
    }
    alignas(16) float b4[4], a4[4];
    _mm_store_ps(b4, both), _mm_store_ps(a4, alone);
    const float sum = a4[0] + a4[1] + a4[2] + a4[3];
    return sum > 0 ? 2 * (b4[0] + b4[1] + b4[2] + b4[3]) / sum : 0;
}

double loudness(const float* pairs) { // of as many as are compared
    double sum = 0;
    for (std::size_t i = 0; i < 2 * compared; ++i) sum += static_cast<double>(pairs[i]) * pairs[i];
    return sum;
}

// So many of the last pairs of one side may be heard once more: all of the past, or only the silence behind a sound that is over.
std::size_t may_come_back(const float* end, std::size_t side) {
    const auto at = [&](std::size_t ago) { return std::abs(*(end - 2 * ago + side)); }; // 1 is the last
    float peak = 0;
    for (std::size_t ago = 1; ago <= past; ++ago) peak = std::max(peak, at(ago));
    std::size_t silent = 0;
    while (silent < past && at(silent + 1) <= peak / 32) ++silent;
    return silent < shortest_silence ? past : silent;
}

} // namespace

Interpolator::Interpolator(double output_rate) : table_((phases + 1) * taps) {
    // The middle of the slope lies at 22 kHz: nothing below 19 kHz is touched, and nothing above 25 kHz is left to be mirrored.
    const double cut = 0.92 * std::min(1.0, output_rate / SoundStream::input_rate);
    constexpr double beta = 9; // 90 dB
    for (std::size_t p = 0; p <= phases; ++p) {
        double sum = 0;
        auto* row = &table_[p * taps];
        for (std::size_t t = 0; t < taps; ++t) {
            const double x = static_cast<double>(t) - static_cast<double>(before) - static_cast<double>(p) / phases;
            const double w = x / (taps / 2.0), a = std::numbers::pi * cut * x;
            const double v = std::abs(w) >= 1 ? 0 : (a == 0 ? 1 : std::sin(a) / a) * bessel(beta * std::sqrt(1 - w * w));
            row[t] = static_cast<float>(v), sum += v;
        }
        for (std::size_t t = 0; t < taps; ++t) row[t] = static_cast<float>(row[t] / sum); // a constant stays the same everywhere
    }
}

void Interpolator::read(const float* pairs, double part, float* to) const {
    const double place = part * phases;
    const auto phase = static_cast<std::size_t>(place);
    const auto between = static_cast<float>(place - static_cast<double>(phase));
    const float *a = &table_[phase * taps], *b = a + taps;
    const __m128 share = _mm_set1_ps(between);
    __m128 sum = _mm_setzero_ps(), other = sum; // left right left right
    for (std::size_t t = 0; t < taps; t += 4) {
        const __m128 low = _mm_loadu_ps(a + t);
        const __m128 weight = _mm_add_ps(low, _mm_mul_ps(_mm_sub_ps(_mm_loadu_ps(b + t), low), share));
        sum = _mm_add_ps(sum, _mm_mul_ps(_mm_loadu_ps(pairs + 2 * t), _mm_unpacklo_ps(weight, weight)));
        other = _mm_add_ps(other, _mm_mul_ps(_mm_loadu_ps(pairs + 2 * t + 4), _mm_unpackhi_ps(weight, weight)));
    }
    sum = _mm_add_ps(sum, other);
    _mm_storel_pi(reinterpret_cast<__m64*>(to), _mm_add_ps(sum, _mm_movehl_ps(sum, sum)));
}

SoundStream::SoundStream(double output_rate, double piece, double lump)
    : output_rate_(output_rate), lump_(lump), half_lump_(lump / 2), base_(reserve + piece),
      fade_(static_cast<std::size_t>(std::lround(fade_time * output_rate))), filter_(output_rate), target_(base_), mean_(base_) {
    queue_.reserve(2 * static_cast<std::size_t>(input_rate)); // so that the audio thread does not ask for memory
    source_.reserve(2 * static_cast<std::size_t>(input_rate));
    forget();
}

float SoundStream::ramp(std::size_t i, std::size_t of) const { // 0 to 1, without a corner at either end
    return static_cast<float>(0.5 - 0.5 * std::cos(std::numbers::pi * (static_cast<double>(i) + 0.5) / static_cast<double>(of)));
}

void SoundStream::forget() {
    source_.clear(), last_ = after_ = 0, cutting_ = false;
    queue_.assign(2 * Interpolator::before, 0.0f);
    first_ = 0, part_ = 0, playing_ = false;
}

void SoundStream::set_speed(unsigned percent) {
    if (percent != percent_) percent_ = percent, measure_anew();
}

void SoundStream::measure_anew() { // As if the game had been so fast for a moment. Without a limit nobody knows how fast that will be.
    took_ = 0.05, came_ = took_ * (percent_ ? percent_ / 100.0 : 4), since_push_ = 0;
}

// Puts the next piece, of `length` pairs, behind the queue. It begins at `next` or up to `reach` pairs later: there where it looks most
// like what follows the last piece.
void SoundStream::cut(std::size_t next, std::size_t reach, std::size_t length) {
    const float *const goes_on = source_.data() + 2 * after_, *const from = source_.data() + 2 * next;
    std::size_t pick = reach / 2; // the middle if all places are as good, as in a silence
    float best = alike(from + 2 * pick, goes_on, 2 * join);
    for (std::size_t i = 0; i <= reach; ++i)
        if (const float now = alike(from + 2 * i, goes_on, 2 * join); now > best) best = now, pick = i;
    best = std::max(best, 0.0f);

    const float* const begin = from + 2 * pick;
    const std::size_t at = queue_.size();
    queue_.insert(queue_.end(), begin, begin + 2 * length);
    for (std::size_t i = 0; i < 2 * join; ++i) {
        const float in = ramp(i / 2, join), out = 1 - in;
        const float level = 1 / std::sqrt(in * in + out * out + 2 * best * in * out); // equally loud on the way, as in once_more()
        queue_[at + i] = (goes_on[i] * out + begin[i] * in) * level;
    }
    last_ = next, after_ = next + pick + length;
}

// The game runs at another speed, so its sound does not last as long as the card needs.
void SoundStream::stretch(std::span<const std::int16_t> pairs) {
    for (const auto s : pairs) source_.push_back(static_cast<float>(s) / 32768.0f);
    if (percent_ == 100) return go_through();

    // How fast is the game really? It may not reach what the player wants. From push to push, over a fifth of a second
    if (since_push_ > 0.25) measure_anew(); // it stood still
    const bool slower = cutting_ && since_push_ > 0 && waiting() < 0.012; // than a moment ago, so that the sound runs out: only the last push counts
    const double fades = slower ? 0 : std::exp(-since_push_ / 0.2);
    came_ = came_ * fades + static_cast<double>(pairs.size() / 2) / input_rate, took_ = took_ * fades + std::exchange(since_push_, 0);
    const double pace = std::max(came_ / took_, 0.05);
    half_lump_ = lump_ / 2 / pace;

    if (!cutting_) { // What the card has not had yet is cut as well. So the new speed is heard at once, and without a hole before it.
        const std::size_t kept = std::min(queue_.size() / 2, first_ + Interpolator::taps);
        if (queue_.size() / 2 - kept + source_.size() / 2 < hop + join) return; // with the next push
        source_.insert(source_.begin(), queue_.begin() + static_cast<std::ptrdiff_t>(2 * kept), queue_.end());
        queue_.resize(2 * kept);
        cut(0, 0, hop), cutting_ = true;
    }

    // Right after a push a whole lump should wait, and as much more as is left before a push at the usual speed. A fifth of the error goes with each
    // push, which nobody hears, but what waits must neither run out nor pile up. In pairs: what should be made now, and what would be at this pace
    const std::size_t there = source_.size() / 2;
    const double wanted = (std::max(target_ - half_lump_, 0.022) + 2 * half_lump_ - waiting()) * input_rate + hop / 2;
    const double usual = std::max(0.0, static_cast<double>(there) - static_cast<double>(last_ + search + hop + join)) / pace;
    const double made = std::clamp(usual - (usual - wanted) / 5, wanted - 960, wanted + 1920);
    const auto step = static_cast<std::size_t>(std::lround(hop * pace / (usual > 0 ? std::clamp(made / usual, 1.0 / 3, 3.0) : 1)));
    for (std::size_t next; (next = last_ + step) + hop + join <= there;) {
        const std::size_t reach = std::min(search, there - next - hop - join);
        if (reach < search && waiting() > 2 * half_lump_ + 0.014) break; // the best place may lie in what comes next, and the card can wait for it
        cut(next, reach, hop);
    }
    source_.erase(source_.begin(), source_.begin() + static_cast<std::ptrdiff_t>(2 * last_));
    after_ -= last_, last_ = 0;
}

// Back at the usual speed: one more fade, and behind it the plain sound, as much of it as usually waits
void SoundStream::go_through() {
    half_lump_ = lump_ / 2;
    const std::size_t there = source_.size() / 2;
    if (cutting_) {
        if (after_ + join > there) return; // with the next push
        const double earliest = static_cast<double>(after_), latest = static_cast<double>(there - join) - search;
        const double place = static_cast<double>(there) - (target_ + half_lump_ - waiting()) * input_rate - search / 2;
        const auto next = static_cast<std::size_t>(std::clamp(place, earliest, std::max(earliest, latest)));
        cut(next, std::min(search, there - join - next), join);
    }
    queue_.insert(queue_.end(), source_.begin() + static_cast<std::ptrdiff_t>(2 * after_), source_.end());
    source_.clear(), last_ = after_ = 0, cutting_ = false;
}

void SoundStream::push(std::span<const std::int16_t> pairs) {
    if (pairs.empty()) return;
    // Late by a little: a larger buffer would have covered it. A game that has stopped is another matter.
    if (std::exchange(dry_counts_, false) && dry_ < 0.030 && percent_ == 100) target_ = std::min(base_ + growth, target_ + 0.005);
    repeated_ = 0;
    if (first_ > 8192) queue_.erase(queue_.begin(), queue_.begin() + static_cast<std::ptrdiff_t>(2 * (first_ - past))), first_ = past;
    pairs = pairs.first(pairs.size() / 2 * 2);
    if (percent_ != 100 || !source_.empty()) return stretch(pairs);
    for (const auto s : pairs) queue_.push_back(static_cast<float>(s) / 32768.0f);
}

double SoundStream::waiting() const {
    const auto behind = static_cast<double>(queue_.size() / 2 - first_) - static_cast<double>(Interpolator::before) - part_;
    return std::max(0.0, behind / input_rate);
}

std::size_t SoundStream::obtainable() const {
    const double room = static_cast<double>(queue_.size() / 2 - first_) - static_cast<double>(Interpolator::taps) - part_;
    return room < 0 ? 0 : static_cast<std::size_t>(room / (input_rate / output_rate_ * speed_)) + 1;
}

void SoundStream::produce(std::span<float> out) {
    const double step = input_rate / output_rate_ * speed_;
    for (std::size_t i = 0; i < out.size(); i += 2) {
        filter_.read(&queue_[2 * first_], part_, &out[i]);
        part_ += step;
        const auto whole = static_cast<std::size_t>(part_);
        first_ += whole, part_ -= static_cast<double>(whole);
    }
}

// The level goes up and down by 17 ms with each lump, by 20 with the European version. On a screen with 60 Hz there is also a slow saw tooth of the same size,
// because once in 17 seconds a refresh gets no picture. Following it would mean to change the pitch for nothing, so within 7 ms
// hardly anything happens. Beyond that the speed follows clearly. What is needed for longer is learned: the clocks' difference.
void SoundStream::steer(double level, double time) {
    target_ = std::max(base_, target_ - 0.005 / 300 * time); // what one bad evening needed is given back in some minutes
    mean_ += (level - mean_) * std::min(1.0, time / 2.0);
    const double error = mean_ - target_, beyond = error - std::clamp(error, -0.007, 0.007);
    const double gentle = 0.025 * error, firm = 0.15 * beyond; // of the speed, for each second of sound
    in_time_ += time;
    if (in_time_ > 2) learned_ = std::clamp(learned_ + (gentle / 120 + firm / 20) * time, -most, most); // a PC that is too slow is no clock
    speed_ = 1 + std::clamp(gentle + firm + learned_, -most, most);
}

void SoundStream::begin(double surplus) {
    // Too much has come together in the silence: the oldest goes. Nobody has heard its neighbours.
    first_ += static_cast<std::size_t>(surplus * input_rate);
    playing_ = true, faded_in_ = 0, mean_ = target_, dry_counts_ = false;
    speed_ = 1 + learned_;
}

// The game is late, and what waits is not enough. Instead of a silence, the end of it is heard once more: from the place that looks most
// like the end itself, so that a tone goes on, and with a fade from the one into the other. The pitch stays as it is. A PC that is too slow
// for the game plays its sound more slowly in this way.
bool SoundStream::once_more() {
    const std::size_t end = queue_.size() / 2, unread = end - std::min(end, first_ + Interpolator::taps); // the filter has not come to these
    std::size_t change = std::min(unread, longest_change), farthest = std::min(most_back, static_cast<std::size_t>(most_again * input_rate) - repeated_);
    if (change < shortest_change || end < past || farthest < least_back) return false;

    const float* const tail = &queue_[2 * (end - compared)];
    // A sound that is just over does not come back, not in the fade either: then only the quiet piece behind it is heard once more.
    if (std::max(loudness(tail - 2 * compared), loudness(tail - 2 * (compared + longest_change))) > 4 * loudness(tail))
        change = std::min(change, compared - least_back), farthest = std::min(farthest, compared - change);
    std::size_t back = farthest;
    float best = -1;
    for (std::size_t i = farthest; i >= least_back; --i)
        if (const float now = alike(tail, tail - 2 * i, 2 * compared); now > best) best = now, back = i;

    const float* const after = queue_.data() + 2 * end;
    const std::array<std::size_t, 2> goes_back{may_come_back(after, 0), may_come_back(after, 1)};
    const auto again = [&](std::size_t ago, std::size_t side) { // without a step where the silence begins
        return queue_[2 * (end - ago) + side] * std::clamp((static_cast<float>(goes_back[side]) - static_cast<float>(ago)) / 32, 0.0f, 1.0f);
    };
    queue_.resize(2 * (end + back));
    for (std::size_t i = 0; i < back; ++i)
        for (std::size_t side = 0; side < 2; ++side) queue_[2 * (end + i) + side] = again(back - i, side);
    best = std::max(best, 0.0f);
    for (std::size_t i = 0; i < change; ++i) {
        const float in = ramp(i, change), out = 1 - in;
        const float level = 1 / std::sqrt(in * in + out * out + 2 * best * in * out); // equally loud on the way, also if the two are strangers
        float* const to = &queue_[2 * (end - change + i)];
        for (std::size_t side = 0; side < 2; ++side) to[side] = (to[side] * out + again(back + change - i, side) * in) * level;
    }
    repeated_ += back, in_time_ = 0, ++again_;
    dry_ = 0, dry_counts_ = true;
    return true;
}

void SoundStream::render(std::span<float> out) {
    const std::size_t frames = out.size() / 2;
    const double time = static_cast<double>(frames) / output_rate_;
    const double level = waiting();
    since_push_ += time;
    if (!playing_) {
        dry_ += time;
        // The last push lies half a piece back on average, at most half a picture, and nothing was taken since.
        const double surplus = level - (target_ + half_lump_ - std::min(time / 2, half_lump_));
        if (surplus < 0 || obtainable() < frames + fade_) {
            std::ranges::fill(out, 0.0f);
            return;
        }
        begin(surplus);
    } else if (!cutting_) {
        steer(level, time);
    } else { // stretch() looks after it
        mean_ = target_, speed_ = 1 + learned_;
    }
    hurry_ = std::max(0.0, hurry_ - time);
    const bool leap = level > target_ + half_lump_ + (hurry_ > 0 ? 0.020 : too_much) && faded_in_ == fade_;
    while (!leap && obtainable() < frames + fade_ && once_more()) {}
    const std::size_t there = obtainable();
    const bool last = leap || there < frames + fade_; // it would run out in the next piece, or already in this one
    const std::size_t sound = std::min(there, frames);
    produce(out.first(2 * sound));
    std::ranges::fill(out.subspan(2 * sound), 0.0f);
    for (std::size_t i = 0; i < sound && faded_in_ < fade_; ++i, ++faded_in_)
        out[2 * i] *= ramp(faded_in_, fade_), out[2 * i + 1] *= ramp(faded_in_, fade_);
    if (!last) return;
    const std::size_t end = std::min(sound, fade_);
    for (std::size_t i = 0; i < end; ++i)
        for (std::size_t side = 0; side < 2; ++side) out[2 * (sound - 1 - i) + side] *= ramp(i, end);
    playing_ = false, dry_ = 0, dry_counts_ = !leap;
    ++(leap ? leaps_ : gaps_);
}

void SoundStream::fade_out(std::span<float> out) {
    const bool was = playing_;
    const std::size_t sound = was ? std::min({obtainable(), out.size() / 2, fade_}) : 0;
    produce(out.first(2 * sound));
    std::ranges::fill(out.subspan(2 * sound), 0.0f);
    for (std::size_t i = 0; i < sound; ++i)
        for (std::size_t side = 0; side < 2; ++side) out[2 * (sound - 1 - i) + side] *= ramp(i, sound);
    forget();
}

} // namespace platform
