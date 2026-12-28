// The way of the sound without a sound card: distortion, pitch, clocks that drift, a game that stops, cards that come and go.
#include "check.h"

#include "sound_format.h"
#include "sound_stream.h"
#include "speaker.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <numbers>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace platform;

namespace {

constexpr double pi = std::numbers::pi;
constexpr double field = 1001.0 / 60000, european = 1.0 / 50; // seconds of sound that the game delivers at once, for one picture
constexpr double normal = SoundStream::reserve + 0.010; // the target for a card that takes 10 ms at a time

// --- how clean a sine is -----------------------------------------------------------------------------------------------------

struct Fit {
    double frequency, amplitude, dirt; // dirt: everything that is not the sine, in dB below it
};

double dirt_at(std::span<const float> x, double w, double& amplitude) { // the best sine of this frequency, and what is left
    double ss = 0, sc = 0, cc = 0, xs = 0, xc = 0, xx = 0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        const double s = std::sin(w * static_cast<double>(i)), c = std::cos(w * static_cast<double>(i));
        ss += s * s, sc += s * c, cc += c * c, xs += x[i] * s, xc += x[i] * c, xx += static_cast<double>(x[i]) * x[i];
    }
    const double d = ss * cc - sc * sc, a = (xs * cc - xc * sc) / d, b = (xc * ss - xs * sc) / d;
    amplitude = std::hypot(a, b);
    return std::max(1e-30, xx - a * xs - b * xc);
}

Fit fit(std::span<const float> x, double rate, double about) {
    // Close to the right frequency there is a single valley; its width goes with the length.
    double amplitude = 0, low = 2 * pi * (about / rate) - 1.5 / static_cast<double>(x.size()), high = 2 * pi * (about / rate) + 1.5 / static_cast<double>(x.size());
    for (int i = 0; i < 70; ++i) {
        const double a = low + (high - low) * 0.382, b = low + (high - low) * 0.618;
        if (dirt_at(x, a, amplitude) < dirt_at(x, b, amplitude)) high = b;
        else low = a;
    }
    const double w = (low + high) / 2, left = dirt_at(x, w, amplitude);
    return {w * rate / (2 * pi), amplitude, 10 * std::log10(left / (amplitude * amplitude / 2 * static_cast<double>(x.size())))};
}

void test_filter() {
    std::puts("  a sine through the filter at a fixed speed (part of full scale 0.8):");
    for (const double output : {48000.0, 44100.0, 96000.0}) {
        const Interpolator filter(output);
        for (const double hertz : {100.0, 1000.0, 6000.0, 12000.0, 16000.0}) {
            for (const double speed : {1.0, 1.005, 0.995}) {
                std::vector<float> in(2 * 24000), out, right;
                for (std::size_t i = 0; i < in.size() / 2; ++i)
                    for (std::size_t side = 0; side < 2; ++side) // another tone on the right: nothing of it may come to the left
                        in[2 * i + side] = static_cast<float>(0.8 * std::sin(2 * pi * hertz * (side ? 0.7 : 1) * static_cast<double>(i) / 48000));
                const double step = 48000 / output * speed;
                for (double at = 100; at < 23000; at += step) {
                    const auto whole = static_cast<std::size_t>(at);
                    float pair[2];
                    filter.read(&in[2 * (whole - Interpolator::before)], at - static_cast<double>(whole), pair);
                    out.push_back(pair[0]), right.push_back(pair[1]);
                }
                const auto f = fit(std::span(out).first(std::min<std::size_t>(out.size(), 20000)), output, hertz * speed);
                if (speed == 1.005) std::printf("    %5.0f Hz to a card with %5.0f: %.5f Hz, %+.3f dB, rest %.1f dB\n", hertz, output, f.frequency, 20 * std::log10(f.amplitude / 0.8), f.dirt);
                CHECK(std::abs(f.frequency / (hertz * speed) - 1) < 1e-6);
                CHECK(std::abs(20 * std::log10(f.amplitude / 0.8)) < 0.1);
                CHECK(f.dirt < -80);
                const auto g = fit(std::span(right).first(std::min<std::size_t>(right.size(), 20000)), output, hertz * 0.7 * speed);
                CHECK(std::abs(g.frequency / (hertz * 0.7 * speed) - 1) < 1e-6 && g.dirt < -80);
            }
        }
    }
}

// --- a game and a card with clocks of their own ------------------------------------------------------------------------------

struct Course {
    double drift = 0;                                  // the game's clock is so much faster
    double seconds = 600;
    double refresh = 0;                                // the screen; 0: each picture exactly in time
    double late = 0;                                   // a picture comes later by up to so much, at random
    double pair_up = 0;                                // how often a picture comes late and together with the next one
    double stop_at = -1, stop_for = 0;
    double hitch_at = -1, hitch_for = 0;               // nothing comes for so long, and then everything at once
    double card = 48000, hertz = 440;
    double picture = field;                            // or european
    std::function<double(double)> wave = {};           // another sound than the sine: -1 to 1 for a time in seconds
};
struct Outcome {
    unsigned gaps = 0, again = 0, leaps = 0;
    double lowest = 1e9, highest = 0, sum = 0, slowest = 9, fastest = 0; // what waits when the card asks, and the speed
    double far_low = 1e9, far_high = 0;                                 // the average, after the first ten seconds
    double end = 0;
    unsigned long long count = 0;
    double bend = 0, step = 0;        // the largest corner and step in the wave
    double silent = 0;                // seconds
    unsigned apart = 0;               // the right side is not the mirror of the left one, as it was sent
    std::vector<float> wave;          // of the left side, on demand
};

