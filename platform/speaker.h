// The game's sound, on whatever Windows calls the default device.
#pragma once

#include "sound_device.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace platform {

class Speaker {
public:
    // `volume`: 0 to 1, as on a slider: half of it sounds about half as loud. `lump`: seconds of sound that the game pushes at once, for one picture:
    // a fiftieth of a second with the European version.
    explicit Speaker(double volume = 1, bool mute = false, MakeSoundSystem make = make_windows_sound, double lump = 1001.0 / 60000);
    ~Speaker();
    Speaker(const Speaker&) = delete;
    Speaker& operator=(const Speaker&) = delete;

    // From the game's thread: left and right in turn, 48,000 pairs in a second of the game. Never waits. Without a device the
    // sound is thrown away, and the game runs on.
    void push(std::span<const std::int16_t> pairs);

    // Seconds from push() to the ear on average, as far as Windows knows it. 0 while nothing plays.
    [[nodiscard]] double delay() const { return delay_.load(std::memory_order_relaxed); }

    void set_volume(double volume) { volume_.store(volume, std::memory_order_relaxed); }
    void set_mute(bool on) { mute_.store(on, std::memory_order_relaxed); }
    void set_speed(unsigned percent) { pace_.store(percent, std::memory_order_relaxed); } // game thread

    struct State {
        std::string device;   // empty: none
        bool playing = false;
        double delay = 0;     // see delay()
        double waiting = 0;   // the part of it that is ours: what waits here when the device asks, on average
        double target = 0, speed = 1;
        // These two only while there is something to hear. In the port's menu the game stands still, and that is no mistake.
        unsigned gaps = 0;    // the game's sound ran out: it stopped, or was very late
        unsigned again = 0;   // it was late, and a little was played once more
        unsigned leaps = 0;   // far too much had come, a part was left out
        unsigned device_gaps = 0; // this program was not woken in time
        unsigned devices = 0; // how many have been opened so far
        std::uint64_t lost = 0; // pairs for which there was no room
    };
    [[nodiscard]] State state() const;

private:
    void run(const MakeSoundSystem& make);
    void play(SoundSystem& system, SoundDevice& device);

    // From one thread to one other, without a lock: the game never waits for the sound.
    class Pipe {
    public:
        std::size_t put(std::span<const std::int16_t> samples); // how many had room
        void take(std::vector<std::int16_t>& to);               // all that is there

    private:
        static constexpr std::size_t size = 1 << 16; // samples, 0.68 seconds
        std::vector<std::int16_t> ring_ = std::vector<std::int16_t>(size);
        std::atomic<std::size_t> written_{0}, read_{0};
    } pipe_;

    const double lump_;
    std::atomic<double> volume_, delay_{0};
    std::atomic<bool> mute_;
    std::atomic<unsigned> pace_{100};
    std::atomic<std::uint64_t> lost_{0};
    mutable std::mutex lock_; // only for state_
    State state_;
    void *stop_, *changed_; // events of Windows
    std::thread thread_;
};

} // namespace platform
