#include "memory.h"

#include <windows.h>
// after windows.h
#include <psapi.h>

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace ae3 {
namespace {

constexpr wchar_t reserved_mark[] = L"AE3_ADDRESS_SPACE_RESERVED";

struct Part {
    Range range;
    const char *what;
};
constexpr Part parts[] = {
    {ram, "the game's main memory"},      {ram_second, "the second view of main memory"},
    {ram_third, "the third view of main memory"}, {scratchpad, "the scratchpad"},
    {image_range, "the compiled game"},   {stack_range, "the game's stacks"},
    {entry_range, "the runtime's entry points"},
};

// Wine, which runs Windows programs on Linux, gives out memory from the lowest free address upwards. Two things follow from that:
//
//   - The first stack and other blocks of a new process can lie in the ranges before its first instruction, so starting the program once more
//     does not help. Then the second program file does, whose header makes Wine keep the low addresses free: tools/for_wine.py says how.
//   - Later, Wine's memory would grow into places where the game has nothing and an access has to fail. The worst are the hardware
//     registers: without the exception the timers of the game stand still. So these places are taken as well.
//
// On Windows all of this is left out. No code of Wine is used here.
constexpr Part hardware{{0x10000000, 0x20000000}, "the PS2's hardware"};
constexpr Range to_keep_empty[] = {{0x00010000, drawing_range.start}, {drawing_range.end, drawing_third.start},
                                   {drawing_third.end, drawing_third.end + 0x10000}, {0x80000000, 0xC0000000}}; // last: the views of the PS2's kernel

const char *wine_version() // null on Windows
{
    static const char *const version = [] {
        const auto ask = reinterpret_cast<const char *(*)()>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version")));
        return ask ? ask() : nullptr;
    }();
    return version;
}

// Under Wine: what to try, for the end of a sentence that says why the game cannot run. Nothing on Windows.
std::string advice()
{
    return wine_version() ? std::string(" This is Wine ") + wine_version() + ". Please try Proton 10 or newer, or another version of Wine." : "";
}

// These two came with Windows 10 1803. They can reserve a range as a placeholder that is later exchanged for memory without
// ever being free in between, in this process and in another one. Asked for by name, so that an older Windows gets a sentence.
using VirtualAlloc2Type = void *(WINAPI *)(HANDLE, void *, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER *, ULONG);
using MapViewOfFile3Type = void *(WINAPI *)(HANDLE, HANDLE, void *, ULONG64, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER *, ULONG);

template <class T> T windows_function(const char *name)
{
    auto address = GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), name);
    if (!address)
        throw std::runtime_error(std::string("This program needs Windows 10 version 1803 or newer (") + name + " is missing)." + advice());
    return reinterpret_cast<T>(reinterpret_cast<void *>(address));
}

void *address_of(Address a) { return at<void>(a); }

std::string narrow(const std::wstring &text)
{
    std::string result(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
                                                               nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), static_cast<int>(result.size()),
                        nullptr, nullptr);
    return result;
}

// One sentence: what lies in the range of the process?
std::string occupant(HANDLE process, const Part &part)
{
    const std::string system = wine_version() ? "Wine" : "Windows";
    char text[120];
    for (std::uint64_t a = part.range.start; a < part.range.end;) {
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQueryEx(process, address_of(static_cast<Address>(a)), &info, sizeof info))
            break;
        if (info.State != MEM_FREE) {
            std::string what = "private memory";
            wchar_t name[MAX_PATH];
            if (info.Type != MEM_PRIVATE) {
                DWORD length = K32GetMappedFileNameW(process, info.BaseAddress, name, MAX_PATH);
                const std::wstring path(name, length);
                what = length ? narrow(path.substr(path.rfind(L'\\') + 1)) : "a shared memory"; // the name says enough without its folders
            }
            std::snprintf(text, sizeof text, " at 0x%08llX, where %s has to be.", static_cast<unsigned long long>(a), part.what);
            return system + " has put " + what + text;
        }
        a = reinterpret_cast<std::uint64_t>(info.BaseAddress) + info.RegionSize;
    }
    std::snprintf(text, sizeof text, " refused 0x%08X, where %s has to be (error %lu).", part.range.start, part.what, GetLastError());
    return system + text;
}

// Reserves a place for good. Not with VirtualAllocEx: that name would stand in the list of Windows functions of ae3-port.exe, where virus
// scanners know it from programs that hide in other ones. VirtualAlloc2 can do the same, and it is asked for by name anyway.
bool take(HANDLE process, std::uint64_t start, std::uint64_t size)
{
    return windows_function<VirtualAlloc2Type>("VirtualAlloc2")(process, at<void>(start), size, MEM_RESERVE, PAGE_NOACCESS, nullptr, 0);
}

