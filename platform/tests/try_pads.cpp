// The real controllers of this PC. try_pads [seconds] [rumble]
// Shows what is plugged in and what it sends, and how long the game would wait for it. Needs no window: it takes the focus as given.
#include "pads.h"
#include "windows_things.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int count, char** words) {
    const double seconds = count > 1 ? std::atof(words[1]) : 5;
    const bool rumble = count > 2 && !std::strcmp(words[2], "rumble");
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    const auto ms = [&] { return static_cast<double>(b.QuadPart - a.QuadPart) * 1e3 / static_cast<double>(f.QuadPart); };
    platform::Pads::Options options;
    options.focused = [] { return true; };
    options.key_down = [](std::uint8_t) { return false; }; // the keyboard belongs to somebody else at the moment
    std::vector<std::string> before;
    double longest = 0, sum = 0;
    unsigned reads = 0;
    ae3::Pad last;
    QueryPerformanceCounter(&a);
    {
        platform::Pads pads(options);
        QueryPerformanceCounter(&b);
        std::printf("begin: %.2f ms\n", ms());
        for (const auto end = GetTickCount64() + static_cast<ULONGLONG>(seconds * 1000); GetTickCount64() < end; Sleep(16)) {
            QueryPerformanceCounter(&a);
            const auto pad = pads.read(0);
            (void)pads.read(1);
            if (rumble) pads.rumble(0, pad.buttons & 0x4000, pad.pressure[11]);
            QueryPerformanceCounter(&b);
            longest = std::max(longest, ms()), sum += ms(), ++reads;
            if (auto names = pads.names(); names != before) {
                before = std::move(names);
                for (const auto& n : before) std::printf("[%s] ", n.c_str());
                std::puts("");
            }
            if (std::memcmp(&pad, &last, sizeof pad) != 0) {
                last = pad;
                std::printf("buttons %04x, left %3u %3u, right %3u %3u, L2 %3u, R2 %3u\n", pad.buttons, pad.sticks[2], pad.sticks[3], pad.sticks[0], pad.sticks[1], pad.pressure[10], pad.pressure[11]);
            }
        }
        QueryPerformanceCounter(&a);
    }
    QueryPerformanceCounter(&b);
    std::printf("%u pictures: both pads read in %.4f ms on average, %.4f at most; end: %.1f ms\n", reads, sum / std::max(1u, reads), longest, ms());
}
