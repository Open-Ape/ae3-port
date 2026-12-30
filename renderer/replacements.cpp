#include "replacements.h"

#include "bytes.h"
#include "texture_sum.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace renderer {
namespace {

constexpr std::pair<Format, std::string_view> words[] = {{Format::P8, "t8"}, {Format::P4, "t4"}, {Format::C32, "c32"}};

template <class T>
bool read(std::string_view text, T& to, int base) { // all of it, without a sign
    const auto [end, problem] = std::from_chars(text.data(), text.data() + text.size(), to, base);
    return !text.empty() && problem == std::errc() && end == text.data() + text.size();
}

constexpr std::uint64_t a_second = 60; // fields
constexpr std::uint64_t megabyte = 1u << 20;

struct Hash {
    std::size_t operator()(const TextureName& name) const { // the sum is one already
        return static_cast<std::size_t>(name.sum[0] ^ std::uint64_t{name.width} << 40 ^ std::uint64_t{name.height} << 20 ^ std::uint64_t(name.format));
    }
};
[[nodiscard]] TextureName without_palette(TextureName name) { return name.palette = 0, name; }

[[nodiscard]] std::string digits(std::uint64_t number) {
    char text[20];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(number));
    return text;
}

// What a PNG file says of itself if save() has made it: its name, the sum of its points, and the palette if it has one that is not in the name.
struct Words {
    std::string name, sum, palette;
    explicit Words(const std::string& text) { std::istringstream(text) >> name >> sum >> palette; }
};
[[nodiscard]] std::string sum_of_points(std::span<const std::uint8_t> points) {
    const auto sum = texture_sum(points);
    return digits(sum[0]) + digits(sum[1]);
}
// Whether the picture is just what the game has: nobody has changed the file, nor given it the name of another texture.
[[nodiscard]] bool as_written(const FilePicture& picture, const TextureName& name) {
    const Words saved(picture.words);
    return picture.packing == Packing::none && !saved.name.empty() && saved.name == text_of(name) && saved.sum == sum_of_points(picture.data);
}

[[nodiscard]] std::string text_of_path(const std::filesystem::path& path) { // with / on every system
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}

// All files in a folder and in those inside of it, in the order of their paths. A folder that cannot be read has none, and a link to a folder is not followed.
[[nodiscard]] std::vector<std::pair<std::string, std::filesystem::path>> files_in(const std::filesystem::path& folder) {
    std::vector<std::pair<std::string, std::filesystem::path>> files;
    // One folder after the other: the iterator that goes into them by itself ends at the first one that it cannot read, and all behind it would be missing.
    for (std::vector<std::filesystem::path> folders{folder}; !folders.empty();) {
        std::error_code problem, ignored;
        std::filesystem::directory_iterator at(folders.back(), problem);
        folders.pop_back();
        for (; !problem && at != std::filesystem::directory_iterator(); at.increment(problem)) {
            if (at->symlink_status(ignored).type() == std::filesystem::file_type::directory) folders.push_back(at->path());
            if (!at->is_regular_file(ignored)) continue;
            try {
                files.emplace_back(text_of_path(at->path().lexically_relative(folder)), at->path());
            } catch (const std::exception&) { // a name that is no text
            }
        }
    }
    std::ranges::sort(files, {}, &std::pair<std::string, std::filesystem::path>::first);
    return files;
}

[[nodiscard]] bool is_picture(std::string_view path) {
    std::string kind(path.substr(std::max(path.size(), std::size_t{4}) - 4));
    std::ranges::transform(kind, kind.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return kind == ".png" || kind == ".dds";
}

[[nodiscard]] std::string pictures(std::uint64_t count) { return std::to_string(count) + (count == 1 ? " picture" : " pictures"); }

// Another writer may have finished the same PNG since the folder was read. Only publish a complete file, and never replace theirs.
[[nodiscard]] bool publish_png(const std::filesystem::path& file, std::span<const std::uint8_t> data) {
    static std::atomic<std::uint64_t> next{static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count())};
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        const auto part = file.parent_path() / ("open-ape-" + digits(next.fetch_add(1, std::memory_order_relaxed)) + ".part");
#ifdef _WIN32
        const auto output = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (output == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_EXISTS) continue;
            break;
        }
        DWORD written = 0;
        const bool complete = WriteFile(output, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) && written == data.size();
        const bool closed = CloseHandle(output) != 0;
        if (complete && closed && MoveFileW(part.c_str(), file.c_str())) return true;
        const auto error = GetLastError();
        const bool exists = error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS;
        DeleteFileW(part.c_str());
