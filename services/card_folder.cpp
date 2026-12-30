#include "card_folder.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace services {
namespace {

namespace fs = std::filesystem;

constexpr const char* index_title = "memory card folder 1";
constexpr std::string_view other_index = "_pcsx2_"; // what PCSX2 keeps beside the files of its folder cards
constexpr std::size_t longest_name = 31;            // the card has room for 32 characters, the last one is a zero

// Names go through UTF-8, whatever the system's own way to write them is.
fs::path host_path(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }
std::string host_text(const fs::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

std::string lower(std::string_view text) {
    std::string result(text);
    for (char& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return result;
}

bool is_unfinished(const std::string& name) { return name.ends_with(CardFolder::unfinished_ending); }

// What lies in the folder and is not the card's: the index of PCSX2, and what Windows, macOS and programs that keep
// folders of several computers alike leave everywhere. The game counts the files of its directories, so a single one
// more hides a save from it. host_name() makes none of these names: it writes a dot at the begin and every '~' in
// another way.
bool is_foreign(const fs::directory_entry& entry) {
    const std::string name = lower(host_text(entry.path().filename()));
    if (name.starts_with(other_index) || name.starts_with('.') || name.starts_with('~') || name == "desktop.ini" ||
        name == "thumbs.db" || name == "ehthumbs.db")
        return true;
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(entry.path().c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_SYSTEM) != 0;
#else
    return false;
#endif
}

// Other programs have a file open for a moment, right after it was written: a virus scanner, one that copies the folder
// to another computer. Windows refuses to read, replace or remove it for that time. So everything is tried again for a second.
class Patience {
public:
    [[nodiscard]] bool again() const { // after a failure: waits, and says whether to try once more
#ifdef _WIN32
        const DWORD reason = GetLastError();
        const bool may_pass = reason == ERROR_SHARING_VIOLATION || reason == ERROR_LOCK_VIOLATION ||
                              reason == ERROR_ACCESS_DENIED || reason == ERROR_USER_MAPPED_FILE;
        if (!may_pass || std::chrono::steady_clock::now() >= end_) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        return true;
#else
        return false; // nobody is refused there
#endif
    }

private:
    std::chrono::steady_clock::time_point end_ = std::chrono::steady_clock::now() + std::chrono::seconds(1);
};

// What Windows, or the system, says about the last failure
std::string reason_now() {
#ifdef _WIN32
    const DWORD number = GetLastError();
    char text[300];
    const DWORD size = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, number,
            MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), text, sizeof text, nullptr);
    std::string result(text, size);
    while (!result.empty() && (result.back() == '\n' || result.back() == '\r' || result.back() == '.')) result.pop_back();
    return (result.empty() ? "error" : result) + " (" + std::to_string(number) + ")";
#else
    return std::generic_category().message(errno);
#endif
}

// All of a file, and nothing if only a part of it can be read.
bool read_whole(const fs::path& path, std::vector<std::uint8_t>& bytes, const Patience& patience) {
#ifdef _WIN32
    for (;;) {
        const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER size{};
            DWORD got = 0;
            bool good = GetFileSizeEx(file, &size) && size.QuadPart < 0x7FFFFFFF;
            if (good) bytes.resize(static_cast<std::size_t>(size.QuadPart));
            good = good && (bytes.empty() || (ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr) &&
                                              got == bytes.size()));
            const DWORD reason = GetLastError();
            CloseHandle(file);
            SetLastError(reason);
            if (good) return true;
        }
        if (!patience.again()) return false;
    }
#else
    (void)patience;
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) return false;
    bytes.assign(std::istreambuf_iterator<char>(file), {});
    std::error_code error;
    return bytes.size() == fs::file_size(path, error) && !error;
#endif
}

// Windows knows these as devices, with any ending.
bool is_device(std::string_view name) {
    const std::string base = lower(name.substr(0, name.find('.')));
    if (base == "con" || base == "prn" || base == "aux" || base == "nul") return true;
    return base.size() == 4 && (base.starts_with("com") || base.starts_with("lpt")) &&
            std::isdigit(static_cast<unsigned char>(base[3]));
}

