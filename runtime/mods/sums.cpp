#include "mods/sums.h"

#include "mods/json_text.h"
#include "mods/patience.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cwctype>
#include <iterator>
#include <memory>
#include <set>
#include <span>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

namespace ae3::mods {
namespace {

namespace fs = std::filesystem;

// The limits of FORMATS.md, section 1
constexpr std::size_t most_files = 20'000, most_characters = 200;
constexpr std::uint64_t most_bytes = std::uint64_t{4} << 30;

struct Closer {
    void operator()(void *handle) const { CloseHandle(handle); }
};
using Handle = std::unique_ptr<void, Closer>;
Handle open(const fs::path &file, DWORD access, DWORD flags)
{
    const HANDLE handle = CreateFileW(file.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, flags, nullptr);
    return Handle(handle == INVALID_HANDLE_VALUE ? nullptr : handle);
}

class Sha256 {
public:
    Sha256() { check(BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash_, nullptr, 0, nullptr, 0, 0)); }
    ~Sha256() { BCryptDestroyHash(hash_); }
    Sha256(const Sha256 &) = delete;
    void add(const void *bytes, std::size_t size) // less than 4 GB
    {
        check(BCryptHashData(hash_, static_cast<PUCHAR>(const_cast<void *>(bytes)), static_cast<ULONG>(size), 0));
    }
    std::string digits()
    {
        std::array<unsigned char, 32> sum;
        check(BCryptFinishHash(hash_, sum.data(), static_cast<ULONG>(sum.size()), 0));
        std::string result;
        for (const unsigned char byte : sum)
            for (const int digit : {byte >> 4, byte & 15})
                result += "0123456789abcdef"[digit];
        return result;
    }

private:
    static void check(NTSTATUS result)
    {
        if (result < 0)
            throw std::runtime_error("Windows cannot calculate a check sum (SHA-256).");
    }
    BCRYPT_HASH_HANDLE hash_ = nullptr;
};

std::wstring small_letters(std::wstring_view text)
{
    std::wstring result(text);
    std::transform(result.begin(), result.end(), result.begin(), [](wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + 32) : c; });
    return result;
}

// Names that lead somewhere else than to a file of this name, or that some programs of Windows cannot handle
bool is_name_of_a_device(std::wstring_view name)
{
    std::wstring word = small_letters(name.substr(0, name.find(L'.')));
    word.erase(word.find_last_not_of(L' ') + 1);
    if (word.size() == 4 && (word.starts_with(L"com") || word.starts_with(L"lpt")))
        return std::wstring_view(L"0123456789\u00B9\u00B2\u00B3").find(word[3]) != std::wstring_view::npos;
    return word == L"con" || word == L"prn" || word == L"aux" || word == L"nul" || word == L"conin$" || word == L"conout$";
}
bool is_allowed_name(std::wstring_view name)
{
    if (name.empty() || name.ends_with(L'.') || name.ends_with(L' ') || name.find_first_of(L"<>:\"/\\|?*") != name.npos)
        return false;
    for (std::size_t i = 0; i < name.size(); i++) {
        if (name[i] < 0x20)
            return false;
        if (IS_HIGH_SURROGATE(name[i]) && i + 1 < name.size() && IS_LOW_SURROGATE(name[i + 1]))
            i++;
        else if (IS_HIGH_SURROGATE(name[i]) || IS_LOW_SURROGATE(name[i])) // half of a pair: this name has no UTF-8
            return false;
    }
    return true;
}

