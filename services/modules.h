// The service LOADFILE (0x80000006): the main processor puts a module into the second processor's memory and asks to have it
// started. Nothing is executed here. A module is recognised by the sum of its bytes, and what it would offer is switched on.
#pragma once

#include "drive.h"
#include "service.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace services {

// A file of the game's disc. The names are those of the files, in small letters and without ".irx".
struct KnownModule {
    std::string_view name;
    std::uint64_t sum; // module_sum() of the file
    std::uint32_t size;
    // What the module's start function gives back: 0 and 2 mean that it stays in memory, 2 that it could be removed.
    std::uint32_t start_result;
};

[[nodiscard]] std::uint64_t module_sum(View image); // FNV-1a, 64 bits
[[nodiscard]] const KnownModule* find_module(View image);
[[nodiscard]] const KnownModule* find_module(std::uint64_t sum, std::size_t size);
// The length of the ELF file that begins here, from its own header, or nothing if it is none.
[[nodiscard]] std::optional<std::uint32_t> module_size(View memory);
// The name that a module carries inside, for messages.
[[nodiscard]] std::string module_name(View image);

class ModuleService final : public Service {
public:
    static constexpr std::uint32_t server = 0x80000006;
    // Called for each module that is started, before the answer goes out. `arguments` are zero-terminated texts in a row.
    using Started = std::function<void(std::string_view name, const std::string& arguments)>;

    ModuleService(Board& board, Drive& drive, Started started) : board_(board), drive_(drive), started_(std::move(started)) {}
    [[nodiscard]] std::vector<std::uint32_t> servers() const override { return {server}; }
    void call(std::uint32_t server, std::uint32_t function, View sent, std::uint32_t answer_size, std::uint32_t number) override;

private:
    void load_from_memory(std::uint32_t address, const std::string& arguments, std::uint32_t number);
    void start(View image, const std::string& arguments, std::uint32_t number);

    Board& board_;
    Drive& drive_;
    Started started_;
    std::uint32_t next_id_ = 1; // the console counts its system modules as well; the game only looks at the sign
};

} // namespace services