void add_escaped(std::string& to, char c) {
    char text[4];
    std::snprintf(text, sizeof text, "%%%02X", static_cast<unsigned char>(c));
    to += text;
}

std::string time_text(const CardTime& time) {
    char text[17];
    for (std::size_t i = 0; i < time.size(); ++i)
        std::snprintf(text + i * 2, 3, "%02x", static_cast<unsigned>(time[i]));
    return text;
}

bool read_time(const std::string& text, CardTime& time) {
    if (text.size() != time.size() * 2 || text.find_first_not_of("0123456789abcdef") != std::string::npos) return false;
    for (std::size_t i = 0; i < time.size(); ++i)
        time[i] = static_cast<std::uint8_t>(std::stoul(text.substr(i * 2, 2), nullptr, 16));
    return true;
}

// What the index knows about an entry.
struct Known {
    int index = -1;
    CardEntry entry;
};

std::string line_of(int index, const CardEntry& entry) {
    std::ostringstream line;
    line << std::hex << index << ' ' << entry.mode << ' ' << entry.attributes << ' ' << entry.length << ' '
         << time_text(entry.created) << ' ' << time_text(entry.modified);
    return line.str();
}

bool read_line(const std::string& text, Known& known) {
    std::istringstream line(text);
    std::string created, modified;
    line >> std::hex >> known.index >> known.entry.mode >> known.entry.attributes >> known.entry.length >> created
            >> modified;
    return line && read_time(created, known.entry.created) && read_time(modified, known.entry.modified);
}

// The game overwrites a recording by deleting its files one after the other and writing them again. If one of them is
// refused, the ones before it are gone already, so this waits as patiently as the writing does.
std::error_code remove_file(const fs::path& path) {
    const Patience patience;
    for (;;) {
        std::error_code error;
        fs::remove(path, error); // what is not there counts as removed
        if (!error) return error;
#ifdef _WIN32
        SetLastError(static_cast<DWORD>(error.value()));
#endif
        if (!patience.again()) return error;
    }
}

bool missing(const fs::path& path) {
    std::error_code error;
    return fs::symlink_status(path, error).type() == fs::file_type::not_found;
}

// The destination might have appeared after the check.
bool move_new(const fs::path& from, const fs::path& to) {
#ifdef _WIN32
    return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH) != 0;
#elif defined(__linux__) && defined(SYS_renameat2)
    return syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0;
#else
    if (!missing(to)) {
        errno = EEXIST;
        return false;
    }
    return std::rename(from.c_str(), to.c_str()) == 0;
#endif
}

// Writes beside the real file first. Only when everything is there, the new file takes the place of the old one. With
// `to_the_disk` it is on the disk itself by then and not only in memory: without that, the new name can outlive a power
// cut with zeros in place of its contents, and the old file is gone.
bool replace_file(const fs::path& path, const char* data, std::size_t size, bool to_the_disk, bool replace) {
    fs::path unfinished = path;
    unfinished += CardFolder::unfinished_ending;
#ifdef _WIN32
    const Patience patience;
    for (;;) {
        const HANDLE file = CreateFileW(unfinished.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            const bool good = (!size || (WriteFile(file, data, static_cast<DWORD>(size), &written, nullptr) && written == size)) &&
                              (!to_the_disk || FlushFileBuffers(file));
            const DWORD reason = GetLastError();
            const bool closed = CloseHandle(file) != 0;
            if (good && closed) break;
            DeleteFileW(unfinished.c_str());
            SetLastError(reason);
            return false; // a full disk is not free again in a second
        }
        if (!patience.again()) return false;
    }
    const DWORD flags = (replace ? MOVEFILE_REPLACE_EXISTING : 0) | (to_the_disk ? MOVEFILE_WRITE_THROUGH : 0);
    while (!MoveFileExW(unfinished.c_str(), path.c_str(), flags)) {
        if (patience.again()) continue;
        const DWORD reason = GetLastError();
        DeleteFileW(unfinished.c_str());
        SetLastError(reason);
        return false;
    }
    return true;
#else
    (void)to_the_disk;
    std::error_code error;
    {
        std::ofstream file(unfinished, std::ios::binary | std::ios::trunc);
        file.write(data, static_cast<std::streamsize>(size));
        file.flush();
        file.close();
        if (!file || fs::file_size(unfinished, error) != size || error) {
            fs::remove(unfinished, error);
            return false;
        }
    }
    if (replace ? std::rename(unfinished.c_str(), path.c_str()) == 0 : move_new(unfinished, path)) return true;
    const int reason = errno;
    fs::remove(unfinished, error);
    errno = reason;
    return false;
#endif
}

} // namespace

