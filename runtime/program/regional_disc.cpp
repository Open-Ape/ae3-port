#include "regional_disc.h"
#include "which_disc.h"
#include "again.h"
#include "log.h"
#include "platform/settings.h"

#include <zlib.h>
#include <algorithm>
#include <cstring>
#include <future>
#include <iterator>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

namespace ae3 {
namespace {
using Bytes = std::vector<std::uint8_t>;
using File = DiscImage::File;
constexpr unsigned sector_size = DiscImage::sector_size;
constexpr unsigned blocks(unsigned bytes) { return bytes / sector_size + (bytes % sector_size != 0); }

void require(bool ok)
{
    if (!ok) // only a start that takes something from a second disc comes here
        throw NoSecondDisc("The files that your settings take from the European or the Japanese disc are not as expected. Make the image of that disc again, "
                           "or turn off the settings that use it: then the game starts with your American disc alone.",
                           "The files on the European or the Japanese disc are not as expected. Make the image of that disc again.");
}

template<class T = std::uint32_t>
T number(const Bytes &bytes, std::size_t offset)
{
    require(offset <= bytes.size() && bytes.size() - offset >= sizeof(T));
    T value;
    std::memcpy(&value, bytes.data() + offset, sizeof value);
    return value;
}

void put(Bytes &bytes, std::size_t offset, std::uint32_t value)
{
    require(offset <= bytes.size() && bytes.size() - offset >= sizeof value);
    std::memcpy(bytes.data() + offset, &value, sizeof value);
}

Bytes load(DiscImage &disc, File file)
{
    require(file.size > 0 && file.size <= (4u << 20));
    Bytes data(blocks(file.size) * sector_size);
    require(disc.read(file.sector, blocks(file.size), data.data()));
    data.resize(file.size);
    return data;
}

// See services/file3_index.h. Keep the US path hashes, directory order and handles intact.
// Accept only the known retail directory layouts, including the nested PAL sound directories.
struct Index {
    DiscImage &disc;
    File archive;
    Bytes table;
    std::map<std::string, unsigned, std::less<>> entries;

    // Without a fingerprint: for whoever only wants to know the names, whatever disc it is
    Index(DiscImage &source, File container, std::optional<std::uint32_t> fingerprint) : disc(source), archive(container)
    {
        require(container.size >= sector_size && std::uint64_t(container.sector) + blocks(container.size) <= disc.sectors());
        const auto first = load(disc, {container.sector, sector_size});
        const auto count = number(first, 8);
        require(number(first, 0) == 0x494656 && count > 0 && count <= 128 && count * sector_size <= container.size);
        table = load(disc, {container.sector, count * sector_size});
        require(!fingerprint || crc32_z(0, table.data(), table.size()) == *fingerprint);
        const auto name = [&](unsigned pos, unsigned end) {
            require(pos < end && end <= table.size());
            const auto zero = std::find(table.begin() + pos, table.begin() + end, 0);
            require(zero != table.begin() + end);
            return std::string(table.begin() + pos, zero);
        };
        std::map<unsigned, std::string> dirs;
        const auto start = number(table, 24);
        auto at = start;
        for (unsigned left = number<std::uint16_t>(table, 18); left; --left) {
            const auto len = number<std::uint16_t>(table, at);
            const auto parent = number<std::uint16_t>(table, at + 4);
            const auto path = parent ? dirs.at(parent) : std::string();
            dirs.emplace(at - start, path + name(at + 8, at + len) + '/');
            at += len;
        }
        at = number(table, 20);
        for (unsigned left = number<std::uint16_t>(table, 16); left; --left) {
            const auto len = number<std::uint16_t>(table, at);
            const auto &dir = dirs.at(number<std::uint16_t>(table, at + 2));
            require(entries.emplace(dir + name(at + 12, at + len), at).second);
            at += len;
        }
    }