// The launcher checks the zip. A mod unpacked by hand has to follow the same rules (FORMATS.md, section 1).
bool is_for_windows(std::wstring_view path, std::wstring_view name)
{
    constexpr std::wstring_view programs[] = {L".exe", L".dll", L".com", L".scr", L".sys", L".cpl", L".ocx", L".msi", L".msp", L".msix", L".pif", L".lnk"};
    constexpr std::wstring_view scripts[] = {L".bat", L".cmd", L".ps1", L".psm1", L".psd1", L".vbs", L".vbe", L".js", L".jse", L".ws",
                                             L".wsf", L".wsh", L".hta", L".sct", L".scf", L".reg", L".url", L".appref-ms"};
    const auto dot = name.rfind(L'.');
    if (dot == name.npos)
        return false;
    const auto kind = small_letters(name.substr(dot));
    return std::ranges::count(programs, kind) || (std::ranges::count(scripts, kind) && small_letters(path.substr(0, 7)) != L"source/");
}

// Walk looks at each name by itself, because it goes through the folders. This is for a path that somebody has written down.
bool is_allowed_path_of(std::wstring_view path)
{
    if (path.empty() || path.size() > most_characters)
        return false;
    for (std::size_t from = 0, end = 0; end != path.size(); from = end + 1) {
        end = std::min(path.find(L'/', from), path.size());
        const std::wstring_view name = path.substr(from, end - from);
        if (!is_allowed_name(name) || is_name_of_a_device(name))
            return false;
    }
    return true;
}

class Walk {
public:
    explicit Walk(const fs::path &mod) : mod_(mod) { look_into(L""); }
    std::vector<FileInMod> files;

private:
    // `before`: the folder, counted from that of the mod, with a slash at its end. The mod's own is empty.
    void look_into(const std::wstring &before)
    {
        const auto cannot = [&]() -> std::runtime_error { return std::runtime_error("Its folder " + shown(utf8(before)) + " cannot be read."); };
        std::vector<std::wstring> folders;
        std::set<std::wstring> names; // in capitals, because a disk can have a folder in which they matter
        const Handle folder = open(mod_ / before, FILE_LIST_DIRECTORY, FILE_FLAG_BACKUP_SEMANTICS);
        if (!folder)
            throw cannot();
        while (GetFileInformationByHandleEx(folder.get(), FileFullDirectoryInfo, buffer_.data(), static_cast<DWORD>(buffer_.size() * sizeof buffer_[0]))) {
            const auto *at = reinterpret_cast<const char *>(buffer_.data());
            for (const FILE_FULL_DIR_INFO *entry = nullptr; !entry || entry->NextEntryOffset;) {
                entry = reinterpret_cast<const FILE_FULL_DIR_INFO *>(at);
                at += entry->NextEntryOffset;
                const std::wstring_view name(entry->FileName, entry->FileNameLength / sizeof(wchar_t));
                if (name != L"." && name != L"..")
                    add(*entry, before + std::wstring(name), name, names, folders);
            }
        }
        if (const DWORD end = GetLastError(); end != ERROR_NO_MORE_FILES && end != ERROR_FILE_NOT_FOUND)
            throw cannot();
        for (const std::wstring &next : folders)
            look_into(next + L"/");
    }