Outcome run(const Course& c, bool keep = false) {
    SoundStream stream(c.card, 0.010, c.picture);
    Outcome o;
    std::mt19937 dice(7);
    std::uniform_real_distribution<double> some(0, 1);
    const auto period = static_cast<std::size_t>(c.card / 100);
    std::vector<float> out(2 * period);
    std::vector<std::int16_t> lump;
    double due = 0.0013, phase = 0, owed = 0, a = 0, b = 0;
    std::uint64_t sent = 0;
    unsigned waiting = 0;
    double arrives = due;
    const double game_field = c.picture / (1 + c.drift);
    const auto deliver = [&] {
        owed += c.picture * 48000;
        const auto pairs = static_cast<std::size_t>(owed);
        owed -= static_cast<double>(pairs);
        lump.clear();
        for (std::size_t i = 0; i < pairs; ++i) {
            const auto s = static_cast<std::int16_t>(std::lround(16000 * (c.wave ? c.wave(static_cast<double>(sent++) / 48000) : std::sin(phase))));
            phase = std::remainder(phase + 2 * pi * c.hertz / 48000, 2 * pi);
            lump.push_back(s), lump.push_back(static_cast<std::int16_t>(-s));
        }
        stream.push(lump);
    };
    for (double now = 0; now < c.seconds; now += 0.010) {
        while (arrives <= now) {
            const bool stopped = c.stop_at >= 0 && due >= c.stop_at && due < c.stop_at + c.stop_for;
            const bool held = c.hitch_at >= 0 && due >= c.hitch_at && due < c.hitch_at + c.hitch_for;
            ++waiting;
            // Two at once: this one does not come now, but with the next.
            if (!stopped && !held && !(waiting == 1 && some(dice) < c.pair_up)) {
                for (; waiting; --waiting) deliver();
            } else if (stopped) waiting = 0;
            due += game_field;
            arrives = c.refresh > 0 ? std::ceil(due / c.refresh) * c.refresh : due;
            arrives += some(dice) * c.late;
        }
        const double before = stream.waiting();
        stream.render(out);
        if (stream.playing()) {
            o.lowest = std::min(o.lowest, before), o.highest = std::max(o.highest, before), o.sum += before, ++o.count;
            o.slowest = std::min(o.slowest, stream.speed()), o.fastest = std::max(o.fastest, stream.speed());
            if (now > 10) o.far_low = std::min(o.far_low, stream.mean()), o.far_high = std::max(o.far_high, stream.mean());
        } else o.silent += 0.010;
        for (std::size_t i = 0; i < period; ++i) {
            const double x = out[2 * i];
            o.apart += out[2 * i + 1] != -out[2 * i];
            o.bend = std::max(o.bend, std::abs(x - 2 * a + b)), o.step = std::max(o.step, std::abs(x - a));
            b = a, a = x;
            if (keep) o.wave.push_back(out[2 * i]);
        }
    }
    o.gaps = stream.gaps(), o.again = stream.again(), o.leaps = stream.leaps(), o.end = stream.mean();
    return o;
}

void show(const char* what, const Outcome& o) {
    std::printf("    %-44s gaps %u, again %u, waits %4.1f..%4.1f ms, mean %4.1f, average moves %4.1f..%4.1f, at the end %4.1f, speed %+.3f..%+.3f %%\n", what, o.gaps, o.again, o.lowest * 1e3,
                o.highest * 1e3, o.sum / static_cast<double>(std::max(1ull, o.count)) * 1e3, o.far_low * 1e3, o.far_high * 1e3, o.end * 1e3, (o.slowest - 1) * 100, (o.fastest - 1) * 100);
}

// A sine of 440 Hz never bends or steps more than this by itself; the speed adds half a percent, rounding a little.
constexpr double part = 16000.0 / 32768;
const double natural_step = part * 2 * pi * 440 / 48000 * 1.01 + 1e-4, natural_bend = part * std::pow(2 * pi * 440 / 48000, 2) * 1.02 + 2e-4;

void test_hour(double drift, double picture = field) {
    std::puts("  one hour, the card takes 10 ms at a time:");
    const auto o = run({.drift = drift, .seconds = 3600, .picture = picture});
    show(drift > 0 ? "the game is 0.1 % faster" : "the game is 0.1 % slower", o);
    CHECK(o.gaps == 0 && o.again == 0 && o.leaps == 0 && o.silent < 0.1 && o.apart == 0);
    CHECK(std::abs(o.end - normal) < 0.002 && o.far_low > normal - 0.015 && o.far_high < normal + 0.015);
    CHECK(o.slowest >= 0.995 && o.fastest <= 1.005);
    CHECK(o.step < natural_step && o.bend < natural_bend); // nothing left out or repeated anywhere in the hour
}

void test_screens() {
    std::puts("  ten minutes:");
    const struct {
        const char* what;
        Course course;
    } courses[]{
        {"no drift", {}},
        {"screen with 60.000 Hz", {.refresh = 1 / 60.0}},
        {"screen with 60 Hz, up to 3 ms late", {.refresh = 1 / 60.0, .late = 0.003}},
        {"screen with 60 Hz, up to 3 ms late, +0.01 %", {.drift = 0.0001, .refresh = 1 / 60.0, .late = 0.003}},
        {"screen with 60 Hz, up to 3 ms late, -0.01 %", {.drift = -0.0001, .refresh = 1 / 60.0, .late = 0.003}},
        {"screen with 144 Hz, up to 3 ms late", {.refresh = 1 / 144.0, .late = 0.003}},
        {"card with 44,100 Hz, 60 Hz, 3 ms late", {.refresh = 1 / 60.0, .late = 0.003, .card = 44100}},
        {"one picture in 100 late, then two at once", {.late = 0.002, .pair_up = 0.01}},
    };
    for (const auto& c : courses) {
        const auto o = run(c.course);
        show(c.what, o);
        CHECK(o.gaps == 0 && o.again == 0 && o.leaps == 0);
        CHECK(std::abs(o.end - normal) < 0.009);
    }
    // Much worse than it should be: a little is played again some times at first, then the buffer has grown and it stays whole.
    const auto o = run({.refresh = 1 / 60.0, .late = 0.006, .pair_up = 0.02});
    show("60 Hz, 6 ms late, one in 50 with the next", o);
    CHECK(o.gaps == 0 && o.again > 0 && o.again < 12);
}

