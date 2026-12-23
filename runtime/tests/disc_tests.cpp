// The sentences for files that are not the disc that the port needs. The images are made here: a few sectors, with names and nothing of any game.
#include "check.h"

#include "program/which_disc.h"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <random>
#include <string>
#include <utility>

namespace {

const std::filesystem::path folder = std::filesystem::temp_directory_path() / L"ae3 disc \u00e4\u30b5\u30eb";

std::filesystem::path file_with(const std::string &bytes, const char *name = "game.iso")
{
    std::ofstream(folder / name, std::ios::binary) << bytes;
    return folder / name;
}

// An image with these files in its first folder. `sectors`: how many it says that it has, if not as many as there are.
std::string image(std::initializer_list<std::pair<std::string, std::string>> files, std::uint32_t sectors = 0)
{
    constexpr std::uint32_t size = 2048, directory = 18;
    std::string all((directory + 1) * size, '\0');
    const auto put = [&](std::size_t at, std::uint32_t value) { std::memcpy(&all[at], &value, 4); };
    std::size_t record = directory * size;
    for (const auto &[name, content] : files) {
        put(record + 2, static_cast<std::uint32_t>(all.size() / size));
        put(record + 10, static_cast<std::uint32_t>(content.size()));
        all[record + 32] = static_cast<char>(name.size());
        all.replace(record + 33, name.size(), name);
        const std::size_t length = (33 + name.size() + 1) & ~std::size_t{1};
        all[record] = static_cast<char>(length);
        record += length;
        all += content + std::string(size - content.size() % size, '\0');
    }
    all.replace(16 * size, 6, "\x01" "CD001");
    put(16 * size + 80, sectors ? sectors : static_cast<std::uint32_t>(all.size() / size));
    all[16 * size + 156] = 34;
    put(16 * size + 158, directory);
    put(16 * size + 166, size);
    return all;
}

std::string game(const std::string &program, std::uint32_t sectors = 0)
{
    return image({{"SYSTEM.CNF;1", "BOOT2 = cdrom0:\\" + program + ";1\r\nVER = 1.00\r\n"}, {program + ";1", "a program"}}, sectors);
}

bool says(const std::filesystem::path &file, std::string_view words)
{
    const std::string sentence = ae3::why_not_this_disc(file);
    std::printf("  %s\n", sentence.c_str());
    return sentence.find(words) != sentence.npos;
}

} // namespace

int main()
{
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    CHECK(says(folder / "nothing.iso", "cannot find this file"));
    CHECK(says(folder, "a folder"));
    CHECK(says(file_with(""), "not the image of a disc"));
    CHECK(says(file_with("hello"), "not the image of a disc"));
    CHECK(says(file_with(std::string(100000, 'x')), "not the image of a disc"));
    CHECK(says(file_with("PK\x03\x04..."), "ZIP") && says(file_with("7z\xBC\xAF\x27\x1C"), "7-Zip") && says(file_with("MComprHD"), "CHD") && says(file_with("CISO...."), "CSO"));
    CHECK(says(file_with(std::string("\x00\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x00", 12) + std::string(100000, 'x')), "BIN"));
    CHECK(says(file_with("FILE \"game.bin\" BINARY\r\n"), "CUE") && says(file_with(std::string(100000, 'x'), "game.nrg"), ".nrg file"));
    CHECK(says(file_with(image({})), "no PlayStation 2 game") && says(file_with(image({{"SYSTEM.CNF;1", "BOOT = cdrom:\\SLUS_000.01;1"}})), "no PlayStation 2 game"));
    CHECK(says(file_with(game("SLUS_123.45")), "another game (SLUS-12345)") && says(file_with(game("MAIN.ELF")), "another game."));
    CHECK(says(file_with(game("SCES_536.42")), "European version of Ape Escape 3 (SCES-53642). The port does not run it yet"));
    CHECK(says(file_with(game("SCPS_150.96")), "Japanese version") && says(file_with(game("SCUS_975.48")), "American demo of Ape Escape 3 (SCUS-97548). That is not the game"));
    CHECK(says(file_with(game("SCUS_975.01")), "damaged or has been changed"));
    CHECK(says(file_with(game("SCUS_975.01", 1061568)), "it has 0 of 2073 MB") && says(file_with(game("SCES_536.42", 1927440)), "European"));
    CHECK(says(file_with(image({}, 5000)), "it has 0 of 2073 MB"));

    // Damaged images: always a sentence, never a crash.
    std::mt19937 dice(1);
    const std::string good = game("SCUS_975.01");
    for (int i = 0; i < 2000; i++) {
        std::string bad = good;
        for (unsigned j = dice() % 20 + 1; j; j--)
            bad[(dice() % 4 ? 16 : 18) * 2048u + dice() % (dice() % 2 ? 200 : 2048)] = static_cast<char>(dice() % 3 ? dice() : 255);
        bad.resize(dice() % 8 ? bad.size() : dice() % bad.size());
        CHECK(!ae3::why_not_this_disc(file_with(bad)).empty());
    }
    std::filesystem::remove_all(folder);
    std::puts("disc: good");
}
