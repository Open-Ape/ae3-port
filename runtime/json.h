#pragma once
// A small reader for JSON: game.json and the recordings. Strings are views into the text, without treating escapes, which
// these files do not have. Numbers stay text until they are asked for.
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace ae3 {

class Json {
public:
    // The text has to live as long as the result. Throws std::runtime_error with the place of a mistake.
    static Json read(std::string_view text);

    const Json &operator[](std::string_view name) const; // a member; an empty value if there is none
    const Json *find(std::string_view name) const;
    const std::vector<std::pair<std::string_view, Json>> &members() const { return members_; }
    const std::vector<Json> &items() const { return items_; }
    std::string_view text() const { return text_; }
    std::uint64_t number() const;      // decimal
    std::int64_t signed_number() const;
    bool is_null() const { return text_ == "null"; }
    std::uint64_t hex() const;         // a string of hexadecimal digits, at most 16

private:
    friend struct JsonReader;
    std::string_view text_;
    std::vector<std::pair<std::string_view, Json>> members_;
    std::vector<Json> items_;
};

std::uint64_t parse_hex(std::string_view digits);

} // namespace ae3
