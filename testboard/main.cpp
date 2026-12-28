// The test board: replays recordings of the original on the compiled game and shows, function by function, what is the same.
// README.md says how to use it.
//
// One process hands out the recordings, one line each, to workers: the same program with --worker. A worker holds the game
// and answers every line with one line. If a worker ends, its recording counts as "stopped the test board" and a new one starts.
// Its first line says that the game is loaded: without it, the image is broken and no other worker would do better.
#include "faults.h"
#include "image.h"
#include "jumps.h"
#include "page.h"
#include "replay.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using board::Outcome;

struct Options {
    std::filesystem::path image, program, recordings, out;
    std::string function; // only this one
    unsigned jobs = 8;
    board::Mode mode;
    bool worker = false;
};

constexpr const char *usage =
    "testboard --image <folder with game.elf and game.json> --program <your SCUS_975.01> --recordings <folder>\n"
    "          [--out <folder>] [--function <PS2 address>] [--callees answer|run] [--rounding console|nearest]\n"
    "          [--jobs <1 to 8>]\n";

Options read_options(int count, wchar_t **words)
{
    Options o;
    for (int i = 1; i < count; i++) {
        const std::wstring name = words[i];
        if (name == L"--worker") {
            o.worker = true;
            continue;
        }
        if (++i >= count)
            throw std::runtime_error(usage);
        const std::filesystem::path value = words[i];
        if (name == L"--image")
            o.image = value;
        else if (name == L"--program")
            o.program = value;
        else if (name == L"--recordings")
            o.recordings = value;
        else if (name == L"--out")
            o.out = value;
        else if (name == L"--function")
            o.function = value.string();
        else if (name == L"--jobs")
            o.jobs = std::min(8u, std::max(1u, static_cast<unsigned>(std::stoul(value.string()))));
        else if (name == L"--callees" && (value == L"answer" || value == L"run"))
            o.mode.run_callees = value == L"run";
        else if (name == L"--rounding" && (value == L"console" || value == L"nearest"))
            o.mode.nearest = value == L"nearest";
        else
            throw std::runtime_error(usage);
    }
    if (o.image.empty() || o.program.empty() || o.recordings.empty())
        throw std::runtime_error(usage);
    return o;
}

const char *kind_name(const Outcome &r)
{
    if (r.partly)
        return "same, but not compared completely";
    return r.kind == Outcome::Kind::same ? "same" : r.kind == Outcome::Kind::different ? "different" : "not run";
}

// The game in this process, ready to be called
class Game {
public:
    explicit Game(const Options &o) : map_(ae3::read_map(o.image / "game.json")), store_(o.recordings)
    {
        ae3::load_image(o.image / "game.elf", map_);
        ae3::load_program(o.program);
        ae3::clear_code(map_);
        ae3::Jumps jumps(map_);
        for (const ae3::Function &f : map_.functions)
            jumps.watch(f.address, board::Board::called_by_game);
        jumps.write_all();
        ae3::add_entry([](ae3::GameCall &call) { // the first entry point: missing pieces of the image come here with their name
            ae3::stop_game(call, ae3::Fault::Kind::missing_piece, "needs " + std::string(ae3::at<const char>(call.integers[0])));
        });
        ae3::watch_faults(map_);
        ae3::allow_null_pointers(); // as the original on the console model that made the recordings; the result says whether there was one
        board::watch_time();
        board_.emplace(map_, store_, o.mode);
        if (map_.link != "board")
            throw std::runtime_error("The image has to be built with --link board: otherwise calls inside it cannot be watched.");
    }
    Outcome run(const std::string &recording)
    {
        try {
            return board_->run(store_.read(recording));
        } catch (const std::exception &problem) {
            return {Outcome::Kind::not_run, "the recording cannot be read", problem.what()};
        }
    }

private:
    ae3::GameMap map_;
    board::Store store_;
    std::optional<board::Board> board_;
};

std::string clean(std::string text) // for a line with tabs as separators
{
    for (char &c : text)
        if (c == '\t' || c == '\n' || c == '\r')
            c = ' ';
    return text;
}

// One recording for each line of the input, one answer for each line of the output
int work(const Options &o)
{
    Game game(o);
    std::puts("ready");
    std::fflush(stdout);
    char line[300];
    while (std::fgets(line, sizeof line, stdin)) {
        std::string name(line);
        while (!name.empty() && (name.back() == '\n' || name.back() == '\r'))
            name.pop_back();
        const Outcome r = game.run(name);
        std::printf("%d\t%u\t%u\t%u\t%d\t%d\t%d\t%d\t%s\t%s\n", static_cast<int>(r.kind), r.calls, r.inlined, r.helpers, r.null_pointers,
                    r.passed_locals, r.partly, r.with_callees, clean(r.cause).c_str(), clean(r.detail).c_str());
        std::fflush(stdout);
    }
    return 0;
}

int run_one_function(const Options &o)
{
    Game game(o);
    int runs = 0;
    for (const std::string &name : board::Store(o.recordings).names())
        if (name.starts_with(o.function)) {
            const Outcome r = game.run(name);
            std::printf("%s: %s%s, %u calls compared%s%s\n", name.c_str(), kind_name(r), r.with_callees ? " (with the compiled callees)" : "",
                        r.calls, r.cause.empty() ? "" : ": ", r.cause.c_str());
            if (!r.detail.empty())
                std::printf("    %s\n", r.detail.c_str());
            runs++;
        }
    if (!runs)
        std::printf("There is no recording of %s.\n", o.function.c_str());
    return runs ? 0 : 1;
}

