// A memory card whose contents lie in a folder of the computer: one file for each file, one folder for each directory.
// What a plain file cannot carry (attributes, times, the place in the directory) is in a small text file beside them.
//
// The whole card is kept in memory; the folder follows with save(). A file that is still being written is left out of
// save(), so the folder holds the old one until the new one is complete.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace services {

// The attributes of an entry, as the main processor's library names them.
namespace card_mode {
inline constexpr std::uint16_t readable = 0x0001, writable = 0x0002, executable = 0x0004, file = 0x0010,
        folder = 0x0020,
                               closed = 0x0080, always = 0x0400, special = 0x1800, hidden = 0x2000, exists = 0x8000;
}

using CardTime = std::array<std::uint8_t, 8>; // 0, second, minute, hour, day, month, year (two bytes)

// Where an entry stands: the number of its directory's content and the place in it.
struct CardPlace {
    int folder = 0, index = 0;
    friend bool operator==(const CardPlace&, const CardPlace&) = default;
};

struct CardEntry {
    std::uint16_t mode = 0, unused = 0;
    std::uint32_t length = 0; // bytes of a file, entries of a directory
    CardTime created{}, modified{};
    int content = -1;             // number of the content; -1 for a file that never got any
    int index = 0;                // in the first entry of a directory: where the directory itself stands, with content
    std::uint32_t attributes = 0; // for the program; the card does not look at it
    std::string name;             // up to 32 characters
    std::string host;             // its name in the computer's folder

    [[nodiscard]] bool is(std::uint16_t bits) const { return (mode & bits) == bits; }
};

struct CardContent {
    std::uint32_t clusters = 0;      // that it takes on the card
    std::vector<CardEntry> entries;  // of a directory, always clusters * 2
    std::vector<std::uint8_t> bytes; // of a file, always clusters * 1024
    std::uint32_t version = 0;       // grows with each change of the bytes
};

class CardFolder {
public:
    static constexpr std::uint32_t cluster_size = 1024, entries_in_cluster = 2;
    // The original gives out 8001 clusters of an 8 MB card; one is the root directory's from the start.
    static constexpr std::uint32_t clusters = 8001;
    static constexpr int root = 0;

    // Reads the folder. An empty folder, or none, is a card that was never formatted. Files that nobody wrote down (put
    // there by hand, or from another program's card) get usual attributes and the time `now`. Unfinished files of a
    // save that was cut off are removed. False if the folder or a file in it cannot be read, and problem() says which:
    // then this is no card at all, because an empty one would invite the game to write over what is there.
    [[nodiscard]] bool load(const std::filesystem::path& folder, const CardTime& now);
    // Brings the folder up to date, except for the entries in `unfinished`. False if the computer did not let us, or if
    // something is in the way that somebody else has put there; problem() says which file it was.
    [[nodiscard]] bool save(const std::vector<CardPlace>& unfinished);
    [[nodiscard]] const std::string& problem() const { return problem_; }
    // Somebody else has put something into the folder, or changed or removed it, since it was read or written here.
    [[nodiscard]] bool changed_by_others() const;

    // From now on this folder is the card's. It has to hold the same as the one before.
    void move_to(const std::filesystem::path& folder);

    [[nodiscard]] bool formatted() const { return formatted_; }
    void format(const CardTime& now); // everything is gone
    void unformat();

    [[nodiscard]] CardEntry& entry(CardPlace place);
    [[nodiscard]] CardContent& content(int number) { return contents_.at(number); }
    [[nodiscard]] std::uint32_t free_clusters() const;

    // One cluster more for `number`, or a new content with one cluster for -1. The number, or -1 if the card is full.
    [[nodiscard]] int grow(int number, bool folder);
    void release(int number);
    void restore(int number, CardContent content); // put back a released file, with its original number

    void set_name(CardPlace place, const std::string& name); // also gives it a name in the computer's folder
    void rename(CardPlace place, const std::string& name);   // the same for one that is in the folder already

    // The name in the computer's folder for one on the card, and back. Nothing that comes out can leave the folder or
    // mean something to Windows.
    [[nodiscard]] static std::string host_name(std::string_view card_name);
    [[nodiscard]] static std::string card_name(std::string_view host_name);

    [[nodiscard]] bool defer_index(CardPlace place); // an open must not publish an incomplete or stale index

    static constexpr const char* index_name = "_card_index.txt";
    static constexpr const char* unfinished_ending = ".new~";

private:
    struct Saved {
        bool folder = false;
        int content = -1;
        std::uint32_t version = 0;
        std::string line; // in the index
        std::shared_ptr<const std::vector<std::uint8_t>> bytes{}; // independent of the game's working copy
    };
    using Tree = std::map<std::string, Saved>; // by path in the folder; a directory stands before what is in it

    struct Seen { // of a file in the folder
        std::uintmax_t size = 0;
        std::filesystem::file_time_type written{};
    };
    using Look = std::map<std::string, Seen>; // by path; without what is not the card's

    [[nodiscard]] bool read_folder(const std::filesystem::path& folder, CardPlace self, const std::string& path,
            Tree& index, const CardTime& now);
    [[nodiscard]] bool look(Look& all) const; // false if it is not possible
    [[nodiscard]] bool save_all(const std::vector<CardPlace>& unfinished);
    bool fails(const std::string& why); // false
    [[nodiscard]] int place_for(int folder, int wanted);
    void collect(int folder, const std::string& path, const std::vector<CardPlace>& unfinished, Tree& tree,
            Tree& kept, const Tree& previous) const;
    [[nodiscard]] bool write_index(const Tree& tree, bool to_the_disk);
    [[nodiscard]] std::string path_of(CardPlace place);
    [[nodiscard]] int new_content();

    std::filesystem::path folder_;
    bool formatted_ = false;
    bool index_is_old_ = false;
    std::map<int, CardContent> contents_; // the root directory is number 0
    int next_ = 1;
    std::uint32_t used_ = 0;
    Tree saved_; // what the folder holds
    std::optional<std::vector<std::uint8_t>> index_bytes_; // a missing index differs from an empty one
    Look seen_;  // the same, as the computer describes it
    std::string problem_;
    std::vector<std::pair<std::string, std::string>> renamed_;
};

} // namespace services