    File file(const std::string &path) const
    {
        const auto found = entries.find(path);
        require(found != entries.end());
        const auto pos = found->second;
        const auto sector = number(table, pos + 4), size = number(table, pos + 8);
        require(size && std::uint64_t(sector) * sector_size + size <= archive.size);
        return {archive.sector + sector, size};
    }
};

Bytes unpack(const Bytes &stored)
{
    const auto size = number(stored, 0);
    require(stored.size() > 8 && size > 0 && size <= (512u << 10));
    Bytes plain(size);
    z_stream z{};
    require(inflateInit2(&z, -15) == Z_OK);
    z.next_in = const_cast<Bytef *>(stored.data() + 4);
    z.avail_in = static_cast<uInt>(stored.size() - 8);
    z.next_out = plain.data();
    z.avail_out = size;
    const int result = inflate(&z, Z_FINISH);
    inflateEnd(&z);
    require(result == Z_STREAM_END && z.total_out == size && !z.avail_in);
    const auto sum = adler32_z(1, plain.data(), size);
    for (unsigned i = 0; i < 4; ++i)
        require(stored[stored.size() - 1 - i] == ((sum >> (8 * i)) & 255));
    return plain;
}

Bytes pack(const Bytes &plain)
{
    // .sz has the length instead of the two-byte zlib header, and keeps the big-endian Adler checksum.
    const auto size = static_cast<unsigned>(plain.size());
    auto room = compressBound(size);
    Bytes stored(room + 2);
    require(compress2(stored.data() + 2, &room, plain.data(), size, 9) == Z_OK);
    stored.resize(room + 2);
    put(stored, 0, size);
    return stored;
}

// Name and note use the same two labels in the stage and in the book. Retain the destination
// table's style commands and all other text. Only the final string offsets are redirected.
unsigned text_field(const Bytes &plain, std::string_view label)
{
    require(number(plain, 0) == 0x72312487 && number(plain, 4) <= 2000);
    for (unsigned i = 0; i < number(plain, 4); ++i) {
        const auto pos = std::size_t(number(plain, 8)) + 40 * i;
        require(pos + 40 <= plain.size());
        if (std::memcmp(plain.data() + pos, label.data(), label.size()) || plain[pos + label.size()]) continue;
        const auto cmd = std::size_t(number(plain, 16)) + number(plain, pos + 36);
        require(number(plain, pos + 32) == 1 && number(plain, cmd) == 3);
        const auto style = std::size_t(number(plain, 24)) + number(plain, cmd + 4);
        require(number(plain, style + 16) == 1);
        return static_cast<unsigned>(style + 20);
    }
    throw std::runtime_error("The regional monkey text has no entry for slot 527.");
}

std::string text_of(const Bytes &plain, std::string_view label)
{
    const auto pos = std::size_t(number(plain, 32)) + number(plain, text_field(plain, label));
    require(pos < plain.size());
    const auto end = std::find(plain.begin() + pos, plain.end(), 0);
    require(end != plain.end() && end - (plain.begin() + pos) <= 512);
    return std::string(plain.begin() + pos, end);
}

Bytes renamed(Bytes plain, const std::string &name, const std::string &note)
{
    const auto append = [&](const char *key, const std::string &text) {
        const auto base = number(plain, 32);
        require(base < plain.size());
        put(plain, text_field(plain, key), static_cast<unsigned>(plain.size()) - base);
        plain.insert(plain.end(), text.begin(), text.end());
        plain.push_back(0);
    };
    append("ape_name527", name);
    append("ape_note527", note);
    plain.resize((plain.size() + 15) & ~std::size_t(15));
    return pack(plain);
}

// A film (*.str, demo_stream.h of the decompilation): one sector for the header, four pieces of sound, then blocks with pictures, and between them the other
// pieces of sound. A block says how large the next one is. In sectors from the start of the film.
struct Piece {
    unsigned at, count;
    bool sound;
};

std::vector<Piece> pieces_of(DiscImage &disc, File film)
{
    constexpr unsigned sound = 0x4000 / sector_size;
    constexpr std::string_view block = "GroupOfDataInfo";
    const auto header = load(disc, {film.sector, sector_size});
    require(number(header, 0) == 0x727473);
    std::vector<Piece> pieces;
    auto next = number(header, 24);
    unsigned at = 1;
    const auto add = [&](unsigned count, bool is_sound) {
        require(count && count <= blocks(film.size) - at);
        pieces.push_back({at, count, is_sound});
        at += count;
    };
    for (unsigned i = 0; i < 4; ++i)
        add(sound, true);
    while (at < blocks(film.size)) {
        const auto head = load(disc, {film.sector + at, sector_size});
        if (std::memcmp(head.data(), block.data(), block.size())) {
            add(sound, true);
        } else {
            require(next % sector_size == 0);
            add(next / sector_size, false);
            next = number(head, 40);
        }
    }
    return pieces;
}

constexpr std::string_view us_root = "debug/us/";
const std::map<std::string, std::uint32_t> sound_indices{
    {"uk", 0x0fabf1ad}, {"fr", 0xff5a6e0b}, {"de", 0x42d0d6ac}, {"es", 0xa76c9c58}, {"it", 0x26f45d3f}};

} // namespace

// Where the settings say that an image is
static std::filesystem::path path_of_image(const std::string &name, const std::filesystem::path &folder, const char *setting)
{
    try {
        return folder / std::filesystem::path(std::u8string(name.begin(), name.end()));
    } catch (const std::system_error &) { // some editors save a file in the alphabet of this Windows
        const std::string why = std::string("Nobody can read the path behind ") + setting + " in ae3-port.ini. The file has to be saved as UTF-8.";
        throw NoSecondDisc(why, why);
    }
}

mods::NamesOnDisc names_on(DiscImage &disc)
{
    mods::NamesOnDisc names;
    try {
        const Index index(disc, disc.find("DATA.BIN").value_or(File{}), std::nullopt);
        for (const auto &[path, place] : index.entries)
            names.add(path);
    } catch (const std::exception &) {
        return {};
    }
    return names;
}

// Everything here can take long if the drive is away, so it has nothing of the one who waits for it.
JapaneseDisc::Seen JapaneseDisc::look_at(const std::string &name, const std::filesystem::path &folder)
{
    Seen seen;
    std::error_code problem;
    std::filesystem::path path;
    const auto is_gone = [&] { return !path.empty() && !std::filesystem::exists(path, problem); };
    std::string why, found;
    try {
        path = path_of_image(name, folder, "jp_disc");
        if (is_gone()) {
            seen.state.state = mods::DiscState::gone;
            return seen;
        }
        why = why_not_this_disc(path, &found);
        if (why.empty() && found != japanese)
            why = "This is " + std::string(release_of(found)->name) + ".";
        why.resize(std::min(why.size(), why.find(" Choose the image of your own disc"))); // of any version: not here
        if (why.empty()) {
            seen.image = std::make_shared<DiscImage>(path);
            const Index index(*seen.image, seen.image->find("DATA.BIN").value_or(File{}), release_of(japanese)->index);
            for (const auto &[file, place] : index.entries)
                seen.files.emplace(file, index.file(file)), seen.names.add(file);
        }
    } catch (const NoSecondDisc &problem_with_it) {
        why = path.empty() ? problem_with_it.why : "The files on it are not as expected. Make the image again from your disc."; // from require()
    } catch (const std::exception &) {
        why = "Windows cannot read it to its end.";
    }
    if (why.empty()) {
        seen.state.state = mods::DiscState::here;
        return seen;
    }
    Seen without;
    without.state.state = is_gone() ? mods::DiscState::gone : mods::DiscState::wrong;
    if (without.state.state == mods::DiscState::wrong)
        without.state.why = why;
    return without;
}

const mods::SecondDisc &JapaneseDisc::look()
{
    if (seen_)
        return seen_->state;
    if (name_.empty())
        return seen_.emplace().state;
    try {
        // Windows can wait for a long time for a computer in the network that is off, and nobody can shorten that.
        std::packaged_task<Seen()> task([name = name_, folder = folder_] { return look_at(name, folder); });
        std::future<Seen> its = task.get_future();
        std::thread other(std::move(task));
        if (its.wait_for(patience_) == std::future_status::ready) {
            other.join();
            seen_ = its.get();
        } else {
            let_end(other);
        }
    } catch (const std::exception &) { // there is no thread or no memory left for it
    }
    if (!seen_) {
        seen_.emplace().state.state = mods::DiscState::gone;
        seen_->state.why = "its drive does not answer";
    }
    if (const auto its = std::exchange(seen_->image, nullptr); its && !image_)
        image_ = its;
    if (seen_->state.state == mods::DiscState::here)
        image_->has_to_stay_as_it_is();
    return seen_->state;
}

mods::SecondDisc JapaneseDisc::look_for(const mods::FromDisc &wanted, const mods::NamesOnDisc *game, mods::Disc which)
{
    mods::SecondDisc result = look();
    if (result.state != mods::DiscState::here)
        return result;
    const auto look_for_name = [&](const std::string &name, const char *where) {
        if (seen_->names.all_in("debug/jp/" + name).empty())
            result.remarks.push_back("the Japanese disc has no " + name + where);
    };
    for (const std::string &name : wanted.files)
        look_for_name(name, "");
    for (const std::string &name : wanted.without)
        look_for_name(name, ", which stands behind \"without\"");
    if (!game)
        return result;
    std::set<std::string> in_known_areas;
    try {
        for (std::size_t entry = 0; entry < wanted.files.size(); entry++)
            for (const std::string &path : mods::brought_by(wanted, entry, seen_->names, *game, which)) {
                if (mods::is_in_a_known_area(path, *game, which))
                    in_known_areas.insert(path);
                if (!file(path)) {
                    result.damaged.push_back(entry);
                    result.remarks.push_back("nothing of " + wanted.files[entry] + " comes from the Japanese disc, because " + path +
                                             " is damaged there. Make the image again from your disc");
                    break;
                }
            }
        if (!in_known_areas.empty())
            result.remarks.push_back("the disc in the game lacks " + *in_known_areas.begin() +
                                     (in_known_areas.size() == 1 ? "" : " and " + std::to_string(in_known_areas.size() - 1) + " more like it") +
                                     ", but it has the area, so what the Japanese disc adds there can change a finished place. Name only what the mod needs");
        return result;
    } catch (const std::exception &) { // it was there a moment ago
        return {mods::DiscState::gone, "its drive does not answer"};
    }
}

std::shared_ptr<DiscImage> JapaneseDisc::image()
{
    if (!image_)
        image_ = std::make_shared<DiscImage>(path_of_image(name_, folder_, "jp_disc"));
    return image_;
}

const mods::NamesOnDisc &JapaneseDisc::names()
{
    look();
    return seen_->names;
}

// Whether a file is whole, and what the game gets of it. A packed one has its sum at its end.
static std::optional<FileOnSecond> look_through(DiscImage &disc, const std::string &path, File place)
{
    if (!place.size)
        return {};
    FileOnSecond result{place, place.size, {}};
    const bool is_packed = path.ends_with(".sz");
    const auto sum = is_packed ? std::nullopt : sum_of_japanese(path);
    if (!is_packed && !sum)
        return result;
    if (place.size > mods::largest_contents)
        return {};
    Bytes bytes(std::size_t{blocks(place.size)} * sector_size);
    const std::function<bool()> stop = [tries = 0]() mutable { return ++tries > 6; }; // three seconds for a file
    constexpr std::uint32_t most = 16 * 1024; // sectors, for one read
    for (std::uint32_t done = 0; done < blocks(place.size); done += most)
        if (!disc.read(place.sector + done, std::min(most, blocks(place.size) - done), bytes.data() + std::size_t{done} * sector_size, stop))
            return {}; // it lies behind the end
    bytes.resize(place.size);
    if (sum)
        return crc32_z(0, bytes.data(), bytes.size()) == *sum ? std::optional(std::move(result)) : std::nullopt;
    if (bytes.size() <= sizeof result.unpacked)
        return {};
    std::memcpy(&result.unpacked, bytes.data(), sizeof result.unpacked);
    if (!result.unpacked || result.unpacked > mods::largest_contents)
        return {};
    mods::Unpacked unpacked = mods::unpack(bytes);
    if (unpacked.contents.empty() || !mods::has_its_sum(bytes, unpacked.contents))
        return {};
    if (!unpacked.fits)
        result.packed_again = mods::pack(std::move(unpacked.contents));
    return result;
}

const FileOnSecond *JapaneseDisc::file(const std::string &path)
{
    look();
    const auto found = seen_->files.find(path);
    if (found == seen_->files.end())
        return nullptr;
    auto known = looked_through_.find(path);
    if (known == looked_through_.end())
        known = looked_through_.emplace(path, look_through(*image_, path, found->second)).first;
    return known->second ? &*known->second : nullptr;
}

RegionalDisc::RegionalDisc(DiscImage &base, const platform::Settings &s, const std::filesystem::path &folder, JapaneseDisc *japanese_disc)
    : base_(base), end_(base.sectors())
{
    // The European file of tape 30 is another film, in another size and with 25 pictures a second, which the American program cannot show.
    if (s.tape30 != "us" && s.tape30 != "jp")
        throw std::runtime_error("Tape 30 can come from the American or the Japanese disc. Choose one of the two behind \"tape30 =\" in the settings.");
    if (s.films != "us" && s.films != "jp") // for the same reason
        throw std::runtime_error("The films can come from the American or the Japanese disc. Choose one of the two behind \"films =\" in the settings.");
    if (s.title != "us" && s.title != "jp")
        throw std::runtime_error("The title can come from the American or the Japanese disc. Choose one of the two behind \"title =\" in the settings.");
    const bool need_jp = s.jp_costumes || s.ratchet == "jp" || s.tape30 == "jp" || s.dialogue == "jp" || s.voices == "jp" || s.films == "jp" || s.title == "jp";
    const bool need_pal = s.ratchet == "uk" || sound_indices.contains(s.voices) || sound_indices.contains(s.dialogue) || s.monkey_text != "us";
    if (!need_pal && !need_jp) return;
    notes_.push_back(regional_notice + s.regional_selection());
    const auto attach = [&](bool jp, std::shared_ptr<DiscImage> &image) {
        const auto &name = jp ? s.jp_disc : s.pal_disc;
        const std::string kind = jp ? "Japanese" : "European", or_not = " in Open-Ape, or turn off the settings that take something from it.";
        if (name.empty())
            throw NoSecondDisc("Your settings take something from the " + kind + " disc, and the program does not know where its image is. Choose it" + or_not,
                               "The program does not know where the image of the " + kind + " disc is.");
        const auto path = path_of_image(name, folder, jp ? "jp_disc" : "pal_disc");
        std::string found, why = why_not_this_disc(path, &found);
        if (why.empty() && found != (jp ? japanese : european))
            why = "This is " + std::string(release_of(found)->name) + ".";
        if (!why.empty())
            throw NoSecondDisc("The image of the " + kind + " disc, from which your settings take something, cannot be used:\n" + name + "\n\n" + why +
                               "\n\nChoose another one" + or_not,
                               "The image of the " + kind + " disc cannot be used:\n" + name + "\n\n" + why);
        image = jp && japanese_disc ? japanese_disc->image() : std::make_shared<DiscImage>(path);
        return Index(*image, image->find("DATA.BIN").value_or(File{}), release_of(found)->index);
    };
    Index us(base, base.find("DATA.BIN").value_or(File{}), release_of(american)->index);
    std::optional<Index> jp, pal;
    if (need_jp) jp.emplace(attach(true, japan_));
    if (need_pal) pal.emplace(attach(false, europe_));

    const auto map_file = [&](const std::string &dst, DiscImage *disc, File file, Bytes memory = {}) {
        const auto at = us.entries.at(dst);
        const auto count = blocks(file.size);
        require(count && end_ <= 0x7fffffff - count);
        put(us.table, at + 4, end_ - us.archive.sector);
        put(us.table, at + 8, file.size);
        if (!disc) memory.resize(count * sector_size);
        files_.emplace(end_, Source{disc, file.sector, count, std::move(memory)});
        end_ += count;
        replaced_.insert(dst);
    };
    const auto replace = [&](const std::string &path, const std::string &region) {
        auto &src = region == "jp" ? *jp : *pal;
        map_file(std::string(us_root) + path, &src.disc, src.file("debug/" + region + "/" + path));
    };
    const auto costume = [&](unsigned id, const std::string &area, const std::string &region) {
        auto &src = region == "jp" ? *jp : *pal;
        for (const auto *part : {"character.pck.sz", "exdb.pck.sz", "apelodtex.pck.sz"})
            replace("stage/" + area + "/" + part, region);
        for (const auto *book : {"mpack_book.dat", "mpack_lite.dat"}) {
            const auto path = std::string("etc/monkeybook/") + book;
            const auto dst = us.file("debug/us/" + path), from = src.file("debug/" + region + "/" + path);
            const auto header = load(base, {dst.sector, 64});
            require(header == load(src.disc, {from.sector, 64}) && id < number(header, 16));
            const auto stride = number(header, 24);
            const auto offset = 64 + std::uint64_t(id) * stride;
            require(stride > 0 && stride < (512u << 10) && offset + stride <= std::min(dst.size, from.size));
            const auto skip = static_cast<unsigned>(offset % sector_size);
            const auto part = load(src.disc, {from.sector + static_cast<unsigned>(offset / sector_size), skip + stride});
            patches_.emplace(std::uint64_t(dst.sector) * sector_size + offset, Bytes(part.begin() + skip, part.end()));
        }
    };
    if (s.jp_costumes) {
        costume(16, "castle_b", "jp");
        costume(37, "studio_b", "jp");
        costume(43, "studio_d", "jp");
        costume(307, "tomo_g", "jp");
    }
    if (s.ratchet != "us") {
        costume(527, "space_k", s.ratchet);
        for (const auto *file : {"stage/space_k/area.eff.sz", "stage/space_k/area.eft.sz", "stage/space_k/bg.pck.sz"})
            replace(file, s.ratchet);
    }
    if (s.tape30 != "us") replace("movie/new_rc4.str", s.tape30);

    // The pictures of a film from one disc with the sound from another
    const auto dub = [&](const std::string &film, const std::string &seen, const std::string &heard) {
        auto &shown = seen == "jp" ? *jp : us, &spoken = heard == "jp" ? *jp : us;
        const auto path = std::string(us_root) + film;
        const auto ours = shown.file("debug/" + seen + "/" + film), theirs = spoken.file("debug/" + heard + "/" + film);
        const auto pictures = pieces_of(shown.disc, ours), other = pieces_of(spoken.disc, theirs);
        std::vector<Piece> sounds;
        std::copy_if(other.begin(), other.end(), std::back_inserter(sounds), [](const Piece &p) { return p.sound; });
        require(std::ranges::count(pictures, true, &Piece::sound) == static_cast<std::ptrdiff_t>(sounds.size()));
        auto header = load(shown.disc, {ours.sector, sector_size});
        put(header, 28, number(load(spoken.disc, {theirs.sector, sector_size}), 28)); // the length of the sound
        put(us.table, us.entries.at(path) + 4, end_ - us.archive.sector);
        put(us.table, us.entries.at(path) + 8, ours.size);
        replaced_.insert(path);
        const auto add = [&](DiscImage *disc, unsigned sector, unsigned count, Bytes memory = {}) {
            require(end_ <= 0x7fffffff - count);
            files_.emplace(end_, Source{disc, sector, count, std::move(memory)});
            end_ += count;
        };
        add(nullptr, 0, 1, std::move(header));
        std::size_t n = 0;
        for (const auto &piece : pictures) {
            if (piece.sound)
                add(&spoken.disc, theirs.sector + sounds[n++].at, piece.count);
            else
                add(&shown.disc, ours.sector + piece.at, piece.count);
        }
    };
    // The opening leads to the title, so it ends with the logo that fits. Its music is the same on both discs. Only the voices are not, up to the one that
    // calls out at the logo, at the same time on both.
    if (const std::string opening = "movie/new_advertise.str"; s.title != s.films)
        dub(opening, s.title, s.films);
    else if (s.title != "us")
        replace(opening, s.title);
    if (s.films != "us") {
        // These two have Japanese writing in the middle of the story, a notice of Specter TV and the words above an example, and no subtitles for it.
        const std::string mixed[] = {"movie/new_scene03.str", "movie/new_scene06.str"};
        for (const auto &film : mixed)
            dub(film, "us", s.films);
        for (const auto &[path, offset] : us.entries) {
            // new_play01 to 06 are the stages that the title shows when nobody presses anything. The game draws its logo over them, which belongs to `title`.
            // In s014a_c some seconds of the motions are others, in all others the sound is the only difference, and film 12 has none.
            // demo/*.str has the voices and the motions of the cutscenes that the game draws itself. The American subtitles are separate files with times
            // in seconds, and they fit.
            const bool film = path.starts_with("debug/us/movie/new_play0") ||
                              (path.starts_with("debug/us/movie/new_scene") && !path.ends_with("scene12.str"));
            const bool cutscene = path.starts_with("debug/us/demo/s");
            if (!(film || cutscene) || !path.ends_with(".str")) continue;
            const auto local = path.substr(us_root.size());
            if (std::find(std::begin(mixed), std::end(mixed), local) == std::end(mixed))
                replace(local, s.films);
        }
        notes_.push_back("Films: " + s.films);
    }

    const auto &lang = s.monkey_text;
    if (lang != "us") {
        const std::string root = "debug/" + lang + "/";
        const auto font = root + "etc/font/seurat_20x20_1ff.apefnt";
        // Only French and British English extend the font. All five atlases match the US one.
        if (pal->entries.contains(font))
            map_file("debug/us/etc/font/seurat_20x20.apefnt", &pal->disc, pal->file(font));
        for (const auto &[path, offset] : us.entries) {
            if (!path.starts_with("debug/us/stage/") || !path.ends_with("/monkeytext.bin.sz") ||
                path == "debug/us/stage/space_k/monkeytext.bin.sz") continue;
            auto local = path.substr(us_root.size());
            local.insert(local.size() - 7, "_" + lang);
            map_file(path, &pal->disc, pal->file(pal->entries.contains(root + local) ? root + local : "debug/uk/" + local));
        }
    }
    if (s.ratchet != "us" || lang != "us") {
        const std::string room = "stage/space_k/monkeytext.bin.sz", book = "etc/monkeybook/monkeytext.bin.sz";
        const auto room_for = [](const std::string &language) {
            return "debug/" + language + "/stage/space_k/monkeytext_" + language + ".bin.sz";
        };
        if (s.ratchet != "us" && lang != "us") {
            map_file("debug/us/" + room, &pal->disc, pal->file(room_for(lang)));
            replace(book, lang);
        } else {
            // US text with a regional model, or European text with the original US model.
            // The American disc has nothing about the Japanese model, and the Japanese one nothing in English: this note is our own.
            std::string name = "Ape Ratchet", note = "A guest from another game.";
            if (s.ratchet != "jp") {
                auto &src = lang == "us" ? *pal : us;
                const auto labels = unpack(load(src.disc, src.file(lang == "us" ? room_for("uk") : "debug/us/" + room)));
                name = text_of(labels, "ape_name527");
                note = text_of(labels, "ape_note527");
            }
            for (const auto &path : {room, book}) {
                if (path == room && lang != "us") continue; // US room already names SAL-3000
                auto &src = lang == "us" ? us : *pal;
                auto packed = renamed(unpack(load(src.disc, src.file("debug/" + lang + "/" + path))), name, note);
                const auto size = static_cast<unsigned>(packed.size());
                map_file("debug/us/" + path, nullptr, {0, size}, std::move(packed));
            }
        }
    }

    if (s.voices != "us") {
        // The sample offsets in an HD bank belong to the matching BD. Keep each pair together.
        for (const auto &[path, offset] : us.entries) {
            constexpr std::string_view prefix = "debug/us/sound/se/";
            if (!path.starts_with(prefix) || !path.ends_with(".hd")) continue;
            const auto bank = path.substr(prefix.size(), path.size() - prefix.size() - 3);
            if (bank == "pcvoice_boy" || bank == "pcvoice_girl" || bank == "boy_girl_select" ||
                (bank.starts_with("p_") && bank.find("_voice_") != bank.npos) ||
                bank.starts_with("boss_") || bank.starts_with("specter") || bank == "cinema" || bank == "sce_call") {
                for (const auto *suffix : {".hd", ".bd"})
                    replace("sound/se/" + bank + suffix, s.voices);
            }
        }
        replace("etc/publogo/publogo.pck.sz", s.voices); // the name of the publisher, which a voice reads out at the start (sce_call)
        notes_.push_back("Character voice banks: " + s.voices);
    }
    if (s.dialogue != "us") {
        // The phone, conversations, Aki after a stage, the bosses, Mesal Gear, and two songs: that of Monkey Pink's stage, and one from the shop. The European
        // disc has Mesal Gear outside of stream.bin, in English alone, so it stays American there. What is left out is thema30s, the song of the title.
        constexpr std::string_view spoken[] = {"phone", "c_", "result_", "D_S", "goliac_", "mgs_", "mgm_d11_", "pink_song", "sayaka_song"};
        const bool japanese = s.dialogue == "jp";
        std::optional<Index> nested;
        if (!japanese)
            nested.emplace(pal->disc, pal->file("debug/" + s.dialogue + "/sound/stream.bin"), sound_indices.at(s.dialogue));
        auto &src = japanese ? *jp : *nested;
        for (const auto &[path, offset] : src.entries) {
            const std::string_view root = japanese ? "debug/jp/sound/stream/" : "stream/";
            if (!path.starts_with(root)) continue;
            const auto leaf = path.substr(root.size());
            if (std::any_of(std::begin(spoken), std::end(spoken), [&](std::string_view start) { return leaf.starts_with(start); }))
                map_file("debug/us/sound/stream/" + leaf, &src.disc, src.file(path));
        }
    }
    if (s.title != "us") {
        // The logo stands with English words in one container, both in the title and over the videos that it shows when nobody presses anything. So only this
        // picture changes: it has the same size, kind and place on both discs. How the logo of the title moves is in the program (move_logo in main.cpp).
        const auto logo = [&](const std::string &container, unsigned at) {
            constexpr unsigned file_header = 16, format = 40; // format: the first bytes with kind, size and number of colours
            auto ours = unpack(load(base, us.file(std::string(us_root) + container)));
            const auto theirs = unpack(load(jp->disc, jp->file("debug/jp/" + container)));
            require(ours.size() == theirs.size() && number(ours, at) == 0x324D4954); // TIM2
            const auto size = file_header + number(ours, at + file_header);
            require(size > format && size <= ours.size() - at && std::equal(ours.begin() + at, ours.begin() + at + format, theirs.begin() + at));
            std::copy_n(theirs.begin() + at, size, ours.begin() + at);
            auto packed = pack(ours);
            const auto length = static_cast<unsigned>(packed.size());
            map_file(std::string(us_root) + container, nullptr, {0, length}, std::move(packed));
        };
        logo("etc/title/ui_title.pck.sz", 0x12750);
        logo("etc/advertise/ui.pck.sz", 0x10F0);
        replace("sound/stream/thema30s.x", s.title);
        notes_.push_back("Title: " + s.title);
    }
    patches_.emplace(std::uint64_t(us.archive.sector) * sector_size, std::move(us.table));
    notes_.push_back("Regional files: slot 527 " + s.ratchet + ", Japanese costumes " + (s.jp_costumes ? "on" : "off") + ", monkey text " + lang + ", dialogue " + s.dialogue +
                     ", tape 30 " + s.tape30 + " (" + std::to_string(files_.size()) + " files)");
}

void RegionalDisc::tell_choices() const
{
    for (const std::string &note : notes_)
        tell("%s", note.c_str());
}

// Into the log: what each mod gets from the Japanese disc, or why it gets nothing. `names` are those on that disc, and `disc` those on the one in the game.
static void tell_what_comes(const mods::List &list, const mods::NamesOnDisc &names, const mods::NamesOnDisc &disc)
{
    for (std::size_t i = 0; i < list.on.size(); i++) {
        const mods::Mod &mod = list.on[i];
        if (!mod.from_disc)
            continue;
        const char *const id = mod.id.c_str(), *const what = mod.from_disc->what.c_str();
        const mods::DiscState state = mod.from_disc->disc.state;
        if (state == mods::DiscState::here)
            tell("Mod %s: files from the Japanese disc: %zu (%s)", id, mods::from_disc_for(list, i, names, disc).size(), what);
        else if (state == mods::DiscState::own)
            tell("Mod %s: the Japanese disc is the one in the game, so nothing is added (%s)", id, what);
        else
            tell("Mod %s: no files from the Japanese disc (%s). %s%s", id, what, mods::why_not_there(mod.from_disc->disc).c_str(),
                 state == mods::DiscState::none ? " Its place is jp_disc in ae3-port.ini." : "");
    }
}

void RegionalDisc::add_files_of_mods(const mods::List &list, JapaneseDisc *japanese_disc)
{
    const auto wants_disc = [](const mods::Mod &mod) { return mod.from_disc && mod.from_disc->disc.state == mods::DiscState::here; };
    if (std::none_of(list.on.begin(), list.on.end(), [&](const mods::Mod &mod) { return mod.has_files || wants_disc(mod); })) {
        tell_what_comes(list, {}, {});
        return;
    }
    constexpr const char *unknown = "The files of mods are left out, because the archive of this disc is not as expected";
    std::optional<Index> index;
    mods::NamesOnDisc names;
    try {
        index.emplace(base_, base_.find("DATA.BIN").value_or(File{}), std::nullopt);
        for (const auto &[path, place] : index->entries)
            names.add(path);
    } catch (const std::exception &) {
        tell("%s", unknown);
        return;
    }
    const auto sizes_in = [&](const std::string &folder) { // nothing of a second disc lies in a folder for which somebody asks this
        std::map<std::string, std::uint64_t> sizes;
        for (auto at = index->entries.lower_bound(folder); at != index->entries.end() && at->first.starts_with(folder); ++at) {
            if (at->first.find('/', folder.size()) != std::string::npos)
                continue;
            const File file = index->file(at->first);
            Bytes begin(sector_size);
            sizes[at->first] = at->first.ends_with(".sz") && base_.read(file.sector, 1, begin.data()) ? number(begin, 0) : file.size;
        }
        return sizes;
    };
    try {
        SecondDisc second;
        const mods::NamesOnDisc *its_names = nullptr;
        if (japanese_disc && std::any_of(list.on.begin(), list.on.end(), wants_disc)) {
            japan_ = japanese_disc->image();
            its_names = &japanese_disc->names();
            second = {japan_.get(), [&](const std::string &path) { return japanese_disc->file(path); }};
        }
        std::vector<std::string> remarks;
        auto files = mods::files_of(list, names, remarks, its_names);
        for (const std::string &remark : remarks)
            tell("%s", remark.c_str());
        of_mods_ = std::make_unique<FilesOfMods>(std::move(files), list, end_, sizes_in, second);
        tell_what_comes(list, its_names ? *its_names : mods::NamesOnDisc(), names);
        if (of_mods_->end() == end_) { // there is not a single file
            of_mods_.reset();
            return;
        }
    } catch (const NoSecondDisc &) { // from require(), whose sentence is for those who use a second one
        tell("%s", unknown);
        return;
    } catch (const std::exception &problem) {
        tell("The files of mods are left out: %s", problem.what());
        return;
    }
    std::string both;
    std::size_t count = 0;
    constexpr std::size_t named = 10;
    for (const std::string &path : replaced_)
        if (of_mods_->has(path) && ++count <= named)
            both += (both.empty() ? "" : ", ") + path;
    if (count > named)
        both += " and " + std::to_string(count - named) + " more";
    if (count)
        tell("Files of mods lie over these that the settings take from the second disc: %s", both.c_str());
}

bool RegionalDisc::has_file(const std::string &path)
{
    if (of_mods_ && of_mods_->has_ready(path))
        return true;
    if (!names_) {
        names_.emplace();
        try {
            const Index index(base_, base_.find("DATA.BIN").value_or(File{}), std::nullopt);
            for (const auto &[name, place] : index.entries)
                names_->insert(name);
        } catch (const std::exception &) { // nobody knows the archive of this disc
        }
    }
    return names_->contains(path);
}

void RegionalDisc::wait_until_it_is_back(const std::function<bool()> &given_up)
{
    for (DiscImage *const image : {&base_, europe_.get(), japan_.get()})
        if (image)
            image->wait_until_it_is_back(given_up);
    if (of_mods_)
        of_mods_->wait_until_it_is_back(given_up);
}

bool RegionalDisc::read(std::uint32_t sector, std::uint32_t count, std::uint8_t *to)
{
    if (of_mods_ && std::uint64_t(sector) + count > end_) {
        if (!count || count > 16384 || std::uint64_t(sector) + count > of_mods_->end()) return false;
        if (sector < end_) {
            const auto n = end_ - sector;
            if (!read(sector, n, to)) return false;
            sector += n;
            count -= n;
            to += n * sector_size;
        }
        of_mods_->read(sector, count, to);
        return true;
    }
    if (patches_.empty()) return base_.read(sector, count, to);
    if (!count || count > 16384 || std::uint64_t(sector) + count > end_) return false;
    if (sector < base_.sectors()) {
        const auto n = std::min(count, base_.sectors() - sector);
        if (!base_.read(sector, n, to)) return false;
        const auto first = std::uint64_t(sector) * sector_size, last = first + n * sector_size;
        auto it = patches_.upper_bound(first);
        if (it != patches_.begin()) --it;
        for (; it != patches_.end() && it->first < last; ++it) {
            const auto &[at, data] = *it;
            const auto begin = std::max(first, at), stop = std::min(last, at + data.size());
            if (begin < stop) std::memcpy(to + (begin - first), data.data() + (begin - at), stop - begin);
        }
        sector += n;
        count -= n;
        to += n * sector_size;
    }
    while (count) {
        const auto &[at, src] = *std::prev(files_.upper_bound(sector));
        const auto skip = sector - at, n = std::min(count, src.count - skip);
        if (src.disc) {
            if (!src.disc->read(src.start + skip, n, to)) return false;
        } else {
            std::memcpy(to, src.memory.data() + skip * sector_size, n * sector_size);
        }
        sector += n;
        count -= n;
        to += n * sector_size;
    }
    return true;
}

void RegionalDisc::expect(std::uint32_t sector, std::uint32_t count)
{
    if (sector < base_.sectors()) return base_.expect(sector, count);
    if (sector >= end_) {
        if (of_mods_) of_mods_->expect(sector, count);
        return;
    }
    const auto &[at, src] = *std::prev(files_.upper_bound(sector));
    if (src.disc) src.disc->expect(src.start + (sector - at), count);
}

bool choose_again(platform::Settings &settings, const std::string &selection)
{
    platform::Settings then = settings;
    then.jp_costumes = false;
    then.ratchet = then.tape30 = then.dialogue = then.voices = then.monkey_text = then.films = then.title = "us";
    if (!selection.empty()) {
        std::vector<std::string> parts(1);
        for (const char c : selection)
            c == '/' ? parts.emplace_back() : parts.back() += c;
        if (parts.size() < 4 || parts.size() > 7)
            return false;
        constexpr std::string_view costumes = "+jp";
        if (parts[0].ends_with(costumes))
            then.jp_costumes = true, parts[0].resize(parts[0].size() - costumes.size());
        const auto known = [](const std::string &region, bool languages, bool japanese_too) {
            return region == "us" || (region == "jp" ? japanese_too : region == "uk" || (languages && sound_indices.contains(region)));
        };
        if (!known(parts[0], false, true) || (parts[1] != "us" && parts[1] != "jp") || !known(parts[2], true, true) || !known(parts[3], true, false) ||
            (parts.size() >= 5 && !known(parts[4], true, true)) ||
            (parts.size() >= 6 && parts[5] != "us" && parts[5] != "jp") || (parts.size() == 7 && parts[6] != "us" && parts[6] != "jp"))
            return false;
        then.ratchet = parts[0], then.tape30 = parts[1], then.dialogue = parts[2], then.monkey_text = parts[3];
        if (parts.size() >= 5)
            then.voices = parts[4];
        if (parts.size() >= 6)
            then.films = parts[5];
        if (parts.size() == 7)
            then.title = parts[6];
    }
    settings = then;
    return true;
}

} // namespace ae3
