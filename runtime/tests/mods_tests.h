#pragma once
// What the tests of mods have in common (runtime/mods, runtime/jumps.h).
//
// Each program gets what it needs as words of the form name=value: examples=<docs/mods/examples>, game=<tiny.elf> ... It runs each of its cases in a process
// of its own, all of them side by side, because a process can load a game only once. With the name of one case behind the rest it runs only that one. So a
// new case is a line in main() of its file, and CMakeLists.txt stays as it is.
#include "check.h"
#include "image.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

inline std::map<std::string, std::string> arguments_;
inline std::filesystem::path argument(const std::string &name)
{
    CHECK(arguments_.contains(name));
    return arguments_[name];
}

struct Folder { // is gone at the end
    std::filesystem::path path = std::filesystem::temp_directory_path() / ("ae3-mods-" + std::to_string(std::random_device()()));
    Folder() { std::filesystem::create_directories(path); }
    ~Folder()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    Folder(const Folder &) = delete;
    void write(const std::filesystem::path &name, const std::string &bytes) const
    {
        std::filesystem::create_directories((path / name).parent_path());
        std::ofstream(path / name, std::ios::binary) << bytes;
    }
};

struct Case {
    std::string name;
    std::function<void()> run;
};

inline int run_cases(int count, char **words, const std::vector<Case> &cases) // the result of the program
{
    const Folder all; // the cases have theirs in it. A log stays open until its process ends, and so long nobody can remove the folder with it
    CHECK(SetEnvironmentVariableW(L"TMP", all.path.c_str()));
    for (int i = 1; i < count; i++) {
        const std::string word = words[i];
        if (const std::size_t sign = word.find('='); sign != word.npos) {
            arguments_[word.substr(0, sign)] = word.substr(sign + 1);
            continue;
        }
        const auto wanted = std::find_if(cases.begin(), cases.end(), [&](const Case &one) { return one.name == word; });
        CHECK(wanted != cases.end());
        wanted->run();
        _fcloseall();
        return 0;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE; // none of them stays behind, however this program ends
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    CHECK(SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits));
    std::vector<HANDLE> running;
    for (const Case &one : cases) {
        std::string command = GetCommandLineA() + (" " + one.name);
        STARTUPINFOA start{};
        start.cb = sizeof start;
        PROCESS_INFORMATION process{};
        CHECK(CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr, nullptr, &start, &process));
        CHECK(AssignProcessToJobObject(job, process.hProcess));
        ResumeThread(process.hThread);
        running.push_back(process.hProcess);
    }
    int result = 0;
    for (std::size_t i = 0; i < cases.size(); i++) {
        DWORD code = STILL_ACTIVE;
        WaitForSingleObject(running[i], 50'000);
        GetExitCodeProcess(running[i], &code);
        std::printf("%-30s %s\n", cases[i].name.c_str(), code == 0 ? "ok" : code == STILL_ACTIVE ? "DID NOT END" : "FAILED");
        result |= code != 0;
    }
    return result;
}

inline std::string content(const std::filesystem::path &file)
{
    std::ifstream in(file, std::ios::binary);
    CHECK(in.good());
    return {std::istreambuf_iterator<char>(in), {}};
}

// What an action says when it refuses something. Empty: it has not
inline std::string refused(const std::function<void()> &action)
{
    try {
        action();
    } catch (const std::runtime_error &problem) {
        return problem.what();
    }
    return {};
}

// The table about one of the folders in docs/mods/examples, as "values": the cells of each line. The first one has the path of the example.
inline std::vector<std::vector<std::string>> examples(const std::string &folder)
{
    const auto own_page = argument("examples") / folder / "README.md";
    std::ifstream in(exists(own_page) ? own_page : argument("examples") / "README.md");
    std::vector<std::vector<std::string>> rows;
    for (std::string line; std::getline(in, line);) {
        if (!line.starts_with("| `" + folder + "/"))
            continue;
        auto &cells = rows.emplace_back();
        for (std::size_t from = 1, to; (to = line.find('|', from)) != line.npos; from = to + 1) {
            const std::size_t first = line.find_first_not_of(' ', from), last = line.find_last_not_of(' ', to - 1);
            cells.push_back(first < to ? line.substr(first, last + 1 - first) : "");
        }
        cells[0] = cells[0].substr(1, cells[0].size() - 2); // without the marks around it
    }
    CHECK(!rows.empty()); // otherwise the table looks different now
    return rows;
}

// The tiny game of game.c in the memory, with its functions under the names that the decompilation gives to those without one
inline ae3::GameMap load_tiny_game()
{
    ae3::claim_address_space();
    ae3::GameMap map;
    ae3::load_image(argument("game"), map);
    for (const auto &symbol : map.symbols)
        if (symbol.name.starts_with("f_")) {
            ae3::Function &f = map.functions.emplace_back();
            f.address = static_cast<ae3::Address>(std::stoul(symbol.name.substr(2), nullptr, 16));
            f.at = symbol.start;
            f.size = symbol.size;
            f.name = "func_" + symbol.name.substr(2);
        }
    map.sort();
    return map;
}