std::string CardFolder::host_name(std::string_view card_name) {
    if (card_name.empty()) return "%";
    static constexpr std::string_view plain = " !#$&'()+,-.;=@[]^_`{}";
    std::string result;
    for (std::size_t i = 0; i < card_name.size(); ++i) {
        const char c = card_name[i];
        const bool letter = c > ' ' && c < 0x7F && std::isalnum(static_cast<unsigned char>(c));
        // Windows drops dots and blanks at the end, and "." and ".." are folders.
        const bool at_edge = (i == 0 && c == '.') || (i + 1 == card_name.size() && (c == '.' || c == ' '));
        if ((letter || plain.find(c) != std::string_view::npos) && !at_edge) result += c;
        else add_escaped(result, c);
    }
    const std::string small = lower(result);
    if (is_device(result) || small == index_name || small.starts_with(other_index)) {
        std::string escaped;
        add_escaped(escaped, result[0]);
        result.replace(0, 1, escaped);
    }
    return result;
}

std::string CardFolder::card_name(std::string_view host_name) {
    // "%=" and a number is what set_name() adds where the computer sees no difference between two names.
    if (const std::size_t end = host_name.find("%="); end != std::string_view::npos)
        host_name = host_name.substr(0, end);
    std::string result;
    for (std::size_t i = 0; i < host_name.size(); ++i) {
        if (host_name[i] != '%') {
            result += host_name[i];
        } else if (i + 2 < host_name.size() && std::isxdigit(static_cast<unsigned char>(host_name[i + 1])) &&
                   std::isxdigit(static_cast<unsigned char>(host_name[i + 2]))) {
            result += static_cast<char>(std::stoi(std::string(host_name.substr(i + 1, 2)), nullptr, 16));
            i += 2;
        }
    }
    result.resize(std::min(result.size(), longest_name));
    return result;
}

CardEntry& CardFolder::entry(CardPlace place) {
    return contents_.at(place.folder).entries.at(static_cast<std::size_t>(place.index));
}

std::uint32_t CardFolder::free_clusters() const { return used_ < clusters ? clusters - used_ : 0; }

int CardFolder::new_content() {
    const int number = next_++;
    contents_[number];
    return number;
}

int CardFolder::grow(int number, bool folder) {
    if (used_ >= clusters) return -1;
    if (number < 0) number = new_content();
    CardContent& content = contents_.at(number);
    ++content.clusters;
    ++used_;
    if (folder) content.entries.resize(content.clusters * entries_in_cluster);
    // Erased memory reads as ones. The game sees this only if it writes behind the end of a file.
    else content.bytes.resize(content.clusters * cluster_size, 0xFF);
    return number;
}

void CardFolder::release(int number) {
    const auto found = contents_.find(number);
    if (found == contents_.end()) return;
    used_ -= found->second.clusters;
    // A deleted directory may still be the current one, so its entries stay readable.
    if (found->second.entries.empty()) contents_.erase(found);
    else found->second.clusters = 0;
}

void CardFolder::restore(int number, CardContent content) {
    if (number < 0) return;
    used_ += content.clusters;
    contents_[number] = std::move(content);
}

void CardFolder::format(const CardTime& now) {
    contents_.clear();
    renamed_.clear();
    next_ = 1;
    used_ = 0;
    formatted_ = true;
    index_is_old_ = true;
    contents_[root];
    (void)grow(root, true);
    CardEntry& self = contents_[root].entries[0];
    self.mode = card_mode::exists | card_mode::always | card_mode::folder | 7;
    self.length = 2;
    self.created = self.modified = now;
    self.content = root;
    self.name = ".";
    CardEntry& parent = contents_[root].entries[1];
    parent = self;
    parent.mode = card_mode::exists | card_mode::hidden | card_mode::always | card_mode::folder | 6;
    parent.length = 0;
    parent.name = "..";
}