// The European game: 960 pairs for each of its 50 pictures a second, on screens that show them evenly and on others.
void test_european_screens() {
    std::puts("  ten minutes of the European version:");
    const struct {
        const char* what;
        Course course;
    } courses[]{
        {"no drift", {}},
        {"screen with 50 Hz, up to 3 ms late", {.refresh = 1 / 50.0, .late = 0.003}},
        {"screen with 50 Hz, up to 3 ms late, +0.01 %", {.drift = 0.0001, .refresh = 1 / 50.0, .late = 0.003}},
        {"screen with 50 Hz, up to 3 ms late, -0.01 %", {.drift = -0.0001, .refresh = 1 / 50.0, .late = 0.003}},
        {"screen with 60 Hz, up to 3 ms late", {.refresh = 1 / 60.0, .late = 0.003}},
        {"screen with 59.94 Hz, up to 3 ms late", {.refresh = field, .late = 0.003}},
        {"screen with 144 Hz, up to 3 ms late", {.refresh = 1 / 144.0, .late = 0.003}},
        {"card with 44,100 Hz, 60 Hz, 3 ms late", {.refresh = 1 / 60.0, .late = 0.003, .card = 44100}},
        {"one picture in 100 late, then two at once", {.late = 0.002, .pair_up = 0.01}},
    };
    for (auto c : courses) {
        c.course.picture = european;
        const auto o = run(c.course);
        show(c.what, o);
        CHECK(o.gaps == 0 && o.again == 0 && o.leaps == 0 && o.silent < 0.1 && o.apart == 0);
        CHECK(std::abs(o.end - normal) < 0.009);
        if (!c.course.drift && !c.course.late) CHECK(o.far_low > normal - 0.0005 && o.far_high < normal + 0.0005); // it has begun at the target: the length of a picture is known
    }
}

double loudness(std::span<const float> x) { // of both the quietest and the loudest it is the same thing: the root of the mean square
    double sum = 0;
    for (const float v : x) sum += static_cast<double>(v) * v;
    return std::sqrt(sum / static_cast<double>(x.size()));
}

// A PC that is too slow for the game: the sound is not cut into pieces, it takes longer. The pitch stays.
void test_slow(double picture = field) {
    std::puts("  a PC that is too slow, twenty seconds:");
    for (const double speed : {0.97, 0.9, 0.8, 0.65, 0.5}) {
        for (const double card : {48000.0, 44100.0}) {
            const auto o = run({.drift = speed - 1, .seconds = 20, .late = 0.003, .card = card, .picture = picture}, true);
            char what[64];
            std::snprintf(what, sizeof what, "%2.0f %% of the speed, card with %5.0f Hz", speed * 100, card);
            show(what, o);
            CHECK(o.gaps == 0 && o.leaps == 0 && o.silent < 0.1 && o.apart == 0);
            // As much as is missing, in pieces of 8 to 20 ms.
            CHECK(o.again > 20 * (1 - speed - 0.005) / 0.020 * 0.85 && o.again < 20 * (1 - speed) / 0.008);
            const double wider = 48000 / card;
            CHECK(o.step < natural_step * wider * 1.1 && o.bend < natural_bend * wider * wider * 1.5);
            double low = 1e9, high = 0, dirt = -200, quiet = 1e9, loud = 0;
            const auto part_of = static_cast<std::size_t>(card / 20);
            for (std::size_t at = static_cast<std::size_t>(card); at + part_of < o.wave.size(); at += 3 * part_of) {
                const auto f = fit(std::span(o.wave).subspan(at, part_of), card, 440);
                low = std::min(low, f.frequency), high = std::max(high, f.frequency), dirt = std::max(dirt, f.dirt);
                const double now = loudness(std::span(o.wave).subspan(at, part_of));
                quiet = std::min(quiet, now), loud = std::max(loud, now);
            }
            std::printf("      440 Hz are heard as %.2f to %.2f, the rest at most %.1f dB, level %+.2f to %+.2f dB\n", low, high, dirt, 20 * std::log10(quiet / (part * std::sqrt(0.5))),
                        20 * std::log10(loud / (part * std::sqrt(0.5))));
            CHECK(low > 440 * 0.99 && high < 440 * 1.01 && dirt < -20);
        }
    }

    // Not a single tone: a chord, with a beat twice a second, and noise. It stays as loud as it is, everywhere.
    std::mt19937 dice(3);
    std::vector<double> hiss(48000 * 25);
    for (std::normal_distribution<double> n(0, 0.2); double& v : hiss) v = std::clamp(n(dice), -1.0, 1.0);
    const struct {
        const char* what;
        std::function<double(double)> wave;
        double range; // dB
    } sounds[]{
        {"chord", [](double t) { return 0.2 * (std::sin(2 * pi * 110 * t) + std::sin(2 * pi * 277.18 * t) + std::sin(2 * pi * 329.63 * t) + std::sin(2 * pi * 1760 * t)); }, 1.5},
        {"noise", [&](double t) { return hiss[static_cast<std::size_t>(std::lround(t * 48000)) % hiss.size()]; }, 1.0},
    };
    for (const auto& s : sounds) {
        double level[2][2]{};
        double step[2]{};
        for (const bool slow : {false, true}) {
            const auto o = run({.drift = slow ? -0.2 : 0, .seconds = 20, .picture = picture, .wave = s.wave}, true);
            CHECK(o.gaps == 0 && (o.again > 0) == slow);
            double quiet = 1e9, loud = 0;
            for (std::size_t at = 48000; at + 9600 < o.wave.size(); at += 4800) {
                const double now = loudness(std::span(o.wave).subspan(at, 9600));
                quiet = std::min(quiet, now), loud = std::max(loud, now);
            }
            level[slow][0] = 20 * std::log10(quiet), level[slow][1] = 20 * std::log10(loud), step[slow] = o.step;
        }
        std::printf("    %s: level %.2f to %.2f dB at full speed, %.2f to %.2f at 80 %%; largest step %.4f and %.4f\n", s.what, level[0][0], level[0][1], level[1][0], level[1][1], step[0], step[1]);
        CHECK(level[1][0] > level[0][0] - s.range && level[1][1] < level[0][1] + s.range && step[1] < step[0] * 1.3);
    }
}

