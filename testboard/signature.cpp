#include "signature.h"

#include <cstdlib>
#include <string>

namespace board {
namespace {

Kind kind_of(std::string_view name)
{
    if (name == "void") return Kind::nothing;
    if (name == "i1") return Kind::i1;
    if (name == "i8") return Kind::i8;
    if (name == "i16") return Kind::i16;
    if (name == "i32") return Kind::i32;
    if (name == "i64") return Kind::i64;
    if (name == "ptr") return Kind::pointer;
    if (name == "i128") return Kind::i128;
    if (name == "float") return Kind::f32;
    if (name == "double") return Kind::f64;
    if (name == "<4 x float>" || name == "<4 x i32>" || name == "<16 x i8>" || name == "<8 x i16>" || name == "<2 x i64>")
        return Kind::vector;
    return Kind::other;
}

Signature from_places(const ae3::Function &f)
{
    Signature s;
    s.fixed_places = true;
    const auto width = [](std::string_view text) {
        return text.ends_with(":128") ? Kind::i128 : text.ends_with(":64") || text.ends_with(":structure") ? Kind::i64 : Kind::i32;
    };
    s.leaves = f.out == "left";
    s.result = f.out.empty() || s.leaves ? Kind::nothing : f.out == "f0" ? Kind::f32 : width(f.out);
    for (const std::string &text : f.in) {
        if (text == "...") {
            s.variable = true;
            break;
        }
        Argument a{width(text), Argument::Row::whole, 0, 0};
        a.used = !text.ends_with(":unused");
        a.place = text.ends_with(":result");
        const auto number = static_cast<std::uint8_t>(std::strtoul(text.c_str() + (text.starts_with("stack+") ? 6 : 1), nullptr, 10));
        if (text.starts_with("stack+")) {
            a.row = Argument::Row::stack;
            a.number = number / 8;
            a.ps2 = static_cast<std::uint8_t>(Argument::on_stack + a.number);
            if (a.used)
                s.ps2_stack = a.number + (a.kind == Kind::i128 ? 2u : 1u);
        } else if (text[0] == 'f') {
            a.kind = Kind::f32;
            a.row = Argument::Row::real;
            a.number = number - 12;
            a.ps2 = number;
        } else {
            a.number = static_cast<std::uint8_t>(number + (text[0] == 't' ? 4 : 0));
            a.ps2 = static_cast<std::uint8_t>(4 + a.number);
        }
        s.arguments.push_back(a);
    }
    return s;
}

Signature from_type(std::string_view type)
{
    Signature s;
    const std::size_t open = type.find(" (");
    if (open == std::string_view::npos || !type.ends_with(')')) {
        s.understood = false;
        return s;
    }
    s.result = kind_of(type.substr(0, open));
    s.understood = s.result != Kind::other;
    std::string_view rest = type.substr(open + 2, type.size() - open - 3);
    std::uint8_t whole = 0, real = 0, ps2_whole = 0, ps2_real = 0;
    while (!rest.empty()) {
        std::size_t comma = 0; // structures and vectors may hold commas themselves
        for (int depth = 0; comma < rest.size() && (rest[comma] != ',' || depth); comma++)
            depth += rest[comma] == '{' || rest[comma] == '<' || rest[comma] == '[' ? 1
                   : rest[comma] == '}' || rest[comma] == '>' || rest[comma] == ']' ? -1 : 0;
        const std::string_view name = rest.substr(0, comma);
        rest.remove_prefix(comma);
        while (rest.starts_with(',') || rest.starts_with(' '))
            rest.remove_prefix(1);
        if (name == "...") {
            s.variable = true;
            break;
        }
        Argument a{kind_of(name), Argument::Row::whole, 0, 0};
        const bool in_real = a.kind == Kind::f32 || a.kind == Kind::f64 || a.kind == Kind::vector;
        const std::uint8_t registers = a.kind == Kind::i128 ? 2 : 1;
        if (in_real ? real < 8 : whole + registers <= 6) {
            a.row = in_real ? Argument::Row::real : Argument::Row::whole;
            a.number = in_real ? real++ : whole;
            whole += in_real ? 0 : registers;
        } else {
            const bool wide = a.kind == Kind::i128 || a.kind == Kind::vector; // 16 bytes, aligned
            s.stack_words += wide && s.stack_words % 2;
            a.row = Argument::Row::stack;
            a.number = static_cast<std::uint8_t>(s.stack_words);
            s.stack_words += wide ? 2 : 1;
        }
        std::uint8_t &row = a.kind == Kind::f32 ? ps2_real : ps2_whole;
        const bool fits = row < 8;
        if (fits)
            a.ps2 = static_cast<std::uint8_t>((a.kind == Kind::f32 ? 12 : 4) + row++);
        else
            a.ps2 = static_cast<std::uint8_t>(Argument::on_stack + s.ps2_stack++);
        s.understood = s.understood && a.kind != Kind::other && a.kind != Kind::nothing && (fits || (a.kind != Kind::i128 && a.kind != Kind::vector));
        s.arguments.push_back(a);
    }
    return s;
}

} // namespace

Signature read_signature(const ae3::Function &function)
{
    return function.has_places ? from_places(function) : from_type(function.type);
}

} // namespace board
