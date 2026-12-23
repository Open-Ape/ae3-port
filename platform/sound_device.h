// What the speaker needs from Windows. A test brings a card of its own.
#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>

namespace platform {

struct SoundDeviceLost : std::runtime_error { // unplugged, switched off, or with another format now
    using std::runtime_error::runtime_error;
};

// All calls come from one thread, and may throw SoundDeviceLost.
class SoundDevice {
public:
    virtual ~SoundDevice() = default;
    [[nodiscard]] virtual const std::string& name() const = 0;
    [[nodiscard]] virtual double rate() const = 0;
    [[nodiscard]] virtual double period() const = 0; // seconds of sound that it takes at once
    [[nodiscard]] virtual void* news() const = 0;   // an event of Windows: there may be room again
    [[nodiscard]] virtual std::size_t room() = 0;   // pairs that should be written now
    [[nodiscard]] virtual std::size_t held() = 0;   // pairs that were written and have not been taken yet
    virtual void write(std::span<const float> pairs) = 0; // at most room()
    [[nodiscard]] virtual double delay() = 0;       // seconds until the next pair that is written can be heard
    [[nodiscard]] virtual unsigned gaps() const = 0; // how often it had nothing to play
};

class SoundSystem {
public:
    virtual ~SoundSystem() = default;
    // The device that Windows has chosen for now. Null: there is none, or it cannot be opened at the moment.
    [[nodiscard]] virtual std::unique_ptr<SoundDevice> open() = 0;
    [[nodiscard]] virtual bool chosen(const SoundDevice& device) = 0; // it still is that one
};

// `changed` is called from any thread when Windows may have chosen another device.
using MakeSoundSystem = std::function<std::unique_ptr<SoundSystem>(std::function<void()> changed)>;
[[nodiscard]] std::unique_ptr<SoundSystem> make_windows_sound(std::function<void()> changed); // WASAPI, for the calling thread

} // namespace platform