// One picture that comes much too late, with everything after it at once: up to 60 ms nothing is heard of it.
void test_hitch(double picture = field) {
    std::puts("  one picture comes late, then the game has caught up:");
    for (const double late : {0.020, 0.040, 0.060, 0.080}) {
        unsigned gaps = 0, again = 0, leaps = 0;
        double silent = 0, step = 0, bend = 0;
        for (int i = 0; i < 40; ++i) { // wherever it happens inside of a piece
            const auto o = run({.seconds = 4, .hitch_at = 2 + i * 0.00077, .hitch_for = late, .picture = picture});
            gaps += o.gaps, again += o.again, leaps += o.leaps;
            silent = std::max(silent, o.silent), step = std::max(step, o.step), bend = std::max(bend, o.bend);
        }
        std::printf("    by %2.0f ms, 40 times: gaps %u, played again %u times, largest step %.4f (a sine alone %.4f), largest corner %.5f (%.5f)\n", late * 1e3, gaps, again, step,
                    natural_step, bend, natural_bend);
        CHECK(leaps == 0 && step < natural_step * 1.15 && bend < natural_bend * 2);
        CHECK(late > 0.060 || (gaps == 0 && silent < 0.06));
    }
}

// The game stands still after 50 ms of sound. What is played again are 55 ms at most, whatever the length of a wave is, and a sound that was over does not come back.
void test_end() {
    const auto play = [](const std::function<double(int)>& wave, std::size_t output) {
        SoundStream s(48000);
        std::vector<std::int16_t> pairs;
        for (int i = 0; i < 2400; ++i) pairs.insert(pairs.end(), 2, static_cast<std::int16_t>(std::lround(16000 * wave(i))));
        s.push(pairs);
        std::vector<float> all(2 * output);
        for (std::size_t at = 0; at + 960 <= all.size(); at += 960) s.render(std::span(all).subspan(at, 960));
        CHECK(!s.playing() && s.gaps() == 1);
        return all;
    };
    std::size_t longest = 0, shortest = 1 << 20;
    for (int length = 384; length <= 960; length += 7) { // of a wave: exactly so much is played again each time
        const auto all = play([&](int i) { return 0.3 + 0.6 * (i % length) / length; }, 9600);
        std::size_t end = all.size() / 2;
        while (end && all[2 * end - 1] == 0) --end;
        longest = std::max(longest, end), shortest = std::min(shortest, end);
    }
    std::printf("  50 ms of sound and nothing more: heard for %.1f to %.1f ms\n", static_cast<double>(shortest) / 48, static_cast<double>(longest) / 48);
    CHECK(longest <= 106 * 48 && shortest >= 85 * 48);
    double back = 0;
    for (int over = 1440; over <= 1920; over += 16) { // from here on it is silent, for 10 to 20 ms
        const auto all = play([&](int i) { return i < over ? 0.9 * std::cos(i * 0.05) : 0; }, 9600);
        for (std::size_t i = static_cast<std::size_t>(over) + 60; i < all.size() / 2; ++i) back = std::max(back, std::abs(static_cast<double>(all[2 * i])));
    }
    std::printf("  a sound that is over, and then nothing more: at most %.5f comes back\n", back);
    CHECK(back < 1e-4);
}

