// FILEIO, the second processor's service for files that are opened by their name (0x80000001). It is there from the start, because sceFsInit looks for it.
//
// The game opens one file this way: rom0:ROMVER, the text with the version of the console's own software, before it asks for the time zone
// (sceScfGetTimeZone, for the fortune teller). Every other path stops with its name, every other function with its number.
#pragma once

#include "service.h"

#include <map>

namespace services {

class SystemFiles final : public Service {
public:
    explicit SystemFiles(Board& board) : board_(board) {}

    [[nodiscard]] std::vector<std::uint32_t> servers() const override { return {0x80000001}; }
    void call(std::uint32_t server, std::uint32_t function, View sent, std::uint32_t answer_size, std::uint32_t number) override;

private:
    // The call itself is only answered with "accepted". The result comes later: into a buffer of the main processor's library, with a command behind it.
    void result(View sent, std::uint32_t function, std::uint32_t value, View more = {});

    Board& board_;
    std::uint32_t buffer_ = 0; // of the library
    struct Open {
        std::string content;
        std::size_t place = 0;
    };
    std::map<std::uint32_t, Open> open_;
};

} // namespace services
