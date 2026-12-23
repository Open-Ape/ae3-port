#include "sound_service.h"

namespace services {
namespace {

constexpr std::uint64_t cycles_per_sample = sound::Spu2::cycles_per_sample;

} // namespace

void SoundService::start() {
    if (driver_) throw std::runtime_error("second processor: the sound driver was loaded twice");
    waiting_ = take();
    begin_ = board_.now() / cycles_per_sample * cycles_per_sample;
    driver_.emplace(memory_);
}

void SoundService::forget() {
    waiting_ = take();
    driver_.reset();
}

void SoundService::call(std::uint32_t, std::uint32_t function, View sent, std::uint32_t, std::uint32_t number) {
    driver_->run_to(own_time());
    driver_->call(function, sent);
    if (function != 0) {
        // The original gives back nothing, and the caller then gets the buffer in which its own data arrived.
        return board_.answer(number, Bytes(sent.begin(), sent.end()));
    }
    const auto& answer = driver_->driver().answer();
    Bytes data(sizeof(answer));
    std::memcpy(data.data(), &answer, sizeof(answer));
    board_.answer(number, std::move(data));
}

std::vector<std::int16_t> SoundService::take() {
    std::vector<std::int16_t> samples = std::exchange(waiting_, {});
    const std::uint64_t due = board_.now() / cycles_per_sample;
    if (driver_) {
        driver_->run_to(own_time());
        const auto made = driver_->take_output();
        samples.insert(samples.end(), made.begin(), made.end());
        taken_ += made.size() / 2;
    }
    // Before the driver, and where a call moved the driver's clock ahead of ours, the count would not fit.
    if (taken_ < due) {
        samples.resize(samples.size() + (due - taken_) * 2);
        taken_ = due;
    }
    return samples;
}

} // namespace services