#else
        auto* const output = std::fopen(part.c_str(), "wbx");
        if (!output) {
            if (errno == EEXIST) continue;
            break;
        }
        const bool complete = std::fwrite(data.data(), 1, data.size(), output) == data.size();
        const bool closed = std::fclose(output) == 0;
#if defined(__linux__) && defined(RENAME_NOREPLACE)
        // This works even on a volume without hard links.
        if (complete && closed && ::renameat2(AT_FDCWD, part.c_str(), AT_FDCWD, file.c_str(), RENAME_NOREPLACE) == 0) return true;
#endif
        const bool published = complete && closed && ::link(part.c_str(), file.c_str()) == 0;
        const bool exists = errno == EEXIST;
        ::unlink(part.c_str());
        if (published) return true;
#endif
        std::error_code ignored;
        if (complete && closed && exists && std::filesystem::is_regular_file(file, ignored)) return false;
        break;
    }
    throw std::runtime_error("a file could not be written");
}

} // namespace

std::string text_of(const TextureName& name) {
    const auto word = std::ranges::find(words, name.format, &std::pair<Format, std::string_view>::first);
    auto text = digits(name.sum[0]) + digits(name.sum[1]) + '-' + std::to_string(name.width) + 'x' + std::to_string(name.height) + '-';
    if (word != std::end(words)) text += word->second;
    return name.palette ? text + '-' + digits(name.palette) : text;
}

std::optional<TextureName> texture_name(std::string_view file) {
    constexpr std::uint16_t largest = 4095; // the chip counts the sides of an upload with 12 bits
    std::array<std::string_view, 4> parts;  // sum, size, format, palette
    std::size_t count = 0;
    for (auto rest = file.substr(0, file.find_first_of(" ."));;) {
        if (count == parts.size()) return {};
        const auto end = rest.find('-');
        parts[count++] = rest.substr(0, end);
        if (end == rest.npos) break;
        rest.remove_prefix(end + 1);
    }
    const auto [sum, size, format, palette] = parts;
    const auto by = std::min(size.find('x'), size.size());
    const auto width = size.substr(0, by), height = size.substr(std::min(by + 1, size.size()));
    const auto word = std::ranges::find(words, format, &std::pair<Format, std::string_view>::second);
    TextureName name;
    if (sum.size() != 32 || !read(sum.substr(0, 16), name.sum[0], 16) || !read(sum.substr(16), name.sum[1], 16) || !read(width, name.width, 10) ||
        !read(height, name.height, 10) || !name.width || !name.height || name.width > largest || name.height > largest || word == std::end(words))
        return {};
    name.format = word->first;
    if (count == 4 && (name.format == Format::C32 || palette.size() != 16 || !read(palette, name.palette, 16) || !name.palette)) return {};
    return name;
}

// A picture that a mod has
struct Replacements::Entry {
    std::size_t folder;
    std::string path; // in that folder
    std::filesystem::path file;
    TextureName name;

    // Written by the thread that draws, read by the one that reads files
    std::atomic<std::uint64_t> used{0};  // the last field that had the texture. 0: none has
    std::atomic<std::uint32_t> asked{0}; // for the picture: the strongest alpha that the texture had then. It stays when the picture is there. 0: nobody has asked
    std::atomic<bool> shown{false}, covered{false}; // covered: it would have fitted, but another one for the same texture counts more
    // A reload is a different picture, even in the same field. Only the drawing thread reads or writes this number after publication.
    struct Picture : ReplacementPicture {
        std::uint64_t replay_field = 0;
    };
    // The other way round
    std::atomic<Picture*> picture{nullptr};
    std::atomic<bool> unchanged{false}; // as_written()

    // Only of the thread that reads files
    std::unique_ptr<Picture> kept;
    bool answered = false;
    std::uint64_t needs = 0, not_before = 0; // so many bytes, for which there was no room, and the field in which it is looked for again

    // Written by that thread too, with Parts::report_lock
    std::string problem;
    bool waited = false, only_one_size = false;
};

struct Replacements::Texture {
    TextureName name;             // without a palette
    std::vector<Entry*> pictures; // those that count more come first
    bool examined = false;
    std::array<bool, 256> has{}; // the colours of a palette that it has somewhere
    std::uint32_t strongest = 0; // alpha, of these colours:
    std::uint64_t of_palette = 0;
    std::uint32_t of_expansion = 0;

    // For Options::out
    bool letters = false;
    std::vector<std::uint64_t> palettes; // for which nothing is left to do. None: the texture has no file, also not from an earlier start
    std::uint64_t last_field = 0;
    unsigned fields = 0; // that have had it
};

struct Replacements::Parts {
    explicit Parts(Options o) : options(std::move(o)), remarks(options.folders.size()), counts(options.folders.size()) {}

