#pragma once
// The log for people: one line for each step of the game, with the console's time. The same run gives the same file.
#include <cstdint>
#include <filesystem>

namespace ae3 {

void open_log(const std::filesystem::path &file); // on the game thread, before other writers start
std::uint64_t publish_log_time(); // game thread only, at each field and when writing a line
void close_log(); // after all threads that write to it have ended, before a new start
void tell(const char *format, ...) __attribute__((format(printf, 1, 2)));
// Too frequent for a line each: only the last 200 are kept, and they go into the log when the game stops. `what` has to stay where it is.
void remember(const char *what, std::uint64_t a, std::uint64_t b, std::uint64_t c, std::uint64_t d);
void tell_remembered();
bool log_is_whole(); // no: something could not be written, for example because the disk is full

} // namespace ae3
