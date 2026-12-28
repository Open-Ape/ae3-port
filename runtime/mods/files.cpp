#include "mods/files.h"

#include "mods/json_text.h"
#include "mods/mod_json.h"
#include "mods/sums.h"
#include "replacements.h" // renderer/

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <new>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace ae3::mods {
namespace {

constexpr std::string_view in_front = "debug/us/"; // of what a mod has in "files". For every language it has as many letters
constexpr std::string_view packed_end = ".sz";
constexpr std::uint64_t largest_file = 0x7FFFFFFF; // bytes: the game counts them with a sign
constexpr std::size_t most_looked_into = 1000;     // files of a mod, for a remark. A launcher waits for it, and to open so many takes a tenth of a second
std::string_view without_end(std::string_view path) { return path.substr(0, path.size() - (path.ends_with(packed_end) ? packed_end.size() : 0)); }
std::string_view name_of(std::string_view path) { return path.substr(path.rfind('/') + 1); }

// On all three discs there are only packed ones of these. In small letters
bool is_always_packed(std::string_view path)
{
    constexpr std::array kinds{".pck", ".eff", ".eft", ".xml", ".tm2"};
    return std::any_of(kinds.begin(), kinds.end(), [&](const char *kind) { return path.ends_with(kind); }) ||
           (name_of(path).starts_with("monkeytext") && path.ends_with(".bin"));
}

// Windows and macOS put these into folders by themselves. In small letters
bool is_of_nobody(std::string_view path)
{
    constexpr std::array names{"thumbs.db", "desktop.ini", ".ds_store"};
    return std::find(names.begin(), names.end(), name_of(path)) != names.end();
}

struct Language {
    std::string_view name;                 // of its folder in the archive, behind debug/
    std::vector<std::string_view> folders; // of a mod, that count for it. The last one counts most
};
const std::vector<Language> &languages_of(Disc disc)
{
    static const std::vector<Language> us{{"us", {"files", "files.us"}}}, jp{{"jp", {"files", "files.jp"}}},
        eu{{"uk", {"files", "files.eu", "files.uk"}},
           {"fr", {"files", "files.eu", "files.fr"}},
           {"de", {"files", "files.eu", "files.de"}},
           {"es", {"files", "files.eu", "files.es"}},
           {"it", {"files", "files.eu", "files.it"}}};
    return disc == Disc::us ? us : disc == Disc::jp ? jp : eu;
}

// On the European disc most files are there once for all languages, in debug/uk, and the game looks for them only there (func_002527A4). In small letters
bool is_for_all_languages(std::string_view path)
{
    constexpr std::array own{"/stage/boss", "/stage/travel_", "/stage/space_", "/stage/specter", "/sound/bgm/p_"};
    constexpr std::array shared{"/stage/", "/demo/", "/movie/", "/sound/bgm/", "/sound/stream/mg", "/etc/font/", "/etc/langselect/", "/etc/monkeybook/mpack_"};
    const auto has = [&](const char *part) { return path.find(part) != path.npos; };
    return std::none_of(own.begin(), own.end(), has) && std::any_of(shared.begin(), shared.end(), has);
}

// What is said about a mod is about the disc that is known, or about all three
std::vector<Disc> discs_for(std::optional<Disc> known) { return known ? std::vector{*known} : std::vector{Disc::us, Disc::eu, Disc::jp}; }

// A file of a mod, as one language of a disc sees it
struct Seen {
    const FileInMod *file;
    const Language *language;
    std::size_t rank;      // of its folder in the mod. The highest one counts
    std::string_view path; // behind that folder: etc/charselect/ui.pck
};
std::vector<Seen> seen_by(Disc disc, const std::vector<FileInMod> &files)
{
    std::vector<Seen> result;
    for (const FileInMod &file : files) {
        const auto slash = file.path.find('/');
        if (slash == file.path.npos || is_of_nobody(small_letters(file.path)))
            continue;
        const std::string folder = small_letters(std::string_view(file.path).substr(0, slash));
        for (const Language &language : languages_of(disc))
            if (const auto at = std::find(language.folders.begin(), language.folders.end(), folder); at != language.folders.end())
                result.push_back({&file, &language, static_cast<std::size_t>(at - language.folders.begin()), std::string_view(file.path).substr(slash + 1)});
    }
    return result; // those of the same file stand together
}

// The name of a new file is that of the mod. But a folder that the disc has too is the one of the disc, as it would be on a disk of Windows
std::string with_the_folder_of(const NamesOnDisc &disc, const std::string &path)
{
    for (auto slash = path.rfind('/'); slash != path.npos && slash != 0; slash = path.rfind('/', slash - 1))
        if (const std::string *const folder = disc.find(std::string_view(path).substr(0, slash + 1)))
            return *folder + path.substr(slash + 1);
    return path;
}

// What comes into the archive from one mod, by its path there in small letters. `files` are those of files_in()
struct Counts {
    std::size_t how_much = 0;
    const FileInMod *in_mod = nullptr;
    const Language *language = nullptr;
    FileOfMod file;
};
std::map<std::string, Counts> what_counts(const Mod &mod, const std::vector<FileInMod> &files, Disc disc, const NamesOnDisc &names)
{
    std::map<std::string, Counts> result;
    const std::vector<Seen> seen = seen_by(disc, files);
    for (auto first = seen.begin(), last = first; first != seen.end(); first = last) {
        last = std::find_if(first, seen.end(), [&](const Seen &other) { return other.file != first->file; });
        std::vector<std::pair<const Seen *, FileOfMod>> places;
        bool is_on_the_disc = false;
        for (auto one = first; one != last; ++one) {
            FileOfMod file;
            file.path = "debug/" + std::string(one->language->name) + "/" + std::string(one->path);
            file.from = (mod.folder / std::filesystem::path(std::u8string(one->file->path.begin(), one->file->path.end()))).make_preferred();
            if (const std::string *const there = names.find(file.path)) {
                file.path = *there;
            } else if (const std::string *const packed = names.find(file.path + std::string(packed_end))) {
                file.path = *packed, file.pack = true;
            } else {
                file.is_new = true, file.pack = is_always_packed(small_letters(file.path));
                file.path = with_the_folder_of(names, file.path);
                if (file.pack)
                    file.path += packed_end;
            }
            is_on_the_disc |= !file.is_new;
            places.emplace_back(&*one, std::move(file));
        }
        for (auto &[one, file] : places) {
            if (file.is_new && is_on_the_disc) // only in another language: the game looks for it there
                continue;
            const std::size_t how_much = 2 * one->rank + (file.pack ? 0 : 1); // of x.pck and x.pck.sz in the same folder the packed one counts
            const auto [at, is_first] = result.try_emplace(small_letters(file.path));
            if (is_first || at->second.how_much < how_much)
                at->second = {how_much, one->file, one->language, std::move(file)};
        }
    }
    return result;
}

std::string what_is_wrong(const std::exception &problem)
{
    return dynamic_cast<const std::bad_alloc *>(&problem) ? "There is not enough memory for its files." : problem.what();
}

// ---- two mods that want the same -----------------------------------------------------------------------------------------------------------------------------

// Two texture packs can have thousands of pictures for the same textures. So the first two get a name, for each lower mod, and the rest is a number.
class Wins {
public:
    void add(const std::string &mod, const std::string &over, const std::string &kind, const std::string &name) // "file", "etc/charselect/ui.pck"
    {
        const auto [at, is_first] = places_.try_emplace({mod, over, kind}, common_.size());
        if (is_first)
            common_.push_back({mod, over, kind, {}});
        common_[at->second].names.emplace(small_letters(name), name); // the same file counts once, whatever the number of discs and languages
    }
    std::vector<Win> all() const
    {
        std::vector<Win> result;
        for (const Common &one : common_) {
            const std::size_t named = one.names.size() > 3 ? 2 : one.names.size();
            const auto rest = std::next(one.names.begin(), static_cast<std::ptrdiff_t>(named));
            for (auto name = one.names.begin(); name != rest; ++name)
                result.push_back({one.mod, one.over, "the " + one.kind + " " + name->second});
            if (rest != one.names.end())
                result.push_back({one.mod, one.over, std::to_string(one.names.size() - named) + " more " + one.kind + "s"});
        }
        return result;
    }

private:
    struct Common {
        std::string mod, over, kind;
        std::map<std::string, std::string> names; // by themselves in small letters
    };
    std::vector<Common> common_;
    std::map<std::tuple<std::string, std::string, std::string>, std::size_t> places_; // in common_
};

struct Holder { // of a file, or of a texture with these palettes
    std::string mod, name;
    std::set<std::uint64_t> palettes;
};
using Holders = std::map<std::string, std::vector<Holder>>; // by what they hold, the highest mod first

// Sentences about files of a mod, each with those of the discs on which it is true. They begin with a small letter
class Remarks {
public:
    explicit Remarks(std::size_t discs) : all_discs_(discs) {}
    void add(Disc disc, std::string sentence)
    {
        std::vector<Disc> &discs = all_[std::move(sentence)];
        if (discs.empty() || discs.back() != disc) // once for all languages
            discs.push_back(disc);
    }
    void put_into(std::vector<std::string> &to, const char *kind) const // ten of them, and how many "files" there are more
    {
        constexpr std::size_t most = 10;
        std::size_t count = 0;
        for (const auto &[sentence, discs] : all_) {
            if (++count > most)
                continue;
            const std::string alone = static_cast<char>(std::toupper(sentence[0])) + sentence.substr(1);
            to.push_back(discs.size() == all_discs_ ? alone : "On " + names_of(discs) + " disc " + sentence);
        }
        if (count > most)
            to.push_back("The same with " + std::to_string(count - most) + " more " + kind + ".");
    }

private:
    std::size_t all_discs_;
    std::map<std::string, std::vector<Disc>> all_;
};

bool is_picture(std::string_view path) { return path.ends_with(".png") || path.ends_with(".dds"); } // in small letters
// What somebody could take for a picture that counts. Notes and the files of a program for pictures can lie beside the pictures without a word
bool is_other_picture(std::string_view path)
{
    constexpr std::array kinds{".jpg", ".jpeg", ".bmp", ".tga", ".gif", ".webp", ".tif", ".tiff", ".tm2"};
    return std::any_of(kinds.begin(), kinds.end(), [&](const char *kind) { return path.ends_with(kind); });
}

std::map<std::string, std::set<std::uint64_t>> pictures_in(const std::vector<FileInMod> &files) // the palettes for each texture. 0: every one
{
    std::map<std::string, std::set<std::uint64_t>> result;
    for (const FileInMod &file : files)
        if (file.is_in("textures") && is_picture(small_letters(file.path)))
            if (auto name = renderer::texture_name(name_of(file.path))) {
                const std::uint64_t palette = std::exchange(name->palette, 0);
                result[renderer::text_of(*name)].insert(palette);
            }
    return result;
}

} // namespace

void NamesOnDisc::add(std::string_view file)
{
    names_.emplace(small_letters(file), file);
    for (auto slash = file.rfind('/'); slash != file.npos; slash = slash ? file.rfind('/', slash - 1) : file.npos)
        if (!names_.emplace(small_letters(file.substr(0, slash + 1)), file.substr(0, slash + 1)).second)
            break; // and those above it are there too
}

const std::string *NamesOnDisc::find(std::string_view path) const
{
    const auto found = names_.find(small_letters(path));
    return found == names_.end() ? nullptr : &found->second;
}

std::vector<std::string> NamesOnDisc::all_in(std::string_view path) const
{
    std::vector<std::string> result;
    for (const std::string &file : {std::string(path), std::string(path) + std::string(packed_end)})
        if (const std::string *const there = find(file))
            result.push_back(*there);
    const std::string folder = small_letters(path) + "/";
    for (auto one = names_.lower_bound(folder); one != names_.end() && one->first.starts_with(folder); ++one)
        if (!one->first.ends_with('/'))
            result.push_back(one->second);
    return result;
}

namespace {

constexpr std::string_view japanese_root = "debug/jp/";

// Whether a disc has this file in one of its languages, packed or not. `path` is without the root and without .sz
bool has_in_a_language(const NamesOnDisc &disc, Disc which, const std::string &path)
{
    const std::size_t dot = std::max(path.rfind('.') + 1, path.rfind('/') + 1); // behind the last one of each, and 0 without any
    const std::vector<Language> &languages = languages_of(which);
    return std::any_of(languages.begin(), languages.end(), [&](const Language &language) {
        const std::string name(language.name), here = "debug/" + name + "/" + path;
        if (disc.find(here) || disc.find(here + std::string(packed_end)))
            return true;
        if (which != Disc::eu || dot == 0 || path[dot - 1] != '.')
            return false;
        const std::string its_own = "debug/" + name + "/" + path.substr(0, dot - 1) + "_" + name + path.substr(dot - 1);
        return disc.find(its_own) || disc.find(its_own + std::string(packed_end));
    });
}

bool is_inside(std::string_view path, std::string_view folder) { return path.size() > folder.size() && path.starts_with(folder) && path[folder.size()] == '/'; }

// What mods take from the Japanese disc: each file once, in every language of the disc in the game, for the highest mod that wants it
std::vector<FileOfMod> files_from(const NamesOnDisc &japanese, const List &list, const NamesOnDisc &disc)
{
    std::vector<FileOfMod> result;
    std::set<std::string> taken;
    for (std::size_t i = 0; i < list.on.size(); i++)
        for (const std::string &one : from_disc_for(list, i, japanese, disc)) {
            if (!taken.insert(one).second)
                continue;
            for (const Language &language : languages_of(list.disc.value())) {
                FileOfMod file;
                file.path = with_the_folder_of(disc, "debug/" + std::string(language.name) + "/" + one.substr(japanese_root.size()));
                file.is_new = true, file.mod = i, file.on_japanese = one;
                result.push_back(std::move(file));
            }
        }
    return result;
}

} // namespace

std::vector<std::string> brought_by(const FromDisc &from, std::size_t entry, const NamesOnDisc &japanese, const NamesOnDisc &disc, Disc which)
{
    std::set<std::string> without;
    for (const std::string &one : from.without)
        without.insert(small_letters(one));
    const auto is_left_out = [&](const std::string &path) { // in small letters: the file, or a folder above it
        if (without.contains(path) || without.contains(std::string(without_end(path))))
            return true;
        for (auto slash = path.rfind('/'); slash != path.npos && slash != 0; slash = path.rfind('/', slash - 1))
            if (without.contains(path.substr(0, slash)))
                return true;
        return false;
    };
    std::vector<std::string> result = japanese.all_in(std::string(japanese_root) + from.files.at(entry));
    std::erase_if(result, [&](const std::string &one) {
        const std::string path = one.substr(japanese_root.size());
        return is_left_out(small_letters(path)) || has_in_a_language(disc, which, std::string(without_end(path)));
    });
    return result;
}

bool is_in_a_known_area(const std::string &on_japanese, const NamesOnDisc &disc, Disc which)
{
    const std::string path = small_letters(on_japanese.substr(japanese_root.size())), folder = path.substr(0, path.rfind('/') + 1);
    const std::vector<Language> &languages = languages_of(which);
    return path.starts_with("stage/") && folder.size() > 6 &&
           std::any_of(languages.begin(), languages.end(), [&](const Language &language) { return disc.find("debug/" + std::string(language.name) + "/" + folder); });
}

std::vector<std::string> from_disc_for(const List &list, std::size_t mod, const NamesOnDisc &japanese, const NamesOnDisc &disc)
{
    const auto gets_some = [](const Mod &one) { return one.from_disc && one.from_disc->disc.state == DiscState::here; };
    if (!gets_some(list.on.at(mod)))
        return {};
    std::vector<std::string> damaged; // folders, in small letters
    for (const Mod &one : list.on)
        if (gets_some(one))
            for (const std::size_t entry : one.from_disc->disc.damaged)
                if (entry < one.from_disc->files.size())
                    damaged.push_back(small_letters(one.from_disc->files[entry]));
    const FromDisc &from = *list.on[mod].from_disc;
    std::set<std::string> result;
    for (std::size_t entry = 0; entry < from.files.size(); entry++) {
        const std::string name = small_letters(from.files[entry]);
        if (std::find(from.disc.damaged.begin(), from.disc.damaged.end(), entry) == from.disc.damaged.end() &&
            std::none_of(damaged.begin(), damaged.end(), [&](const std::string &folder) { return is_inside(name, folder); }))
            result.merge([&] {
                const auto its = brought_by(from, entry, japanese, disc, list.disc.value());
                return std::set<std::string>(its.begin(), its.end());
            }());
    }
    return {result.begin(), result.end()};
}

std::vector<FileOfMod> files_of(const List &list, const NamesOnDisc &disc, std::vector<std::string> &remarks, const NamesOnDisc *japanese)
{
    std::map<std::string, FileOfMod> all;
    std::vector<FileOfMod> from_japanese;
    std::optional<NamesOnDisc> with_them; // what a mod brings can take the place of these too, and is packed as they are
    if (japanese)
        from_japanese = files_from(*japanese, list, disc);
    if (!from_japanese.empty()) {
        with_them = disc;
        for (const FileOfMod &file : from_japanese)
            with_them->add(file.path);
    }
    for (std::size_t i = 0; i < list.on.size(); i++) {
        const Mod &mod = list.on[i];
        if (!mod.has_files)
            continue;
        std::vector<FileInMod> files;
        std::map<std::string, Counts> its;
        try {
            files = files_in(mod.folder);
            its = what_counts(mod, files, list.disc.value(), with_them ? *with_them : disc);
        } catch (const std::exception &problem) {
            remarks.push_back("The files of the mod " + mod.id + " are left out: " + what_is_wrong(problem));
            continue;
        }
        for (auto &[small, counts] : its) {
            counts.file.mod = i;
            if (with_them)
                counts.file.is_new = !disc.find(counts.file.path);
            all.try_emplace(counts.file.path, counts.file); // the one of a higher mod is there already
        }
    }
    std::vector<FileOfMod> result;
    for (auto &[path, file] : all)
        result.push_back(std::move(file));
    for (FileOfMod &file : from_japanese)
        result.push_back(std::move(file));
    std::stable_sort(result.begin(), result.end(), [](const FileOfMod &a, const FileOfMod &b) { return a.path < b.path; });
    return result;
}

bool can_be_opened(Disc disc, std::string_view path, const std::function<bool(const std::string &)> &is_there)
{
    const std::vector<Language> &all = languages_of(disc);
    const bool is_in_one = disc == Disc::eu && is_for_all_languages(small_letters("/" + std::string(path)));
    return std::all_of(all.begin(), is_in_one ? all.begin() + 1 : all.end(), [&](const Language &language) {
        const std::string whole = "debug/" + std::string(language.name) + "/" + std::string(path);
        return is_there(whole) || is_there(whole + std::string(packed_end));
    });
}

std::vector<Win> wins_of_files(const List &list)
{
    const std::vector<Disc> discs = discs_for(list.disc);
    Holders files_held, textures_held;
    Wins wins;
    for (const Mod &mod : list.on) {
        if (!mod.has_files && !mod.has_textures)
            continue;
        std::vector<FileInMod> files;
        try {
            files = files_in(mod.folder);
        } catch (const std::exception &) { // it does nothing then, and a start says why
            continue;
        }
        const auto hold = [&](Holders &holders, const std::string &what, const char *kind, const std::string &name, const std::set<std::uint64_t> &palettes) {
            std::vector<Holder> &higher = holders[what];
            if (!higher.empty() && higher.back().mod == mod.id)
                return;
            std::set<std::uint64_t> its = palettes; // which it has something for. 0: also for those that nobody names
            if (palettes.contains(0))
                for (const Holder &one : higher)
                    its.insert(one.palettes.begin(), one.palettes.end());
            for (const std::uint64_t palette : its) {
                const auto has_it = [&](const Holder &one) { return one.palettes.contains(palette) || one.palettes.contains(0); };
                if (const auto first = std::find_if(higher.begin(), higher.end(), has_it); first != higher.end())
                    wins.add(first->mod, mod.id, kind, first->name);
            }
            higher.push_back({mod.id, name, palettes});
        };
        for (const Disc disc : discs)
            for (const Seen &one : seen_by(disc, files)) {
                const std::string path(without_end(one.path));
                hold(files_held, std::string(one.language->name) + "/" + small_letters(path), "file", path, {0});
            }
        for (const auto &[texture, palettes] : pictures_in(files))
            hold(textures_held, texture, "texture", texture, palettes);
    }
    return wins.all();
}

std::vector<std::string> remarks_about_files(const Mod &mod, std::optional<Disc> known)
{
    std::vector<FileInMod> files;
    try {
        files = files_in(mod.folder);
    } catch (const std::exception &) {
        return {};
    }
    std::map<const FileInMod *, std::uint32_t> heads;
    const auto unpacked = [&](const Counts &one) -> std::uint64_t {
        if (one.file.pack || !one.file.path.ends_with(packed_end) || (heads.size() == most_looked_into && !heads.contains(one.in_mod)))
            return std::max<std::uint64_t>(1, one.in_mod->size);
        const auto [head, is_first] = heads.try_emplace(one.in_mod, 0);
        if (is_first && !std::ifstream(one.file.from, std::ios::binary).read(reinterpret_cast<char *>(&head->second), sizeof head->second))
            head->second = 0;
        return head->second;
    };
    const std::vector<Disc> discs = discs_for(known);
    Remarks left_out(discs.size()), unused(discs.size()), halves(discs.size()), crowded(discs.size());
    bool has_debug = false;
    for (const Disc disc : discs) {
        const std::map<std::string, Counts> its = what_counts(mod, files, disc, NamesOnDisc()); // as if the disc had none of them: nobody knows that here
        std::map<std::string, std::pair<std::size_t, std::size_t>> folders; // of stages: how many files there are, and how many bytes for their names
        for (const auto &[path, one] : its) {
            const std::string_view inside = std::string_view(path).substr(in_front.size());
            if (inside.starts_with("debug/")) {
                has_debug = true;
                continue;
            }
            if (disc == Disc::eu && one.language->name != "uk" && is_for_all_languages(path)) {
                if (one.in_mod->is_in(one.language->folders.back())) // files.de. Otherwise it lies in debug/uk as well
                    unused.add(disc, shown(one.in_mod->path) + " does nothing, because the game looks for it in debug/uk in every language. It belongs "
                                                               "into files.uk.");
                continue;
            }
            if (const std::string why = why_it_is_left_out(path, one.in_mod->size, unpacked(one)); !why.empty())
                left_out.add(disc, shown(one.in_mod->path) + " is left out, because " + why + ".");
            for (const auto &[half, other] : {std::pair(".hd", ".bd"), std::pair(".bd", ".hd")})
                if (path.ends_with(half) && !its.contains(path.substr(0, path.size() - 3) + other))
                    halves.add(disc, "it has only one half of a sound bank, " + shown(one.in_mod->path) + " without the " + other +
                                         ", so some sounds can be wrong.");
            if (inside.starts_with("stage/")) {
                auto &[names, bytes] = folders[path.substr(0, path.rfind('/'))];
                names++, bytes += name_of(path).size() + 5;
            }
        }
        // The game finds the files of a stage by looking into its folder. It has room for 64 names there, and for 1,024 bytes: the names, with 5 more for
        // each (func_0024DD6C).
        for (const auto &[folder, takes] : folders)
            if (takes.first > 64 || takes.second > 1024)
                crowded.add(disc, "the game does not find all files in " + shown(folder.substr(in_front.size())) +
                                      ": no more than 64 in a folder, and fewer if their names are long.");
    }
    std::vector<std::string> result;
    if (has_debug)
        result.push_back("Its folder files/debug does nothing. What the disc has in debug/us belongs right into the folder files.");
    left_out.put_into(result, "files");
    unused.put_into(result, "files");
    halves.put_into(result, "sound banks");
    crowded.put_into(result, "folders");
    return result;
}

std::vector<std::string> remarks_about_pictures(const Mod &mod)
{
    std::vector<FileInMod> files;
    try {
        files = files_in(mod.folder);
    } catch (const std::exception &) {
        return {};
    }
    struct IsGood {};
    std::size_t looked_into = 0;
    std::map<std::string, std::string> first; // of each name, its path
    Remarks useless(1);
    for (const FileInMod &file : files) {
        const std::string path = small_letters(file.path);
        if (!file.is_in("textures") || !(is_picture(path) || is_other_picture(path)))
            continue;
        // As the renderer says it in the log of a start, where that one finds the same
        std::string problem;
        const std::optional<renderer::TextureName> name = renderer::texture_name(name_of(file.path));
        if (!is_picture(path))
            problem = "does nothing, because it is neither a PNG file nor a DDS file";
        else if (!name)
            problem = "has not the name of a texture, so nobody can know which one it is for";
        else if (const auto [before, is_first] = first.try_emplace(renderer::text_of(*name), file.path); !is_first)
            problem = "has the same name as " + shown(before->second) + ", and that one counts";
        else if (looked_into++ < most_looked_into)
            try {
                // It asks for room when the picture can take the place of the texture, and before it reads its points
                (void)renderer::read_picture(mod.folder / std::u8string(file.path.begin(), file.path.end()), name->width, name->height,
                                             [](std::uint64_t) { throw IsGood(); });
            } catch (const IsGood &) {
            } catch (const std::exception &error) {
                problem = error.what();
            }
        if (!problem.empty())
            useless.add(Disc::us, shown(file.path) + " " + problem + ".");
    }
    std::vector<std::string> result;
    useless.put_into(result, "pictures");
    return result;
}

Place place_for(std::string_view path)
{
    constexpr struct {
        std::string_view begins, ends; // behind in_front
        Place place;
    } places[] = {
        // Data of the player, of a costume and of the car: func_00255520. The two small players are for the title, which gives them memory of their own.
        {"player/b_nrm_mini/", "", {}},
        {"player/g_nrm_mini/", "", {}},
        {"player/b_nrm/", "", {0x280000, true}},
        {"player/g_nrm/", "", {0x280000, true}},
        {"player/ape_mgs/", "", {0x280000, true}},
        {"player/gm_", "", {0x19000, true}},
        {"player/", "", {0x140000, true}},
        // Fonts: func_001EB458
        {"etc/font/seurat_20x20", ".apefnt", {0x207C}},
        {"etc/font/seurat_20x20", ".ttxbin", {0x1C04}},
        {"etc/font/limited_jis", ".apefnt", {0xE48}},
        // The heads of sound banks: SoundSys::init. Some get memory of their own, but only the first one here is longer than this place on the discs.
        {"sound/se/stationed.", ".hd", {}},
        {"sound/se/", ".hd", {0x3000}},
        // Their sounds, in the sound memory: func_003632A4. The game's own music and the sounds of its gadgets are a little longer than their places,
        // 0x6C000 and 0x17000, so what counts here is the longest file of the discs.
        {"sound/se/stationed.", ".bd", {0x70000}},
        {"sound/se/gmecha.", ".bd", {0x171D0}},
        {"sound/se/saruvoice.", ".bd", {0x7800}},
        {"sound/se/pcvoice_", ".bd", {0x2A800}},
        {"sound/se/p_", ".bd", {0xC800}},
        // In four stages the sounds of the part begin behind those of the stage: area_se_table in startup/exdb_common.pck says where.
        {"sound/se/ciscocity.", ".bd", {350'000}},
        {"sound/se/ciscocity_", ".bd", {0x64000 - 350'000}},
        {"sound/se/toyhouse.", ".bd", {170'000}},
        {"sound/se/toyhouse_", ".bd", {0x64000 - 170'000}},
        {"sound/se/bay.", ".bd", {270'000}},
        {"sound/se/bay_", ".bd", {0x64000 - 270'000}},
        {"sound/se/space.", ".bd", {50'000}},
        {"sound/se/space_", ".bd", {0x64000 - 50'000}},
        {"sound/se/", ".bd", {0x64000}},
        {"sound/bgm/p_", ".bd", {0x32000}},
        {"sound/bgm/", ".bd", {0x6C7E0}},
    };
    if (path.starts_with("debug/jp/etc/font/")) // the older version loads one after the other into the same place
        return {0x4B000};
    path.remove_prefix(std::min(path.size(), in_front.size()));
    for (const auto &one : places)
        if (path.starts_with(one.begins) && path.ends_with(one.ends))
            return one.place;
    return {};
}

std::string why_it_is_left_out(std::string_view path, std::uint64_t size, std::uint64_t unpacked)
{
    // The game has 256 bytes for a path, with a zero at its end (func_001D9EBC), and stops as soon as it wants a file with a longer one.
    constexpr std::size_t longest_path = 255;
    if (path.size() > longest_path)
        return "its path in the archive has " + std::to_string(path.size()) + " bytes and the game has room for " + std::to_string(longest_path);
    if (path.ends_with(packed_end)) {
        if (size > largest_contents)
            return "the game has no more than 32 MB of memory";
        if (unpacked == 0 || unpacked > largest_contents)
            return "it is no packed file (.sz)";
    } else if (size > largest_file) {
        return "it has more than 2 GB";
    }
    if (const Place place = place_for(path); place.size && !place.is_for_folder && unpacked > place.size)
        return "it has " + std::to_string(unpacked) + " bytes and the game has a place for " + std::to_string(place.size);
    return {};
}

// ---- packed files --------------------------------------------------------------------------------------------------------------------------------------------

namespace {

constexpr std::size_t head = 4, tail = 4; // bytes in front of what is packed, and behind it
constexpr std::size_t taken_out = 0x40000, unit = 128;
constexpr std::int64_t enough_room = 4160;

struct Looked {
    Bytes contents;
    std::int64_t room = 0; // the least that there is while the game unpacks: see below
};

// Null: it is no packed file, or it says that it has more than `most` bytes
std::optional<Looked> look_through(std::span<const std::uint8_t> packed, std::size_t most)
{
    constexpr std::size_t step = 4096;
    if (packed.size() <= head)
        return {};
    std::uint32_t size;
    std::memcpy(&size, packed.data(), sizeof size);
    if (size == 0 || size > most)
        return {};
    Looked result;
    result.contents.resize(size);
    z_stream z{};
    if (inflateInit2(&z, -MAX_WBITS) != Z_OK)
        throw std::bad_alloc();
    z.next_out = result.contents.data();
    z.avail_out = size;
    const auto left = [&] { return packed.size() - head - z.total_in; };
    result.room = static_cast<std::int64_t>(size) - static_cast<std::int64_t>(left());
    int how = Z_OK;
    while (how == Z_OK && left() != 0) {
        z.next_in = const_cast<Bytef *>(packed.data() + head + z.total_in);
        z.avail_in = static_cast<uInt>(std::min(step, left()));
        how = inflate(&z, Z_NO_FLUSH);
        if (left() >= taken_out)
            result.room = std::min(result.room, static_cast<std::int64_t>(size - z.total_out) - static_cast<std::int64_t>(left()));
    }
    const bool is_whole = how == Z_STREAM_END && z.total_out == size;
    inflateEnd(&z);
    return is_whole ? std::optional(std::move(result)) : std::nullopt;
}

// How the game unpacks (func_0036CC58 and what it calls). The packed file lies in a block of its heap, which is made as large as the contents are.
//
// Up to 256 KB: then the packed file is copied out of the block, and unpacked back into it. If the block has become smaller, some of it is gone by then. The
// heap counts in units of 128 bytes.
//
// More: it is moved to the end of the block, and what comes out of it goes to the begin. While more than 256 KB of it are left, the game fills the room in
// between, which grows again by what it has read for that. Without any room the rest is copied out of the block, however large it is, and the game has no
// memory to give away.
//
// So this gives the number of bytes by which the contents have to be longer. 0: the file is as the game wants it.
std::size_t too_short_by(std::size_t packed, std::size_t contents, std::int64_t room)
{
    const auto units = [](std::size_t bytes) { return (bytes + unit - 1) / unit; };
    if (packed <= taken_out)
        return units(packed) > units(contents) ? packed - contents : 0;
    return room < enough_room ? static_cast<std::size_t>(enough_room - room) : 0;
}

Bytes packed_once(const Bytes &contents)
{
    z_stream z{};
    // The files of the discs are packed with 9. 6 is four times as fast, and what comes out is 1 % larger.
    if (deflateInit2(&z, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        throw std::bad_alloc();
    Bytes packed;
    try {
        packed.resize(head + deflateBound(&z, static_cast<uLong>(contents.size())) + tail);
    } catch (...) {
        deflateEnd(&z);
        throw;
    }
    const auto size = static_cast<std::uint32_t>(contents.size());
    std::memcpy(packed.data(), &size, sizeof size);
    z.next_in = const_cast<Bytef *>(contents.data());
    z.avail_in = size;
    z.next_out = packed.data() + head;
    z.avail_out = static_cast<uInt>(packed.size() - head - tail);
    deflate(&z, Z_FINISH); // there is room for the worst
    packed.resize(head + z.total_out + tail);
    deflateEnd(&z);
    const uLong sum = adler32_z(1, contents.data(), contents.size());
    for (std::size_t i = 0; i < tail; i++)
        packed[packed.size() - 1 - i] = static_cast<std::uint8_t>(sum >> (8 * i));
    return packed;
}

} // namespace

Bytes pack(Bytes contents)
{
    if (contents.empty())
        contents.push_back(0);
    while (true) {
        Bytes packed = packed_once(contents);
        const std::int64_t room = packed.size() > taken_out ? look_through(packed, contents.size()).value().room : 0;
        const std::size_t more = too_short_by(packed.size(), contents.size(), room);
        if (more == 0) {
            packed.shrink_to_fit(); // it stays in memory as long as the game runs
            return packed;
        }
        contents.resize((contents.size() + more + 15) / 16 * 16);
    }
}

bool has_its_sum(std::span<const std::uint8_t> packed, const Bytes &contents)
{
    if (packed.size() < head + tail)
        return false;
    uLong sum = 0;
    for (const std::uint8_t byte : packed.last(tail))
        sum = sum << 8 | byte;
    return adler32_z(1, contents.data(), contents.size()) == sum;
}

Unpacked unpack(std::span<const std::uint8_t> packed)
{
    auto looked = look_through(packed, largest_contents);
    if (!looked)
        return {};
    const bool fits = too_short_by(packed.size(), looked->contents.size(), looked->room) == 0;
    return {std::move(looked->contents), fits};
}

} // namespace ae3::mods