    Options options;
    std::deque<Entry> entries; // they never move
    std::vector<std::vector<std::string>> remarks; // about the files, for each folder. Nothing changes them after the constructor
    std::vector<std::size_t> counts;               // so many entries has each folder

    // Of the thread that draws
    std::unordered_map<TextureName, Texture, Hash> textures;
    const void* device = nullptr;
    std::size_t files_wanted = 0;

    // Single numbers for both threads. `news` counts up when there is something to do for the one that reads files, and that one sleeps while it stays the same.
    std::atomic<std::uint32_t> news{0}, questions{0}, answers{0}, card_number{0};
    std::atomic<std::uint64_t> field{1}, bytes{0};
    std::atomic<std::uint64_t> wanted_limit{256 * megabyte}, most_bytes{~std::uint64_t{0}}; // most_bytes: less when the card has had no room for more
    [[nodiscard]] std::uint64_t limit() const { return std::min(wanted_limit.load(), most_bytes.load()); }
    std::atomic<std::size_t> pictures_there{0}, writes_left{0};
    std::atomic<bool> ends{false}, stopped{false};
    void tell() { news.fetch_add(1, std::memory_order_release), news.notify_one(); }

    std::mutex lock; // for these two. The thread that draws only tries it, except when there is a new card
    std::shared_ptr<Card> next_card;
    struct Write {
        TextureName name;
        std::string area;
        std::vector<std::uint8_t> upload;
        std::vector<std::uint32_t> palette;
        std::uint64_t palette_sum;
        std::uint32_t strongest;
    };
    std::deque<Write> writes;
    std::atomic<std::size_t> waiting_bytes{0};

    mutable std::mutex report_lock;
    bool card_was_full = false;
    std::uint64_t new_files = 0, new_palettes = 0;
    std::string not_written; // the last file with which that did not work

    // Of the thread that reads files
    std::shared_ptr<Card> card;
    std::uint32_t number_of_card = 0;
    bool card_works = true;
    std::vector<Entry*> there, without_room;
    struct Grave { // a draw can still have hold of a picture that has just gone
        std::uint64_t field;
        std::unique_ptr<Entry::Picture> picture;
    };
    std::vector<Grave> graves;
    std::map<std::string, std::filesystem::path> files; // in Options::out, by the names of the textures
    std::map<std::string, std::set<std::string>> sums;  // of the points of all files that a texture has, or the name of one that does not say it
    std::thread thread; // the last one here, because it uses all the others

    void find_files();
    void find_files_before();
    void exchange_card(const void* new_device, std::shared_ptr<Card> new_card);
    void work();
    void tidy();
    void change_card();
    [[nodiscard]] Entry* next_question();
    void answer(Entry& entry);
    void bury(Entry& entry);
    [[nodiscard]] bool bury_oldest();
    [[nodiscard]] bool has_room(std::uint64_t needed) const;
    [[nodiscard]] bool write_next();
    void write(const Write& what);
    [[nodiscard]] bool save(const std::filesystem::path& folder, const TextureName& name, std::span<const std::uint8_t> points, std::uint64_t palette);
    void name_palette_of_first(const TextureName& texture);
};

Replacements::Replacements(Options options) : parts_(std::make_unique<Parts>(std::move(options))) {
    parts_->find_files();
    parts_->find_files_before();
    if (!parts_->entries.empty() || !parts_->options.out.empty()) parts_->thread = std::thread([this] { parts_->work(); });
}
Replacements::~Replacements() { finish(); }
void Replacements::finish() {
    if (!parts_->thread.joinable()) return;
    parts_->ends = true;
    parts_->tell();
    parts_->thread.join();
}

void Replacements::Parts::find_files() {
    for (std::size_t folder = 0; folder < options.folders.size(); ++folder) {
        auto& remark = remarks[folder];
        std::unordered_map<TextureName, const Entry*, Hash> names;
        for (const auto& [path, file] : files_in(options.folders[folder])) {
            if (!is_picture(path)) continue;
            const auto name = texture_name(std::string_view(path).substr(path.rfind('/') + 1));
            if (!name) {
                remark.push_back(path + " has not the name of a texture, so nobody can know which one it is for");
                continue;
            }
            if (const auto before = names.find(*name); before != names.end()) {
                remark.push_back(path + " has the same name as " + before->second->path + ", and that one counts");
                continue;
            }
            auto& entry = entries.emplace_back();
            entry.folder = folder, entry.path = path, entry.file = file, entry.name = *name;
            names[*name] = &entry;
            textures[without_palette(*name)].pictures.push_back(&entry);
            ++counts[folder];
        }
    }
    for (auto& [name, texture] : textures) {
        texture.name = name;
        std::ranges::stable_sort(texture.pictures, {}, [](const Entry* e) { return std::pair(e->folder, e->name.palette == 0); });
    }
}

