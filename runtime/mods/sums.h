#pragma once
// The files of a mod, and check sums over them: whether it is still the same mod, and whether the player has allowed this very code (docs/mods/FORMATS.md,
// sections 1 and 5). Only the port works the sums out. The launcher takes them from --check-mods. Called on the thread that starts the game.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ae3::mods {

std::string sha256(std::string_view bytes); // 64 digits with small letters

struct FileInMod {
    std::string path; // from the folder of the mod on, with / between its parts, in UTF-8
    std::uint64_t size = 0;
    // When Windows has last written its contents, and when it has last changed anything about it. The first one is what the zip file says, and that can be
    // the same for two versions of a picture. The second one nobody sets by hand. 0: this drive does not know it.
    std::int64_t written = 0, changed = 0;

    // Whether it lies in this folder at the top of the mod, or is this file there. Capitals do not matter, as nowhere in Windows: "code", "mod.json"
    bool is_in(std::string_view name) const;
    bool is_code() const { return is_in("code") || is_in("scripts"); }
};

// All files of a mod, sorted by the bytes of their paths. None of them is opened. std::runtime_error with a whole sentence for the player, "It has a path
// with more than 200 characters.", if there is a link or if a limit of section 1 is passed.
std::vector<FileInMod> files_in(const std::filesystem::path &mod);
// Whether a file with this path could lie in a mod: / between its parts, no .., no name that Windows does not allow, and at most 200 characters
bool is_allowed_path(std::string_view path);

// mods/sums.txt: what the port has already worked out, so that a mod with thousands of pictures does not have to be read again at each start. It is a help
// and nothing else. Whatever is wrong with it counts as not there, and what lies in code/ and scripts/ is never looked up in it.
class KnownSums {
public:
    KnownSums() = default; // knows nothing and writes nothing
    explicit KnownSums(std::filesystem::path file);

    // The sum of a file that is still as it was. Empty: it has to be worked out.
    std::string_view find(const std::string &mod, const FileInMod &file) const;
    // All that is known about a mod now, in place of what was. `sums` belong to `files`, and an empty one is not known.
    void put(const std::string &mod, const std::vector<FileInMod> &files, const std::vector<std::string> &sums);
    // Writes the file if that saves the next start some time. What goes wrong does not matter. sums_of() does it after each few thousand files.
    void write();

private:
    struct Known {
        std::uint64_t size;
        std::int64_t written, changed;
        std::string sum;
    };
    std::filesystem::path file_;
    std::unordered_map<std::string, std::unordered_map<std::string, Known>> mods_; // by the whole path of the mod, then by the path in it
    std::size_t new_files_ = 0; // that were not in it
    std::uint64_t new_bytes_ = 0;
};

using CodeFiles = std::map<std::string, std::pair<std::uint64_t, std::string>>; // relative path to size and SHA-256
struct Sums {
    CodeFiles files;
    std::string mod_json, values_json; // individual sums included in all
    std::string all;  // of the whole mod, without what cannot change the game: its picture, README.txt, LICENSE.txt and source/
    std::string code; // of code/ and scripts/ alone. Empty: it has neither
};
// `files` is what files_in() has given. std::runtime_error with a whole sentence if a file cannot be read.
Sums sums_of(const std::filesystem::path &mod, const std::vector<FileInMod> &files, KnownSums &known);

} // namespace ae3::mods
