#include "which_disc.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <vector>

namespace ae3 {
namespace {

constexpr std::uint32_t sector_size = 2048;

struct Disc {
    const char *name, *program; // its name on the disc, which is also the number on the box
    const char *advice;
};
constexpr Disc needed = {"the American version of Ape Escape 3", "SCUS_975.01", ""};
constexpr std::uint64_t needed_size = 2174091264; // of the image
constexpr const char *needed_sum = "475f5225b1be4890e114063ece0578baa3dce89d"; // SHA-1 of the program on it
constexpr const char *later = "The port does not run it yet.", *not_the_game = "That is not the game from the shops.";
constexpr Disc others[] = {
    {"the European version of Ape Escape 3", "SCES_536.42", later},
    {"the Japanese version of Ape Escape 3", "SCPS_150.96", later},
    {"the American demo of Ape Escape 3", "SCUS_975.48", not_the_game},
    {"the Japanese demo of Ape Escape 3", "PCPX_966.57", not_the_game},
};

struct Form {
    std::string_view begins, name, advice;
};
constexpr std::string_view unpack = "Unpack it first and choose the .iso file.", convert = "Convert it into an .iso file first.";
constexpr Form forms[] = {
    {"MComprHD", "a packed image (CHD)", convert},
    {"CISO", "a packed image (CSO)", convert},
    {"ZISO", "a packed image (ZSO)", convert},
    {"PK\x03\x04", "a ZIP archive", unpack},
    {"7z\xBC\xAF\x27\x1C", "a 7-Zip archive", unpack},
    {"Rar!\x1A\x07", "a RAR archive", unpack},
    {"\x1F\x8B", "a packed file (GZ)", unpack},
    {std::string_view("\x00\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x00", 12), "an image in another form (BIN), with more in each sector than the data", convert},
    {"MEDIA DESCRIPTOR", "a description of an image (MDS), and not the image itself", convert},
    {"FILE \"", "a description of an image (CUE), and not the image itself", convert},
};

std::uint32_t number(std::string_view from, std::size_t at)
{
    std::uint32_t value = 0;
    if (at + 4 <= from.size())
        std::memcpy(&value, from.data() + at, 4);
    return value;
}

std::string upper(std::string_view text)
{
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return result;
}

class Image { // nothing in it is trusted
public:
    explicit Image(const std::filesystem::path &file) : in_(file, std::ios::binary) {}
    std::string read(std::uint64_t at, std::size_t size) // shorter at the end of the file
    {
        std::string bytes(size, '\0');
        in_.clear();
        in_.seekg(static_cast<std::streamoff>(at));
        in_.read(bytes.data(), static_cast<std::streamsize>(size));
        bytes.resize(static_cast<std::size_t>(std::max<std::streamsize>(0, in_.gcount())));
        return bytes;
    }
    bool opened() const { return in_.is_open(); }

