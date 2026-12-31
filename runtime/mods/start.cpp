#include "mods/start.h"

#include "log.h"
#include "mods/json_text.h"
#include "mods/mod_json.h"
#include "mods/patience.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdio>
#include <mutex>
#include <utility>

namespace ae3::mods {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t largest = 1 << 20; // bytes of start.txt. A start with a hundred mods has less than 10 KB
constexpr int most_bad_starts = 999'999;

// Keep the identity from creation. If another start replaces this record, its log must stay separate.
DWORD write_through(const fs::path &file, BY_HANDLE_FILE_INFORMATION &record, const std::string &text, fs::path *pending = nullptr)
{
    HANDLE out = INVALID_HANDLE_VALUE;
    DWORD problem = pending ? make_pending(file, *pending, out) : with_patience([&] {
        out = CreateFileW(file.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_DELETE,
                          nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        return out != INVALID_HANDLE_VALUE;
    });
    if (problem)
        return problem;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(out, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || info.nNumberOfLinks != 1 ||
        (!pending && (record.dwVolumeSerialNumber != info.dwVolumeSerialNumber || record.nFileIndexHigh != info.nFileIndexHigh ||
                      record.nFileIndexLow != info.nFileIndexLow))) {
        CloseHandle(out);
        return ERROR_INVALID_DATA;
    }
    if (pending) record = info;
    DWORD put = 0;
    if (!WriteFile(out, text.data(), static_cast<DWORD>(text.size()), &put, nullptr) || put != text.size() || !FlushFileBuffers(out))
        problem = std::max<DWORD>(GetLastError(), 1);
    CloseHandle(out);
    return problem;
}

} // namespace

LastStart read_last_start(const fs::path &file)
{
    std::error_code ignored;
    if (!fs::exists(file, ignored))
        return {}; // no mod was on
    std::string text;
    try {
        text = read_whole(file, largest);
    } catch (const std::exception &) {
        return {};
    }

    using State = LastStart::State;
    LastStart last;
    int number = 0, before = 0;
    std::string_view rest = text;
    for (std::size_t end; (end = rest.find('\n')) != rest.npos; rest.remove_prefix(end + 1)) { // the PC can go out in the middle of the last line
        std::string_view line = rest.substr(0, end);
        if (line.ends_with('\r'))
            line.remove_suffix(1);
        const auto begins_with = [&](std::string_view word) {
            const bool does = line.starts_with(word);
            line.remove_prefix(does ? word.size() : 0);
            return does;
        };
        switch (++number) {
        case 1: {
            if (!begins_with("bad starts "))
                return {};
            const auto [stop, wrong] = std::from_chars(line.data(), line.data() + line.size(), before);
            if (wrong != std::errc{} || stop != line.data() + line.size() || before < 0 || before > most_bad_starts)
                return {};
            break;
        }
        case 2:
            if (!begins_with("port "))
                return {};
            break;
        case 3:
            if (!begins_with("mods "))
                return {};
            break;
        default:
            last.mod.clear();
            if (line == "begins")
                last.state = State::begins;
            else if (line == "loaded")
                last.state = State::loaded, last.was_loaded = true;
            else if (line == "runs")
                last.state = State::runs, last.ran = true;
            else if (line == "ended")
                last.state = State::ended;
            else if (line == "stopped -")
                last.state = State::stopped;
            else if (begins_with("loads "))
                last.state = State::loads, last.mod = line;
            else if (begins_with("stopped "))
                last.state = State::stopped, last.mod = line;
            else
                last.state = State::none; // a later version of the port has written it, or nobody knows who
            if (!last.mod.empty() && !is_id(last.mod))
                last.state = State::none;
        }
    }
    if (last.state == State::none)
        return {};
    last.bad_starts = last.ran || last.state == State::ended ? 0 : before + 1;
    return last;
}

Advice advice_after(const LastStart &last, const Wish &wish)
{
    using State = LastStart::State;
    if (!wish.on || !wish.single.empty() || !wish.without.empty()) // then somebody has decided already
        return {};
    if (last.state == State::none || last.state == State::ended || last.state == State::runs || (last.ran && last.mod.empty()))
        return {};
    // Whoever has switched off the mod in question, or all of them, needs no question.
    List list = decide(find_candidates(wish, [](const Candidate &) { return false; }), {.advice = true});
    const auto mod = std::find_if(list.on.begin(), list.on.end(), [&](const Mod &one) { return last.mod.empty() || one.id == last.mod; });
    if (mod == list.on.end())
        return {};
    const std::string name = mod->name;
    const bool are_apart = saves_apart(list);
    if (last.ran) {
        leave_out(list, last.mod, {});
        return {Advice::Kind::ask, last.mod, "The game stopped in the mod " + name + ". Start without it this time?", are_apart && !saves_apart(list)};
    }
    if (last.bad_starts > 1)
        return {Advice::Kind::without_mods, {}, "The last starts with mods did not get going, so this one goes without them.", are_apart};
    const std::string where = last.mod.empty() ? "" : last.was_loaded ? "(It stopped in " + name + ".) " : "(" + name + " was being loaded.) ";
    return {Advice::Kind::ask, {}, "The last start with mods did not get going. " + where + "Start without mods this time?", are_apart};
}

struct StartFile::Parts {
    std::mutex lock; // for everything below
    fs::path file;
    BY_HANDLE_FILE_INFORMATION record{};
    std::string loads; // the mod into whose files somebody looks at the moment
    bool ends = false, has_failed = false;
    std::string cannot; // what is wrong with the file, until it has been told
    std::atomic<bool> runs = false;