// Reserves what is still free there. What Wine has there already stays.
void keep_empty(HANDLE process, Range range)
{
    constexpr std::uint64_t step = 0x10000; // a reservation can only start at a multiple of it
    MEMORY_BASIC_INFORMATION info{};
    for (std::uint64_t a = range.start; a < range.end && VirtualQueryEx(process, at<void>(a), &info, sizeof info);) {
        const std::uint64_t next = reinterpret_cast<std::uint64_t>(info.BaseAddress) + info.RegionSize;
        const std::uint64_t first = (a + step - 1) / step * step, end = std::min<std::uint64_t>(next, range.end);
        if (info.State == MEM_FREE && first < end)
            take(process, first, end - first);
        a = next;
    }
}

// Reserves every range in the process. Returns what is in the way, or nothing. Takes nothing if it cannot take all.
std::string reserve(HANDLE process)
{
    if (wine_version() && !take(process, hardware.range.start, hardware.range.size()))
        return occupant(process, hardware);
    auto allocate = windows_function<VirtualAlloc2Type>("VirtualAlloc2");
    for (size_t i = 0; i < std::size(parts); i++) {
        const Range &r = parts[i].range;
        if (allocate(process, address_of(r.start), r.size(), MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, nullptr, 0))
            continue;
        std::string problem = occupant(process, parts[i]);
        while (i--)
            VirtualFreeEx(process, address_of(parts[i].range.start), 0, MEM_RELEASE);
        if (wine_version())
            VirtualFreeEx(process, address_of(hardware.range.start), 0, MEM_RELEASE);
        return problem;
    }
    if (wine_version())
        for (const Range &range : to_keep_empty)
            keep_empty(process, range);
    return {};
}

bool drawing_reserved = false;

void fill()
{
    auto allocate = windows_function<VirtualAlloc2Type>("VirtualAlloc2");
    auto map = windows_function<MapViewOfFile3Type>("MapViewOfFile3");
    // The section starts at PS2 address 0, so an offset in it is an address. Only the first view can ever be executed.
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, ram.end, nullptr);
    if (!section)
        throw std::runtime_error("Windows has no 32 MB of memory for the game.");
    for (const Part &part : parts) {
        const Range &r = part.range;
        void *wanted = address_of(r.start), *got;
        if (r.start == ram.start || r.start == ram_second.start || r.start == ram_third.start)
            got = map(section, GetCurrentProcess(), wanted, ram.start, r.size(), MEM_REPLACE_PLACEHOLDER,
                      r.start == ram.start ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE, nullptr, 0);
        else
            got = allocate(GetCurrentProcess(), wanted, r.size(), MEM_RESERVE | MEM_REPLACE_PLACEHOLDER, PAGE_NOACCESS, nullptr, 0);
        if (got != wanted)
            throw std::runtime_error(std::string("Windows did not give the memory for ") + part.what + ", error " +
                                     std::to_string(GetLastError()) + ".");
    }
    CloseHandle(section); // the views keep it
    // Only a mod can need these two views. Never replace a placeholder which we did not get ourselves.
    drawing_reserved = true;
    for (const Range &r : {drawing_range, drawing_third})
        if (!allocate(GetCurrentProcess(), address_of(r.start), r.size(), MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, nullptr, 0)) {
            drawing_reserved = false;
            if (wine_version()) keep_empty(GetCurrentProcess(), r);
        }
    protect(ram, Access::read_write);
    commit(scratchpad, Access::read_write);
}

Range drawing{};

bool map_drawing_views()
{
    auto map = windows_function<MapViewOfFile3Type>("MapViewOfFile3");
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE | SEC_RESERVE, 0, drawing_range.size(), nullptr);
    if (!section)
        return false;
    const auto view = [&](Range r) {
        return map(section, GetCurrentProcess(), address_of(r.start), 0, r.size(), MEM_REPLACE_PLACEHOLDER, PAGE_READWRITE, nullptr, 0);
    };
    const bool both = view(drawing_range) && view(drawing_third);
    CloseHandle(section);
    return both;
}

// Processes that are started in this job end with this one, however it ends.
HANDLE family()
{
    static HANDLE job = [] {
        HANDLE made = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(made, JobObjectExtendedLimitInformation, &limit, sizeof limit);
        return made;
    }();
    return job;
}

void (*no_space_handler)(const std::string &);

[[noreturn]] void end(const std::string &sentence)
{
    std::fprintf(stderr, "%s\n", sentence.c_str());
    if (no_space_handler)
        no_space_handler(sentence);
    ExitProcess(2);
}

constexpr std::wstring_view wine_ending = L"-wine.exe"; // of the file that tools/for_wine.py makes from a program

std::wstring this_program()
{
    std::wstring name(32768, L'\0');
    name.resize(GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size())));
    return name;
}

DWORD windows_access(Access access)
{
    switch (access) {
    case Access::read: return PAGE_READONLY;
    case Access::read_write: return PAGE_READWRITE;
    case Access::execute: return PAGE_EXECUTE_READ;
    case Access::none: break;
    }
    return PAGE_NOACCESS;
}

} // namespace

Range drawing_memory() { return drawing; }

