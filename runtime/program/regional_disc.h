#pragma once

#include "disc_image.h"
#include "files_of_mods.h"
#include "mods/list.h"

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace platform { struct Settings; }

namespace ae3 {

// A second disc that cannot be used. The sentence is for a player whose settings need it now. `why` says only which image it is and what is wrong with it.
struct NoSecondDisc : std::runtime_error {
    NoSecondDisc(const std::string &sentence, std::string why) : std::runtime_error(sentence), why(std::move(why)) {}
    std::string why;
};

// The names in the archive of a disc. None if nobody knows its archive.
mods::NamesOnDisc names_on(DiscImage &disc);

// The player's Japanese disc for a start in which mods can want files of it (`from_disc` in mod.json). Its image is not opened before somebody asks, stays
// open from then on, and is the same one that the settings take something from. For the thread that starts the game, and then for the game's.
class JapaneseDisc {
public:
    // jp_disc of the settings. `patience`: a drive that sleeps is awake by then, and one that is not there does not hold up the start for longer
    JapaneseDisc(std::string image, std::filesystem::path folder, std::chrono::milliseconds patience = std::chrono::seconds(10))
        : name_(std::move(image)), folder_(std::move(folder)), patience_(patience) {}
    // Whether it can be used. It takes a few hundredths of a second, looks at the size, the program and the table of files, and never throws.
    const mods::SecondDisc &look();
    // The same for one mod, and goes through all the files that it would get, 0.1 seconds for 10 MB, so that a damaged one shows before the game comes there. `game`:
    // the names on the disc in the game, which has whatever is there already. Null: nobody knows it, and then no file is looked at.
    mods::SecondDisc look_for(const mods::FromDisc &wanted, const mods::NamesOnDisc *game, mods::Disc which);
    // For whoever cannot do without it. Throws what why_not_this_disc() and the like have to say.
    std::shared_ptr<DiscImage> image();
    const mods::NamesOnDisc &names(); // in its archive. None if it cannot be used
    const FileOnSecond *file(const std::string &path); // null: it is damaged, or not there

private:
    struct Seen { // when somebody has looked at the image
        mods::SecondDisc state;
        std::shared_ptr<DiscImage> image;
        mods::NamesOnDisc names;
        std::map<std::string, DiscImage::File> files; // in the sectors of the image
    };
    static Seen look_at(const std::string &name, const std::filesystem::path &folder);
    std::string name_;
    std::filesystem::path folder_;
    std::chrono::milliseconds patience_;
    std::optional<Seen> seen_; // empty: nobody has asked yet
    std::shared_ptr<DiscImage> image_;
    std::map<std::string, std::optional<FileOnSecond>> looked_through_; // empty: it is damaged
};

// The player's disc as the game's disc service sees it. With the American disc, some files can come from a second one, the European or the Japanese:
// they occupy virtual sectors after the American disc. Only the archive index and the selected
// fixed-size Monkey Book records overlap original sectors, which can also contain neighbouring records.
// Behind all that lie the files of mods. They are not in the index: the service that reads it asks for them first (services/file3.cpp).
class RegionalDisc {
public:
    explicit RegionalDisc(DiscImage &base) : base_(base), end_(base.sectors()) {} // as it is
    // With what the settings choose. `japanese`: if something comes from that disc, its image is taken from there, and not opened a second time
    RegionalDisc(DiscImage &base, const platform::Settings &settings, const std::filesystem::path &folder, JapaneseDisc *japanese = nullptr);
    std::uint32_t sectors() const { return of_mods_ ? of_mods_->end() : end_; }
    bool read(std::uint32_t sector, std::uint32_t count, std::uint8_t *to);
    void expect(std::uint32_t sector, std::uint32_t count);
    void tell_choices() const; // into the log: what comes from the second disc
    // The files of the mods that are on, and those that they take from the Japanese disc, lie over everything else from now on. Before the first read; whatever is worth a line in the log is told here. Never
    // throws because of a mod, or because this disc has a table of files that nobody knows: then the files of mods are left out, with a line in the log.
    //
    // If such a file cannot be read later, read() waits for it as for an image: twice a second, with a sentence for the player (waiting.h), until given_up().
    // Without given_up a std::runtime_error names the file after some seconds. It never answers false, because then the game would ask for ever.
    //
    // `japanese`: for mods with FromDisc.
    void add_files_of_mods(const mods::List &list, JapaneseDisc *japanese = nullptr);
    void wait_until_it_is_back(const std::function<bool()> &given_up); // for all images, DiscImage::wait_until_it_is_back, and for the files of mods

    // Whether there is a file with this whole path, on the disc or from a mod, that can be read. The log says nothing about it.
    bool has_file(const std::string &path);

    // As in Outside: what the services ask about these files
    std::optional<Outside::AddedFile> added_file(std::string_view path) { return of_mods_ ? of_mods_->file(path) : std::nullopt; }
    std::optional<Outside::AddedFile> added_file(std::int32_t handle) { return of_mods_ ? of_mods_->file(handle) : std::nullopt; }
    std::string_view added_name(std::int32_t handle) const { return of_mods_ ? of_mods_->name(handle) : std::string_view(); }
    std::span<const std::int32_t> added_in(std::string_view directory) const { return of_mods_ ? of_mods_->in(directory) : std::span<const std::int32_t>(); }

private:
    using Bytes = std::vector<std::uint8_t>;
    struct Source {
        DiscImage *disc;
        std::uint32_t start, count;
        Bytes memory;
    };
    DiscImage &base_;
    std::shared_ptr<DiscImage> europe_, japan_;
    std::uint32_t end_;
    std::map<std::uint32_t, Source> files_;
    std::map<std::uint64_t, Bytes> patches_;
    std::vector<std::string> notes_;
    std::set<std::string> replaced_; // paths in the archive of the American disc: what comes from the second one
    std::unique_ptr<FilesOfMods> of_mods_; // behind end_. Null: there are none
    std::optional<std::set<std::string>> names_; // in the archive of base_. Empty: nobody has asked has_file() yet
};

// Sets the choices as an earlier start had them. `selection` is what Settings::regional_selection() has said then. False if it is not understood: nothing has
// changed in that case.
bool choose_again(platform::Settings &settings, const std::string &selection);

} // namespace ae3