    void add(const std::string &line, bool is_last = false) // with the lock
    {
        if (!ends)
            note(write_through(file, record, line + "\n")); // if it fails, the next line can still go well, and the last one is what counts
        ends = ends || is_last;
        loads.clear();
    }
    void note(DWORD problem)
    {
        if (problem && !std::exchange(has_failed, true))
            cannot = utf8(file) + " cannot be written (" + words_for(problem) + "). So the next start will not know how this one went.";
    }
    void tell_once() // the log is open now
    {
        if (!cannot.empty())
            tell("%s", std::exchange(cannot, {}).c_str());
    }
};

StartFile::StartFile(const fs::path &file, const LastStart &last, const List &list, const std::string &port_version)
{
    const auto remove_old = [&] {
        with_patience([&] { return DeleteFileW(file.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND; });
    };
    // Whoever kills a start while it writes this file leaves its new one beside it.
    const auto remove_interrupted = [&] {
        for (unsigned attempt = 0; attempt < pending_names; ++attempt) {
            const fs::path interrupted = pending_name(file, attempt);
            const DWORD old = GetFileAttributesW(interrupted.c_str());
            if (old == INVALID_FILE_ATTRIBUTES || (old & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
                continue;
            try {
                const std::string begun = read_whole(interrupted, largest);
                if (begun.empty() || begun.starts_with("bad starts "))
                    DeleteFileW(interrupted.c_str());
            } catch (const std::exception &) {
                // Leave an unknown partial file alone.
            }
        }
    };
    const DWORD flags = GetFileAttributesW(file.c_str());
    if (flags != INVALID_FILE_ATTRIBUTES && (flags & FILE_ATTRIBUTE_READONLY) && !(flags & FILE_ATTRIBUTE_REPARSE_POINT)) {
        std::error_code error;
        if (fs::hard_link_count(file, error) == 1 && !error)
            SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL);
    }
    if (list.on.empty()) {
        remove_old();
        remove_interrupted();
        return;
    }
    parts_ = std::make_shared<Parts>();
    parts_->file = file;
    SYSTEMTIME now;
    GetLocalTime(&now);
    char date[32];
    std::snprintf(date, sizeof date, "%04d-%02d-%02d %02d:%02d:%02d", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    std::string text = "bad starts " + std::to_string(std::min(last.bad_starts, most_bad_starts)) + "\nport " + port_version + ", " + date + "\nmods ";
    for (const Mod &mod : list.on)
        text += (&mod == &list.on.front() ? "" : ", ") + mod.id + " " + mod.version;
    text += "\nbegins\n";
    fs::path fresh;
    DWORD problem = write_through(file, parts_->record, text, &fresh);
    if (problem == ERROR_FILE_EXISTS) { // those have taken every name there is for a new one. Without this nobody could write the file any more
        remove_interrupted();
        problem = write_through(file, parts_->record, text, &fresh);
    }
    if (!problem)
        problem = with_patience([&] { return MoveFileExW(fresh.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH); });
    if (problem) {
        remove_old();
        if (parts_->record.nNumberOfLinks) DeleteFileW(fresh.c_str());
        parts_->note(problem);
        parts_->ends = true;
    }
}

void StartFile::loads(std::string_view mod)
{
    if (!parts_)
        return;
    const std::lock_guard hold(parts_->lock);
    parts_->add("loads " + std::string(mod));
    parts_->loads = mod;
}

void StartFile::loaded()
{
    if (!parts_)
        return;
    const std::lock_guard hold(parts_->lock);
    parts_->add("loaded");
}

void StartFile::runs()
{
    if (!parts_ || parts_->runs.exchange(true))
        return;
    const std::lock_guard hold(parts_->lock);
    parts_->add("runs");
    parts_->tell_once();
}

void StartFile::ended()
{
    if (!parts_)
        return;
    const std::lock_guard hold(parts_->lock);
    parts_->add("ended", true);
    parts_->tell_once();
}

void StartFile::stopped(std::string_view mod)
{
    if (!parts_)
        return;
    const std::lock_guard hold(parts_->lock);
    const std::string in(mod.empty() ? std::string_view(parts_->loads) : mod);
    parts_->add("stopped " + (in.empty() ? "-" : in), true);
    parts_->tell_once();
}

} // namespace ae3::mods