    void add(const FILE_FULL_DIR_INFO &entry, const std::wstring &path, std::wstring_view name, std::set<std::wstring> &names,
             std::vector<std::wstring> &folders)
    {
        const std::string text = shown(utf8(path));
        if (is_name_of_a_device(name))
            throw std::runtime_error("It has " + text + ", a name that Windows keeps for itself.");
        if (!is_allowed_name(name))
            throw std::runtime_error("It has " + text + ", a name that Windows does not allow.");
        // Other marks of this kind are no links: a file that OneDrive keeps in the cloud, or one that Windows has packed.
        if (entry.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT && IsReparseTagNameSurrogate(entry.EaSize))
            throw std::runtime_error("It has a link, " + text + ".");
        if (path.size() > most_characters)
            throw std::runtime_error("It has a path with more than 200 characters.");
        // Many functions of Windows take no more, unless somebody has changed a setting of this PC.
        if (mod_.native().size() + 1 + path.size() >= MAX_PATH)
            throw std::runtime_error("The path of " + text + " is too long for Windows in this folder.");
        std::wstring capitals(name.size(), L'\0');
        LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, name.data(), static_cast<int>(name.size()), capitals.data(), static_cast<int>(capitals.size()),
                      nullptr, nullptr, 0);
        if (!names.insert(std::move(capitals)).second)
            throw std::runtime_error("It has " + text + " twice, with other capitals.");
        if (entry.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (++folders_ > most_files)
                throw std::runtime_error("It has more than 20,000 folders.");
            folders.push_back(path);
            return;
        }
        if (is_for_windows(path, name))
            throw std::runtime_error("This mod contains a program (" + in_one_line(utf8(name), 60) + "). Mods for this port never need one.");
        if (files.size() == most_files)
            throw std::runtime_error("It has more than 20,000 files.");
        const auto size = static_cast<std::uint64_t>(entry.EndOfFile.QuadPart);
        if (size > most_bytes || (bytes_ += size) > most_bytes)
            throw std::runtime_error("It has more than 4 GB.");
        files.push_back({utf8(path), size, entry.LastWriteTime.QuadPart, entry.ChangeTime.QuadPart});
    }

    const fs::path &mod_;
    std::vector<std::uint64_t> buffer_ = std::vector<std::uint64_t>(8192); // 64 KB
    std::uint64_t bytes_ = 0;
    std::size_t folders_ = 0;
};

std::string sum_of(const fs::path &mod, const FileInMod &file, std::vector<char> &buffer) // empty: it cannot be read
{
    const Handle handle = open(mod / fs::path(std::u8string(file.path.begin(), file.path.end())), GENERIC_READ, FILE_FLAG_SEQUENTIAL_SCAN);
    if (!handle)
        return {};
    Sha256 sum;
    for (std::uint64_t left = file.size; left;) {
        DWORD got = 0;
        if (!ReadFile(handle.get(), buffer.data(), static_cast<DWORD>(std::min<std::uint64_t>(left, buffer.size())), &got, nullptr) || !got)
            return {};
        sum.add(buffer.data(), got);
        left -= got;
    }
    return sum.digits();
}

// The sums of these files, each at its place in `sums`. Before anybody can read a new file for the first time, Windows looks for viruses in it, and with
// thousands of them that takes half a minute. It looks at several at once if several threads ask.
void work_out(const fs::path &mod, const std::vector<FileInMod> &files, std::span<const std::size_t> which, std::vector<std::string> &sums)
{
    std::atomic<std::size_t> next = 0;
    const auto work = [&]() noexcept {
        try {
            std::vector<char> buffer(std::size_t{1} << 20);
            for (std::size_t i; (i = next++) < which.size();)
                sums[which[i]] = sum_of(mod, files[which[i]], buffer);
        } catch (const std::exception &) { // no memory: what is missing then counts as not readable
        }
    };
    std::vector<std::jthread> others; // they end before this returns
    try {
        for (std::size_t i = 1; i < std::min<std::size_t>({which.size(), std::thread::hardware_concurrency(), 8}); i++)
            others.emplace_back(work);
    } catch (const std::system_error &) { // fewer do as well
    }
    work();
}

template <class Number> bool take(std::string_view &line, Number &to) // and the blank behind it
{
    const auto [end, problem] = std::from_chars(line.data(), line.data() + line.size(), to);
    if (problem != std::errc{} || end == line.data() + line.size() || *end != ' ')
        return false;
    line.remove_prefix(static_cast<std::size_t>(end + 1 - line.data()));
    return true;
}

constexpr std::string_view first_line = "sums 1\n", folder_line = "folder ", last_line = "end ";
constexpr std::size_t digits = 64;
constexpr std::size_t largest_help = 100 << 20;   // bytes of sums.txt. It has less than 200 for each file
constexpr std::int64_t second = 10'000'000;       // as Windows counts time
constexpr std::size_t files_at_once = 2'000;      // after so many, or so many bytes, sums.txt is brought up to date
constexpr std::uint64_t bytes_at_once = 256 << 20;

} // namespace