    // A file in the first folder of the disc, where all that is looked for here lies.
    std::optional<std::string> file(std::string_view name, std::size_t largest)
    {
        const std::string root = read(std::uint64_t{16} * sector_size + 156, 34); // the record of the first folder
        const std::string folder = read(std::uint64_t{number(root, 2)} * sector_size, std::min<std::size_t>(number(root, 10), 1 << 20));
        for (std::size_t at = 0; at + 34 <= folder.size();) {
            const auto length = static_cast<std::uint8_t>(folder[at]), letters = static_cast<std::uint8_t>(folder[at + 32]);
            if (!length) { // no record goes across the end of a sector
                at = (at / sector_size + 1) * sector_size;
                continue;
            }
            if (length < 34 || at + length > folder.size() || 33 + letters > length)
                return {};
            const std::string_view here = std::string_view(folder).substr(at + 33, letters);
            if (upper(here.substr(0, here.find(';'))) == name) {
                const std::size_t size = number(folder, at + 10);
                std::string bytes = size > largest ? std::string() : read(std::uint64_t{number(folder, at + 2)} * sector_size, size);
                return bytes.size() == size ? std::optional(bytes) : std::nullopt;
            }
            at += length;
        }
        return {};
    }

private:
    std::ifstream in_;
};

// The name of the program, from a line like "BOOT2 = cdrom0:\SLUS_123.45;1"
std::string program_of(std::string_view configuration)
{
    const std::string text = upper(configuration);
    std::size_t at = text.find("BOOT2");
    if (at == text.npos)
        return {};
    std::string line = text.substr(at, text.find_first_of("\r\n", at) - at);
    line.resize(std::min(line.size(), line.find(';')));
    line.erase(0, line.find_last_of("=:\\/") + 1);
    line.erase(0, line.find_first_not_of(" \t"));
    line.resize(line.find_last_not_of(" \t") + 1);
    return line;
}

// The number as it stands on the box, SCUS-97501. Empty if the program has a name of another form.
std::string number_of(const std::string &program)
{
    if (program.size() != 11 || program[4] != '_' || program[8] != '.' || !std::all_of(program.begin(), program.end(), [](unsigned char c) { return c > 32 && c < 127; }))
        return {};
    return program.substr(0, 4) + "-" + program.substr(5, 3) + program.substr(9);
}

std::string sha1(const std::string &bytes)
{
    std::array<unsigned char, 20> sum;
    if (BCryptHash(BCRYPT_SHA1_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char *>(bytes.data())), static_cast<ULONG>(bytes.size()), sum.data(), static_cast<ULONG>(sum.size())) < 0)
        throw std::runtime_error("Windows cannot calculate a check sum (SHA-1).");
    std::string text;
    for (const unsigned char byte : sum) {
        char digits[3];
        std::snprintf(digits, sizeof digits, "%02x", byte);
        text += digits;
    }
    return text;
}

std::string judge(const std::filesystem::path &file)
{
    static const std::string wanted = std::string("The port needs an .iso file of ") + needed.name + " (" + number_of(needed.program) + ").";
    std::error_code problem;
    if (std::filesystem::is_directory(file, problem))
        return "This is a folder. " + wanted;
    const std::uint64_t size = std::filesystem::file_size(file, problem);
    if (problem)
        return "Windows cannot find this file (" + problem.message() + ").";
    Image image(file);
    const std::string first = image.read(0, 64);
    if (!image.opened() || (first.empty() && size))
        return "Windows cannot read this file. Another program may be using it, or the drive has a problem.";
    for (const Form &form : forms)
        if (first.starts_with(form.begins))
            return "This is " + std::string(form.name) + ". " + std::string(form.advice);
    const std::string volume = image.read(std::uint64_t{16} * sector_size, sector_size);
    if (!volume.starts_with("\x01" "CD001")) {
        const auto ending = file.extension().u8string();
        const std::string kind(ending.begin(), ending.end());
        for (const std::string_view other : {".BIN", ".CUE", ".IMG", ".MDF", ".MDS", ".NRG", ".CCD", ".ISZ", ".ECM"})
            if (upper(kind) == other)
                return "This is a " + kind + " file, but a plain .iso file is needed. " + std::string(convert);
        return "This is not the image of a disc. " + wanted;
    }
    const std::uint64_t whole = std::uint64_t{number(volume, 80)} * sector_size;
    const auto configuration = image.file("SYSTEM.CNF", 1 << 14);
    const std::string program = program_of(configuration.value_or(""));
    const bool cut_off = size < whole; // files at its end are missing
    const std::string incomplete = "The image is not complete: it has " + std::to_string(size >> 20) + " of " + std::to_string(std::max(whole, needed_size) >> 20) +
                                   " MB. Copy it again, or make a new one from your disc.";
    if (program.empty())
        return cut_off ? incomplete : "This is the image of a disc, but there is no PlayStation 2 game on it. " + wanted;
    const std::string box = number_of(program);
    for (const Disc &other : others)
        if (program == other.program)
            return "This is " + std::string(other.name) + " (" + box + "). " + other.advice + " " + wanted;
    if (program != needed.program)
        return "This is another game" + (box.empty() ? "" : " (" + box + ")") + ". " + wanted;
    if (cut_off)
        return incomplete;
    const auto bytes = image.file(needed.program, 16 << 20);
    if (!bytes || sha1(*bytes) != needed_sum)
        return "This is " + std::string(needed.name) + ", but its program is damaged or has been changed. Copy the image again, or make a new one from your disc.";
    if (size < needed_size)
        return incomplete;
    return {};
}

} // namespace

std::string why_not_this_disc(const std::filesystem::path &file)
{
    try {
        return judge(file);
    } catch (const std::exception &problem) {
        return std::string("The file cannot be used: ") + problem.what();
    }
}

} // namespace ae3
