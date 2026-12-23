#include "profile.h"

#include "hardware.h"

#include <windows.h>
#include <dbghelp.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <map>
#include <share.h>
#include <string>
#include <thread>
#include <vector>

namespace ae3 {

struct Range64 {
    std::uint64_t start = 0, end = 0;
    bool contains(std::uint64_t a) const { return a >= start && a < end; }
};

static Range64 own_code()
{
    const auto base = reinterpret_cast<std::uint64_t>(GetModuleHandleW(nullptr));
    const auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
    const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(base + static_cast<std::uint64_t>(dos->e_lfanew));
    return {base + nt->OptionalHeader.BaseOfCode, base + nt->OptionalHeader.BaseOfCode + nt->OptionalHeader.SizeOfCode};
}

struct Profile::Parts {
    std::filesystem::path file;
    const GameMap *map;
    HANDLE game = nullptr;
    std::atomic<bool> ends{false};
    std::uint64_t from = 0;
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::uint64_t> places; // with the place in this program that called, for a library of Windows
    std::uint64_t looks = 0;
    Range64 own;
    std::thread thread;

    // Every address of this program's code on the top of the stack counts, also one that is left over: good enough to find who asks for so many copies.
    std::uint64_t caller(std::uint64_t place, std::uint64_t stack) const
    {
        if (place < 0x7FFF'FFFF || own.contains(place))
            return 0;
        std::uint64_t words[160];
        SIZE_T got = 0;
        ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(stack), words, sizeof words, &got);
        for (std::size_t i = 0; i < got / 8; i++)
            if (own.contains(words[i]))
                return words[i];
        return 0;
    }

    void run()
    {
        HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        while (!ends) {
            LARGE_INTEGER due;
            due.QuadPart = -10'000;
            SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
            WaitForSingleObject(timer, INFINITE);
            if (hardware.fields() < from)
                continue;
            if (SuspendThread(game) == static_cast<DWORD>(-1))
                break;
            CONTEXT c;
            c.ContextFlags = CONTEXT_CONTROL;
            const bool got = GetThreadContext(game, &c); // nothing that allocates while it stands
            const std::uint64_t by = got ? caller(c.Rip, c.Rsp) : 0;
            ResumeThread(game);
            if (got) {
                places[{c.Rip, by}]++;
                looks++;
            }
        }
        CloseHandle(timer);
    }

    std::string name_of(std::uint64_t place) const
    {
        if (image_range.contains(place)) {
            const std::string text = map->describe(static_cast<Address>(place));
            return text.substr(0, text.rfind(" +0x"));
        }
        if (ram.contains(place))
            return "jumps between functions";
        if (entry_range.contains(place))
            return "the way out of the game";
        alignas(SYMBOL_INFO) char room[sizeof(SYMBOL_INFO) + 512]{};
        auto &symbol = *reinterpret_cast<SYMBOL_INFO *>(room);
        symbol.SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol.MaxNameLen = 511;
        HMODULE module = nullptr;
        wchar_t name[MAX_PATH]{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<const wchar_t *>(place), &module);
        GetModuleFileNameW(module, name, MAX_PATH);
        const std::string where = std::filesystem::path(name).filename().string();
        DWORD64 distance;
        if (SymFromAddr(GetCurrentProcess(), place, &distance, &symbol))
            return where + " " + symbol.Name;
        return where;
    }

    void tell() const
    {
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
        SymInitialize(GetCurrentProcess(), nullptr, TRUE);
        std::map<std::string, std::uint64_t> functions, modules;
        for (const auto &[both, count] : places) {
            const auto [place, by] = both;
            const std::string name = name_of(place);
            functions[name + (by ? "  <- " + name_of(by) : "")] += count;
            modules[image_range.contains(place) ? "the game" : name.substr(0, name.find(' '))] += count;
        }
        std::FILE *out = _wfsopen(file.c_str(), L"wb", _SH_DENYNO);
        if (!out)
            return;
        std::fprintf(out, "%llu looks\n", static_cast<unsigned long long>(looks));
        const auto list = [&](const std::map<std::string, std::uint64_t> &all, std::size_t most) {
            std::vector<std::pair<std::uint64_t, std::string>> sorted;
            for (const auto &[name, count] : all)
                sorted.emplace_back(count, name);
            std::sort(sorted.rbegin(), sorted.rend());
            for (std::size_t i = 0; i < std::min(most, sorted.size()); i++)
                std::fprintf(out, "%6.2f %%  %s\n", 100.0 * static_cast<double>(sorted[i].first) / static_cast<double>(std::max<std::uint64_t>(looks, 1)), sorted[i].second.c_str());
            std::fprintf(out, "\n");
        };
        list(modules, 30);
        list(functions, 200);
        std::fclose(out);
    }
};

Profile::Profile(std::filesystem::path file, const GameMap &map, std::uint64_t from_field) : parts_(new Parts)
{
    parts_->from = from_field;
    parts_->file = std::move(file);
    parts_->map = &map;
    parts_->own = own_code();
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &parts_->game, 0, FALSE, DUPLICATE_SAME_ACCESS);
    parts_->thread = std::thread([p = parts_] { p->run(); });
}

Profile::~Profile()
{
    parts_->ends = true;
    parts_->thread.join();
    CloseHandle(parts_->game);
    parts_->tell();
    delete parts_;
}

} // namespace ae3