std::string sha256(std::string_view bytes)
{
    Sha256 sum;
    for (; bytes.size() > std::size_t{1} << 30; bytes.remove_prefix(std::size_t{1} << 30))
        sum.add(bytes.data(), std::size_t{1} << 30);
    sum.add(bytes.data(), bytes.size());
    return sum.digits();
}

bool FileInMod::is_in(std::string_view name) const
{
    return path.size() >= name.size() && (path.size() == name.size() || path[name.size()] == '/') &&
           std::equal(name.begin(), name.end(), path.begin(), [](char a, char b) { return a == (b >= 'A' && b <= 'Z' ? b + 32 : b); });
}

bool is_allowed_path(std::string_view path) { return is_allowed_path_of(fs::path(std::u8string(path.begin(), path.end())).native()); }

std::vector<FileInMod> files_in(const fs::path &mod)
{
    std::vector<FileInMod> files = std::move(Walk(mod).files);
    // char_traits compares bytes without a sign
    std::sort(files.begin(), files.end(), [](const FileInMod &a, const FileInMod &b) { return a.path < b.path; });
    return files;
}

KnownSums::KnownSums(fs::path file) : file_(std::move(file))
{
    std::error_code ignored;
    if (!fs::exists(file_, ignored))
        return; // there is none yet
    std::string text;
    try {
        text = read_whole(file_, largest_help);
    } catch (const std::exception &) {
    }
    if (text.size() < first_line.size() + last_line.size() + digits + 1)
        return;
    // Behind everything stands its own sum. So a file that somebody has cut off or changed is not used at all.
    const std::size_t end = text.size() - (last_line.size() + digits + 1);
    if (!text.starts_with(first_line) || text.compare(end, last_line.size(), last_line) != 0 || text.back() != '\n' ||
        text.compare(end + last_line.size(), digits, sha256(std::string_view(text).substr(0, end))) != 0)
        return;
    std::unordered_map<std::string, Known> *mod = nullptr;
    for (std::string_view rest = std::string_view(text).substr(first_line.size(), end - first_line.size()); !rest.empty();) {
        const std::size_t length = rest.find('\n');
        std::string_view line = rest.substr(0, length);
        rest.remove_prefix(length == rest.npos ? rest.size() : length + 1);
        if (line.starts_with(folder_line)) {
            mod = &mods_[std::string(line.substr(folder_line.size()))];
            continue;
        }
        Known known{};
        const std::string_view sum = line.substr(0, digits + 1);
        line.remove_prefix(sum.size());
        if (!mod || !sum.ends_with(' ') || !take(line, known.size) || !take(line, known.written) || !take(line, known.changed)) {
            mods_.clear();
            return;
        }
        known.sum = sum.substr(0, digits);
        mod->insert_or_assign(std::string(line), std::move(known));
    }
}

std::string_view KnownSums::find(const std::string &mod, const FileInMod &file) const
{
    const auto folder = mods_.find(mod);
    if (folder == mods_.end() || !file.changed || file.is_code())
        return {};
    const auto found = folder->second.find(file.path);
    if (found == folder->second.end() || found->second.size != file.size || found->second.written != file.written || found->second.changed != file.changed)
        return {};
    return found->second.sum;
}

void KnownSums::put(const std::string &mod, const std::vector<FileInMod> &files, const std::vector<std::string> &sums)
{
    if (file_.empty())
        return;
    FILETIME time;
    GetSystemTimePreciseAsFileTime(&time);
    const std::int64_t now = static_cast<std::int64_t>(std::uint64_t{time.dwHighDateTime} << 32 | time.dwLowDateTime);
    std::unordered_map<std::string, Known> known;
    for (std::size_t i = 0; i < files.size(); i++) {
        const FileInMod &file = files[i];
        // A file that has just been changed could be changed once more within the same tick of the clock, and nobody would see it.
        if (sums[i].empty() || file.is_code() || !file.changed || file.changed > now - 2 * second)
            continue;
        if (find(mod, file).empty())
            new_files_++, new_bytes_ += file.size;
        known.emplace(file.path, Known{file.size, file.written, file.changed, sums[i]});
    }
    mods_[mod] = std::move(known);
}

