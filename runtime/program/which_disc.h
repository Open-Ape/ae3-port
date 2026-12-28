#pragma once
// Which disc an image is of.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace ae3 {

// The three releases of the game. The port runs with the disc of any of them, and has a game image for each.
struct Release {
    const char *program;    // its file on the disc. The folder with its game image has the same name
    const char *name;       // "the American version of Ape Escape 3"
    bool pal;               // for European televisions
    std::uint64_t size;     // of an image of the disc
    const char *sum;        // SHA-1 of the program. A European version from before the release has the same number on it
    std::uint32_t index;    // CRC-32 of the table of files in its archive, DATA.BIN
};
inline constexpr std::string_view american = "SCUS_975.01", european = "SCES_536.42", japanese = "SCPS_150.96";
const Release *release_of(std::string_view program); // null: another program

// Of a file that is not packed, and that only the Japanese disc has: CRC-32 of its contents. Such a file has no sum of its own. Empty: nobody has noted one, as for the
// spoken lines, which the European disc has in another form.
std::optional<std::uint32_t> sum_of_japanese(std::string_view path); // in its archive, debug/jp/stage/asia_c/area.luc

// Empty if this is an image that the port can use, as far as its size and the program on it tell: that takes a few hundredths of a second, and the whole
// file would take minutes. Then `program` says which release it is. Otherwise what it is instead, and what to do.
std::string why_not_this_disc(const std::filesystem::path &file, std::string *program = nullptr);

} // namespace ae3
