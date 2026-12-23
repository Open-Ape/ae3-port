#pragma once
// Times in which the game waits for a file of this PC. A hard disk that Windows has switched off needs some seconds to start, a network or a drive that somebody has pulled out can be away
// for minutes. The console waits for its drive without any limit, so the game may wait here as well: the watchdog does not count this time (player.h), and after two seconds the window says
// what the game waits for.
#include <string>

namespace ae3 {

class Waiting {
public:
    explicit Waiting(const std::string &what); // a sentence for the player. One at a time, on the game's thread
    ~Waiting();
    Waiting(const Waiting &) = delete;
    Waiting &operator=(const Waiting &) = delete;
    void say(const std::string &what);

    // For another thread: how long the present one has lasted, in seconds, and 0 if there is none; and its sentence
    static double lasts();
    static std::string sentence();
};

} // namespace ae3