void CardFolder::unformat() {
    contents_.clear();
    renamed_.clear();
    used_ = 0;
    formatted_ = false;
    index_is_old_ = true;
}

void CardFolder::set_name(CardPlace place, const std::string& name) {
    const std::string wanted = host_name(name);
    std::string host = wanted;
    const CardContent& siblings = contents_.at(place.folder);
    const auto taken = [&] {
        const std::string small = lower(host);
        for (int i = 0; i < static_cast<int>(siblings.entries.size()); ++i) {
            const CardEntry& other = siblings.entries[static_cast<std::size_t>(i)];
            if (i != place.index && other.is(card_mode::exists) && lower(other.host) == small) return true;
        }
        return false;
    };
    for (int number = 2; taken(); ++number) host = wanted + "%=" + std::to_string(number);
    CardEntry& it = entry(place);
    it.name = name;
    it.host = host;
}

std::string CardFolder::path_of(CardPlace place) {
    std::string path = entry(place).host;
    while (place.folder != root) {
        const CardEntry& self = entry({place.folder, 0});
        place = {self.content, self.index};
        path = entry(place).host + '/' + path;
    }
    return path;
}

bool CardFolder::defer_index(CardPlace place) {
    const std::string name = path_of(place);
    // An imported file has no index entry yet. Do not create a partial index for it on open.
    // A newly occupied name must also keep its owner's index until close reports the conflict.
    return saved_.contains(name) ? !index_bytes_ : !missing(folder_ / host_path(name));
}

void CardFolder::rename(CardPlace place, const std::string& name) {
    const std::string before = path_of(place);
    set_name(place, name);
    const std::string after = path_of(place);
    if (before != after) renamed_.emplace_back(before, after);
}

// The entry for something that lies in the folder: where the index had it, otherwise the first free one.
int CardFolder::place_for(int folder, int wanted) {
    const CardEntry self = entry({folder, 0});
    CardEntry& directory = entry({self.content, self.index});
    CardContent& content = contents_.at(folder);
    const auto is_free = [&](int index) {
        return index >= static_cast<int>(content.entries.size()) ||
                !content.entries[static_cast<std::size_t>(index)].is(card_mode::exists);
    };
    constexpr int most = static_cast<int>(clusters * entries_in_cluster);
    if (wanted < 2 || wanted >= most || !is_free(wanted)) {
        wanted = 2;
        while (!is_free(wanted)) ++wanted;
    }
    while (wanted >= static_cast<int>(content.entries.size()))
        if (grow(folder, true) < 0) return -1;
    // The root's own entry may be one of those that grow() has just moved.
    CardEntry& moved = folder == root ? entry({root, 0}) : directory;
    moved.length = std::max(moved.length, static_cast<std::uint32_t>(wanted) + 1);
    return wanted;
}

bool CardFolder::fails(const std::string& why) {
    problem_ = why;
    return false;
}

