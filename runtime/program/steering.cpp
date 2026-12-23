#include "steering.h"

#include <windows.h>

#include <cstdio>
#include <sstream>
#include <stdexcept>

namespace ae3 {

std::string bytes_of(const Pad &pad)
{
    if (!pad.connected)
        return "-";
    char text[16];
    const auto up = static_cast<std::uint16_t>(~pad.buttons);
    std::snprintf(text, sizeof text, "%02x%02x%02x%02x%02x%02x", up & 0xFF, up >> 8, pad.sticks[0], pad.sticks[1], pad.sticks[2], pad.sticks[3]);
    return text;
}

Pad pad_from(const std::string &text)
{
    if (text == "-")
        return {};
    std::size_t used = 0;
    const std::uint64_t bytes = std::stoull(text, &used, 16);
    if (used != 12 || text.size() != 12)
        throw std::runtime_error("a pad with " + std::to_string(text.size()) + " digits");
    const auto byte = [&](unsigned index) { return static_cast<std::uint8_t>(bytes >> (40 - index * 8)); };
    Pad pad;
    pad.connected = true;
    pad.buttons = static_cast<std::uint16_t>(~(byte(0) | byte(1) << 8));
    for (unsigned i = 0; i < 4; i++)
        pad.sticks[i] = byte(2 + i);
    return pad;
}

std::string bytes_from(const std::string &hexadecimal)
{
    std::string result;
    if (hexadecimal.empty() || hexadecimal.size() % 2)
        throw std::runtime_error("bytes have two digits each");
    for (std::size_t i = 0; i < hexadecimal.size(); i += 2)
        result += static_cast<char>(std::stoul(hexadecimal.substr(i, 2), nullptr, 16));
    return result;
}

static void say(const std::string &line)
{
    DWORD written;
    if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line.data(), static_cast<DWORD>(line.size()), &written, nullptr))
        throw std::runtime_error("the program that steers does not listen any more");
}

Steering::Steering() { say("steered by " + std::to_string(GetCurrentProcessId()) + "\n"); }

std::string Steering::next_line()
{
    for (;;) {
        if (const auto end = waiting_.find('\n'); end != std::string::npos) {
            std::string line = waiting_.substr(0, end);
            waiting_.erase(0, end + 1);
            if (line.ends_with('\r'))
                line.pop_back();
            return line;
        }
        char text[4096];
        DWORD got = 0;
        if (!ReadFile(GetStdHandle(STD_INPUT_HANDLE), text, sizeof text, &got, nullptr) || !got)
            throw std::runtime_error("the program that steers has ended");
        waiting_.append(text, got);
    }
}

Steering::Answer Steering::ask(std::uint64_t field, const std::function<void(std::uint32_t, const std::string &)> &write)
{
    say("field " + std::to_string(field) + "\n");
    Answer answer;
    for (;;) {
        const std::string line = next_line();
        std::istringstream words(line);
        std::string what, first, second;
        words >> what >> first >> second;
        if (what == "bytes") {
            write(static_cast<std::uint32_t>(std::stoul(first, nullptr, 16)), bytes_from(second));
        } else if (what == "end") {
            answer.end = true;
        } else if (what == "pads") {
            answer.pads[0] = pad_from(first);
            answer.pads[1] = pad_from(second.empty() ? "-" : second);
            return answer;
        } else {
            throw std::runtime_error("the program that steers says something that is not understood: " + line);
        }
    }
}

} // namespace ae3