void Replacements::Parts::find_files_before() {
    if (options.out.empty()) return;
    for (const auto& [path, file] : files_in(options.out)) {
        const auto name = texture_name(std::string_view(path).substr(path.rfind('/') + 1));
        if (!name || !is_picture(path)) continue;
        if (!files.emplace(text_of(*name), file).second) continue;
        auto& texture = textures[without_palette(*name)];
        texture.name = without_palette(*name);
        texture.palettes.push_back(name->palette);
    }
}

// The thread that draws

void Replacements::use(const void* device, std::shared_ptr<Card> card, std::uint64_t limit) {
    set_limit(limit);
    if (device != parts_->device) parts_->exchange_card(device, std::move(card));
}

void Replacements::let_go() {
    if (parts_->device) parts_->exchange_card(nullptr, nullptr);
}

void Replacements::Parts::exchange_card(const void* new_device, std::shared_ptr<Card> new_card) {
    device = new_device;
    {
        const std::lock_guard hold(lock);
        next_card = std::move(new_card);
        card_number.fetch_add(1); // what was made for the one before cannot be drawn any more
    }
    tell();
}

void Replacements::set_limit(std::uint64_t bytes) { parts_->wanted_limit = bytes, parts_->tell(); }

bool Replacements::give_way() {
    constexpr std::uint64_t too_little = 32 * megabyte;
    const auto half = parts_->bytes / 2;
    if (half < too_little) return false;
    parts_->most_bytes = half;
    parts_->tell();
    return true;
}

void Replacements::field_ends() {
    // In the strongest order, like everything about Entry::picture: whoever sees the new number knows that what this thread has read before is read.
    if (parts_->field.fetch_add(1) % a_second == 0) parts_->tell(); // for tidy()
}

bool Replacements::has_picture(const TextureName& name) const {
    const auto found = parts_->textures.find(without_palette(name));
    return found != parts_->textures.end() && !found->second.pictures.empty();
}

Replacements::Texture* Replacements::texture(const TextureName& name, std::span<const std::uint8_t> upload) {
    const auto wanted = without_palette(name);
    auto known = parts_->textures.find(wanted);
    if (known == parts_->textures.end()) {
        if (parts_->options.out.empty()) return nullptr;
        known = parts_->textures.try_emplace(wanted).first;
        known->second.name = wanted;
    }
    auto& t = known->second;
    if (t.examined) return &t;
    t.examined = true;
    if (name.format == Format::C32) {
        std::uint8_t highest = 0;
        for (std::size_t i = 3; i < upload.size(); i += 4) highest = std::max(highest, upload[i]);
        t.strongest = std::max<std::uint32_t>(highest, 128);
        return &t;
    }
    std::array<bool, 256> bytes{};
    for (const auto byte : upload) bytes[byte] = true;
    if (name.format == Format::P8) t.has = bytes;
    else for (std::size_t i = 0; i < 256; ++i) if (bytes[i]) t.has[i & 15] = t.has[i >> 4] = true;
    // The sheet with the letters of the game's texts, which it puts together anew for each sentence (src/game/text/font_cache.cpp of the decompilation): no other
    // texture has nothing but these two numbers. Nobody can use a picture of a sentence.
    t.letters = name.format == Format::P8 && name.width == 512 && name.height == 512 && std::ranges::count(t.has, true) - t.has[0] - t.has[7] == 0;
    return &t;
}

std::uint32_t Replacements::strongest_alpha(Texture& t, const Colours& colours) {
    if (colours.palette.empty() || (t.strongest && t.of_palette == colours.sum && t.of_expansion == colours.expansion)) return std::max(t.strongest, 128u);
    t.strongest = 128, t.of_palette = colours.sum, t.of_expansion = colours.expansion;
    for (std::size_t i = 0; i < colours.palette.size(); ++i)
        if (t.has[i]) t.strongest = std::max(t.strongest, colours.palette[i] >> 24);
    return t.strongest;
}

const ReplacementPicture* Replacements::figure(const TextureName& name, std::uint32_t strongest, bool may_request) {
    // Leave the list of used indices for texture() to fill from a real upload.
    const auto found = parts_->textures.find(without_palette(name));
    if (found == parts_->textures.end()) return nullptr;
    const Colours colours{{}, name.palette, 0};
    return may_request ? find(found->second, colours, strongest) : shown(found->second, colours);
}

const ReplacementPicture* Replacements::find(Texture& t, const Colours& colours) {
    return find(t, colours, 0);
}

