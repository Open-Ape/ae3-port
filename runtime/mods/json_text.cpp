#include "mods/json_text.h"

#include "mods/patience.h"

#include <windows.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <memory>
#include <stdexcept>

namespace ae3::mods {
namespace {

std::string place_of(int line, int column) { return "line " + std::to_string(line) + ", column " + std::to_string(column); }
[[noreturn]] void complain(int line, int column, const std::string &what) { throw std::runtime_error(place_of(line, column) + ": " + what); }

// How many bytes the character at the start has, 0 if this is no UTF-8. Neither detours nor halves of pairs are allowed.
std::size_t size_of_character(std::string_view text)
{
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    const unsigned first = byte(0);
    const std::size_t size = first < 0x80 ? 1 : first < 0xC2 ? 0 : first < 0xE0 ? 2 : first < 0xF0 ? 3 : first < 0xF5 ? 4 : 0;
    if (!size || size > text.size())
        return 0;
    for (std::size_t i = 1; i < size; i++)
        if ((byte(i) & 0xC0) != 0x80)
            return 0;
    if ((first == 0xE0 && byte(1) < 0xA0) || (first == 0xED && byte(1) >= 0xA0) || (first == 0xF0 && byte(1) < 0x90) || (first == 0xF4 && byte(1) >= 0x90))
        return 0;
    return size;
}

// Control characters, U+2028 to U+202E and U+2066 to U+2069
bool breaks_the_line(std::string_view character)
{
    const auto byte = [&](std::size_t i) { return i < character.size() ? static_cast<unsigned char>(character[i]) : 0u; };
    return byte(0) < 0x20 || byte(0) == 0x7F || (byte(0) == 0xC2 && byte(1) < 0xA0) ||
           (byte(0) == 0xE2 && ((byte(1) == 0x80 && byte(2) >= 0xA8 && byte(2) <= 0xAE) || (byte(1) == 0x81 && byte(2) >= 0xA6 && byte(2) <= 0xA9)));
}

void add_character(std::string &to, std::uint32_t c)
{
    constexpr std::uint32_t first[] = {0x00, 0xC0, 0xE0, 0xF0};
    const int more = c < 0x80 ? 0 : c < 0x800 ? 1 : c < 0x10000 ? 2 : 3; // bytes behind the first one, with six bits each
    to += static_cast<char>(first[more] | c >> 6 * more);
    for (int i = more - 1; i >= 0; i--)
        to += static_cast<char>(0x80 | (c >> 6 * i & 0x3F));
}

} // namespace

class JsonText::Reader {
public:
    explicit Reader(std::string_view text) : text_(text)
    {
        if (text_.starts_with("\xEF\xBB\xBF"))
            at_ = 3;
    }

    JsonText all()
    {
        skip();
        if (at_end())
            complain(line_, column_, "there is nothing in it");
        JsonText result = value(0);
        skip();
        if (!at_end())
            fail("this stands behind the end");
        return result;
    }

private:
    bool at_end() const { return at_ == text_.size(); }
    char here() const { return at_end() ? '\0' : text_[at_]; }
    [[noreturn]] void fail(const std::string &what) const { complain(line_, column_, at_end() && at_ ? "it ends in the middle: " + what : what); }

    void go_on()
    {
        const std::size_t size = character_size();
        const bool ends_line = text_[at_] == '\n';
        at_ += size;
        ends_line ? (line_++, column_ = 1) : column_++;
    }

    std::size_t character_size() const
    {
        const std::size_t size = size_of_character(text_.substr(at_));
        if (!size)
            complain(line_, column_, "this is not UTF-8. The file has to be saved as UTF-8");
        return size;
    }

    bool take(char wanted)
    {
        if (at_end() || text_[at_] != wanted)
            return false;
        go_on();
        return true;
    }

    bool take_word(std::string_view word)
    {
        if (!text_.substr(at_).starts_with(word))
            return false;
        for (std::size_t i = 0; i < word.size(); i++)
            go_on();
        return true;
    }

    void blanks()
    {
        while (!at_end() && (here() == ' ' || here() == '\t' || here() == '\r' || here() == '\n'))
            go_on();
    }

    void skip() // blanks and comments. Where a comment ends, and which ones are refused, is as in .NET
    {
        for (blanks();; blanks()) {
            if (take_word("//")) {
                while (!at_end() && here() != '\n' && here() != '\r') {
                    if (const std::string_view next = text_.substr(at_, 3); next == "\xE2\x80\xA8" || next == "\xE2\x80\xA9") // U+2028 and U+2029
                        fail("this comment has a line end of another kind in it");
                    go_on();
                }
            } else if (take_word("/*")) {
                while (!take_word("*/")) {
                    if (at_end())
                        fail("a comment has no */");
                    go_on();
                }
            } else {
                return;
            }
        }
    }