// The other end of a worker
class Worker {
public:
    explicit Worker(const std::wstring &command)
    {
        // Two pipes. Only the ends for the worker are inherited, and only by this one: starting is one at a time.
        static std::mutex starting;
        std::lock_guard lock(starting);
        SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
        HANDLE in = nullptr, out = nullptr, error = GetStdHandle(STD_ERROR_HANDLE);
        SetHandleInformation(error, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        if (!CreatePipe(&in, &to_, &inherit, 0) || !CreatePipe(&from_, &out, &inherit, 0))
            throw std::runtime_error("Windows has no pipe left.");
        SetHandleInformation(to_, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(from_, HANDLE_FLAG_INHERIT, 0);
        process_ = ae3::start_reserved(command, in, out, error, IDLE_PRIORITY_CLASS | CREATE_NO_WINDOW).handle;
        CloseHandle(in);
        CloseHandle(out);
        if (read_line() != "ready")
            throw std::runtime_error("The game could not be loaded.");
    }
    ~Worker()
    {
        CloseHandle(to_);
        WaitForSingleObject(process_, 5000);
        TerminateProcess(process_, 1);
        CloseHandle(process_);
        CloseHandle(from_);
    }
    Worker(const Worker &) = delete;
    Worker &operator=(const Worker &) = delete;

    bool ask(const std::string &name, Outcome &result) // false: the worker has ended
    {
        const std::string line = name + "\n";
        DWORD count = 0;
        if (!WriteFile(to_, line.data(), static_cast<DWORD>(line.size()), &count, nullptr))
            return false;
        std::vector<std::string> fields(1);
        for (const char c : read_line())
            if (c == '\t')
                fields.emplace_back();
            else
                fields.back() += c;
        if (fields.size() != 10)
            return false;
        result.kind = static_cast<Outcome::Kind>(std::stoi(fields[0]));
        result.calls = static_cast<std::uint32_t>(std::stoul(fields[1]));
        result.inlined = static_cast<std::uint32_t>(std::stoul(fields[2]));
        result.helpers = static_cast<std::uint32_t>(std::stoul(fields[3]));
        result.null_pointers = fields[4] == "1";
        result.passed_locals = fields[5] == "1";
        result.partly = fields[6] == "1";
        result.with_callees = fields[7] == "1";
        result.cause = fields[8];
        result.detail = fields[9];
        return true;
    }

private:
    std::string read_line() // empty: the worker has ended
    {
        std::string line;
        DWORD count = 0;
        for (char part[1024]; line.empty() || line.back() != '\n'; line.append(part, count))
            if (!ReadFile(from_, part, sizeof part, &count, nullptr) || !count)
                return {};
        std::erase_if(line, [](char c) { return c == '\n' || c == '\r'; });
        return line;
    }

    HANDLE to_ = nullptr, from_ = nullptr, process_ = nullptr;
};

std::wstring quoted(const std::filesystem::path &path) { return L"\"" + path.wstring() + L"\""; }

int run_all(const Options &o)
{
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const std::wstring command = quoted(self) + L" --worker --image " + quoted(o.image) + L" --program " + quoted(o.program) +
                                 L" --recordings " + quoted(o.recordings) + L" --callees " + (o.mode.run_callees ? L"run" : L"answer") + L" --rounding " +
                                 (o.mode.nearest ? L"nearest" : L"console");
    const ae3::GameMap map = ae3::read_map(o.image / "game.json"); // before the work, so that a wrong path is noticed
    const std::vector<std::string> names = board::Store(o.recordings).names();
    std::vector<Outcome> results(names.size());
    std::atomic<std::size_t> next = 0;
    std::atomic<unsigned> restarts = 0;
    std::vector<std::thread> threads;
    std::vector<std::string> problems(o.jobs);
    std::vector<std::optional<Worker>> workers(o.jobs);
    workers[0].emplace(command); // alone: if the game cannot be loaded, that is said once
    for (unsigned i = 0; i < o.jobs; i++)
        threads.emplace_back([&, i] {
            try {
                std::optional<Worker> &worker = workers[i];
                if (!worker)
                    worker.emplace(command);
                for (std::size_t n; (n = next++) < names.size();)
                    if (!worker->ask(names[n], results[n])) {
                        results[n] = {Outcome::Kind::not_run, "stops the test board", "The process ended without an answer."};
                        if (++restarts > 100)
                            throw std::runtime_error("The workers end again and again; see the messages above.");
                        worker.emplace(command);
                    }
            } catch (const std::exception &problem) {
                problems[i] = problem.what();
            }
        });
    for (std::thread &t : threads)
        t.join();
    for (const std::string &problem : problems)
        if (!problem.empty())
            throw std::runtime_error(problem);

    const board::Table table(map, names, results);
    std::printf("%s", table.summary().c_str());
    if (!o.out.empty()) {
        std::filesystem::create_directories(o.out);
        table.write_json(o.out / "board.json");
        table.write_page(o.out / "board.html");
        std::printf("Table: %s\nPage:  %s\n", (o.out / "board.json").string().c_str(), (o.out / "board.html").string().c_str());
    }
    return 0;
}

} // namespace

int wmain(int count, wchar_t **words)
{
    try {
        const Options o = read_options(count, words);
        SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS);
        if (!o.worker && o.function.empty())
            return run_all(o);
        ae3::claim_address_space();
        return o.worker ? work(o) : run_one_function(o);
    } catch (const std::exception &problem) {
        std::fprintf(stderr, "%s\n", problem.what());
        return 1;
    }
}
