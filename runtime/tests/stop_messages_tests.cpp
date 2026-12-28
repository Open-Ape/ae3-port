// One reason why the program has stopped, and it stays until the player has read it: whatever else fails meanwhile, and however long the game stands still.
#include "check.h"
#include "faults.h"
#include "image.h"
#include "memory.h"
#include "program/player.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <optional>
#include <string>
#include <thread>

using namespace ae3;

namespace {

std::atomic<int> messages;

void message(const std::string &text)
{
    const int number = ++messages;
    std::printf("message %d: %s\n", number, text.c_str());
    std::fflush(stdout);
    Sleep(8000); // longer than the patience of the watchdog and its five seconds
    std::printf("read %d of %d\n", number, messages.load());
    std::fflush(stdout);
}

void fail(bool in_this_program)
{
    if (in_this_program) *reinterpret_cast<volatile int *>(0x50) = 1;
    RaiseException(EXCEPTION_ACCESS_VIOLATION, 0, 0, nullptr); // as in a driver
}

} // namespace

int main(int count, char **words)
{
    CHECK(count == 2);
    const bool in_this_program = std::string_view(words[1]) == "own";
    claim_address_space();
    static GameMap map;
    no_silent_end(message);
    watch_faults(map);
    std::optional<Watchdog> watchdog(std::in_place, [] { return 0.5; }, message);
    std::thread([&] { // the drawing thread, because the game does not answer any more
        Sleep(500);
        fail(in_this_program);
    }).detach();
    fail(in_this_program);
}