const ReplacementPicture* Replacements::find(Texture& t, const Colours& colours, std::uint32_t known_alpha) {
    if (parts_->stopped) return nullptr;
    const auto field = parts_->field.load(std::memory_order_relaxed);
    Entry* counts = nullptr;
    std::optional<std::size_t> as_the_game_has_it; // a folder that has the texture as it is with these colours. It leaves it to those that count less
    for (Entry* const e : t.pictures) {
        if (e->name.palette && e->name.palette != colours.sum) continue;
        if (counts || as_the_game_has_it == e->folder) {
            if (!e->covered.load(std::memory_order_relaxed)) e->covered = true;
            continue;
        }
        e->used.store(field, std::memory_order_relaxed);
        if (e->unchanged.load(std::memory_order_relaxed)) as_the_game_has_it = e->folder;
        else counts = e;
    }
    if (!counts) return nullptr;
    auto* const picture = counts->picture.load();
    if (picture && picture->card == parts_->card_number.load(std::memory_order_relaxed)) {
        picture->replay_field = field + 1;
        if (!counts->shown.load(std::memory_order_relaxed)) counts->shown = true;
        return picture;
    }
    if (!counts->asked.load(std::memory_order_acquire)) {
        counts->asked.store(known_alpha ? known_alpha : strongest_alpha(t, colours), std::memory_order_release);
        parts_->questions.fetch_add(1, std::memory_order_relaxed);
        parts_->tell();
    }
    return nullptr;
}

const ReplacementPicture* Replacements::shown(const Texture& t, const Colours& colours) const {
    if (parts_->stopped) return nullptr;
    std::optional<std::size_t> unchanged;
    for (const auto* e : t.pictures) {
        if ((e->name.palette && e->name.palette != colours.sum) || unchanged == e->folder) continue;
        if (e->unchanged.load(std::memory_order_relaxed)) {
            unchanged = e->folder;
            continue;
        }
        const auto* picture = e->picture.load();
        if (!picture || picture->replay_field != parts_->field.load(std::memory_order_relaxed)) return nullptr;
        return picture->card == parts_->card_number.load(std::memory_order_relaxed) ? picture : nullptr;
    }
    return nullptr;
}

bool Replacements::wants(Texture& t, std::uint64_t palette) {
    constexpr unsigned short_time = 8;
    constexpr std::size_t most_palettes = 32, most_files = 20000; // the first for one texture: many look the same, and write() looks at that. The second in one start
    if (parts_->options.out.empty() || parts_->stopped || t.letters || t.palettes.size() >= most_palettes || std::ranges::find(t.palettes, palette) != t.palettes.end()) return false;
    // The pictures of a film are textures of 32-bit colours, and each is there for a few fields.
    if (t.name.format == Format::C32) {
        const auto now = parts_->field.load(std::memory_order_relaxed);
        if (std::exchange(t.last_field, now) != now) ++t.fields;
        if (t.fields <= short_time) return false;
    }
    return parts_->files_wanted < most_files;
}

void Replacements::write_out(Texture& t, const Colours& colours, std::span<const std::uint8_t> upload) {
    constexpr std::size_t most_waiting = 64 * megabyte;
    const auto bits = t.name.format == Format::C32 ? 32u : t.name.format == Format::P8 ? 8u : 4u;
    if (upload.size() != std::size_t{t.name.width} * t.name.height * bits / 8 || (bits != 32 && colours.palette.size() < std::size_t{1} << bits)) return;
    if (parts_->waiting_bytes.load(std::memory_order_relaxed) > most_waiting) return; // with a later use then
    Parts::Write what{t.name, {}, {upload.begin(), upload.end()}, {colours.palette.begin(), colours.palette.end()}, colours.sum, strongest_alpha(t, colours)};
    if (!t.palettes.empty()) what.name.palette = colours.sum;
    if (parts_->options.area) what.area = parts_->options.area();
    if (what.area.find_first_of("./\\:") != what.area.npos) what.area.clear(); // one folder, and none above
    {
        const std::unique_lock hold(parts_->lock, std::try_to_lock);
        if (!hold) return;
        parts_->waiting_bytes += what.upload.size();
        parts_->writes.push_back(std::move(what));
        ++parts_->writes_left;
    }
    t.palettes.push_back(colours.sum), ++parts_->files_wanted;
    parts_->tell();
}

// The thread that reads and writes files

void Replacements::Parts::work() try {
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); // the game comes first. Nobody ever waits for this thread
#endif
    while (true) {
        const auto seen = news.load(std::memory_order_acquire); // before `ends`: whoever has the last number here also sees that it is the end
        if (ends) break;
        if (number_of_card != card_number.load(std::memory_order_acquire)) change_card();
        tidy();
        if (auto* const entry = next_question()) answer(*entry);
        else if (!write_next()) news.wait(seen, std::memory_order_acquire);
    }
    while (write_next()) {}
    for (Entry* e : there) e->picture = nullptr;
} catch (const std::exception&) {
    // Even recording a failed request can run out of memory. Keep outstanding pictures alive until the last draw is done.
    stopped = true;
}

