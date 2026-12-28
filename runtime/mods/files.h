#pragma once
// Files that mods put into the archive of the game, or in place of files there (docs/mods/FORMATS.md, section 6).
//
// This decides which file of which mod lies at which path of the archive, and packs files as the archive has them. program/files_of_mods.h opens them and
// gives their bytes to the game's disc service, which asks through Outside::added_file (second_processor.h). Nothing here keeps anything outside of what it
// returns, so every thread can use it.
#include "mods/list.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ae3::mods {

// The names in the archive of a disc. A mod can have them with other capitals.
class NamesOnDisc {
public:
    void add(std::string_view file);                      // its whole path, without a slash in front. The folders above it are there with it
    const std::string *find(std::string_view path) const; // a file, or a folder with a slash at its end, as the disc has it. Null: there is none
    std::vector<std::string> all_in(std::string_view path) const; // the file with this path, packed or not, or all files below this folder, as the disc has them

private:
    std::map<std::string, std::string> names_; // by themselves in small letters
};

struct FileOfMod {
    std::string path;           // in the archive, whole, without a slash in front, as the game asks for it: debug/us/etc/charselect/ui.pck.sz
    std::filesystem::path from; // the file of the mod
    bool pack = false;          // the archive has it packed, and the mod brings it unpacked
    bool is_new = false;        // the disc has no file with this path
    std::size_t mod = 0;        // its place in List::on
    std::string on_japanese = {}; // not empty: it does not lie in the mod but here in the archive of the Japanese disc, and `from` is empty
};

// What the entry FromDisc::files[entry] brings, by the paths in the archive of the Japanese disc: whatever the disc in the game does not have in any language,
// packed or not, and `without` does not name. The European disc has a few files with the language in their names, text_uk.bin for text.bin, and these count too.
std::vector<std::string> brought_by(const FromDisc &from, std::size_t entry, const NamesOnDisc &japanese, const NamesOnDisc &disc, Disc which);
// Whether the disc in the game has the area of this file, stage/asia_a, though not the file. The game loads all files of an area that it finds, so there it can change
// a finished place.
bool is_in_a_known_area(const std::string &on_japanese, const NamesOnDisc &disc, Disc which);
// The same for all that this mod of the list gets in this start, sorted. An entry with a damaged file (SecondDisc::damaged) brings nothing, and no other entry of any mod
// brings a part of that folder by its name: a mod that asks for one of its files must not take the whole for there.
std::vector<std::string> from_disc_for(const List &list, std::size_t mod, const NamesOnDisc &japanese, const NamesOnDisc &disc);

// The files that count, each path once, with the highest mod that has it, sorted by path. On the European disc a file of a mod takes the place of that in
// every language, and a new one lies in the folders of all five, with the same `from`, because the game looks for most files only in the one of its language.
// list.disc has to be known. If the folder of a mod cannot be read any more, its files are left out, and `remarks` gets a sentence for the log.
//
// `japanese`: what the archive of the player's Japanese disc has, for the mods that take files from there (FromDisc). Null: nobody does. Only what the disc in
// the game does not have comes from it, and a file of any mod lies over it. Then the path is there twice, and that of the Japanese disc stands second: it is for
// the case that the first one turns out to be broken.
std::vector<FileOfMod> files_of(const List &list, const NamesOnDisc &disc, std::vector<std::string> &remarks, const NamesOnDisc *japanese = nullptr);

// Whether the game can open a file in this start. `path` is that of the folder files, "stage/asia_c/area.luc", also without the end .sz. `is_there` is asked
// about whole paths in the archive. On the European disc the file has to be there in every language in which the game looks for it.
bool can_be_opened(Disc disc, std::string_view path, const std::function<bool(const std::string &)> &is_there);

// The same file, or a picture for the same texture, in two mods. Of more than three files or textures two have a name, and the rest is "11 more files". Needs
// no disc.
std::vector<Win> wins_of_files(const List &list);

// What is worth knowing about the files of a mod although it fits, as sentences for --check-mods: what a start will leave out, what does nothing where it lies,
// only one half of a sound bank, or more files for a stage than the game finds. If no disc is known it is about all three, and what is not so on each of them
// begins with "On the Japanese disc". It looks at sizes, but not through whole files: whether a packed one is damaged further behind is found out in a start.
std::vector<std::string> remarks_about_files(const Mod &mod, std::optional<Disc> disc = {});

// The same about its pictures, as sentences for --check-mods: those that cannot take the place of a texture, because of their names, their kind or their size. It
// reads the beginning of each picture. Whether one is damaged further behind is found out when the game shows its texture.
std::vector<std::string> remarks_about_pictures(const Mod &mod);

// Most files get as much memory of the game as they need. For a few it has a place with a fixed size, and does not look whether they fit: what is too long
// lies over something else there, and the game stops at some time or plays wrong sounds.
struct Place {
    std::uint32_t size = 0;     // bytes. 0: there is no such place
    bool is_for_folder = false; // for all files of the folder together, each unpacked and rounded up to 16 bytes. Otherwise this file has it for itself
};
Place place_for(std::string_view path); // in the archive: debug/us/player/g_nrm/pl_g_nrm.pck.sz

// Why the game could do nothing with a file of a mod, as the end of a sentence: "it has more than 2 GB". Empty: its path and its size are no reason. `path` is
// the one in the archive and `size` that of the mod's file. `unpacked` is what the game gets: for a packed file of a mod its first four bytes.
std::string why_it_is_left_out(std::string_view path, std::uint64_t size, std::uint64_t unpacked);

// A packed file of the archive, .sz: four bytes with the size of the contents, the lowest first; the contents, packed as in RFC 1951; four bytes with their
// Adler-32, the highest first.
using Bytes = std::vector<std::uint8_t>;
constexpr std::size_t largest_contents = 32 << 20; // the console's whole memory. No packed file has more

// The game unpacks a file in the place where it has loaded it, so not every packed file is one for it: see too_short_by() in files.cpp. This makes one that
// is. Contents that cannot be made smaller get a few KB of zeros at their end for that. Empty contents become one zero: the game has no memory for nothing.
Bytes pack(Bytes contents); // at most `largest_contents`
constexpr std::uint64_t most_packed(std::uint64_t contents) { return contents + contents / 1000 + 8192; } // pack() makes no more of so many bytes
constexpr std::uint64_t most_unpacked(std::uint64_t contents) { return contents + (contents < 0x3F000 ? 256 : contents / 1000 + 4352); } // with those zeros
struct Unpacked {
    Bytes contents;    // empty: this is no packed file
    bool fits = false; // the game can unpack it as it is. Otherwise pack() makes one of the contents that it can
};
Unpacked unpack(std::span<const std::uint8_t> packed); // does not look at the sum at its end, because the game does not either
bool has_its_sum(std::span<const std::uint8_t> packed, const Bytes &contents); // whether this is the sum of what has come out of it. A damaged file has another one

} // namespace ae3::mods