    JsonText value(int depth)
    {
        JsonText result;
        result.begins_ = at_, result.line_ = line_, result.column_ = column_;
        if (here() == '"') {
            result.kind_ = Kind::text;
            result.text_ = text();
        } else if (here() == '[' || here() == '{') {
            if (depth == deepest)
                fail("more than " + std::to_string(deepest) + " lists and objects are inside of each other");
            here() == '[' ? list(result, depth + 1) : object(result, depth + 1);
        } else if (here() == '-' || digit()) {
            result.kind_ = Kind::number;
            result.number_ = number();
        } else if (take_word("true")) {
            result.kind_ = Kind::yes_or_no, result.yes_ = true;
        } else if (take_word("false")) {
            result.kind_ = Kind::yes_or_no;
        } else if (!take_word("null")) {
            if (!at_end())
                character_size(); // a UTF-16 file already begins with an impossible byte
            fail("a value has to stand here");
        }
        result.ends_ = at_;
        return result;
    }

    void list(JsonText &result, int depth)
    {
        result.kind_ = Kind::list;
        go_on();
        for (skip(); !take(']'); skip()) {
            result.items_.push_back(value(depth));
            skip();
            if (!take(',') && here() != ']')
                fail("a comma or ] is missing");
        }
    }

    void object(JsonText &result, int depth)
    {
        result.kind_ = Kind::object;
        go_on();
        for (skip(); !take('}'); skip()) {
            if (here() != '"')
                fail("a name in quotes has to stand here");
            std::string name = text();
            blanks();
            if (here() == '/')
                fail("a comment cannot stand between a name and its colon");
            if (!take(':'))
                fail("a colon is missing");
            skip();
            result.members_.emplace_back(std::move(name), value(depth));
            skip();
            if (!take(',') && here() != '}')
                fail("a comma or } is missing");
        }
    }

    bool digit() const { return here() >= '0' && here() <= '9'; }
    void digits()
    {
        if (!digit())
            fail("a digit is missing");
        while (digit())
            go_on();
    }

    double number()
    {
        const std::size_t start = at_;
        const int line = line_, column = column_;
        take('-');
        if (!take('0'))
            digits();
        if (take('.'))
            digits();
        if (take('e') || take('E')) {
            take('+') || take('-');
            digits();
        }
        double result = 0;
        const auto [end, problem] = std::from_chars(text_.data() + start, text_.data() + at_, result);
        if (problem != std::errc{} || end != text_.data() + at_ || !std::isfinite(result))
            complain(line, column, "this number is too large or too small");
        return result;
    }

    std::uint32_t four_digits() // of \u
    {
        std::uint32_t result = 0;
        for (int i = 0; i < 4; i++) {
            const char c = here();
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0)
                fail("four digits have to stand behind \\u");
            result = result * 16 + static_cast<std::uint32_t>(digit);
            go_on();
        }
        return result;
    }

    std::string text()
    {
        std::string result;
        for (go_on(); !take('"');) {
            if (at_end())
                fail("a text has no second quote");
            if (static_cast<unsigned char>(here()) < 0x20)
                fail("a text cannot have a line break or a tab in it. They are written \\n and \\t");
            if (!take('\\')) {
                const std::size_t start = at_;
                go_on();
                result += text_.substr(start, at_ - start);
                continue;
            }
            constexpr std::string_view short_ones = "\"\\/bfnrt", meant = "\"\\/\b\f\n\r\t";
            if (const std::size_t which = at_end() ? short_ones.npos : short_ones.find(here()); which != short_ones.npos) {
                result += meant[which];
                go_on();
            } else if (take('u')) {
                std::uint32_t c = four_digits();
                if (c >= 0xD800 && c < 0xDC00) { // the first half of a pair
                    const std::uint32_t second = take_word("\\u") ? four_digits() : 0;
                    if (second < 0xDC00 || second > 0xDFFF)
                        fail("the second half of a pair of \\u is missing");
                    c = 0x10000 + ((c - 0xD800) << 10) + (second - 0xDC00);
                } else if (c >= 0xDC00 && c < 0xE000) {
                    fail("the first half of a pair of \\u is missing");
                }
                if (!c)
                    fail("a text cannot have a zero in it");
                add_character(result, c);
            } else {
                fail("behind \\ stands one of \" \\ / b f n r t u");
            }
        }
        return result;
    }

    std::string_view text_;
    std::size_t at_ = 0;
    int line_ = 1, column_ = 1; // characters, not bytes
};

JsonText JsonText::read(std::string_view text) { return Reader(text).all(); }