void test_over() { // The game stops shortly after a sound has ended
    constexpr int waiting = 2400; // pairs
    // What is heard from this place in the game's sound on
    const auto play = [](int from, const std::function<std::array<double, 2>(int)>& wave) {
        SoundStream s(48000);
        std::vector<std::int16_t> pairs;
        for (int i = 0; i < waiting; ++i)
            for (const double x : wave(i)) pairs.push_back(static_cast<std::int16_t>(std::lround(16000 * x)));
        s.push(pairs);
        std::vector<float> all(2 * 9600);
        s.render(std::span(all).first(960));
        const auto left_out = std::lround(waiting - 480 - s.waiting() * 48000); // at the beginning
        for (std::size_t at = 960; at < all.size(); at += 960) s.render(std::span(all).subspan(at, 960));
        CHECK(!s.playing() && s.gaps() == 1 && s.again() > 1);
        all.erase(all.begin(), all.begin() + 2 * (from - left_out));
        return all;
    };
    const auto loudest = [](const std::vector<float>& all, std::size_t from, std::size_t to, std::size_t side) {
        float most = 0;
        for (std::size_t i = from; i < std::min(to, all.size() / 2); ++i) most = std::max(most, std::abs(all[2 * i + side]));
        return static_cast<double>(most);
    };
    const auto tone = [](int i, int length) { return std::cos(2 * std::numbers::pi * i / length); };
    double back = 0, alone = 0, other = 1, beat = 0;
    for (const int silent : {100, 150, 200, 288, 380, 470, 600, 801, 1100})
        for (const int length : {1, 37, 120, 400}) { // a level that stays, and tones
            const auto sound = [&](int i) { return i < waiting - silent ? 0.9 * tone(i, length) : 0; };
            const auto both = play(waiting - silent, [&](int i) { return std::array{sound(i), sound(i)}; });
            for (const std::size_t side : {0U, 1U}) back = std::max(back, loudest(both, 30, 9600, side));
            const auto left = play(waiting - silent, [&](int i) { return std::array{sound(i), 0.8 * tone(i, 480)}; }); // and something else goes on
            alone = std::max(alone, loudest(left, 30, 9600, 0));
            other = std::min(other, loudest(left, static_cast<std::size_t>(silent) + 480, static_cast<std::size_t>(silent) + 960, 1));
        }
    std::printf("  a sound that ended 2 to 23 ms before the game stops: at most %.5f comes back, %.5f if it was on one side, and the other side goes on with %.2f\n", back, alone, other);
    CHECK(back < 1e-3 && alone < 1e-3 && other > 0.35);
    double hit = 0; // short ones, with silence before them as well, and a level or a tone on the other side
    for (const int silent : {100, 150, 200, 288, 380, 470, 600})
        for (const int lasts : {20, 60, 144, 288, 480, 700})
            for (const int length : {1, 90, 333}) {
                const auto left = play(waiting - silent, [&](int i) { return std::array{i < waiting - silent && i >= waiting - silent - lasts ? 0.4 : 0, 0.5 * tone(i, length)}; });
                hit = std::max(hit, loudest(left, 30, 9600, 0));
            }
    double loud = 0; // and with a much softer one before it: that does not make them beats
    for (const int silent : {100, 200, 288, 380, 470})
        for (const int between : {100, 200, 300, 400, 500, 600})
            for (const int length : {1, 90, 333}) {
                const auto left = play(waiting - silent, [&](int i) {
                    const int ago = waiting - 1 - i - silent;
                    return std::array{ago < 0 ? 0 : ago < 100 ? 0.4 : ago >= 100 + between && ago < 300 + between ? 0.1 : 0, 0.5 * tone(i, length)};
                });
                loud = std::max(loud, loudest(left, 30, 9600, 0));
            }
    std::printf("  a single hit on one side: at most %.5f comes back, %.5f with a softer one before it\n", hit, loud);
    CHECK(hit < 1e-3 && loud < 1e-3);
    double faded = 0; // one that has faded, and faint noise before it: it is as loud as the end of the hit, but not as the hit
    std::mt19937 dirt(7);
    const auto noise = [&] { return static_cast<double>(dirt()) / 0x7FFFFFFF - 1; };
    for (const double before : {0.0, 0.0375})
        for (int silent = 96; silent <= 576; silent += 24) {
            const auto left = play(waiting - silent, [&](int i) {
                const int ago = waiting - 1 - i - silent;
                const double level = ago < 0 ? 0 : ago < 168 ? ago * 0.000375 : ago < 312 ? 0.0625 + (ago - 168) * 0.00475 : ago < 387 ? 0 : before;
                return std::array{level * noise(), 0.8 * noise()};
            });
            faded = std::max(faded, loudest(left, 30, 9600, 0));
        }
    std::printf("  a hit that has faded: at most %.5f comes back\n", faded);
    CHECK(faded < 0.03);
    double after = 0; // a hit of 3 ms, and another sound that has ended well before it
    for (const double level : {-1.0, 0.0, 0.125}) // of the other side: the same as this one, or noise
        for (const int silent : {120, 144, 168}) {
            const auto left = play(waiting, [&](int i) {
                const int ago = waiting - 1 - i;
                const double x = (ago >= silent && ago < silent + 144 ? 0.75 : ago >= 1200 ? 0.69 : 0) * noise();
                return std::array{x, level < 0 ? x : level * noise()};
            });
            after = std::max(after, loudest(left, 30, 9600, 0));
        }
    std::printf("  a hit after another sound: at most %.5f comes back\n", after);
    CHECK(after < 0.03);
    double quiet = 0; // a loud sound has ended, and what goes on is fifteen times quieter
    std::mt19937 random(5);
    for (const int since : {480, 600, 720, 960, 980, 1000, 1030, 1060, 1100, 1150})
        for (const int length : {1, 37, 120, 400, 0, 0, 0, 0}) { // 0: noise, and no place in it is like another one
            const auto all = play(waiting - since, [&](int i) {
                const double x = (i < waiting - since ? 0.9 : 0.06) * (length ? tone(i, i < waiting - since ? length : 150) : static_cast<double>(random()) / 0x7FFFFFFF - 1);
                return std::array{x, x};
            });
            quiet = std::max(quiet, loudest(all, 30, 9600, 0));
        }
    std::printf("  a quiet sound goes on after a loud one with at most %.3f\n", quiet);
    CHECK(quiet < 0.045);
    for (const int pause : {200, 350, 500}) { // short beats, and the game stops in the middle of a pause: nobody can know that there is another one
        const int length = pause + 100;
        const auto all = play(waiting, [&](int i) {
            const double x = (waiting - 1 - i + pause / 2) % length >= pause ? 0.7 : 0;
            return std::array{x, x};
        });
        beat = std::max(beat, loudest(all, 30, 9600, 0));
    }
    std::printf("  beats with pauses of 4 to 10 ms: at most %.5f comes back\n", beat);
    CHECK(beat < 1e-3);
}

