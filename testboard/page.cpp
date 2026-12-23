#include "page.h"

#include "json.h"
#include "page_text.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>

namespace board {
namespace {

std::string hex(std::uint32_t value)
{
    char text[12];
    std::snprintf(text, sizeof text, "%08X", value);
    return text;
}

std::string quoted(const std::string &text) // for JSON inside a script element: no < either
{
    std::string result = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\')
            result += '\\';
        if (c == '<')
            result += "\\u003c";
        else if (static_cast<unsigned char>(c) >= ' ')
            result += c;
    }
    return result + '"';
}

void write(const std::filesystem::path &file, const std::string &text)
{
    std::ofstream out(file, std::ios::binary);
    out << text;
    if (!out.flush())
        throw std::runtime_error("Cannot write " + file.string() + ".");
}

} // namespace

Table::State Table::state(const Outcome &r)
{
    if (r.partly)
        return State::partly;
    return r.kind == Outcome::Kind::same ? State::same : r.kind == Outcome::Kind::different ? State::different : State::not_run;
}

Table::State Table::state(const Row &row)
{
    return row.different ? State::different
         : row.not_run ? State::not_run
         : row.partly ? State::partly
         : row.same ? State::same : State::no_recording;
}

const char *Table::name(State state)
{
    static constexpr const char *names[] = {"same", "partly", "different", "not run", "no recording"};
    return names[static_cast<int>(state)];
}

Table::Table(const ae3::GameMap &map, const std::vector<std::string> &names, const std::vector<Outcome> &results)
    : build_(map.arithmetic + " arithmetic")
{
    std::map<ae3::Address, Row> rows;
    for (const ae3::Function &f : map.functions) {
        Row &row = rows[f.address];
        row.function = &f;
        row.address = f.address;
    }
    std::map<std::string, Cause> causes;
    std::map<std::string, std::set<ae3::Address>> where;
    for (std::size_t i = 0; i < names.size(); i++) {
        const Outcome &r = results[i];
        const auto address = static_cast<ae3::Address>(ae3::parse_hex(std::string_view(names[i]).substr(0, 8)));
        Row &row = rows[address];
        row.address = address;
        const State before = state(row), now = state(r);
        std::uint32_t *const counts[] = {&row.same, &row.partly, &row.different, &row.not_run};
        (*counts[static_cast<int>(now)])++;
        if (now != State::same && state(row) == now && before != now) { // the first of the worst
            row.cause = r.cause;
            row.detail = r.detail;
            row.recording = names[i];
        }
        row.calls += r.calls;
        row.inlined = std::max(row.inlined, r.inlined);
        row.helpers = std::max(row.helpers, r.helpers);
        row.passed_locals = row.passed_locals || r.passed_locals;
        row.null_pointers = row.null_pointers || r.null_pointers;
        row.with_callees += r.with_callees;
        with_callees_ += r.with_callees;
        calls_ += r.calls;
        recordings_[static_cast<int>(now)]++;
        if (now == State::same)
            continue;
        Cause &cause = causes[r.cause];
        if (!cause.recordings++) {
            cause.text = r.cause;
            cause.example = hex(address) + ": " + r.detail;
            cause.state = now;
        }
        where[r.cause].insert(address);
    }
    for (auto &[address, row] : rows) {
        functions_[static_cast<int>(state(row))]++;
        rows_.push_back(std::move(row));
    }
    for (auto &[text, cause] : causes) {
        cause.functions = static_cast<std::uint32_t>(where[text].size());
        causes_.push_back(std::move(cause));
    }
    std::sort(causes_.begin(), causes_.end(), [](const Cause &a, const Cause &b) {
        return std::tuple(a.state == State::partly, a.state, b.recordings) < std::tuple(b.state == State::partly, b.state, a.recordings);
    });
}

std::string Table::summary() const
{
    char text[400];
    std::string result;
    for (const auto &[what, n] : {std::pair("Recordings: ", recordings_), std::pair("Functions:  ", functions_)}) {
        std::snprintf(text, sizeof text, "%s%u, same %u, same but not compared completely %u, different %u, not run %u\n", what,
                      n[0] + n[1] + n[2] + n[3], n[0], n[1], n[2], n[3]);
        result += text;
    }
    result += "Calls compared: " + std::to_string(calls_) + "\n";
    if (with_callees_)
        result += "Of the recordings that are the same, " + std::to_string(with_callees_) +
                  " needed the compiled callees: the recording lacks a part of what was written into variables of the function.\n";
    for (const auto &[state, title] : {std::pair(State::different, "Different"), std::pair(State::not_run, "Not run"),
                                       std::pair(State::partly, "The same, but not compared completely")}) {
        result += "\n" + std::string(title) + ", by cause (recordings, functions):\n";
        for (const Cause &c : causes_)
            if (c.state == state) {
                std::snprintf(text, sizeof text, "  %5u %5u  ", c.recordings, c.functions);
                result += text + c.text + "\n               " + c.example.substr(0, 260) + "\n";
            }
    }
    return result;
}

std::string Table::json() const
{
    std::string out = "{\"build\":" + quoted(build_) + ",\"calls\":" + std::to_string(calls_) + ",\n\"recordings\":{\"same\":" +
                      std::to_string(recordings_[0]) + ",\"partly\":" + std::to_string(recordings_[1]) + ",\"different\":" +
                      std::to_string(recordings_[2]) + ",\"not run\":" + std::to_string(recordings_[3]) + "},\n\"causes\":[";
    for (std::size_t i = 0; i < causes_.size(); i++) {
        const Cause &c = causes_[i];
        out += std::string(i ? ",\n" : "\n") + "{\"cause\":" + quoted(c.text) + ",\"state\":\"" + name(c.state) +
               "\",\"recordings\":" + std::to_string(c.recordings) + ",\"functions\":" + std::to_string(c.functions) + ",\"example\":" +
               quoted(c.example) + "}";
    }
    out += "],\n\"functions\":[";
    bool first = true;
    for (const Row &r : rows_) {
        out += std::string(first ? "\n" : ",\n") + "{\"address\":\"" + hex(r.address) + "\",\"state\":\"" + name(state(r)) + "\"";
        first = false;
        if (r.function)
            out += ",\"name\":" + quoted(r.function->name) + ",\"source\":" + quoted(r.function->source);
        if (state(r) != State::no_recording)
            out += ",\"same\":" + std::to_string(r.same) + ",\"partly\":" + std::to_string(r.partly) + ",\"different\":" +
                   std::to_string(r.different) + ",\"not_run\":" + std::to_string(r.not_run) + ",\"calls\":" + std::to_string(r.calls);
        if (r.inlined)
            out += ",\"inlined\":" + std::to_string(r.inlined);
        if (r.helpers)
            out += ",\"helpers\":" + std::to_string(r.helpers);
        if (r.null_pointers)
            out += ",\"null_pointers\":true";
        if (r.passed_locals)
            out += ",\"own_variables\":true";
        if (r.with_callees)
            out += ",\"with_callees\":" + std::to_string(r.with_callees);
        if (!r.cause.empty())
            out += ",\"cause\":" + quoted(r.cause) + ",\"detail\":" + quoted(r.detail) + ",\"recording\":" + quoted(r.recording);
        out += "}";
    }
    return out + "]}\n";
}

void Table::write_json(const std::filesystem::path &file) const { write(file, json()); }

void Table::write_page(const std::filesystem::path &file) const
{
    std::string page = page_text;
    const std::string mark = "/*TABLE*/";
    page.replace(page.find(mark), mark.size(), "const board = " + json() + ";");
    write(file, page);
}

} // namespace board
