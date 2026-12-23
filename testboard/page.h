#pragma once
// The result of all replays: one table by function, as JSON for programs and as one HTML page for people.
#include "image.h"
#include "replay.h"

#include <filesystem>
#include <string>
#include <vector>

namespace board {

class Table {
public:
    // names and results of the recordings belong together by their place
    Table(const ae3::GameMap &map, const std::vector<std::string> &names, const std::vector<Outcome> &results);
    std::string summary() const;
    void write_json(const std::filesystem::path &file) const;
    void write_page(const std::filesystem::path &file) const;

private:
    // A function is the same only if every one of its recordings is, and was compared completely.
    enum class State { same, partly, different, not_run, no_recording };
    struct Row {
        const ae3::Function *function = nullptr;
        ae3::Address address = 0;
        std::uint32_t same = 0, partly = 0, different = 0, not_run = 0, calls = 0, inlined = 0, helpers = 0, with_callees = 0;
        bool passed_locals = false, null_pointers = false;
        std::string cause, detail; // of the first recording that is different, or else that does not run, or that is not complete
        std::string recording;
    };
    struct Cause {
        std::string text, example;
        std::uint32_t recordings = 0, functions = 0;
        State state = State::different;
    };
    static State state(const Outcome &r);
    static State state(const Row &row);
    static const char *name(State state);
    std::string json() const;

    std::vector<Row> rows_; // all functions of the game, by address
    std::vector<Cause> causes_;
    std::uint32_t recordings_[4]{}; // by State
    std::uint32_t functions_[5]{};
    std::uint32_t calls_ = 0, with_callees_ = 0;
    std::string build_;
};

} // namespace board