void KnownSums::write()
{
    if (file_.empty() || (new_files_ < 500 && new_bytes_ < 16 << 20)) // working these out once more takes less than a tenth of a second
        return;
    const auto is_there = [](const std::string &mod) {
        try {
            return fs::exists(fs::path(std::u8string(mod.begin(), mod.end())));
        } catch (const std::system_error &) { // also for one that is no UTF-8, which the port has not written
            return false;
        }
    };
    std::string text(first_line);
    for (const auto &[mod, files] : mods_) {
        if (files.empty() || !is_there(mod))
            continue; // somebody has removed the mod
        text.append(folder_line).append(mod) += '\n';
        for (const auto &[path, known] : files)
            text.append(known.sum).append(" ").append(std::to_string(known.size)).append(" ").append(std::to_string(known.written)).append(" ")
                .append(std::to_string(known.changed)).append(" ").append(path) += '\n';
    }
    text += std::string(last_line) + sha256(text) + '\n';
    // Beside it first, so that there is always a whole one. If the launcher and the game do that at the same time, one of them gives up.
    fs::path fresh;
    DWORD put = 0;
    HANDLE handle = INVALID_HANDLE_VALUE;
    if (make_pending(file_, fresh, handle))
        return;
    const bool whole = text.size() <= largest_help && WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &put, nullptr) && put == text.size();
    CloseHandle(handle);
    if (!whole || !MoveFileExW(fresh.c_str(), file_.c_str(), MOVEFILE_REPLACE_EXISTING))
        DeleteFileW(fresh.c_str());
    new_files_ = 0, new_bytes_ = 0;
}

Sums sums_of(const fs::path &mod, const std::vector<FileInMod> &files, KnownSums &known)
{
    const std::string name = utf8(mod);
    const auto is_for_people = [](const FileInMod &file) {
        const bool at_the_top = file.path.find('/') == file.path.npos;
        return at_the_top ? file.is_in("picture.png") || file.is_in("readme.txt") || file.is_in("license.txt") : file.is_in("source");
    };
    std::vector<std::string> sums(files.size());
    std::vector<std::size_t> missing;
    for (std::size_t i = 0; i < files.size(); i++)
        if (!is_for_people(files[i]) && (sums[i] = known.find(name, files[i])).empty())
            missing.push_back(i);
    // The first look at a large mod can take a minute. If the program ends meanwhile, the next one goes on where this one was.
    for (std::span<const std::size_t> rest = missing; !rest.empty();) {
        std::size_t next = 0;
        for (std::uint64_t bytes = 0; next < rest.size() && next < files_at_once && bytes < bytes_at_once; next++)
            bytes += files[rest[next]].size;
        work_out(mod, files, rest.first(next), sums);
        rest = rest.subspan(next);
        known.put(name, files, sums);
        known.write();
    }

    Sums result;
    std::string all, code;
    for (std::size_t i = 0; i < files.size(); i++) {
        if (is_for_people(files[i]))
            continue;
        // Another program may keep a file to itself, and only for a moment.
        if (sums[i].empty() && with_patience([&] { return work_out(mod, files, {&i, 1}, sums), !sums[i].empty(); }))
            throw std::runtime_error("Its file " + shown(files[i].path) + " cannot be read.");
        const std::string line = files[i].path + '|' + std::to_string(files[i].size) + '|' + sums[i] + '\n';
        all += line;
        if (files[i].is_code()) {
            result.files.emplace(files[i].path, std::pair(files[i].size, sums[i]));
            code += line;
        } else if (files[i].is_in("mod.json"))
            result.mod_json = sums[i];
        else if (files[i].is_in("values.json"))
            result.values_json = sums[i];
    }
    result.all = sha256(all);
    if (!code.empty())
        result.code = sha256(code);
    return result;
}

} // namespace ae3::mods