void test_pitch_and_dirt_in_the_stream(double picture = field) {
    // Everything together: lumps, moving speed. In pieces of 50 ms, because the speed moves slowly on purpose.
    const auto o = run({.seconds = 60, .refresh = 1 / 60.0, .late = 0.003, .hertz = 1000, .picture = picture}, true);
    double low = 1e9, high = 0, dirt = -200;
    for (std::size_t at = 48000; at + 2400 < o.wave.size(); at += 2400) {
        const auto f = fit(std::span(o.wave).subspan(at, 2400), 48000, 1000);
        low = std::min(low, f.frequency), high = std::max(high, f.frequency), dirt = std::max(dirt, f.dirt);
    }
    std::printf("  1000 Hz through the whole stream, a minute, 60 Hz screen: %.3f to %.3f Hz, rest at most %.1f dB\n", low, high, dirt);
    CHECK(low > 994.9 && high < 1005.1 && dirt < -60);
}

void test_stop() {
    const auto o = run({.seconds = 20, .stop_at = 10, .stop_for = 0.1}, true);
    std::printf("  the game stops for 100 ms: gaps %u, silent %.0f ms, largest step %.4f (a sine alone %.4f), largest corner %.5f (%.5f)\n", o.gaps, (o.silent - 0.05) * 1e3,
                o.step, natural_step, o.bend, natural_bend);
    CHECK(o.gaps == 1 && o.leaps == 0);
    // The fades bend the wave a little more than the sine does itself; a click would be 0.49.
    CHECK(o.step < natural_step * 1.15 && o.bend < natural_bend * 2);
    // Really silent in between, and back at full strength.
    std::size_t zeros = 0, most = 0;
    for (std::size_t i = 480000; i < o.wave.size(); ++i) zeros = o.wave[i] == 0 ? zeros + 1 : 0, most = std::max(most, zeros);
    CHECK(most > 2400 && most < 7200);
    CHECK(*std::max_element(o.wave.end() - 4800, o.wave.end()) > part * 0.99);

    // Where it happens inside of a piece must not matter.
    double step = 0, bend = 0;
    for (int i = 0; i < 60; ++i) {
        const auto p = run({.seconds = 3, .stop_at = 1.5 + i * 0.00077, .stop_for = 0.1 + i * 0.0031});
        step = std::max(step, p.step), bend = std::max(bend, p.bend);
        CHECK(p.gaps == 1);
    }
    std::printf("  60 stops at other moments: largest step %.4f, largest corner %.5f\n", step, bend);
    CHECK(step < natural_step * 1.15 && bend < natural_bend * 2);

    // Far too much at once, two seconds of it: one leap with a fade, and it goes on near the target.
    SoundStream s(48000);
    std::vector<std::int16_t> wave;
    for (int i = 0; i < 96000; ++i) wave.insert(wave.end(), 2, static_cast<std::int16_t>(16000 * std::sin(2 * pi * 440 * i / 48000)));
    std::vector<float> out(960);
    double a = 0;
    step = 0;
    const std::span<const std::int16_t> all = wave;
    for (std::size_t i = 0; i < 60; ++i) {
        s.push(i == 20 ? all : all.subspan((i < 20 ? i : i - 21) * 960, 960));
        s.render(out);
        for (std::size_t k = 0; k < out.size(); k += 2) step = std::max(step, std::abs(out[k] - a)), a = out[k];
    }
    SAME(s.leaps(), 1u);
    CHECK(s.waiting() < 0.06 && step < natural_step * 1.15);

    // The card had a gap: 50 ms too much are too little for a leap at other times, but not now.
    for (const bool gap : {false, true}) {
        SoundStream t(48000);
        for (std::size_t i = 0; i < 30; ++i) {
            t.push(all.subspan(i * 960, i == 20 ? 4800 + 960 : 960));
            if (i == 20 && gap) t.device_had_gap();
            t.render(out);
        }
        SAME(t.leaps(), gap ? 1u : 0u);
        CHECK(t.playing() && (t.waiting() < 0.055) == gap);
    }
    // A strange card: it takes very little or very much at once. Nothing may be read that is not there.
        for (const std::size_t piece : {16u, 144u, 480u, 1920u})
            for (const double rate : {16000.0, 48000.0, 192000.0}) {
                SoundStream t(rate, static_cast<double>(piece) / rate);
                std::vector<float> some(2 * piece);
                double owed = 0;
                std::size_t at = 0;
                bool sane = true;
                for (double time = 0; time < 1; time += static_cast<double>(piece) / rate) {
                    for (owed += static_cast<double>(piece) / rate; owed > 0; owed -= field, at = (at + 1602) % 96000) t.push(all.subspan(at, 1602));
                    t.render(some);
                    for (const float v : some) sane = sane && std::abs(v) < 0.6f;
                }
                if (!(sane && t.playing() && t.waiting() < 0.5 && t.gaps() == 0))
                    std::printf("  piece %zu, rate %.0f: sane %d, playing %d, waits %.3f, gaps %u, leaps %u\n", piece, rate, sane, t.playing(), t.waiting(), t.gaps(), t.leaps());
                CHECK(sane && t.playing() && t.waiting() < 0.5 && t.gaps() == 0);
            }
}

