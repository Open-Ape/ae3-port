#pragma once
// For files of the player that others can have open for a moment: a virus scanner, or a program that copies the folder to another computer. Windows
// refuses to replace, to rename and to remove them for that time, so it is tried again for a second, as with the memory card itself
// (services/card_folder.cpp).
#include "mods/json_text.h"

#include <windows.h>

#include <filesystem>
#include <string>

namespace ae3::mods {

// 0 as soon as the action could be done, otherwise the number of what Windows has said last. The action gives false if Windows has refused it.
template <class Action> DWORD with_patience(Action action)
{
    for (int more = 20;; more--) {
        if (action())
            return 0;
        const DWORD problem = GetLastError();
        const bool may_pass = problem == ERROR_SHARING_VIOLATION || problem == ERROR_LOCK_VIOLATION || problem == ERROR_ACCESS_DENIED ||
                              problem == ERROR_USER_MAPPED_FILE;
        if (!may_pass || !more)
            return problem ? problem : ERROR_GEN_FAILURE;
        Sleep(50);
    }
}

// The names for a file that is written beside the one whose place it takes
constexpr unsigned pending_names = 16;
inline std::filesystem::path pending_name(std::filesystem::path file, unsigned attempt)
{
    file += attempt ? ".new." + std::to_string(attempt) : ".new";
    return file;
}

// Never truncate a file left by another writer, even when the two names lead to the same file.
inline DWORD make_pending(const std::filesystem::path &file, std::filesystem::path &fresh, HANDLE &out)
{
    for (unsigned attempt = 0; attempt < pending_names; ++attempt) {
        fresh = pending_name(file, attempt);
        const DWORD problem = with_patience([&] {
            out = CreateFileW(fresh.c_str(), GENERIC_WRITE | FILE_READ_ATTRIBUTES, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            return out != INVALID_HANDLE_VALUE;
        });
        if (problem != ERROR_FILE_EXISTS && problem != ERROR_ALREADY_EXISTS)
            return problem;
    }
    return ERROR_FILE_EXISTS;
}

// In the language of this Windows and in one line, without the full stop
inline std::string words_for(DWORD problem)
{
    wchar_t text[400];
    const DWORD size = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS | FORMAT_MESSAGE_MAX_WIDTH_MASK, nullptr, problem, 0,
                                      text, 400, nullptr);
    std::wstring words(text, size);
    while (!words.empty() && (words.back() == L' ' || words.back() == L'.'))
        words.pop_back();
    return words.empty() ? "Windows says no, with the number " + std::to_string(problem) : utf8(words);
}

} // namespace ae3::mods
