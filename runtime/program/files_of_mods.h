#pragma once
// The files of mods, as the game's disc service sees them: each lies in sectors of its own behind the end of the disc (docs/mods/FORMATS.md, section 6). Which
// file of which mod counts is decided in mods/files.h.
//
// All of them are opened at the start and stay open. So a mod that is deleted or replaced while the game runs is there until its end as it was, and the game
// cannot get one half of the old contents and one of the new. A file that comes as it is, is read when the game reads it, like the image of the disc. What the
// port has to pack is packed by a thread of its own, from the start on, and stays in memory. The same thread looks through the packed files of mods, because
// the game believes whatever they say about their size. If the game asks for one of these before the thread is done with it, it has to wait for that. Only
// what replaces a file in a folder with a place of a fixed size (mods::place_for) is looked through at the start.
//
// A mod can also take files from the player's Japanese disc (mods::FromDisc). They are read from its image when the game reads them, as they are. Whoever chooses
// the mods has looked through them before (JapaneseDisc in regional_disc.h). If a mod has a file of its own with the path of one of them, that one is still there
// below it, as a file of the disc in the game is, for the case that the one of the mod is broken.
//
// Every function here is for the game's thread.
#include "disc_image.h"
#include "mods/files.h"
#include "second_processor.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace ae3 {

// The files right in one folder of the disc's archive, debug/us/player/g_nrm/ for example: their whole paths, each with the number of its bytes. Of a packed
// one these are the bytes that come out of it.
using SizesOnDisc = std::function<std::map<std::string, std::uint64_t>(const std::string &folder)>;

struct FileOnSecond { // that somebody has looked through, and it is whole
    DiscImage::File place;
    std::uint32_t unpacked = 0; // bytes that come out of it. If it is not packed: that it has
    mods::Bytes packed_again;   // what the game gets, because it could not unpack this one as it is there. Mostly empty
};
struct SecondDisc { // the Japanese one. All null: no mod takes anything from it
    DiscImage *image = nullptr;
    std::function<const FileOnSecond *(const std::string &path)> file; // null: it is not whole
};

class FilesOfMods {
public:
    // `files` comes from mods::files_of() for this list. `first`: the sector where they begin. What comes in and what is left out is told in the log.
    FilesOfMods(std::vector<mods::FileOfMod> files, const mods::List &list, std::uint32_t first, const SizesOnDisc &on_disc, const SecondDisc &second = {});
    ~FilesOfMods(); // within a fifth of a second
    FilesOfMods(const FilesOfMods &) = delete;
    FilesOfMods &operator=(const FilesOfMods &) = delete;

    std::uint32_t end() const { return end_; } // the sector behind the last one

    // As in Outside. A file that turns out to be broken counts as not there, so the game gets the one of the disc. When the game asks for a path for the first
    // time, the log says how large that file is: if the game stops soon after that, its memory was too small for it.
    std::optional<Outside::AddedFile> file(std::string_view path);
    std::optional<Outside::AddedFile> file(std::int32_t handle);
    std::string_view name(std::int32_t handle) const;
    std::span<const std::int32_t> in(std::string_view directory) const;

    // For sectors from the first one to end(). Behind the end of a file its last sector has zeros. If a file cannot be read, this waits for it, as DiscImage
    // does.
    void read(std::uint32_t sector, std::uint32_t count, std::uint8_t *to);
    void expect(std::uint32_t sector, std::uint32_t count); // as DiscImage::expect
    void wait_until_it_is_back(std::function<bool()> given_up) { given_up_ = std::move(given_up); } // as there

    bool has(std::string_view path) const { return entry(path) != nullptr; } // without a look at its contents
    bool has_ready(std::string_view path); // the game would get it. This may wait, as file() does, but the log says nothing about it

private:
    struct Contents;
    struct Shared;
    struct Entry {
        std::string path;
        Contents *contents; // on the European disc, the same file can lie in five folders
        Contents *below;    // the one of the Japanese disc, if `contents` is of a mod and turns out to be broken. Mostly null
    };
    using There = std::vector<std::pair<mods::FileOfMod, Contents *>>;
    // Null, with a line in the log: it cannot be used. `is_over_another`: a disc has this file too, and the game gets that one if this is broken
    Contents *open(const mods::FileOfMod &file, const std::string &mod, bool is_over_another);
    Contents *open_on_second(const mods::FileOfMod &file, const std::string &mod, const SecondDisc &second);
    Contents *place(Contents &&contents); // behind those that are there
    // All of a folder that would become too large for its place in the game (mods::place_for), and what belongs to a sound that is left out
    void leave_out_groups(There &files, const SizesOnDisc &on_disc);
    const Entry *entry(std::string_view path) const;
    const Entry *entry(std::int32_t handle) const;
    bool is_ready(Contents &contents); // waits for it, and does itself what nobody has begun with. False: it is broken
    Contents *ready(const Entry &entry); // the first of the two that is. Null: none

    const std::shared_ptr<Shared> shared_; // with the thread
    std::vector<Entry> entries_;           // sorted by path. A handle is the place in here
    std::map<std::string, std::vector<std::int32_t>, std::less<>> new_in_;
    std::uint32_t end_;
    std::function<bool()> given_up_;
    std::thread thread_;
    ReadAhead ahead_;
};

} // namespace ae3