void Replacements::Parts::change_card() {
    {
        const std::lock_guard hold(lock);
        card = std::exchange(next_card, nullptr), number_of_card = card_number;
    }
    card_works = card != nullptr;
    while (!there.empty()) bury(*there.back());
    for (Grave& g : graves) g.picture->on_card.reset(); // no draw uses one with an old number, and its memory may be what the new card lacks
}

void Replacements::Parts::bury(Entry& e) {
    std::erase(there, &e);
    e.picture = nullptr;
    bytes -= e.kept->bytes, --pictures_there;
    graves.emplace_back(field.load(), std::move(e.kept)); // allocate before taking the picture from the entry
    e.answered = false;
    e.asked = 0; // the next use asks again
}

bool Replacements::Parts::bury_oldest() {
    const auto oldest = std::ranges::min_element(there, {}, [](const Entry* e) { return e->used.load(std::memory_order_relaxed); });
    if (oldest == there.end()) return false;
    bury(**oldest);
    return true;
}

// Whether it has when those have gone that nobody has used for a second
bool Replacements::Parts::has_room(std::uint64_t needed) const {
    std::uint64_t stays = 0;
    for (const Entry* e : there)
        if (e->used + a_second > field) stays += e->kept->bytes;
    return stays + needed <= limit();
}

void Replacements::Parts::tidy() {
    const auto now = field.load();
    std::erase_if(graves, [&](const Grave& g) { return g.field + 2 <= now; });
    while (bytes > limit() && bury_oldest()) {} // the limit is lower than it was
    std::erase_if(without_room, [&](Entry* e) {
        const bool in_use = e->used + a_second > now;
        if (in_use && (now < e->not_before || !has_room(e->needs))) return false;
        e->answered = false;
        if (in_use) ++questions;
        else e->asked = 0;
        return true;
    });
}

// The one that was used last: it is on the screen now.
Replacements::Entry* Replacements::Parts::next_question() {
    if (!card_works) return nullptr;
    Entry* best = nullptr;
    std::uint64_t best_use = 0;
    for (Entry& e : entries) {
        if (e.answered || !e.asked.load(std::memory_order_acquire)) continue;
        const auto use = e.used.load(std::memory_order_relaxed);
        if (use + 2 * a_second < field) { // it is gone again
            e.asked = 0, ++answers;
            continue;
        }
        if (!best || use > best_use) best = &e, best_use = use;
    }
    return best;
}

void Replacements::Parts::answer(Entry& e) {
    struct NoRoom {};
    const auto strongest = e.asked.load(std::memory_order_acquire);
    const auto says = [&](const std::string& problem) {
        const std::lock_guard hold(report_lock);
        e.problem = problem;
    };
    const auto waits = [&](bool card_is_full) {
        without_room.push_back(&e);
        e.not_before = field + a_second;
        if (card_is_full) most_bytes = std::max(bytes.load(), 16 * megabyte);
        const std::lock_guard hold(report_lock);
        e.waited = true;
        if (card_is_full) card_was_full = true;
    };
    e.answered = true;
    try {
        auto picture = read_picture(e.file, e.name.width, e.name.height, [&](std::uint64_t needed) {
            const auto most = limit();
            if (needed > most)
                throw std::runtime_error("needs " + std::to_string(needed / megabyte + 1) + " MB, and all pictures together may have " + std::to_string(most / megabyte));
            e.needs = needed;
            if (!has_room(needed)) throw NoRoom();
            while (bytes + needed > limit() && bury_oldest()) {}
        });
        if (as_written(picture, e.name)) {
            e.unchanged = true;
        } else {
            auto made = std::make_unique<Entry::Picture>();
            if (picture.packing == Packing::none) { // with the console's alpha: then a draw shows the same as with a texture that has it, also far away
                std::array<std::uint8_t, 256> alphas;
                for (std::uint32_t i = 0; i < 256; ++i) alphas[i] = static_cast<std::uint8_t>(alpha_on_the_console(i, strongest));
                for (std::size_t i = 3; i < picture.data.size(); i += 4) picture.data[i] = alphas[picture.data[i]];
                picture.lowest_alpha = alphas[picture.lowest_alpha], picture.highest_alpha = alphas[picture.highest_alpha], made->full = strongest;
                make_smaller(picture, sizes_for(picture.factor));
            }
            made->factor = picture.factor, made->sizes = picture.sizes;
            made->lowest_alpha = picture.lowest_alpha, made->highest_alpha = picture.highest_alpha;
            made->bytes = picture.data.size(), made->card = number_of_card;
            if (card) made->on_card = card->make(picture);
            else made->here = std::move(picture);
            if (made->factor > 1 && made->sizes == 1) {
                const std::lock_guard hold(report_lock);
                e.only_one_size = true;
            }
            bytes += made->bytes, ++pictures_there;
            e.kept = std::move(made);
            there.push_back(&e);
            e.picture = e.kept.get();
        }
    } catch (const NoRoom&) {
        waits(false);
    } catch (const CardIsFull&) {
        waits(true);
    } catch (const CardIsGone&) { // another one will come
        e.answered = card_works = false;
        return;
    } catch (const std::bad_alloc&) {
        says("needs more memory than there is");
    } catch (const std::exception& problem) {
        says(problem.what());
    }
    ++answers;
}