bool CardFolder::read_folder(const fs::path& folder, CardPlace self, const std::string& path, Tree& index,
        const CardTime& now) {
    const int number = entry(self).content;
    std::vector<std::string> names;
    std::error_code error, ignored;
    fs::directory_iterator it(folder, error);
    for (const fs::directory_iterator end; !error && it != end; it.increment(error)) {
        const std::string name = host_text(it->path().filename());
        if (is_foreign(*it) || (path.empty() && lower(name) == index_name)) continue;
        if (!it->is_directory(ignored) && !it->is_regular_file(ignored)) continue;
        names.push_back(name);
    }
    if (error) return fails("the folder " + host_text(folder) + " cannot be read: " + error.message());
    // The order of the index, so that what it knows keeps its place; then the rest by name.
    const auto known_place = [&](const std::string& name) {
        Known known;
        const auto line = index.find(path + name);
        return line != index.end() && read_line(line->second.line, known) ? known.index : 0x7FFFFFFF;
    };
    std::ranges::sort(names, [&](const std::string& a, const std::string& b) {
        return std::pair(known_place(a), a) < std::pair(known_place(b), b);
    });

    for (const std::string& name : names) {
        const fs::path place = folder / host_path(name);
        const bool directory = fs::is_directory(place, error);
        const std::uintmax_t size = directory ? 0 : fs::file_size(place, error);
        if (!directory && error) return fails("the file " + host_text(place) + " cannot be read: " + error.message());
        const std::uintmax_t needed = directory ? 1 : (size + cluster_size - 1) / cluster_size;

        Known known;
        const auto line = index.find(path + name);
        if (line == index.end() || !read_line(line->second.line, known) ||
                known.entry.is(card_mode::folder) != directory) {
            known = {};
            known.entry.mode = card_mode::exists | card_mode::always | 7 |
                               (directory ? card_mode::folder : card_mode::file | card_mode::closed);
            known.entry.created = known.entry.modified = now;
            known.entry.length = 2;
        }
        const int at = place_for(number, known.index);
        if (at < 0) return true; // the card is full
        if (needed > free_clusters()) continue; // does not fit on a card; it stays where it is and is not shown
        CardEntry& entry_here = entry({number, at});
        entry_here = known.entry;
        entry_here.mode |= card_mode::exists;
        entry_here.name = card_name(name);
        entry_here.host = name;
        Saved saved;
        saved.folder = directory;
        if (directory) {
            const int content = grow(-1, true);
            entry_here.content = saved.content = content;
            entry_here.length = 2;
            std::vector<CardEntry>& entries = contents_.at(content).entries;
            entries[0] = known.entry;
            entries[0].mode = entries[1].mode = card_mode::exists | card_mode::always | card_mode::folder | 7;
            entries[0].length = 0;
            entries[0].content = number;
            entries[0].index = at;
            entries[0].name = ".";
            entries[1].created = entries[1].modified = known.entry.created;
            entries[1].name = "..";
            // Free entries at the end of a directory still take their room.
            const std::uint32_t length = std::min(known.entry.length, clusters * entries_in_cluster);
            while (contents_.at(content).entries.size() < length)
                if (grow(content, true) < 0) break;
            entry({number, at}).length = std::max(2u, std::min(length,
                    contents_.at(content).clusters * entries_in_cluster));
            saved.line = line == index.end() ? std::string() : line->second.line;
            saved_[path + name] = saved;
            if (!read_folder(place, {number, at}, path + name + '/', index, now)) return false;
        } else {
            // Never go on with a part of it: the game could write that back over the good file.
            std::vector<std::uint8_t> bytes;
            if (!read_whole(place, bytes, Patience())) return fails("the file " + host_text(place) + " cannot be read: " + reason_now());
            if (bytes.size() != size) return fails("the file " + host_text(place) + " changes while it is read");
            int content = -1;
            for (std::uintmax_t i = 0; i < needed; ++i) content = grow(content, false);
            if (content >= 0) std::ranges::copy(bytes, contents_.at(content).bytes.begin());
            CardEntry& here = entry({number, at});
            here.content = saved.content = content;
            saved.bytes = std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes));
            here.length = static_cast<std::uint32_t>(size); // the file is right, whatever the index says
            saved.line = line == index.end() ? std::string() : line->second.line;
            saved_[path + name] = saved;
        }
    }
    return true;
}

bool CardFolder::look(Look& all) const {
    std::error_code error, ignored;
    fs::recursive_directory_iterator it(folder_, error);
    for (const fs::recursive_directory_iterator end; !error && it != end; it.increment(error)) {
        if (is_foreign(*it)) {
            it.disable_recursion_pending();
            continue;
        }
        const bool directory = it->is_directory(ignored);
        Seen seen;
        if (!directory) seen = {it->file_size(ignored), it->last_write_time(ignored)};
        all[host_text(it->path().lexically_relative(folder_))] = seen;
    }
    if (error && fs::status(folder_, ignored).type() == fs::file_type::not_found) error.clear(); // a new card has none
    return !error;
}

