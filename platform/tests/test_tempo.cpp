// The game's sound at other speeds than the console's, on its way to a card, without a device. All sound in here is made up.
#include "check.h"
#include "sound_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numbers>
#include <vector>

namespace {

constexpr double field = 1001.0 / 60000; // seconds of sound that the game delivers at once, for one picture
constexpr double fastest = 8;            // so many times the console's speed does a PC reach here without a limit

// From a moment on, in seconds: what the player wants, in per cent, 0 is without a limit, and how fast this PC really is. 1 is the console
struct Part {
    double from;
    unsigned wish;
    double real;
};

struct Heard {
    std::vector<float> sound;  // of one side
    std::vector<double> came;  // at each piece of the card: so many seconds of the game's sound had come
    double most = 0;           // seconds that waited
    unsigned gaps, again, leaps;
};

using Wave = std::function<double(double)>; // from the seconds of the game to -1 .. 1

Heard play(const std::vector<Part>& parts, double seconds, const Wave& wave) {
    platform::SoundStream stream(48000);
    Heard heard{};
    std::vector<std::int16_t> fresh;
    std::array<float, 960> piece;
    double owed = 0;
    std::size_t pairs = 0;
    for (std::size_t n = 0; static_cast<double>(n) < seconds * 100; ++n) {
        const auto part = std::ranges::upper_bound(parts, static_cast<double>(n) / 100 + 1e-6, {}, &Part::from) - 1;
        for (fresh.clear(), owed += 0.010 * part->real; owed >= field; owed -= field)
            for (int i = 0; i < 801; ++i, ++pairs)
                fresh.insert(fresh.end(), 2, static_cast<std::int16_t>(std::lround(32767 * wave(static_cast<double>(pairs) / 48000))));
        stream.set_speed(part->wish), stream.push(fresh), stream.render(piece);
        for (std::size_t i = 0; i < piece.size(); i += 2) heard.sound.push_back(piece[i]);
        heard.came.push_back(static_cast<double>(pairs) / 48000), heard.most = std::max(heard.most, stream.waiting());
    }
    heard.gaps = stream.gaps(), heard.again = stream.again(), heard.leaps = stream.leaps();
    return heard;
}

// Three tones that come round together 220 times in a second: so each such piece of them is as loud as the others.
double chord(double t) {
    const double turn = 2 * std::numbers::pi * 220 * t;
    return 0.4 * std::sin(turn) + 0.2 * std::sin(2 * turn + 1) + 0.1 * std::sin(3 * turn + 2);
}

double sharpest(const std::vector<float>& x, std::size_t from) { // the sharpest corner: a click has one
    double most = 0;
    for (std::size_t i = from; i + 2 < x.size(); ++i) most = std::max(most, std::abs(static_cast<double>(x[i]) - 2 * x[i + 1] + x[i + 2]));
    return most;
}

std::pair<double, double> loudness(const std::vector<float>& x, std::size_t from) { // of the quietest and the loudest piece of 5 ms
    double least = 9, most = 0;
    for (std::size_t i = from; i + 240 <= x.size(); i += 24) {
        double sum = 0;
        for (std::size_t k = i; k < i + 240; ++k) sum += static_cast<double>(x[k]) * x[k];
        least = std::min(least, std::sqrt(sum / 240)), most = std::max(most, std::sqrt(sum / 240));
    }
    return {least, most};
}

// As the chord itself all the time: no click, no hole, nothing left out because too much had come
void sounds_whole(const char* name, const Heard& heard, unsigned again) {
    std::vector<float> plain;
    for (int i = 0; i < 48000; ++i) plain.push_back(static_cast<float>(chord(i / 48000.0)));
    const double corner = sharpest(heard.sound, 14400) / sharpest(plain, 0); // from 0.3 s on: at the beginning is silence
    const auto [least, most] = loudness(heard.sound, 14400);
    const auto [quiet, loud] = loudness(plain, 0);
    std::printf("  %-22s corner %.2f, loudness %.2f to %.2f, %u gaps, %u again, %u leaps, at most %.0f ms wait\n", name, corner, least / quiet, most / loud,
                heard.gaps, heard.again, heard.leaps, 1000 * heard.most);
    CHECK(corner < 1.5);
    CHECK(least > 0.6 * quiet && most < 1.3 * loud);
    CHECK(!heard.gaps && !heard.leaps && heard.again <= again);
    CHECK(heard.most < 0.150);
}

void pitch(unsigned pace, unsigned lump, unsigned rate, bool unlimited = false) {
    platform::SoundStream stream(rate, 0.01, double(lump) / 48000);
    stream.set_speed(unlimited ? 0 : pace);
    std::vector<std::int16_t> input(lump * 2);
    std::vector<float> output(rate / 100 * 2);
    unsigned pushed = 0, crossings = 0;
    float last = 0;
    for (unsigned piece = 0; piece < 350; ++piece) {
        while (pushed * 100 < piece * 480 * pace) {
            for (unsigned i = 0; i < lump; ++i) {
                input[i * 2] = static_cast<std::int16_t>(16000 * std::sin(2 * std::numbers::pi * 437 / 48000 * pushed++));
                input[i * 2 + 1] = -input[i * 2];
            }
            stream.push(input);
        }
        stream.render(output);
        if (piece < 50) continue;
        for (std::size_t i = 0; i < output.size(); i += 2) {
            crossings += last <= 0 && output[i] > 0;
            last = output[i];
        }
        CHECK(std::abs(output[0] + output[1]) < 1e-5);
    }
    std::printf("  %u %% at %u Hz: %.2f Hz, %u gaps, %u leaps, %.1f ms wait\n", pace, rate, crossings / 3.0, stream.gaps(), stream.leaps(),
                1000 * stream.waiting());
    CHECK(std::abs(crossings / 3.0 - 437) < 2);
    CHECK(!stream.gaps() && !stream.leaps() && stream.waiting() < 0.16);
}

// From every speed to every other one
void changes() {
    constexpr std::array<unsigned, 7> speeds{25, 50, 75, 100, 200, 400, 0};
    for (const unsigned before : speeds) {
        for (const unsigned after : speeds) {
            if (before == after) continue;
            const double was = before ? before / 100.0 : fastest, is = after ? after / 100.0 : fastest;
            const std::vector<Part> parts{{0, before, was}, {1.5, after, is}};
            char name[40];
            std::snprintf(name, sizeof name, "from %u to %u", before, after);
            // If the game becomes much slower, the card has to go on for a moment with what is there.
            sounds_whole(name, play(parts, 3, chord), 6);

            // A line that only rises tells which moment of the game is heard.
            const double end = 1.5 * (was + is);
            const auto line = play(parts, 3, [&](double t) { return t / end; });
            const auto place = [&](double at) { return line.sound[static_cast<std::size_t>(at * 48000)] * end; };
            const auto behind = [&](double at) { return line.came[static_cast<std::size_t>(at * 100 + 0.5)] - place(at); };
            CHECK(behind(1.4) > 0 && behind(1.4) / was < 0.18);
            CHECK(behind(2.9) > 0 && behind(2.9) / is < 0.18);
            const double soon = (place(1.85) - place(1.65)) / 0.2 / is; // a seventh of a second after the change, and for a fifth
            CHECK(soon > 0.75 && soon < 1.25);
            if (after == 100) // the plain sound again: nothing is left out or comes twice
                for (double at = 1.7; at < 2.9; at += 0.05) CHECK(std::abs(place(at + 0.05) - place(at) - 0.05) < 0.0015);
        }
    }
}

void not_as_fast_as_wanted() {
    sounds_whole("200, but only 130", play({{0, 200, 1.3}}, 4, chord), 1);
    sounds_whole("400, but only 80", play({{0, 400, 0.8}}, 4, chord), 1);
    sounds_whole("75, but only 50", play({{0, 75, 0.5}}, 4, chord), 1);
    sounds_whole("50, but only 30", play({{0, 50, 0.3}}, 4, chord), 2);
    std::vector<Part> parts; // without a limit, each place of the game is as fast as it can be
    for (const double real : {8.0, 1.5, 12.0, 3.0, 1.2, 6.0, 2.0, 10.0, 1.3, 4.0}) parts.push_back({static_cast<double>(parts.size()) * 0.4, 0, real});
    sounds_whole("without a limit", play(parts, 4, chord), 1);
}

// The menu is open, or a stage is loaded: the game stands still, and goes on at the same speed.
void stands_still() {
    for (const auto& [wish, real] : {std::pair{50u, 0.5}, std::pair{200u, 2.0}, std::pair{0u, fastest}}) {
        const auto heard = play({{0, wish, real}, {1, wish, 0}, {2, wish, real}}, 3, chord);
        const auto silent = [&](double from, double to) {
            return std::all_of(heard.sound.begin() + static_cast<int>(from * 48000), heard.sound.begin() + static_cast<int>(to * 48000), [](float s) { return s == 0; });
        };
        std::printf("  %u stands still: %u gaps, %u leaps, corner %.4f\n", wish, heard.gaps, heard.leaps, sharpest(heard.sound, 0));
        CHECK(silent(1.25, 2) && !silent(2, 2.15));
        SAME(heard.gaps, 1), SAME(heard.leaps, 0);
        CHECK(sharpest(heard.sound, 0) < 0.004); // it fades out and in again
    }
}

} // namespace

int main() {
    for (unsigned pace : {25u, 50u, 75u, 100u, 200u, 400u}) {
        pitch(pace, 960, 48000);
        pitch(pace, 801, 44100);
    }
    pitch(600, 960, 48000, true);
    changes();
    not_as_fast_as_wanted();
    stands_still();
    return result("tempo");
}