void test_formats() {
    const float in[]{0.5f, -0.25f, 2.0f, -2.0f};
    SoundFormat f;
    std::uint8_t b[64];
    float r[4];
    encode(in, f, b), std::memcpy(r, b, 16);
    CHECK(r[0] == 0.5f && r[1] == -0.25f && r[2] == 1 && r[3] == -1);
    f.kind = SoundFormat::Kind::int16;
    std::int16_t s[4];
    encode(in, f, b), std::memcpy(s, b, 8);
    CHECK(s[0] == 16384 && s[1] == -8192 && s[2] == 32767 && s[3] == -32767);
    f.kind = SoundFormat::Kind::int24;
    encode(in, f, b);
    CHECK(b[0] == 0 && b[1] == 0 && b[2] == 0x40 && b[3] == 0 && b[4] == 0 && b[5] == 0xE0 && b[6] == 0xFF && b[8] == 0x7F && b[9] == 1 && b[11] == 0x80);
    f.kind = SoundFormat::Kind::int32;
    std::int32_t w[4];
    encode(in, f, b), std::memcpy(w, b, 16);
    CHECK(w[0] == 1073741824 && w[1] == -536870912 && w[2] == 2147483647 && w[3] == -2147483647);
    f = {}, f.channels = 6;
    place_speakers(f, 0x3F), CHECK(f.left == 0 && f.right == 1);
    encode(std::span(in).first(2), f, b), std::memcpy(r, b + 8, 16);
    CHECK(r[0] == 0 && r[1] == 0 && r[2] == 0 && r[3] == 0);
    f.channels = 3, place_speakers(f, 0x604), CHECK(f.left == 1 && f.right == 2); // a middle one before them
    f.channels = 1, place_speakers(f, 0x4), CHECK(f.left == 0 && f.right == 0);
    encode(std::span(in).first(2), f, b), std::memcpy(r, b, 4), CHECK(r[0] == 0.125f);
}

// --- the whole speaker on made cards, in real time, some seconds -------------------------------------------------------------

double seconds_now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct Shared {
    std::atomic<int> chosen{-1}; // which card Windows would name; -1: none
    std::atomic<bool> pulled{false};
    std::atomic<int> opened{0};
    std::function<void()> changed;
    std::vector<float> heard[3];
};

class Card final : public SoundDevice {
public:
    Card(Shared& s, int number, double rate) : s_(s), number_(number), rate_(rate), name_("card " + std::to_string(number)) {
        beat_ = std::thread([this] {
            while (!end_) Sleep(10), SetEvent(news_);
        });
    }
    ~Card() override {
        end_ = true, beat_.join();
        CloseHandle(news_);
    }
    [[nodiscard]] int number() const { return number_; }
    [[nodiscard]] const std::string& name() const override { return name_; }
    [[nodiscard]] double rate() const override { return rate_; }
    [[nodiscard]] double period() const override { return 0.010; }
    [[nodiscard]] void* news() const override { return news_; }
    [[nodiscard]] std::size_t held() override { return 0; }
    [[nodiscard]] std::size_t room() override { // whole pieces of 10 ms as the clock says, however long Sleep really takes
        if (s_.pulled.exchange(false)) throw SoundDeviceLost("pulled out");
        const double now = std::floor((seconds_now() - begun_) * 100) / 100;
        return static_cast<std::size_t>(std::max(0.0, now * rate_ - static_cast<double>(written_)));
    }
    void write(std::span<const float> pairs) override {
        written_ += pairs.size() / 2;
        auto& to = s_.heard[number_];
        to.insert(to.end(), pairs.begin(), pairs.end());
    }
    [[nodiscard]] double delay() override { return 0.010; }
    [[nodiscard]] unsigned gaps() const override { return 0; }

private:
    Shared& s_;
    int number_;
    double rate_;
    std::string name_;
    HANDLE news_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    double begun_ = seconds_now();
    std::size_t written_ = 0;
    std::atomic<bool> end_{false};
    std::thread beat_;
};

class Cards final : public SoundSystem {
public:
    explicit Cards(Shared& s) : s_(s) {}
    std::unique_ptr<SoundDevice> open() override {
        const int n = s_.chosen;
        if (n < 0) return nullptr;
        ++s_.opened;
        return std::make_unique<Card>(s_, n, n == 1 ? 44100 : 48000);
    }
    bool chosen(const SoundDevice& d) override { return static_cast<const Card&>(d).number() == s_.chosen; }

private:
    Shared& s_;
};

double loudest_step(const std::vector<float>& heard) {
    double step = 0;
    for (std::size_t i = 2; i < heard.size(); ++i) step = std::max(step, static_cast<double>(std::abs(heard[i] - heard[i - 2])));
    return step;
}