bool CardFolder::changed_by_others() const {
    Look now;
    if (!look(now)) return true;
    return !std::ranges::equal(now, seen_, [](const auto& a, const auto& b) {
        const auto apart = a.second.written - b.second.written;
        constexpr auto inexact = std::chrono::seconds(3); // some drives and networks round it, or tell the exact time only later
        return a.first == b.first && a.second.size == b.second.size && apart < inexact && apart > -inexact;
    });
}

void CardFolder::move_to(const fs::path& folder) {
    folder_ = folder;
    seen_.clear(); // its files have other times
    (void)look(seen_); // if that is not possible, the next question for the card notices it
}

bool CardFolder::load(const fs::path& folder, const CardTime& now) {
    folder_ = folder;
    problem_.clear();
    seen_.clear();
    index_bytes_.reset();
    contents_.clear();
    saved_.clear();
    renamed_.clear();
    used_ = 0;
    formatted_ = false;
    index_is_old_ = false;

    std::error_code error;
    // A new card is only where the place for it is there. A drive or a network that is away is no empty card: the game
    // would offer to format it.
    const auto kind = fs::status(folder, error).type();
    if (kind == fs::file_type::not_found) {
        const auto above = folder.parent_path();
        if (above.empty() || fs::is_directory(above, error)) return true;
        return fails("the folder " + host_text(above) + " is not there");
    }
    if (kind != fs::file_type::directory) return fails(host_text(folder) + " cannot be read as a folder: " + (error ? error.message() : "it is something else"));

    std::vector<fs::path> leftovers;
    bool any = false;
    fs::recursive_directory_iterator it(folder, error);
    for (const fs::recursive_directory_iterator end; !error && it != end; it.increment(error)) {
        const std::string name = host_text(it->path().filename());
        if (is_unfinished(name)) leftovers.push_back(it->path());
        else if (is_foreign(*it)) it.disable_recursion_pending();
        else if (lower(name) != index_name) any = true;
    }
    if (error) return fails("the folder " + host_text(folder) + " cannot be read: " + error.message());
    for (const fs::path& path : leftovers) fs::remove(path, error);

    Tree index;
    bool said_formatted = false;
    if (!missing(folder / index_name) && !read_whole(folder / index_name, index_bytes_.emplace(), Patience()))
        return fails("the file " + host_text(folder / index_name) + " cannot be read: " + reason_now());
    if (index_bytes_ && !index_bytes_->empty()) {
        std::istringstream file(std::string(index_bytes_->begin(), index_bytes_->end()));
        std::string line, path;
        std::getline(file, line);
        const bool readable = line == index_title;
        std::getline(file, line);
        said_formatted = readable && line == "formatted";
        // Two lines for each entry: its path, and what is known about it.
        while (said_formatted && std::getline(file, path) && std::getline(file, line)) index[path].line = line;
    }
    if (!said_formatted && !any) return look(seen_) || fails("the folder " + host_text(folder) + " cannot be read");

    format(now);
    index_is_old_ = false;
    if (Known known; index.contains("/") && read_line(index["/"].line, known)) {
        CardEntry& self = entry({root, 0});
        self.created = known.entry.created;
        self.modified = known.entry.modified;
        self.length = std::clamp(known.entry.length, 2u, clusters);
        while (contents_.at(root).entries.size() < entry({root, 0}).length) (void)grow(root, true);
        saved_["/"] = {true, root, 0, index["/"].line};
    }
    if (read_folder(folder, {root, 0}, "", index, now) && (look(seen_) || fails("the folder " + host_text(folder) + " cannot be read")))
        return true;
    contents_.clear(); // a part of a card is none
    saved_.clear();
    formatted_ = false;
    return false;
}

