#include "speaker.h"

#include "sound_stream.h"

#include <windows.h>

#include <avrt.h>

#include <algorithm>
#include <utility>

namespace platform {
namespace {

// The ear hears ten times the power as twice as loud; a square is close to that over the useful part of a slider.
double loudness(double volume, bool mute) {
    const double v = std::clamp(volume, 0.0, 1.0);
    return mute ? 0 : v * v;
}

} // namespace

std::size_t Speaker::Pipe::put(std::span<const std::int16_t> samples) {
    const auto at = written_.load(std::memory_order_relaxed);
    const auto count = std::min(samples.size(), size - (at - read_.load(std::memory_order_acquire))) & ~std::size_t{1};
    for (std::size_t i = 0; i < count; ++i) ring_[(at + i) % size] = samples[i];
    written_.store(at + count, std::memory_order_release);
    return count;
}

void Speaker::Pipe::take(std::vector<std::int16_t>& to) {
    const auto at = read_.load(std::memory_order_relaxed), end = written_.load(std::memory_order_acquire);
    to.clear();
    for (auto i = at; i != end; ++i) to.push_back(ring_[i % size]);
    read_.store(end, std::memory_order_release);
}

Speaker::Speaker(double volume, bool mute, MakeSoundSystem make, double lump)
    : lump_(lump), volume_(volume), mute_(mute), stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)), changed_(CreateEventW(nullptr, FALSE, FALSE, nullptr)),
      thread_([this, make = std::move(make)] { run(make); }) {}

Speaker::~Speaker() {
    SetEvent(stop_);
    thread_.join();
    CloseHandle(stop_), CloseHandle(changed_);
}

void Speaker::push(std::span<const std::int16_t> pairs) {
    if (const auto left = pairs.size() - pipe_.put(pairs)) lost_.fetch_add(left / 2, std::memory_order_relaxed);
}

Speaker::State Speaker::state() const {
    const std::lock_guard hold(lock_);
    auto state = state_;
    state.lost = lost_.load(std::memory_order_relaxed);
    return state;
}

void Speaker::run(const MakeSoundSystem& make) {
    // Windows wakes such threads in time also when the processor is busy.
    DWORD task = 0;
    const HANDLE urgent = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
    const auto system = make([this] { SetEvent(changed_); });
    std::vector<std::int16_t> thrown_away;
    const HANDLE events[]{stop_, changed_};
    for (;;) {
        std::unique_ptr<SoundDevice> device;
        if (system) device = system->open();
        const bool had = device != nullptr;
        if (device) {
            {
                const std::lock_guard hold(lock_);
                state_.device = device->name(), ++state_.devices;
            }
            pipe_.take(thrown_away); // what was meant for the time before
            try {
                play(*system, *device);
            } catch (const SoundDeviceLost&) { // the next one, if there is one
            }
            device.reset();
            delay_.store(0, std::memory_order_relaxed);
            const std::lock_guard hold(lock_);
            state_.device.clear(), state_.playing = false, state_.delay = state_.waiting = 0;
        }
        // Nothing to play on. Windows tells when that changes; it is also tried without, because a device that another program
        // has for itself comes back without a word. After a loss there usually is another one at once.
        DWORD woken = WAIT_TIMEOUT;
        for (int tenths = had ? 2 : 20; tenths && woken == WAIT_TIMEOUT; --tenths) {
            woken = WaitForMultipleObjects(2, events, FALSE, 100);
            pipe_.take(thrown_away);
        }
        if (woken == WAIT_OBJECT_0) break;
    }
    if (urgent) AvRevertMmThreadCharacteristics(urgent);
}

void Speaker::play(SoundSystem& system, SoundDevice& device) {
    SoundStream stream(device.rate(), device.period(), lump_);
    std::vector<std::int16_t> fresh;
    std::vector<float> out;
    fresh.reserve(1 << 16);
    const HANDLE events[]{stop_, changed_, device.news()};
    double gain = loudness(volume_, mute_), delay = 0;
    const double step = 100 / device.rate(); // from silent to full in 10 ms: a jump would click
    unsigned gaps_before, again_before, leaps_before, device_gaps_before, device_gaps = 0, quiet = 0;
    {
        const std::lock_guard hold(lock_);
        gaps_before = state_.gaps, again_before = state_.again, leaps_before = state_.leaps, device_gaps_before = state_.device_gaps;
    }
    const auto turn_down = [&] {
        const double wanted = loudness(volume_.load(std::memory_order_relaxed), mute_.load(std::memory_order_relaxed));
        for (std::size_t i = 0; i < out.size(); i += 2) {
            gain += std::clamp(wanted - gain, -step, step);
            out[i] *= static_cast<float>(gain), out[i + 1] *= static_cast<float>(gain);
        }
    };
    for (;;) {
        const auto woken = WaitForMultipleObjects(3, events, FALSE, 100);
        const bool changed = woken == WAIT_OBJECT_0 + 1;
        if (woken == WAIT_OBJECT_0 || (changed && !system.chosen(device))) {
            // The device still works: the last sound fades away on it, instead of being cut off.
            for (int i = 0; i < 5 && !device.room(); ++i) WaitForSingleObject(device.news(), 20);
            pipe_.take(fresh), stream.push(fresh);
            if (out.assign(2 * std::min(device.room(), std::size_t{4096}), 0.0f); !out.empty()) {
                stream.fade_out(out), turn_down(), device.write(out);
                for (int i = 0; i < 6 && device.held(); ++i) Sleep(5);
            }
            if (changed) SetEvent(changed_); // so that run() does not wait before it opens the next one
            return;
        }
        // Some drivers fall silent without an error when their device is gone.
        quiet = woken == WAIT_TIMEOUT ? quiet + 1 : 0;
        if (quiet >= 10) throw SoundDeviceLost("no news from the sound device");

        stream.set_speed(pace_.load(std::memory_order_relaxed));
        pipe_.take(fresh), stream.push(fresh);
        const std::size_t room = device.room();
        if (!room) continue;
        if (device.gaps() != device_gaps) device_gaps = device.gaps(), stream.device_had_gap();
        const double before = device.delay();
        out.resize(2 * room);
        const unsigned gaps = stream.gaps(), again = stream.again();
        stream.render(out);
        if (gain == 0) gaps_before -= stream.gaps() - gaps, again_before -= stream.again() - again; // the menu is open, and nobody hears them
        turn_down();
        device.write(out);

        const double time = static_cast<double>(room) / device.rate();
        const double here = before + stream.waiting() + time; // a pair that is pushed now has all of this before it
        if (!stream.playing()) delay = 0;
        else delay = delay == 0 ? here : delay + (here - delay) * std::min(1.0, time / 2);
        delay_.store(delay, std::memory_order_relaxed);
        const std::lock_guard hold(lock_);
        state_.playing = stream.playing(), state_.delay = delay, state_.waiting = stream.playing() ? stream.mean() : 0;
        state_.target = stream.wanted(), state_.speed = stream.speed();
        state_.gaps = gaps_before + stream.gaps(), state_.again = again_before + stream.again(), state_.leaps = leaps_before + stream.leaps();
        state_.device_gaps = device_gaps_before + device.gaps();
    }
}

} // namespace platform