bool Replacements::Parts::write_next() {
    Write what;
    {
        const std::lock_guard hold(lock);
        if (writes.empty()) return false;
        what = std::move(writes.front());
        writes.pop_front();
        waiting_bytes -= what.upload.size();
    }
    try {
        write(what);
    } catch (const std::exception&) { // the system's own words could have the player's folders in them, and logs are shown to others
        const std::lock_guard hold(report_lock);
        not_written = text_of(what.name) + ".png";
    }
    --writes_left;
    return true;
}

void Replacements::Parts::write(const Write& what) {
    constexpr std::size_t most_files = 9; // for one texture. One with more palettes glows or fades, and nobody paints all of that
    const auto count = std::size_t{what.name.width} * what.name.height;
    std::vector<std::uint8_t> points(count * 4);
    for (std::size_t i = 0; i < count; ++i) {
        const auto colour = what.name.format == Format::C32  ? load<std::uint32_t>(what.upload.data() + i * 4)
                            : what.name.format == Format::P8 ? what.palette[what.upload[i]]
                                                             : what.palette[what.upload[i / 2] >> i % 2 * 4 & 15];
        store(points.data() + i * 4, (colour & 0xFFFFFF) | alpha_in_a_file(colour >> 24, what.strongest) << 24);
    }
    // Often another palette only differs in colours that the texture does not have. One file is enough for all that look the same.
    const auto texture = without_palette(what.name);
    const auto name = text_of(texture);
    const auto [known, is_new] = sums.try_emplace(name);
    for (auto file = files.lower_bound(name); is_new && file != files.end() && file->first.starts_with(name); ++file) {
        const auto sum = Words(words_in(file->second)).sum;
        known->second.insert(sum.empty() ? file->first : sum); // without one somebody has made it anew, and it counts as one more look
    }
    // If that is the one for all colours, nobody can tell which ones it was made from. With a file for just these beside it, their picture would not be seen any more.
    if (known->second.contains(name) || known->second.size() >= most_files || !known->second.insert(sum_of_points(points)).second) return;

    if (save(what.area.empty() ? options.out : options.out / what.area, what.name, points, what.palette_sum)) {
        const std::lock_guard hold(report_lock);
        ++new_files;
        new_palettes += what.name.palette != 0;
    }
    if (what.name.palette) name_palette_of_first(texture);
}

// `palette`: which one it has, for its words. False: there is such a file already. That one stays as it is, because somebody may have painted on it.
bool Replacements::Parts::save(const std::filesystem::path& folder, const TextureName& name, std::span<const std::uint8_t> points, std::uint64_t palette) {
    const auto text = text_of(name);
    const auto file = folder / (text + ".png");
    std::error_code ignored;
    if (files.contains(text) || std::filesystem::is_regular_file(file, ignored)) return false;
    const auto bytes_of_file = packed_png(name.width, name.height, points, text + ' ' + sum_of_points(points) + (palette && !name.palette ? ' ' + digits(palette) : ""));
    std::filesystem::create_directories(folder, ignored); // without it the next step fails
    if (!publish_png(file, bytes_of_file)) return false;
    files[text] = file;
    return true;
}

// The first file of a texture has no palette in its name, so a picture made from it stands for the texture whatever its colours are. When it comes with others, that is
// wrong: something that goes from green to red would stay green. So that file gets its palette into its name too, unless somebody has painted on it by now.
void Replacements::Parts::name_palette_of_first(const TextureName& texture) {
    const auto first = files.find(text_of(texture));
    if (first == files.end()) return;
    try {
        const auto picture = read_picture(first->second, texture.width, texture.height);
        auto name = texture;
        if (!as_written(picture, texture) || !read(Words(picture.words).palette, name.palette, 16) || !name.palette) return;
        const auto folder = first->second.parent_path();
        // It can be there from an earlier try, when another program had the first one open, so that this could not go. But if somebody has painted on it, both stay.
        if (!save(folder, name, picture.data, 0) && !as_written(read_picture(folder / (text_of(name) + ".png"), name.width, name.height), name)) return;
        std::filesystem::remove(first->second);
        files.erase(first);
    } catch (const std::exception&) { // it is none of ours any more, or a program for pictures holds it
    }
}