void CardFolder::collect(int folder, const std::string& path, const std::vector<CardPlace>& unfinished, Tree& tree,
        Tree& kept, const Tree& previous) const {
    const std::vector<CardEntry>& entries = contents_.at(folder).entries;
    for (int i = 2; i < static_cast<int>(entries.size()); ++i) {
        const CardEntry& entry = entries[static_cast<std::size_t>(i)];
        if (!entry.is(card_mode::exists)) continue;
        const std::string here = path + entry.host;
        if (std::ranges::find(unfinished, CardPlace{folder, i}) != unfinished.end()) {
            // Whatever the folder has under this name stays as it is.
            if (const auto old = previous.find(here); old != previous.end()) kept.insert(*old);
            continue;
        }
        // When a new file runs out of clusters its handle is gone. Keep the partial entry on the virtual card only.
        if (entry.is(card_mode::file) && !entry.is(card_mode::closed) && !previous.contains(here)) continue;
        Saved saved{entry.is(card_mode::folder), entry.content, 0, line_of(i, entry)};
        if (!saved.folder && entry.content >= 0) saved.version = contents_.at(entry.content).version;
        tree[here] = saved;
        if (saved.folder) collect(entry.content, here + '/', unfinished, tree, kept, previous);
    }
}

bool CardFolder::write_index(const Tree& tree, bool to_the_disk) {
    std::string text = std::string(index_title) + (formatted_ ? "\nformatted\n" : "\nunformatted\n");
    for (const auto& [path, saved] : tree) text += path + '\n' + saved.line + '\n';
    if (!replace_file(folder_ / index_name, text.data(), text.size(), to_the_disk, index_bytes_.has_value())) return false;
    index_bytes_.emplace(text.begin(), text.end());
    return true;
}

bool CardFolder::save(const std::vector<CardPlace>& unfinished) {
    problem_.clear();
    if (!save_all(unfinished)) return false;
    seen_.clear();
    (void)look(seen_); // if that is not possible, the next question for the card notices it
    return true;
}

