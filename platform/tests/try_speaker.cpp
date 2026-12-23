// The real sound device of this PC, with volume 0: nothing can be heard. try_speaker [seconds] [stall]
// A made game delivers 59.94 pictures a second as on a screen with 60 Hz. Says what it reaches, and how far the clocks differ.
#include "speaker.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace {

double now() {
    LARGE_INTEGER f, t;
    QueryPerformanceFrequency(&f), QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) / static_cast<double>(f.QuadPart);
}

// Passes everything on to WASAPI, but can say that another device was chosen, and can hold the thread.
class Between final : public platform::SoundSystem {
public:
    struct Switch {
        std::atomic<bool> other{false};
        std::atomic<int> hold{0};
        std::function<void()> changed;
    };
    class Held final : public platform::SoundDevice {
    public:
        Held(std::unique_ptr<SoundDevice> d, Switch& s) : d_(std::move(d)), s_(s) {}
        [[nodiscard]] const std::string& name() const override { return d_->name(); }
        [[nodiscard]] double rate() const override { return d_->rate(); }
        [[nodiscard]] double period() const override { return d_->period(); }
        [[nodiscard]] void* news() const override { return d_->news(); }
        [[nodiscard]] std::size_t room() override {
            if (const int ms = s_.hold.exchange(0)) Sleep(static_cast<DWORD>(ms));
            return d_->room();
        }
        [[nodiscard]] std::size_t held() override { return d_->held(); }
        void write(std::span<const float> pairs) override {
            for (const float v : pairs) // the promise of this program
                if (v != 0) std::puts("NOT SILENT"), std::exit(3);
            d_->write(pairs);
        }
        [[nodiscard]] double delay() override { return d_->delay(); }
        [[nodiscard]] unsigned gaps() const override { return d_->gaps(); }

        std::unique_ptr<SoundDevice> d_;
        Switch& s_;
    };
    Between(std::unique_ptr<SoundSystem> s, Switch& w) : s_(std::move(s)), w_(w) {}
    std::unique_ptr<platform::SoundDevice> open() override {
        auto d = s_->open();
        return d ? std::make_unique<Held>(std::move(d), w_) : nullptr;
    }
    bool chosen(const platform::SoundDevice& d) override { return !w_.other.exchange(false) && s_->chosen(*static_cast<const Held&>(d).d_); }

private:
    std::unique_ptr<SoundSystem> s_;
    Switch& w_;
};

} // namespace

int main(int count, char** words) {
    const double seconds = count > 1 ? std::atof(words[1]) : 10;
    const bool stall = count > 2 && !std::strcmp(words[2], "stall");
    Between::Switch hand;
    platform::Speaker speaker(0, false, [&hand](std::function<void()> changed) {
        hand.changed = changed;
        return std::make_unique<Between>(platform::make_windows_sound(changed), hand);
    });
    const HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    std::vector<std::int16_t> lump(1604, 1000);
    const double begin = now();
    double said = begin, low = 9, high = 0, sum = 0, slow = 9, fast = 0, owed = 0, longest_push = 0, wait_low = 9, wait_high = 0;
    unsigned looks = 0;
    bool switched = false, held = false;
    unsigned long long fields = 0, refresh = 0;
    for (double t = begin; t < begin + seconds; t = now()) {
        // The next refresh of a screen with 60 Hz; the pictures that are due by then come with it.
        const double next = begin + static_cast<double>(++refresh) / 60;
        LARGE_INTEGER due{};
        due.QuadPart = -static_cast<LONGLONG>(std::max(0.0, next - t) * 1e7);
        SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
        WaitForSingleObject(timer, 100);
        for (; static_cast<double>(fields) * 1001 / 60000 <= next - begin; ++fields) {
            owed += 800.8;
            const auto pairs = static_cast<std::size_t>(owed);
            owed -= static_cast<double>(pairs);
            const double before = now();
            speaker.push(std::span(lump).first(2 * pairs));
            longest_push = std::max(longest_push, now() - before);
        }
        const auto s = speaker.state();
        if (t > begin + 5 && s.playing) {
            ++looks, sum += s.delay, low = std::min(low, s.delay), high = std::max(high, s.delay);
            slow = std::min(slow, s.speed), fast = std::max(fast, s.speed);
            wait_low = std::min(wait_low, s.waiting), wait_high = std::max(wait_high, s.waiting);
        }
        if (stall && !held && t > begin + seconds * 0.4) held = true, hand.hold = 60;
        if (stall && !switched && t > begin + seconds * 0.7) switched = true, hand.other = true, hand.changed();
        if (t - said >= 30 || (stall && t - said >= 1)) {
            said = t;
            std::printf("%5.0f s: %s, delay %.1f ms, of it waiting here %.1f (target %.0f), speed %+.4f %%, gaps %u, leaps %u, device gaps %u, devices %u\n", t - begin, s.device.c_str(),
                        s.delay * 1e3, s.waiting * 1e3, s.target * 1e3, (s.speed - 1) * 100, s.gaps, s.leaps, s.device_gaps, s.devices);
            std::fflush(stdout);
        }
    }
    const auto s = speaker.state();
    FILETIME a, b, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &a, &b, &kernel, &user);
    const auto time = [](FILETIME f) { return static_cast<double>(static_cast<std::uint64_t>(f.dwHighDateTime) << 32 | f.dwLowDateTime) * 1e-7; };
    std::printf("%.0f seconds: gaps %u, leaps %u, device gaps %u, devices %u, lost %llu\n", now() - begin, s.gaps, s.leaps, s.device_gaps, s.devices, static_cast<unsigned long long>(s.lost));
    std::printf("delay %.1f..%.1f ms, mean %.1f; waiting here %.1f..%.1f; speed %+.4f..%+.4f %%; longest push %.3f ms; processor %.2f %% of one core\n", low * 1e3, high * 1e3,
                sum / std::max(1u, looks) * 1e3, wait_low * 1e3, wait_high * 1e3, (slow - 1) * 100, (fast - 1) * 100, longest_push * 1e3, (time(kernel) + time(user)) / (now() - begin) * 100);
}