JsonText JsonText::read_file(const std::filesystem::path &file, std::size_t most) { return read(read_whole(file, most)); }

std::string read_whole(const std::filesystem::path &file, std::size_t most)
{
    struct Closer {
        void operator()(void *handle) const { CloseHandle(handle); }
    };
    std::unique_ptr<void, Closer> in;
    with_patience([&] { // the last flag opens a folder as well. Without it Windows would say no as it does to a file in use, and that is waited for
        const HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                          FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle != INVALID_HANDLE_VALUE)
            in.reset(handle);
        else if (GetLastError() == ERROR_FILE_NOT_FOUND) // a new one is just taking this place. Now and then that lasts more than a tenth of a second
            SetLastError(ERROR_SHARING_VIOLATION);
        return handle != INVALID_HANDLE_VALUE;
    });
    // From here on it is one and the same file, whatever gets its name meanwhile.
    LARGE_INTEGER size{};
    const bool has_size = in && GetFileType(in.get()) == FILE_TYPE_DISK && GetFileSizeEx(in.get(), &size); // no device
    if (has_size && static_cast<std::uint64_t>(size.QuadPart) > most)
        throw std::runtime_error("it is larger than " + std::to_string(most / 1024 / 1024) + " MB");
    std::string bytes(static_cast<std::size_t>(size.QuadPart), '\0');
    DWORD got = 0;
    if (!has_size || !ReadFile(in.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr) || got != bytes.size())
        throw std::runtime_error("it cannot be read");
    return bytes;
}

std::string JsonText::place() const { return place_of(line_, column_); }
void JsonText::fail(const std::string &what) const { complain(line_, column_, what); }

bool JsonText::yes_or_no() const
{
    if (kind_ != Kind::yes_or_no)
        fail("true or false has to stand here");
    return yes_;
}

double JsonText::number() const
{
    if (kind_ != Kind::number)
        fail("a number has to stand here");
    return number_;
}

std::int64_t JsonText::whole_number() const
{
    const double value = number();
    if (value != std::trunc(value) || std::abs(value) > 9007199254740992.0) // 2 to the 53rd
        fail("a whole number has to stand here");
    return static_cast<std::int64_t>(value);
}

const std::string &JsonText::text() const
{
    if (kind_ != Kind::text)
        fail("a text in quotes has to stand here");
    return text_;
}

const std::vector<JsonText> &JsonText::items() const
{
    if (kind_ != Kind::list)
        fail("a list in [ ] has to stand here");
    return items_;
}

const std::vector<std::pair<std::string, JsonText>> &JsonText::members() const
{
    if (kind_ != Kind::object)
        fail("an object in { } has to stand here");
    return members_;
}

const JsonText *JsonText::find(std::string_view name) const
{
    const auto &all = members();
    for (auto member = all.rbegin(); member != all.rend(); ++member)
        if (member->first == name)
            return &member->second;
    return nullptr;
}

std::string hex(std::uint32_t number)
{
    char text[12];
    std::snprintf(text, sizeof text, "%08X", number);
    return text;
}

const JsonText &needed(const JsonText &object, const std::string &name)
{
    if (const JsonText *found = object.find(name))
        return *found;
    object.fail("\"" + name + "\" is missing");
}

std::string small_letters(std::string_view text)
{
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return result;
}

std::string in_quotes(std::string_view text)
{
    std::string result = "\"";
    for (const char c : text) {
        if (static_cast<unsigned char>(c) < 0x20) {
            char code[8];
            std::snprintf(code, sizeof code, "\\u%04x", static_cast<unsigned>(c));
            result += code;
            continue;
        }
        if (c == '"' || c == '\\')
            result += '\\';
        result += c;
    }
    return result + '"';
}

std::string utf8(const std::filesystem::path &path)
{
    const std::wstring &wide = path.native();
    std::string result(wide.size() * 3, '\0');
    result.resize(static_cast<std::size_t>(
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), result.data(), static_cast<int>(result.size()), nullptr, nullptr)));
    return result;
}

std::string in_one_line(std::string_view text, std::size_t most)
{
    std::string result;
    for (; !text.empty() && most; most--) {
        const std::size_t size = size_of_character(text);
        result += !size || breaks_the_line(text.substr(0, size)) ? "?" : text.substr(0, size);
        text.remove_prefix(std::max<std::size_t>(1, size));
    }
    return text.empty() ? result : result + "...";
}

std::string shown(std::string_view text) { return '"' + in_one_line(text, 60) + '"'; }

bool is_one_line(std::string_view text)
{
    for (std::size_t size; !text.empty(); text.remove_prefix(size))
        if (size = size_of_character(text); !size || breaks_the_line(text.substr(0, size)))
            return false;
    return true;
}

} // namespace ae3::mods
