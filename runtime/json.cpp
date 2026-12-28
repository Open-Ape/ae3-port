#include "json.h"

#include <charconv>
#include <stdexcept>
#include <string>

namespace ae3 {

struct JsonReader {
    std::string_view text;
    size_t place = 0;

    [[noreturn]] void fail(const char *what) const
    {
        throw std::runtime_error("JSON: " + std::string(what) + " at byte " + std::to_string(place));
    }
    char next()
    {
        while (place < text.size() && (text[place] == ' ' || text[place] == '\n' || text[place] == '\r' || text[place] == '\t'))
            place++;
        if (place == text.size())
            fail("the text ends too early");
        return text[place];
    }
    void expect(char c)
    {
        if (next() != c)
            fail("a different character was expected");
        place++;
    }
    bool more(char end) // after an item: is there another one?
    {
        char c = next();
        place++;
        if (c != ',' && c != end)
            fail("a comma or the end was expected");
        return c == ',';
    }
    std::string_view string()
    {
        expect('"');
        size_t start = place;
        while (place < text.size() && text[place] != '"')
            place += text[place] == '\\' ? 2 : 1;
        if (place >= text.size())
            fail("a string does not end");
        return text.substr(start, place++ - start);
    }
    Json value(int depth)
    {
        if (depth > 32)
            fail("too many levels");
        Json result;
        switch (char c = next()) {
        case '{':
            place++;
            if (next() == '}') {
                place++;
                break;
            }
            do {
                std::string_view name = string();
                expect(':');
                result.members_.emplace_back(name, value(depth + 1));
            } while (more('}'));
            break;
        case '[':
            place++;
            if (next() == ']') {
                place++;
                break;
            }
            do
                result.items_.push_back(value(depth + 1));
            while (more(']'));
            break;
        case '"':
            result.text_ = string();
            break;
        default:
            size_t start = place;
            while (place < text.size() && std::string_view(",]} \r\n\t").find(text[place]) == std::string_view::npos)
                place++;
            result.text_ = text.substr(start, place - start);
            if (result.text_.empty() || !((c >= '0' && c <= '9') || c == '-' || c == 't' || c == 'f' || c == 'n'))
                fail("no value");
        }
        return result;
    }
};

Json Json::read(std::string_view text)
{
    JsonReader reader{text};
    Json all = reader.value(0);
    if (text.find_first_not_of(" \r\n\t", reader.place) != text.npos)
        reader.fail("the text goes on behind its end");
    return all;
}

const Json *Json::find(std::string_view name) const
{
    for (const auto &member : members_)
        if (member.first == name)
            return &member.second;
    return nullptr;
}

const Json &Json::operator[](std::string_view name) const
{
    static const Json nothing;
    const Json *found = find(name);
    return found ? *found : nothing;
}

template<class Number>
static Number decimal(std::string_view text)
{
    Number result = 0;
    auto [end, problem] = std::from_chars(text.data(), text.data() + text.size(), result);
    if (problem != std::errc{} || end != text.data() + text.size())
        throw std::runtime_error("JSON: a number was expected, not \"" + std::string(text.substr(0, 40)) + "\"");
    return result;
}

std::uint64_t Json::number() const { return decimal<std::uint64_t>(text_); }
std::int64_t Json::signed_number() const { return decimal<std::int64_t>(text_); }

std::uint64_t Json::hex() const { return parse_hex(text_); }

std::uint64_t parse_hex(std::string_view digits)
{
    std::uint64_t result = 0;
    auto [end, problem] = std::from_chars(digits.data(), digits.data() + digits.size(), result, 16);
    if (problem != std::errc{} || end != digits.data() + digits.size())
        throw std::runtime_error("a hexadecimal number was expected, not \"" + std::string(digits.substr(0, 40)) + "\"");
    return result;
}

} // namespace ae3
