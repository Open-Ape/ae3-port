#include "memory.h"

#include <windows.h>
// after windows.h
#include <psapi.h>

#include <cstdio>
#include <stdexcept>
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

// These two came with Windows 10 1803. They can reserve a range as a placeholder that is later exchanged for memory without
// ever being free in between, in this process and in another one. Asked for by name, so that an older Windows gets a sentence.
using VirtualAlloc2Type = void *(WINAPI *)(HANDLE, void *, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER *, ULONG);
using MapViewOfFile3Type = void *(WINAPI *)(HANDLE, HANDLE, void *, ULONG64, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER *, ULONG);

template <class T> T windows_function(const char *name)
{
    auto address = GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), name);
    if (!address)
        throw std::runtime_error(std::string("This program needs Windows 10 version 1803 or newer (") + name + " is missing).");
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
    char text[160];
    for (std::uint64_t a = part.range.start; a < part.range.end;) {
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQueryEx(process, address_of(static_cast<Address>(a)), &info, sizeof info))
            break;
        if (info.State != MEM_FREE) {
            std::string what = "private memory";
            wchar_t name[MAX_PATH];
            if (info.Type != MEM_PRIVATE) {
                DWORD length = K32GetMappedFileNameW(process, info.BaseAddress, name, MAX_PATH);
                what = length ? narrow(std::wstring(name, length)) : "a shared memory";
            }
            std::snprintf(text, sizeof text, "Windows has put %.60s at 0x%08llX, where %s has to be.", what.c_str(),
                          static_cast<unsigned long long>(a), part.what);
            return text;
        }
        a = reinterpret_cast<std::uint64_t>(info.BaseAddress) + info.RegionSize;
    }
    std::snprintf(text, sizeof text, "Windows refused 0x%08X, where %s has to be (error %lu).", part.range.start, part.what,
                  GetLastError());
    return text;
}

// Reserves every range in the process. Returns what is in the way, or nothing. Takes nothing if it cannot take all.
std::string reserve(HANDLE process)
{
    auto allocate = windows_function<VirtualAlloc2Type>("VirtualAlloc2");
    for (size_t i = 0; i < std::size(parts); i++) {
        const Range &r = parts[i].range;
        if (allocate(process, address_of(r.start), r.size(), MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, nullptr, 0))
            continue;
        std::string problem = occupant(process, parts[i]);
        while (i--)
            VirtualFreeEx(process, address_of(parts[i].range.start), 0, MEM_RELEASE);
        return problem;
    }
    return {};
}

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
    protect(ram, Access::read_write);
    commit(scratchpad, Access::read_write);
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

Process start_reserved(const std::wstring &command, void *in, void *out, void *error, std::uint32_t priority)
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
        throw std::runtime_error("Windows did not prepare another process, error " + std::to_string(GetLastError()) + ".");
    PROCESS_INFORMATION made{};
    std::wstring line = command; // CreateProcess writes into it
    SetEnvironmentVariableW(reserved_mark, L"1");
    BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT | priority,
                             nullptr, nullptr, &start.StartupInfo, &made);
    DWORD code = GetLastError();
    DeleteProcThreadAttributeList(start.lpAttributeList);
    SetEnvironmentVariableW(reserved_mark, nullptr);
    if (!ok)
        throw std::runtime_error("Windows did not start the program again, error " + std::to_string(code) + ".");
    std::string problem = reserve(made.hProcess);
    if (!problem.empty()) {
        TerminateProcess(made.hProcess, 2);
        CloseHandle(made.hThread);
        CloseHandle(made.hProcess);
        throw std::runtime_error(problem + " This was also so in a fresh process, so the game cannot run here.");
    }
    ResumeThread(made.hThread);
    CloseHandle(made.hThread);
    return {made.hProcess, made.dwProcessId};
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
