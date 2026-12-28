// The game's sound on its way to a sound card with another clock. No device and no clock in here: only samples.
//
// The game delivers a lump of 801 pairs of samples for each picture, or of 960 if it is the European version. The card takes small pieces at its own rate.
// What lies in between is kept near a target by playing up to 0.5 percent faster or slower (8 hundredths of a semitone); nothing is dropped or repeated
// as long as the game keeps its time. If it is late, a hundredth of a second or two is played once more, so that there is no silence.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace platform {

// Reads the waiting samples at any place between two of them: a low pass of 48 steps, sin(x)/x in a Kaiser window.
class Interpolator {
public:
    static constexpr std::size_t taps = 48, before = taps / 2 - 1; // steps before the place itself

    // For a card with 44,100 or more nothing is mirrored back that could be heard. For much slower ones (the 16,000 of a
    // telephone headset) the slope is too wide: a little of what lies above their half rate stays, as a faint wrong tone.
    explicit Interpolator(double output_rate);
    // `pairs` begins `before` pairs before the place, `part` of a sample is added to it.
    void read(const float* pairs, double part, float* to) const;

private:
    static constexpr std::size_t phases = 512; // between two of them it goes in a straight line
    std::vector<float> table_;
};

class SoundStream {
public:
    static constexpr double input_rate = 48000;
    static constexpr double most = 0.005;       // the largest change of the speed
    static constexpr double reserve = 0.030;    // seconds of sound that wait here on average, besides one piece for the device. See README.md
    static constexpr double growth = 0.030;     // so much more if pictures often come late
    static constexpr double fade_time = 0.0027; // of a fade; so much is kept back, to have something to fade out with
    static constexpr double most_again = 0.055; // no more than this is played again: if still nothing new has come, the game stands still, and silence follows

    // `piece`: seconds of sound that the device usually takes at once. `lump`: seconds that the game delivers at once.
    explicit SoundStream(double output_rate, double piece = 0.010, double lump = 1001.0 / 60000);

    void push(std::span<const std::int16_t> pairs);
    // Of the game, in per cent of the console's, before push(). 0: as fast as it can. At another speed than 100 the sound keeps its pitch: it is put
    // together from short pieces, and each begins where it goes on best from the one before.
    void set_speed(unsigned percent);
    void render(std::span<float> out); // the next piece, in pairs
    void fade_out(std::span<float> out); // the last sound for this device
    // The device had a gap, so too much has come together. One leap more does no harm now, and is better than being late for
    // half a minute.
    void device_had_gap() { hurry_ = 0.5; }
    void forget();                       // everything that waits

    [[nodiscard]] double waiting() const; // seconds
    [[nodiscard]] double speed() const { return speed_; }
    [[nodiscard]] double mean() const { return mean_; }           // of what waits, over some seconds
    [[nodiscard]] double wanted() const { return target_; }       // the target now
    [[nodiscard]] bool playing() const { return playing_; }
    [[nodiscard]] unsigned gaps() const { return gaps_; }         // how often the game's sound ran out
    [[nodiscard]] unsigned again() const { return again_; }       // how often a little was played once more, because the game was late
    [[nodiscard]] unsigned leaps() const { return leaps_; }       // how often far too much waited

private:
    void stretch(std::span<const std::int16_t> pairs);
    void go_through();
    void cut(std::size_t next, std::size_t reach, std::size_t length);
    void measure_anew();
    void steer(double level, double time);
    void begin(double surplus);
    bool once_more();
    [[nodiscard]] std::size_t obtainable() const;
    [[nodiscard]] float ramp(std::size_t i, std::size_t of) const;
    void produce(std::span<float> out);

    double output_rate_, lump_;
    double half_lump_; // seconds; right after a push so much more waits than on average
    double base_;      // the target without growth
    std::size_t fade_;
    Interpolator filter_;
    std::vector<float> queue_; // pairs; the first ones are the past that the filter and once_more() need
    std::size_t first_ = 0;    // in pairs
    double part_ = 0;

    bool playing_ = false;
    std::size_t faded_in_ = 0;
    double dry_ = 1;           // seconds without anything new since the sound ran out
    bool dry_counts_ = false;
    double hurry_ = 0;         // seconds
    std::size_t repeated_ = 0; // pairs since the last ones from the game
    double in_time_ = 10;      // seconds since something was played once more
    double target_, mean_, learned_ = 0, speed_ = 1;
    unsigned gaps_ = 0, again_ = 0, leaps_ = 0;

    // For set_speed()
    unsigned percent_ = 100;
    bool cutting_ = false;       // false: the samples go through as they are, and those in source_ come right behind the queue
    std::vector<float> source_;  // pairs from the game that wait to be cut. Empty while the samples go through
    std::size_t last_ = 0;       // where in source_ the last piece was due
    std::size_t after_ = 0;      // the pair behind it
    double came_ = 0, took_ = 1; // of late: so many seconds of the game's sound, in so much time of the card
    double since_push_ = 0;      // seconds
};

} // namespace platform