// Any thread

std::vector<std::vector<std::string>> Replacements::report() const {
    constexpr std::size_t most_lines = 40;
    const auto& p = *parts_;
    struct Sums {
        std::uint64_t shown = 0, met = 0, covered = 0, unchanged = 0, late = 0, waited = 0, only_one_size = 0;
        std::vector<std::string> problems;
    };
    std::vector<Sums> sums(p.options.folders.size());
    const std::lock_guard hold(p.report_lock);
    for (const Entry& e : p.entries) {
        auto& s = sums[e.folder];
        const bool met = e.used != 0;
        s.shown += e.shown, s.met += met, s.covered += !met && e.covered, s.unchanged += e.unchanged, s.waited += e.waited, s.only_one_size += e.only_one_size;
        s.late += met && !e.shown && !e.unchanged && !e.waited && e.problem.empty(); // all other reasons have a line of their own
        if (!e.problem.empty()) s.problems.push_back(e.path + ' ' + e.problem);
    }
    std::vector<std::vector<std::string>> all;
    for (std::size_t i = 0; i < sums.size(); ++i) {
        const auto& s = sums[i];
        auto& lines = all.emplace_back();
        lines.push_back(std::to_string(s.shown) + " of " + pictures(p.counts[i]) + (p.counts[i] == 1 ? " was used" : " were used"));
        if (const auto rest = p.counts[i] - s.met - s.covered)
            lines.push_back((rest == 1 ? "the texture of " : "the textures of ") + pictures(rest) + " did not come up");
        if (s.covered)
            lines.push_back(pictures(s.covered) + (s.covered == 1 ? " was not shown, because another one for the same texture counts more"
                                                                   : " were not shown, because others for the same textures count more"));
        if (s.unchanged)
            lines.push_back(pictures(s.unchanged) + (s.unchanged == 1 ? " is still the game's own, as the port has written it, and replaces nothing"
                                                                       : " are still the game's own, as the port has written them, and replace nothing"));
        if (s.late)
            lines.push_back(pictures(s.late) + (s.late == 1 ? " came too late: its texture was gone before the file had been read"
                                                             : " came too late: their textures were gone before the files had been read"));
        if (s.waited)
            lines.push_back(pictures(s.waited) + " had to wait for others to go, because all together may have " + std::to_string(p.limit() / megabyte) + " MB" +
                            (p.card_was_full ? ": the graphics card had no room for more" : ""));
        if (s.only_one_size)
            lines.push_back(pictures(s.only_one_size) + (s.only_one_size == 1 ? " has" : " have") + " no smaller sizes in the DDS file and can flicker far away");
        const auto first = p.remarks[i].size() + s.problems.size() > most_lines ? most_lines : p.remarks[i].size() + s.problems.size();
        for (std::size_t k = 0; k < first; ++k) lines.push_back(k < s.problems.size() ? s.problems[k] : p.remarks[i][k - s.problems.size()]);
        if (const auto rest = p.remarks[i].size() + s.problems.size() - first) lines.push_back("and " + std::to_string(rest) + " more like these");
        if (p.stopped) lines.emplace_back("Preparing pictures stopped. The game continued with its own textures.");
    }
    return all;
}

std::vector<std::string> Replacements::written() const {
    if (parts_->options.out.empty()) return {};
    const std::lock_guard hold(parts_->report_lock);
    const auto count = parts_->new_files, again = parts_->new_palettes;
    std::vector<std::string> lines{(count ? std::to_string(count) : "no new") + (count == 1 ? " texture was" : " textures were") + " written out" +
                                   (again ? ", " + std::to_string(again) + " of them once more with other colours" : "")};
    if (!parts_->not_written.empty())
        lines.push_back("not all textures could be written out, for example " + parts_->not_written +
                        ". Perhaps the disk is full, nobody may write into that folder, or another program holds the file");
    if (parts_->stopped) lines.emplace_back("Writing textures stopped before all the files were ready.");
    return lines;
}

Replacements::Stock Replacements::stock() const {
    const auto& p = *parts_;
    return {!p.stopped && (p.questions != p.answers || p.writes_left), p.bytes, p.limit(), p.pictures_there};
}

} // namespace renderer
