#pragma once
// JSON as makers of mods and the launcher write it: mod.json, values.json, needs.json and list.json (docs/mods/FORMATS.md).
//
// runtime/json.h is made for one large file of our own. This reader expects anything: every complaint names the line and the column, texts are decoded,
// numbers may have a fraction, and no file can make it use much memory or stack. As a help for people it accepts comments (// and /* */), a comma behind
// the last entry, and the mark that some editors write at the start of a file. The launcher reads the same files with the reader of .NET;
// docs/mods/examples/json has what both have to accept and to refuse.
//
// It keeps nothing outside of what it returns, so every thread can use it.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ae3::mods {

class JsonText {
public:
    enum class Kind { nothing, yes_or_no, number, text, list, object };

    static constexpr std::size_t largest = 1024 * 1024; // bytes of a file
    static constexpr int deepest = 32;                  // lists and objects inside of each other

    // The whole text has to be one value. Otherwise std::runtime_error, as "line 3, column 14: a comma or ] is missing". Whoever asks knows the name of the
    // file and puts it in front.
    static JsonText read(std::string_view text);
    // The same with the content of a file. Its size is looked at first: more than `most` is refused and not read.
    static JsonText read_file(const std::filesystem::path &file, std::size_t most = largest);

    Kind kind() const { return kind_; }
    // What it holds. If it is of another kind: std::runtime_error with its place, as "line 3, column 14: a number has to stand here".
    bool yes_or_no() const;
    double number() const;            // never infinite, never "not a number"
    std::int64_t whole_number() const; // refuses a fraction, and what a double cannot count exactly
    const std::string &text() const;  // UTF-8 without a zero in it
    const std::vector<JsonText> &items() const;
    const std::vector<std::pair<std::string, JsonText>> &members() const; // as they stand in the file, the same name twice included

    const JsonText *find(std::string_view name) const; // in an object. The same name twice: the last one counts, as in the launcher. Null: it is not there

    // Positions in the original bytes, for changing one choice in list.json without rewriting what belongs to somebody else.
    std::size_t begins() const { return begins_; }
    std::size_t ends() const { return ends_; }

    std::string place() const;                             // "line 3, column 14"
    [[noreturn]] void fail(const std::string &what) const; // std::runtime_error with that in front

private:
    class Reader;
    Kind kind_ = Kind::nothing;
    bool yes_ = false;
    int line_ = 1, column_ = 1; // where it begins
    std::size_t begins_ = 0, ends_ = 0;
    double number_ = 0;
    std::string text_;
    std::vector<JsonText> items_;
    std::vector<std::pair<std::string, JsonText>> members_;
};

// The bytes of a small file that another program can be replacing at this moment, as the launcher does with list.json: all of the old one, or all of the
// new one. Waits up to a second for whoever keeps it to himself, and for one that is missing: so look first whether there is any. std::runtime_error: "it is
// larger than 1 MB" with the number of `most`, or "it cannot be read".
std::string read_whole(const std::filesystem::path &file, std::size_t most);

const JsonText &needed(const JsonText &object, const std::string &name); // the named member or an error at the object
std::string small_letters(std::string_view text); // A to Z only
std::string hex(std::uint32_t number); // eight digits as in the files of mods

// For whoever writes. None of them throws because of what a mod or a folder is called.
std::string in_quotes(std::string_view text);          // as JSON wants it, with the marks around it. The text is UTF-8
std::string utf8(const std::filesystem::path &path);   // half of a pair of UTF-16, which a name on a disk can have, becomes U+FFFD
std::string in_one_line(std::string_view text, std::size_t most); // with ? for whatever is_one_line() refuses, and cut behind so many characters
std::string shown(std::string_view text);              // something of a stranger in a sentence: like that in quotes, and cut behind 60 characters
// Whether a UTF-8 text has neither control characters nor line ends, and nothing that turns the letters around it into another order: a question about
// program code has to be read as it was written.
bool is_one_line(std::string_view text);

} // namespace ae3::mods