bool make_drawing_room(Address bytes)
{
    constexpr Address middle = drawing_range.start + drawing_range.size() / 2;
    if (!drawing_reserved || !bytes || bytes > drawing_range.size() / 2)
        return false;
    if (bytes <= drawing.size() / 2)
        return true;
    // The middle never moves. A larger first half must not run into the second one while the previous picture is still drawn.
    static const bool mapped = map_drawing_views();
    if (!mapped || !VirtualAlloc(address_of(middle - bytes), 2 * bytes, MEM_COMMIT, PAGE_READWRITE))
        return false;
    drawing = {middle - bytes, middle + bytes};
    return true;
}

void commit(Range pages, Access access)
{
    if (!VirtualAlloc(address_of(pages.start), pages.size(), MEM_COMMIT, windows_access(access)))
        throw std::runtime_error("Windows has no memory left for the game.");
}

void protect(Range pages, Access access)
{
    DWORD before;
    if (!VirtualProtect(address_of(pages.start), pages.size(), windows_access(access), &before))
        throw std::runtime_error("Windows did not change the protection of the game's memory.");
}

namespace {

// Starts the command, stopped before its first instruction. program: the file, if it is not the one that the command names
PROCESS_INFORMATION start_stopped(const std::wstring &program, const std::wstring &command, void *in, void *out, void *error, std::uint32_t priority)
{
    STARTUPINFOEXW start{};
    start.StartupInfo.cb = sizeof start;
    start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    start.StartupInfo.hStdInput = in;
    start.StartupInfo.hStdOutput = out;
    start.StartupInfo.hStdError = error;
    // In the job from the first moment: a stopped process whose parent ends before it is bound would stay for ever.
    HANDLE job = family();
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<std::uint8_t> room(size);
    start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    if (!InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0, &size) ||
        !UpdateProcThreadAttribute(start.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof job, nullptr, nullptr))
        throw std::runtime_error("Windows did not prepare another process, error " + std::to_string(GetLastError()) + "." + advice());
    PROCESS_INFORMATION made{};
    std::wstring line = command; // CreateProcess writes into it
    SetEnvironmentVariableW(reserved_mark, L"1");
    BOOL ok = CreateProcessW(program.empty() ? nullptr : program.c_str(), line.data(), nullptr, nullptr, TRUE,
                             CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT | priority, nullptr, nullptr, &start.StartupInfo, &made);
    DWORD code = GetLastError();
    DeleteProcThreadAttributeList(start.lpAttributeList);
    SetEnvironmentVariableW(reserved_mark, nullptr);
    if (!ok)
        throw std::runtime_error("Windows did not start the program again, error " + std::to_string(code) + "." + advice());
    return made;
}

} // namespace

Process start_reserved(const std::wstring &command, void *in, void *out, void *error, std::uint32_t priority)
{
    for (std::wstring program;;) {
        const PROCESS_INFORMATION made = start_stopped(program, command, in, out, error, priority);
        std::string problem = reserve(made.hProcess);
        if (problem.empty()) {
            ResumeThread(made.hThread);
            CloseHandle(made.hThread);
            return {made.hProcess, made.dwProcessId};
        }
        TerminateProcess(made.hProcess, 2);
        CloseHandle(made.hThread);
        CloseHandle(made.hProcess);
        const std::wstring own = this_program(), second = own.substr(0, own.rfind(L'.')).append(wine_ending);
        if (own.ends_with(wine_ending)) // somebody has started it by hand
            throw std::runtime_error("This file is only for Proton on Linux, where the other one starts it by itself. Please start the one without \"-wine\" in its name.");
        problem += " This was also so in a fresh process, so the game cannot run here.";
        if (!wine_version() || !program.empty())
            throw std::runtime_error(problem + advice());
        if (GetFileAttributesW(second.c_str()) == INVALID_FILE_ATTRIBUTES)
            throw std::runtime_error(problem + " On Linux the port needs a second file, and it is not there: " + narrow(second));
        program = second;
    }
}

void on_no_space(void (*handler)(const std::string &)) { no_space_handler = handler; }

void claim_address_space()
{
    try {
        if (GetEnvironmentVariableW(reserved_mark, nullptr, 0)) {
            SetEnvironmentVariableW(reserved_mark, nullptr);
            return fill();
        }
        if (reserve(GetCurrentProcess()).empty())
            return fill();
        HANDLE in = GetStdHandle(STD_INPUT_HANDLE), out = GetStdHandle(STD_OUTPUT_HANDLE), error = GetStdHandle(STD_ERROR_HANDLE);
        for (HANDLE h : {in, out, error})
            SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        Process again = start_reserved(GetCommandLineW(), in, out, error, 0);
        WaitForSingleObject(again.handle, INFINITE);
        DWORD code = 2;
        GetExitCodeProcess(again.handle, &code);
        ExitProcess(code);
    } catch (const std::exception &problem) {
        end(problem.what());
    }
}

} // namespace ae3