bool CardFolder::save_all(const std::vector<CardPlace>& unfinished) {
    std::error_code error;
    // Work out where the old files would be after each rename, without touching the folder.
    std::vector<std::pair<std::string, std::string>> moves;
    const auto moved_path = [&](std::string path) {
        for (const auto& [before, after] : moves)
            if (path == before || path.starts_with(before + '/')) path.replace(0, before.size(), after);
        return path;
    };
    for (const auto& change : renamed_) {
        // A queued source may itself be a previous destination. Unpublished files move in memory only.
        if (std::ranges::any_of(saved_, [&](const auto& file) { return moved_path(file.first) == change.first; }))
            moves.push_back(change);
    }
    Tree moved;
    if (!moves.empty()) {
        for (const auto& [path, old] : saved_)
            if (!moved.emplace(moved_path(path), old).second) return fails(path + " is already taken");
    }
    const Tree& previous = moves.empty() ? saved_ : moved;

    Tree tree, kept;
    if (formatted_) {
        tree["/"] = {true, root, 0, line_of(0, contents_.at(root).entries[0])};
        collect(root, "", unfinished, tree, kept, previous);
        tree.insert(kept.begin(), kept.end());
    }

    // Check the whole change before the first rename, write or removal. Equal lengths and
    // timestamps do not tell us that the bytes still belong to the card we loaded.
    const auto unchanged = [&](const fs::path& place, const std::vector<std::uint8_t>& bytes) {
        std::vector<std::uint8_t> now;
        if (fs::file_size(place, error) == bytes.size() && read_whole(place, now, Patience()) && now == bytes) return true;
        return fails(host_text(place) + " has changed or cannot be read, and it is left alone");
    };
    const auto available = [&](const fs::path& place) {
        return missing(place) || fails(host_text(place) + " is already taken or cannot be checked");
    };
    const auto index = folder_ / index_name;
    if (index_bytes_ ? !unchanged(index, *index_bytes_) : !available(index)) return false;
    for (const auto& place : unfinished) {
        const auto name = path_of(place);
        if (!previous.contains(name) && !available(folder_ / host_path(name))) return false;
    }
    for (const auto& [before, after] : moves) {
        const auto destination = folder_ / host_path(after);
#ifdef _WIN32
        if (lower(before) == lower(after) && fs::equivalent(folder_ / host_path(before), destination, error)) continue;
#endif
        if (!available(destination)) return false;
    }
    for (const auto& [path, saved] : tree)
        if (path != "/" && !previous.contains(path) && !available(folder_ / host_path(path))) return false;
    for (const auto& [path, old] : saved_) {
        if (path == "/") continue;
        const auto next = tree.find(moved_path(path));
        const auto place = folder_ / host_path(path);
        const bool leaving = next == tree.end() || next->first != path;
        if (old.folder) {
            if (!fs::is_directory(place, error)) return fails(host_text(place) + " is no longer a folder");
            if (!leaving) continue;
            // A directory rename must not carry an unknown save with it.
            for (fs::directory_iterator it(place, error), end; !error && it != end; it.increment(error)) {
                if (!is_foreign(*it) && !saved_.contains(path + '/' + host_text(it->path().filename())))
                    return fails(host_text(it->path()) + " has come from somewhere else");
            }
            if (error) return fails(host_text(place) + " cannot be read");
        } else if (leaving || old.content != next->second.content || old.version != next->second.version ||
                   old.line != next->second.line) {
            if (!unchanged(place, *old.bytes)) return false;
        }
    }

    fs::create_directories(folder_, error);
    if (error) return fails("the folder " + host_text(folder_) + " cannot be made: " + error.message());
    for (const auto& [before, after] : moves) {
        if (!move_new(folder_ / host_path(before), folder_ / host_path(after)))
            return fails(before + " cannot be renamed: " + reason_now());
        index_is_old_ = true;
    }
    if (!moves.empty()) saved_ = std::move(moved);
    renamed_.clear();

    for (auto& [path, saved] : tree) {
        if (path == "/") continue;
        const auto old = saved_.find(path);
        const fs::path place = folder_ / host_path(path);
        if (saved.folder) {
            if (old != saved_.end()) continue;
            if (!fs::create_directory(place, error))
                return fails("the folder " + host_text(place) + " cannot be made: " + (error ? error.message() : "already exists"));
        } else if (old == saved_.end() || old->second.content != saved.content ||
                old->second.version != saved.version ||
                   old->second.folder) {
            std::size_t size = 0;
            const char* data = nullptr;
            if (saved.content >= 0) {
                Known known;
                (void)read_line(saved.line, known);
                const CardContent& content = contents_.at(saved.content);
                data = reinterpret_cast<const char*>(content.bytes.data());
                size = std::min<std::size_t>(known.entry.length, content.bytes.size());
            }
            if (!replace_file(place, data, size, true, old != saved_.end()))
                return fails("the file " + host_text(place) + " cannot be written: " + reason_now());
            auto bytes = std::make_shared<std::vector<std::uint8_t>>();
            if (size) bytes->assign(data, data + size);
            saved.bytes = std::move(bytes);
        } else {
            saved.bytes = old->second.bytes;
        }
    }
    // What is in a directory stands behind it in the order of the names, so backwards.
    for (auto old = saved_.rbegin(); old != saved_.rend(); ++old) {
        if (old->first == "/" || tree.contains(old->first)) continue;
        const fs::path gone = folder_ / host_path(old->first);
        if (old->second.folder) { // what is not the card's goes with its directory, or that would be back at the next start
            std::vector<fs::path> others;
            bool only_others = true;
            for (fs::directory_iterator it(gone, error), end; !error && it != end; it.increment(error)) {
                if (is_foreign(*it)) others.push_back(it->path());
                else only_others = false;
            }
            if (only_others && !error)
                for (const fs::path& other : others) (void)remove_file(other);
        }
        error = remove_file(gone);
        // Missing is fine. Leave directories that somebody else has filled, but never
        // publish an index without a save that Windows refused to remove.
        if (error && !(old->second.folder && error == std::errc::directory_not_empty))
            return fails(host_text(gone) + " cannot be removed: " + error.message());
    }

    const bool same = !index_is_old_ && tree.size() == saved_.size() &&
                      std::ranges::equal(tree, saved_, [](const auto& a, const auto& b) {
                          return a.first == b.first && a.second.line == b.second.line;
                      });
    if (!same && !write_index(tree, unfinished.empty())) return fails("the file " + host_text(folder_ / index_name) + " cannot be written: " + reason_now());
    index_is_old_ = false;
    saved_ = std::move(tree);
    return true;
}

} // namespace services