void test_speaker() {
    Shared s;
    double phase = 0;
    {
        Speaker speaker(1, false, [&s](std::function<void()> changed) {
            s.changed = std::move(changed);
            return std::make_unique<Cards>(s);
        });
        double next = 0;
        const double begun = seconds_now();
        const auto play = [&](double seconds) {
            for (const double end = next + seconds; next < end; next += field) {
                while (seconds_now() - begun < next) Sleep(1);
                std::vector<std::int16_t> lump;
                for (int i = 0; i < 801; ++i) lump.insert(lump.end(), 2, static_cast<std::int16_t>(16000 * std::sin(phase))), phase += 2 * pi * 440 / 48000;
                speaker.push(lump);
            }
        };
        play(0.5); // no card at all
        CHECK(speaker.state().device.empty() && speaker.delay() == 0 && s.opened == 0);
        s.chosen = 0, s.changed();
        play(1);
        CHECK(speaker.state().device == "card 0" && speaker.state().playing);
        std::printf("  made cards: %.1f ms from the game to the ear\n", speaker.delay() * 1e3);
        // 50 ms; up to 30 more if other programs have taken the processor away for a moment, because the buffer grows then
        CHECK(speaker.delay() > 0.030 && speaker.delay() < 0.090);
        s.changed(), play(0.2), SAME(s.opened.load(), 1); // news without a change
        s.chosen = 1, s.changed();                        // another one, with another rate
        play(1);
        CHECK(speaker.state().device == "card 1" && speaker.state().playing), SAME(s.opened.load(), 2);
        s.chosen = 2, s.pulled = true;                    // pulled out, and nobody says so
        play(1);
        CHECK(speaker.state().device == "card 2" && speaker.state().playing), SAME(s.opened.load(), 3);
        const auto stand_still = [&](double seconds) {
            for (next += seconds; seconds_now() - begun < next;) Sleep(1);
        };
        speaker.set_mute(true), play(0.3);
        const auto muted = speaker.state();
        stand_still(0.2), play(0.3); // the port's menu was open: that is no gap
        SAME(speaker.state().gaps, muted.gaps), SAME(speaker.state().again, muted.again), SAME(speaker.state().lost, 0u);
        speaker.set_mute(false), speaker.set_volume(0.5), play(0.3);
        stand_still(0.2), play(0.3);
        CHECK(speaker.state().gaps > muted.gaps && speaker.state().again > muted.again);
        s.chosen = -1, s.pulled = true, play(0.4);        // the last one is gone
        CHECK(speaker.state().device.empty() && speaker.delay() == 0);
        const auto t = GetTickCount64();
        speaker.push(std::vector<std::int16_t>(2 * 48000)); // more than there is room for: it returns at once and counts
        CHECK(GetTickCount64() - t < 50 && speaker.state().lost > 0);
    }
    const auto& h = s.heard[2];
    std::size_t zeros = 0, most = 0;
    for (const auto v : h) zeros = v == 0 ? zeros + 1 : 0, most = std::max(most, zeros);
    CHECK(most > 2 * 48000 * 0.4);                                                               // mute is zero, not nearly zero
    CHECK(std::abs(*std::max_element(h.end() - 9600, h.end()) - part * 0.25) < 0.01);            // half the slider
    // A step of the sine alone, plus what the volume does in 10 ms. The end of card 2 was cut: that is what pulling out means.
    for (const auto& heard : s.heard) CHECK(loudest_step(heard) < natural_step * 1.2);
    CHECK(!s.heard[0].empty() && s.heard[0].back() == 0); // faded before the change
    // The European version: 960 pairs, 50 times a second.
    Shared e;
    e.chosen = 0;
    {
        Speaker speaker(1, false, [&e](std::function<void()>) { return std::make_unique<Cards>(e); }, european);
        const std::vector<std::int16_t> lump(2 * 960, 8000);
        const double begun = seconds_now();
        for (int i = 0; i < 75; ++i) {
            while (seconds_now() - begun < i * european) Sleep(1);
            speaker.push(lump);
        }
        const auto state = speaker.state();
        std::printf("  the European version: %.1f ms from the game to the ear, %u gaps, %u left out\n", state.delay * 1e3, state.gaps, state.leaps);
        CHECK(state.playing && state.leaps == 0 && state.lost == 0 && state.delay > 0.030 && state.delay < 0.090);
    }
    // The game runs twice as fast, and goes on so on another card: the same tone, not a higher one, and nothing left out.
    Shared f;
    f.chosen = 0;
    {
        Speaker speaker(1, false, [&f](std::function<void()> changed) {
            f.changed = std::move(changed);
            return std::make_unique<Cards>(f);
        });
        speaker.set_speed(200);
        const double begun = seconds_now();
        for (int i = 0; i < 180; ++i) {
            while (seconds_now() - begun < i * field / 2) Sleep(1);
            std::vector<std::int16_t> lump;
            for (int k = 0; k < 801; ++k) lump.insert(lump.end(), 2, static_cast<std::int16_t>(16000 * std::sin(2 * pi * 440 / 48000 * (801 * i + k))));
            speaker.push(lump);
            if (i == 90) f.chosen = 1, f.changed();
        }
        const auto state = speaker.state();
        std::printf("  twice as fast: %.1f ms from the game to the ear, %u gaps, %u again, %u left out\n", state.delay * 1e3, state.gaps, state.again, state.leaps);
        CHECK(state.playing && state.leaps == 0 && state.lost == 0 && state.delay < 0.120);
    }
    for (int card = 0; card < 2; ++card) CHECK(f.heard[card].size() > 40000 && loudest_step(f.heard[card]) < natural_step * 1.2);
    // Volume 0 is silence to the last bit.
    Shared z;
    z.chosen = 0;
    {
        Speaker speaker(0, false, [&z](std::function<void()>) { return std::make_unique<Cards>(z); });
        for (int i = 0; i < 12; ++i) speaker.push(std::vector<std::int16_t>(1602, 30000)), Sleep(16);
    }
    CHECK(z.heard[0].size() > 5000 && std::ranges::all_of(z.heard[0], [](float v) { return v == 0; }));
}

} // namespace

int main(int count, char** words) {
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS); // an hour of sound is some work
    const std::string which = count > 1 ? words[1] : ""; // so that they can run at the same time
    if (which.empty() || which == "filter") test_formats(), test_filter(), test_pitch_and_dirt_in_the_stream();
    if (which.empty() || which == "stop") test_stop(), test_hitch(), test_end(), test_over();
    if (which.empty() || which == "slow") test_slow();
    if (which.empty() || which == "faster") test_hour(0.001);
    if (which.empty() || which == "slower") test_hour(-0.001);
    if (which.empty() || which == "screens") test_screens();
    if (which.empty() || which == "european") test_european_screens(), test_pitch_and_dirt_in_the_stream(european);
    if (which.empty() || which == "european_slow") test_hitch(european), test_slow(european);
    if (which.empty() || which == "european_hours") test_hour(0.001, european), test_hour(-0.001, european);
    if (which.empty() || which == "speaker") test_speaker();
    return result("sound");
}
