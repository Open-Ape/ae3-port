// The program code of mods: reading an object, connecting it with the game, and what the port does for it (mods/object.h, code.h, services.h). The tiny game of
// game.c takes the place of the real one. Each source in tests/mods becomes an object of this name in the folder objects=. What no compiler would write is put
// together here piece by piece.
#include "../game/mods/moments.h"
#include "call.h"
#include "dma.h"
#include "faults.h"
#include "graphics.h"
#include "hardware.h"
#include "jumps.h"
#include "kernel.h"
#include "kernel_calls.h"
#include "log.h"
#include "loops.h"
#include "mods/code.h"
#include "mods/json_text.h"
#include "mods/object.h"
#include "mods/services.h"
#include "mods/sums.h"
#include "mods_tests.h"
#include "oddities.h" // common/
#include "sif.h"

#include <windows.h>

#include <bit>
#include <climits>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <random>
#include <set>

using namespace ae3;
using namespace ae3::mods;

namespace {

constexpr DateTime date{2026, 12, 27, 21, 30, 0};
constexpr Address page = 0x1000;

std::string hex(Address value)
{
    char text[12];
    std::snprintf(text, sizeof text, "%08X", value);
    return text;
}

// ---- An object file, piece by piece

constexpr std::uint32_t in_memory = 2, written = 1, runs = 4; // flags of a section
constexpr std::uint8_t local = 0, global = 1, weak = 2;       // who sees a symbol
constexpr std::uint16_t elsewhere = 0, plain_number = 0xFFF1; // in place of the number of its section

struct Made {
    struct Section {
        std::string name, bytes;
        std::uint32_t flags = in_memory, kind = 1, alignment = 1, without_bytes = 0; // the last one: the size if the kind is 8
        std::uint32_t link = 0, info = 0;
    };
    struct Symbol {
        std::string name;
        std::uint32_t section = elsewhere, value = 0, size = 0;
        std::uint8_t reach = global, kind = 0; // 2: a function
    };
    struct Relocation {
        std::uint32_t section, place, kind, symbol;
        std::int32_t addend;
    };
    std::vector<Section> sections;
    std::vector<Symbol> symbols;
    std::vector<Relocation> relocations;
    std::vector<std::pair<std::uint32_t, std::vector<std::uint32_t>>> groups; // the symbol with the name of each, and its sections

    std::uint32_t add(Section one) { return sections.push_back(std::move(one)), static_cast<std::uint32_t>(sections.size()); } // its number
    std::uint32_t add(Symbol one) { return symbols.push_back(std::move(one)), static_cast<std::uint32_t>(symbols.size()); }

    std::string bytes() const
    {
        std::vector<Section> all = sections;
        const auto table_of_symbols = static_cast<std::uint32_t>(all.size() + groups.size() + sections.size() + 1); // a table of relocations for each section
        for (const auto &[symbol, members] : groups) {
            std::string numbers = word(1);
            for (const std::uint32_t member : members)
                numbers += word(member);
            all.push_back({".group", numbers, 0, 17, 4, 0, table_of_symbols, symbol});
        }
        for (std::uint32_t section = 1; section <= sections.size(); section++) {
            std::string table;
            for (const Relocation &r : relocations)
                if (r.section == section)
                    table += word(r.place) + word(r.symbol << 8 | r.kind) + word(static_cast<std::uint32_t>(r.addend));
            all.push_back({".rela" + sections[section - 1].name, table, 0, 4, 4, 0, table_of_symbols, section});
        }
        std::string names(1, '\0'), table(16, '\0');
        for (const Symbol &s : symbols) {
            table += word(s.name.empty() ? 0 : static_cast<std::uint32_t>(names.size())) + word(s.value) + word(s.size);
            table += static_cast<char>(s.reach << 4 | s.kind), table += '\0', table += word(s.section).substr(0, 2);
            names += s.name + '\0';
        }
        all.push_back({".symtab", table, 0, 2, 4, 0, table_of_symbols + 1, 1});
        all.push_back({".strtab", names, 0, 3});
        all.push_back({".shstrtab", {}, 0, 3});
        std::string names_of_sections(1, '\0'), headers(40, '\0'), file(52, '\0');
        std::vector<std::uint32_t> name;
        for (const Section &s : all)
            name.push_back(static_cast<std::uint32_t>(names_of_sections.size())), names_of_sections += s.name + '\0';
        all.back().bytes = names_of_sections;
        for (std::size_t i = 0; i < all.size(); i++) {
            const Section &s = all[i];
            const std::uint32_t entry = s.kind == 2 ? 16 : s.kind == 4 ? 12 : s.kind == 17 ? 4 : 0;
            for (const std::uint32_t value : {name[i], s.kind, s.flags, 0u, static_cast<std::uint32_t>(file.size()), s.kind == 8 ? s.without_bytes : static_cast<std::uint32_t>(s.bytes.size()),
                                              s.link, s.info, s.alignment, entry})
                headers += word(value);
            file += s.bytes;
            file.resize((file.size() + 3) & ~std::size_t{3});
        }
        file.replace(0, 7, "\x7F" "ELF\1\1\1"); // pointers of 32 bits, the lowest byte first
        const auto put = [&](std::size_t place, std::size_t value, std::size_t size) { std::memcpy(&file[place], &value, size); };
        put(32, file.size(), 4); // the heads of the sections
        for (const auto &[place, value] : {std::pair{16, std::size_t{1}}, {18, 62}, {20, 1}, {40, 52}, {46, 40}, {48, all.size() + 1}, {50, all.size()}})
            put(static_cast<std::size_t>(place), value, 2);
        return file + headers;
    }
    static std::string word(std::uint32_t value) { return {reinterpret_cast<const char *>(&value), 4}; }
};

template <class T> T number_at(Address place)
{
    T value;
    std::memcpy(&value, at(place), sizeof value);
    return value;
}

// ---- Reading it

const Look nobody = [](std::string_view, bool) { return std::optional<Address>(); };

struct Bench { // one object after the other, each in the place of the last one
    GameMap map = load_tiny_game();
    Address free = mods_range.start;

    Objects load(const std::string &bytes, const Look &services = nobody) { return load_objects({{"made.o", bytes}}, map, services, free); }
    // What is said about it. If it is refused, nothing may have changed. Looking and loading say the same, as long as nothing else is there.
    std::string says(const std::string &bytes, const Look &services = nobody)
    {
        const Address before = free;
        const std::string sentence = refused([&] { load(bytes, services); });
        CHECK(!sentence.empty() && free == before);
        if (free == mods_range.start)
            CHECK(refused([&] { look_at_objects({{"made.o", bytes}}, map, services); }) == sentence);
        return sentence;
    }
};

Made ordinary() // code, constants and a variable, with a name for each
{
    Made made;
    made.add(Made::Section{".text", std::string(64, '\x90'), in_memory | runs, 1, 16});
    made.add(Made::Section{".rodata", std::string("words\0\0\0", 8), in_memory, 1, 8});
    made.add(Made::Section{".data", Made::word(1) + Made::word(2) + Made::word(3) + Made::word(4), in_memory | written, 1, 8});
    made.add(Made::Section{".bss", {}, in_memory | written, 8, 16, 32});
    made.add(Made::Symbol{"code", 1, 4, 8, global, 2});
    made.add(Made::Symbol{"constant", 2, 0, 6});
    made.add(Made::Symbol{"variable", 3, 8, 4});
    made.add(Made::Symbol{"empty", 4, 16, 16});
    return made;
}

void places_in_the_memory()
{
    Bench bench;
    const Made made = ordinary();
    const Objects first = bench.load(made.bytes());
    const Address start = mods_range.start;
    CHECK(first.code.size() == 1 && first.code[0].start == start && first.code[0].end == start + page && first.constants[0].start == start + page &&
          first.variables[0].start == start + 2 * page && first.variables[0].size() == page && bench.free == start + 3 * page);
    CHECK(first.names.size() == 4 && first.names.at("code") == start + 4 && first.names.at("constant") == start + page && first.names.at("variable") == start + 2 * page + 8 &&
          first.names.at("empty") == start + 2 * page + 32);
    CHECK(std::strcmp(at<char>(first.names.at("constant")), "words") == 0 && number_at<int>(first.names.at("variable")) == 3 && number_at<int>(first.names.at("empty")) == 0);
    CHECK(first.functions.size() == 1 && first.functions[0].at == start + 4 && first.functions[0].size == 8 && first.functions[0].name == "code" && first.functions[0].source.empty());
    const auto access = [](Address place) {
        MEMORY_BASIC_INFORMATION info{};
        CHECK(VirtualQuery(at<void>(place), &info, sizeof info));
        return info.State == MEM_COMMIT ? info.Protect : 0;
    };
    CHECK(access(start) == PAGE_EXECUTE_READ && access(start + page) == PAGE_READONLY && access(start + 2 * page) == PAGE_READWRITE && access(start + 3 * page) == 0);
    const Objects second = bench.load(made.bytes()); // behind it
    CHECK(second.code[0].start == start + 3 * page && first.names.at("code") + 3 * page == second.names.at("code"));
    // Where something was before: whatever stands there, and whatever could be done with it
    *at<int>(second.names.at("empty")) = 5;
    bench.free = start + page;
    const Objects third = bench.load(made.bytes());
    CHECK(third.code[0].start == start + page && access(start + page) == PAGE_EXECUTE_READ && access(start + 2 * page) == PAGE_READONLY && access(start + 3 * page) == PAGE_READWRITE);
    CHECK(number_at<int>(third.names.at("empty")) == 0 && number_at<int>(third.names.at("variable")) == 3);
    bench.free = second.variables[0].start;
    Made other; // only a variable
    other.add(Made::Section{".bss", {}, in_memory | written, 8, 4096, 5000});
    other.add(Made::Symbol{"room", 1, 0, 5000});
    const Objects fourth = bench.load(other.bytes());
    CHECK(fourth.code.empty() && fourth.constants.empty() && fourth.variables[0].size() == 2 * page && number_at<int>(fourth.names.at("room") + 32) == 0);

    // Looking at it touches nothing, says the same addresses as the very first load, and needs no room
    bench.free = mods_range.end;
    const Objects looked = look_at_objects({{"made.o", other.bytes()}}, bench.map, nobody);
    CHECK(looked.names.at("room") == start && access(start) == PAGE_EXECUTE_READ);
}

void room()
{
    Bench bench;
    const std::string no_room = "There is no room for its program code. All mods together have 8 MB.";
    Made made;
    made.add(Made::Section{".bss", {}, in_memory | written, 8, 16, mods_range.size()});
    made.add(Made::Symbol{"all", 1, 0, mods_range.size()});
    const Objects all = bench.load(made.bytes()); // just fits
    CHECK(bench.free == mods_range.end && all.variables[0].size() == mods_range.size());
    CHECK(bench.says(ordinary().bytes()) == no_room);
    bench.free = mods_range.start;
    made.sections[0].without_bytes++;
    CHECK(bench.says(made.bytes()) == no_room);
    made.sections[0].without_bytes = 0xFFFFFFFF; // would go around the end of all addresses
    CHECK(bench.says(made.bytes()) == no_room);
    for (int i = 0; i < 100; i++)
        made.add(Made::Section{".bss", {}, in_memory | written, 8, 4096, 0xFFFFF000});
    CHECK(bench.says(made.bytes()) == no_room);
}

void relocations()
{
    Bench bench;
    Made made = ordinary();
    const std::uint32_t data = made.add(Made::Symbol{"D_00200000"}), number = made.add(Made::Symbol{"number", plain_number, 0x90000000}), section = made.add(Made::Symbol{"", 2, 0, 0, local, 3});
    const std::uint32_t variable = 3;
    const Address code = mods_range.start, constants = code + page, there = code + 2 * page + 8;
    for (const auto &[place, kind, symbol, addend] : {std::tuple{0u, 1u, data, -0x200001}, {8u, 2u, variable, -4}, {12u, 4u, 1u, 3}, {16u, 10u, variable, 1}, {20u, 11u, data, -0x200002},
                                                      {24u, 9u, variable, -4}, {28u, 41u, variable, 4}, {32u, 42u, data, 0}, {36u, 10u, section, 2}, {40u, 10u, 0u, -7}, {44u, 0u, 99u, 5}, {48u, 10u, number, 0}})
        made.relocations.push_back({1, place, kind, symbol, addend});
    made.relocations.push_back({3, 8, 10, variable, 0}); // a variable that holds its own address
    const Objects objects = bench.load(made.bytes());
    CHECK(number_at<std::int64_t>(code) == -1 && number_at<Address>(code + 8) == there - 4 - (code + 8) && number_at<Address>(code + 12) == code + 4 + 3 - (code + 12));
    CHECK(number_at<Address>(code + 16) == there + 1 && number_at<std::int32_t>(code + 20) == -2 && number_at<Address>(code + 36) == constants + 2 && number_at<std::int32_t>(code + 40) == -7);
    CHECK(number_at<Address>(code + 44) == 0x90909090 && number_at<Address>(code + 48) == 0x90000000 && number_at<Address>(there) == there);
    const Address slot = code + 24 + number_at<Address>(code + 24) + 4, same = code + 28 + number_at<Address>(code + 28) - 4, other = code + 32 + number_at<Address>(code + 32);
    CHECK(slot == same && slot != other && slot >= constants + 8 && slot % 8 == 0 && number_at<std::uint64_t>(slot) == there && number_at<std::uint64_t>(other) == 0x00200000);
    CHECK(std::strcmp(at<char>(constants), "words") == 0);

    // What does not fit into four bytes, and what no clang writes for the port
    const auto with = [&](std::uint32_t section_of, std::uint32_t place, std::uint32_t kind, std::uint32_t symbol, std::int32_t addend) {
        Made one = ordinary();
        one.add(Made::Symbol{"number", plain_number, 0xFFFFFFF0});
        one.add(Made::Symbol{"D_00200000"});
        one.relocations.push_back({section_of, place, kind, symbol, addend});
        return one.bytes();
    };
    const std::string does_not_fit = "made.o: an address at \".text\" +0x00000010 does not fit into its place.";
    for (const std::uint32_t kind : {2u, 4u, 11u})
        CHECK(bench.says(with(1, 16, kind, 5, 0)) == does_not_fit);
    CHECK(bench.says(with(1, 16, 10, 5, 0x10)) == does_not_fit);
    bench.load(with(1, 16, 10, 5, 0xF)); // the last address of all
    for (std::uint32_t kind = 1; kind < 256; kind++)
        if (std::set<std::uint32_t>{1, 2, 4, 9, 10, 11, 41, 42}.contains(kind)) {
            CHECK(bench.says(with(1, 61, kind, 6, 0)) == "made.o: the relocation " + std::to_string(kind) + " at \".text\" +0x0000003D lies outside of its section.");
            CHECK(bench.says(with(1, 0, kind, 7, 0)) == "made.o: the relocation " + std::to_string(kind) + " at \".text\" +0x00000000 names a symbol that is not there.");
            CHECK(bench.says(with(1, 0xFFFFFFFE, kind, 6, 0)).ends_with("lies outside of its section."));
            CHECK(bench.says(with(4, 0, kind, 6, 0)).ends_with("lies outside of its section.")); // there are no bytes
        } else {
            CHECK(bench.says(with(1, 0, kind, 6, 0)) == "made.o: the relocation " + std::to_string(kind) + " at \".text\" +0x00000000 is none that the port knows.");
        }
    CHECK(bench.says(with(1, 57, 1, 6, 0)).ends_with("lies outside of its section.")); // eight bytes
    bench.load(with(1, 56, 1, 6, 0));
}

// The numbers in the file, each with something that is not possible
void wrong_numbers()
{
    Bench bench;
    Made made = ordinary();
    made.relocations.push_back({1, 0, 10, 3, 0});
    made.groups.push_back({1, {1, 2}});
    const std::string good = made.bytes();
    bench.load(good);
    const auto get = [&](const std::string &bytes, std::size_t offset) {
        std::uint32_t value;
        std::memcpy(&value, bytes.data() + offset, 4);
        return value;
    };
    const auto with = [&](std::size_t offset, std::uint32_t value, std::size_t size) {
        std::string bytes = good;
        std::memcpy(&bytes[offset], &value, size);
        return bytes;
    };
    const auto says = [&](std::size_t offset, std::uint32_t value, std::size_t size = 4) { return bench.says(with(offset, value, size)); };
    const std::string none = "made.o: it is no object file as the kit makes them.", another = "made.o: it is made for another kind of program, and not for the port.",
                      cut = "made.o: it is cut off.";
    CHECK(says(0, 0x7E, 1) == "made.o: it is no object file." && says(1, 'e', 1) == "made.o: it is no object file.");
    CHECK(says(4, 2, 1) == another && says(18, 3, 2) == another && says(18, 183, 2) == another); // 64-bit pointers, a 32-bit PC, ARM
    CHECK(says(5, 2, 1) == none && says(6, 0, 1) == none && says(16, 2, 2) == none && says(40, 64, 2) == none && says(46, 41, 2) == none);
    CHECK(says(48, 0, 2) == "made.o: it has no sections, or too many." && says(48, 0xFF00, 2) == "made.o: it has no sections, or too many." && says(48, 0xFEFF, 2) == cut);
    CHECK(says(32, 0xFFFFFFFF) == cut && says(32, static_cast<std::uint32_t>(good.size())) == cut && says(50, 0xFFFF, 2) == "made.o: it names a section that is not there.");
    CHECK(says(50, 1, 2) == "made.o: a name in it is not where it should be.");

    const std::uint32_t headers = get(good, 32);
    const std::size_t sections = (good.size() - headers) / 40;
    const auto header = [&](std::size_t section, std::size_t field) { return headers + section * 40 + field; };
    std::size_t symbols = 0;
    for (std::size_t i = 1; i < sections; i++)
        if (get(good, header(i, 4)) == 2)
            symbols = i;
    constexpr std::size_t name = 0, kind = 4, flags = 8, offset = 16, size = 20, link = 24, info = 28, alignment = 32;
    CHECK(says(header(1, name), 0xFFFF) == "made.o: a name in it is not where it should be.");
    CHECK(says(header(1, offset), 0xFFFFFFFF) == cut && says(header(1, size), 0xFFFFFFFF) == cut);
    CHECK(says(header(1, flags), in_memory | runs | written) == "made.o: its section \".text\" could be written and run at once.");
    CHECK(says(header(1, flags), in_memory | runs | 0x800) == "made.o: its section \".text\" is compressed.");
    CHECK(says(header(3, flags), in_memory | written | 0x400) == "made.o: it has variables that every thread of a PC has for itself, and the game knows no such threads.");
    CHECK(says(header(1, kind), 5) == "made.o: its section \".text\" is of a kind that is not possible here.");
    CHECK(says(header(3, alignment), 3) == "made.o: its section \".data\" has an alignment that is not possible." && says(header(3, alignment), 0x2000).ends_with("is not possible."));
    bench.load(with(header(3, alignment), 0, 4)); // as good as 1
    CHECK(says(header(symbols, size), 17) == "made.o: its table of symbols is not possible." && says(header(symbols, link), 99) == "made.o: it names a section that is not there.");
    CHECK(says(header(symbols, link), 1) == "made.o: a name in it is not where it should be.");
    Made two = ordinary();
    two.add(Made::Section{".symtab", std::string(16, '\0'), 0, 2, 4});
    CHECK(bench.says(two.bytes()) == "made.o: it has two tables of symbols.");
    for (std::size_t i = 1; i < sections; i++) {
        if (get(good, header(i, kind)) == 4 && get(good, header(i, size))) {
            CHECK(says(header(i, size), 13) == "made.o: its table of relocations is not possible." && says(header(i, link), 1) == "made.o: its table of relocations is not possible.");
            CHECK(says(header(i, info), 200) == "made.o: it names a section that is not there." && says(header(i, kind), 9) == "made.o: its relocations are those of another processor.");
        }
        if (get(good, header(i, kind)) == 17)
            for (const auto &[field, value] : {std::pair{size, 6u}, {size, 0u}, {link, 1u}, {info, 500u}})
                CHECK(says(header(i, field), value) == "made.o: a group of sections in it is not possible.");
    }
    const std::size_t first = get(good, header(symbols, offset)) + 16; // the first symbol that has something in it
    CHECK(says(first, 0xFFFFFF) == "made.o: a name in it is not where it should be.");
    CHECK(says(first + 4, 57) == "made.o: \"code\" reaches beyond the end of its section." && says(first + 8, 61) == "made.o: \"code\" reaches beyond the end of its section.");
    CHECK(says(first + 4, 0xFFFFFFFF) == "made.o: \"code\" reaches beyond the end of its section.");
    CHECK(says(first + 14, 300, 2) == "made.o: \"code\" lies in a section that is not there." && says(first + 14, 0xFF05, 2) == "made.o: \"code\" lies in a section that is not there.");
    CHECK(says(first + 14, 0xFFF2, 2) == "made.o: \"code\" has no place of its own (-fno-common is missing).");
    CHECK(says(first + 12, 5 << 4 | 2, 1) == "made.o: \"code\" is a symbol of a kind that is not possible here.");
    CHECK(says(first + 12, 1 << 4 | 6, 1) == "made.o: \"code\" needs a system that the game does not have." && says(first + 12, 1 << 4 | 10, 1) == "made.o: \"code\" needs a system that the game does not have.");

    // Names without an end, or without any
    Made nameless = ordinary();
    nameless.symbols[0].name = std::string(5000, 'x');
    CHECK(bench.says(nameless.bytes()) == "made.o: a name in it is too long or has no end.");
    nameless.symbols[0].name = std::string(4000, 'x');
    bench.load(nameless.bytes());
    Made old = ordinary();
    old.add(Made::Section{".ctors", Made::word(0), in_memory | written, 1, 4});
    CHECK(bench.says(old.bytes()) == "made.o: its constructors are written down in an old form.");
    Made many = ordinary();
    many.symbols.resize(100'000);
    CHECK(bench.says(many.bytes()) == "made.o: its table of symbols is not possible.");
    CHECK(bench.says("") == cut && bench.says("\x7F") == cut && bench.says("\x7F" "EL") == cut && bench.says("\x7F" "ELF") == cut);
    CHECK(bench.says("This is a shopping list, and no object.") == "made.o: it is no object file.");
}

// A small file can say that it is a large one: each of its tables lies over the same bytes. Nobody may work on that for minutes, or ask for all the memory.
void over_each_other()
{
    Bench bench;
    const std::string sections = "made.o: its sections lie over each other.";
    Made made = ordinary();
    made.sections[0].bytes.clear();
    for (int i = 0; i < 1024 * 1024 / 3 * 3; i++)
        made.sections[0].bytes += Made::word(1); // right for each of them, whatever it is taken for
    std::string bytes = made.bytes();
    const auto get = [&](std::size_t offset, std::size_t size) {
        std::uint32_t value = 0;
        std::memcpy(&value, bytes.data() + offset, size);
        return value;
    };
    const std::uint32_t headers = get(32, 4), count = get(48, 2);
    std::uint32_t symbols = 0;
    for (std::uint32_t i = 1; i < count; i++)
        if (get(headers + 40 * i + 4, 4) == 2)
            symbols = i;
    for (const std::uint32_t kind : {17u, 4u}) { // groups, and relocations of the first section
        std::string more = bytes;
        for (int i = 0; i < 60'000; i++)
            for (const std::uint32_t value : {0u, kind, 0u, 0u, get(headers + 40 + 16, 4), get(headers + 40 + 20, 4), symbols, 1u, 4u, kind == 4 ? 12u : 4u})
                more += Made::word(value);
        const std::uint32_t all = count + 60'000;
        std::memcpy(&more[48], &all, 2);
        CHECK(bench.says(more) == sections);
    }

    // Names can share their end: "_code" and "code". So they may be longer together than the bytes that they stand in, but not by any number
    Made names = ordinary();
    for (int i = 0; i < 90'000; i++)
        names.symbols.push_back({"x", 1, 4, 8, global, 2});
    names.symbols[0].name = std::string(4000, 'x');
    bytes = names.bytes();
    const std::uint32_t its_headers = get(32, 4), its_count = get(48, 2);
    for (std::uint32_t i = 1; i < its_count; i++)
        if (get(its_headers + 40 * i + 4, 4) == 2)
            for (std::uint32_t symbol = 1; symbol < get(its_headers + 40 * i + 20, 4) / 16; symbol++)
                std::memcpy(&bytes[get(its_headers + 40 * i + 16, 4) + 16 * symbol], Made::word(1 + symbol % 100).data(), 4);
    CHECK(bench.says(bytes) == "made.o: its names lie over each other.");
}

void reading()
{
    const Folder folder;
    const auto read = [&](const std::filesystem::path &name) { return read_objects(folder.path, {folder.path / name}); };
    folder.write("code/SCUS_975.01/moon.o", std::string("\0\r\n\x1A words", 10));
    CHECK(read("code/SCUS_975.01/moon.o")[0].name == "code/SCUS_975.01/moon.o" && read("code/SCUS_975.01/moon.o")[0].bytes == std::string("\0\r\n\x1A words", 10));
    const std::filesystem::path odd = std::wstring(L"code\\\xE4 \x732B \xD83D.o"); // the last one is half of a pair, which a name on a disk can have
    std::ofstream(folder.path / odd) << "words";
    CHECK(read(odd)[0].name == "code/\xC3\xA4 \xE7\x8C\xAB \xEF\xBF\xBD.o" && read(odd)[0].bytes == "words");
    CHECK(refused([&] { read("code/not there.o"); }) == "code/not there.o: it cannot be read." && refused([&] { read("code"); }).starts_with("code: it "));
    folder.write("large.o", {});
    std::filesystem::resize_file(folder.path / "large.o", 16 * 1024 * 1024);
    CHECK(read("large.o")[0].bytes.size() == 16 * 1024 * 1024);
    std::filesystem::resize_file(folder.path / "large.o", 16 * 1024 * 1024 + 1);
    const std::string too_large = "Its files with program code are larger than 16 MB together.";
    CHECK(refused([&] { read("large.o"); }) == too_large);
    for (const char *name : {"a.o", "b.o"}) {
        folder.write(name, {});
        std::filesystem::resize_file(folder.path / name, 8 * 1024 * 1024);
    }
    CHECK(read_objects(folder.path, {folder.path / "a.o", folder.path / "b.o"}).size() == 2);
    std::filesystem::resize_file(folder.path / "b.o", 8 * 1024 * 1024 + 1);
    CHECK(refused([&] { read_objects(folder.path, {folder.path / "a.o", folder.path / "b.o"}); }) == too_large);
}

const Look any_service = [](std::string_view name, bool) { return is_service(name) ? std::optional(entry_range.start) : std::nullopt; };

ObjectFile made_up_mod(const std::string &name) { return {"made.o", content(argument("objects") / name)}; }

// The objects of clang, cut at every length
void cut_off()
{
    Bench bench;
    const ObjectFile other{"other.o", content(argument("objects") / "loader_part_2.o")};
    int count = 0;
    for (const char *name : {"loader_listens.o", "loader_part_1.o", "loader_exact.o", "loader_crash.o"}) {
        ObjectFile file = made_up_mod(name);
        look_at_objects({file, other}, bench.map, any_service);
        for (; !file.bytes.empty(); count++) {
            file.bytes.pop_back();
            CHECK(refused([&] { look_at_objects({file, other}, bench.map, any_service); }) == "made.o: it is cut off.");
        }
    }
    CHECK(count > 5000);
}

// Whatever the rest of the port takes from an object has to be what it says: these are addresses that it calls, reads and writes.
bool is_whole(const Objects &objects, const GameMap &map)
{
    const auto lies_in = [](const std::vector<Range> &ranges, Address place, std::uint32_t size) {
        return std::any_of(ranges.begin(), ranges.end(), [&](const Range &range) { return range.contains(place) && size <= range.end - place; });
    };
    return std::all_of(objects.rows.begin(), objects.rows.end(), [&](const Row &row) {
               return !row.function || (map.find(row.function) && lies_in(objects.code, row.own, 1) && (!row.next || lies_in(objects.variables, row.next, 4)));
           }) &&
           std::all_of(objects.constructors.begin(), objects.constructors.end(), [&](Address one) { return lies_in(objects.code, one, 1); }) &&
           std::all_of(objects.functions.begin(), objects.functions.end(), [&](const Function &f) { return lies_in(objects.code, f.at, f.size) || !f.size; }) &&
           std::all_of(objects.asks_for.begin(), objects.asks_for.end(), [&](Address one) { return map.find(one); });
}

// The same objects with other bytes in them: some that are only wrong, and some that stand somewhere else in the same table, which look much more like the
// real thing. They may still be right, or there is a sentence. Nothing else, and nobody touches the memory of the game: there is none at these addresses yet,
// so this process would end.
void damaged()
{
    Bench bench;
    const ObjectFile other{"other.o", content(argument("objects") / "loader_part_2.o")};
    std::mt19937 random(27122026); // the same each time
    int good = 0, bad = 0;
    std::set<std::string> kinds;
    const auto look = [&](ObjectFile file) {
        try {
            CHECK(is_whole(look_at_objects({std::move(file), other}, bench.map, any_service), bench.map));
            good++;
        } catch (const Unfit &unfit) {
            const std::string sentence = unfit.what();
            CHECK(sentence.ends_with(".") && sentence.size() < 400 && is_one_line(sentence));
            kinds.insert(sentence.substr(0, 40));
            bad++;
        }
    };
    for (const char *name : {"loader_listens.o", "loader_part_1.o", "loader_exact.o", "small_results.o"}) {
        const ObjectFile whole = made_up_mod(name);
        for (int i = 0; i < 15'000; i++) {
            ObjectFile file = whole;
            const std::size_t size = file.bytes.size();
            for (std::uint32_t n = random() % 3 + 1; n--;) {
                // Half of them in the tables at the end, where the numbers are
                const std::size_t place = random() % 2 ? random() % size : size - 1 - random() % std::min<std::size_t>(size, 1500);
                constexpr std::uint8_t special[] = {0, 1, 0x7F, 0x80, 0xFF};
                file.bytes[place] = static_cast<char>(random() % 2 ? special[random() % 5] : random() % 256);
            }
            look(std::move(file));
        }
        const auto number = [&](std::size_t offset) {
            std::uint32_t value;
            std::memcpy(&value, whole.bytes.data() + offset, 4);
            return value;
        };
        std::vector<Range> tables; // of what is not only bytes: the heads of the sections, symbols, relocations, groups and rows
        const std::uint32_t headers = number(32), count = (static_cast<std::uint32_t>(whole.bytes.size()) - headers) / 40;
        tables.push_back({headers, headers + 40 * count});
        for (std::uint32_t i = 0; i < count; i++)
            if (const std::uint32_t kind = number(headers + 40 * i + 4); kind == 2 || kind == 4 || kind == 14 || kind == 17)
                tables.push_back({number(headers + 40 * i + 16), number(headers + 40 * i + 16) + number(headers + 40 * i + 20)});
        for (int i = 0; i < 15'000; i++) {
            ObjectFile file = whole;
            for (std::uint32_t n = random() % 3 + 1; n--;) {
                const Range &table = tables[random() % tables.size()];
                const std::uint32_t size = 1u << random() % 3, from = random() % (table.size() / size), to = random() % (table.size() / size);
                std::memcpy(&file.bytes[table.start + size * to], &whole.bytes[table.start + size * from], size);
            }
            look(std::move(file));
        }
    }
    std::printf("  %d still right, %d refused in %zu ways\n", good, bad, kinds.size());
    CHECK(good > 10000 && bad > 10000 && kinds.size() > 15);
}

void names()
{
    Bench bench;
    const auto with = [&](const std::string &name, std::uint8_t reach = global, bool is_exact = false) {
        Made made = ordinary();
        made.relocations.push_back({1, 0, 10, made.add(Made::Symbol{name, elsewhere, 0, 0, reach}), 0});
        if (is_exact)
            made.relocations.push_back({1, 4, 10, made.add(Made::Symbol{"ps2"}), 0x1234});
        return made.bytes();
    };
    const auto gives = [&](const std::string &name, std::uint8_t reach = global, bool is_exact = false, const Look &services = nobody) {
        const Objects objects = bench.load(with(name, reach, is_exact), services);
        CHECK(!is_exact || number_at<Address>(objects.code[0].start + 4) == 0x1234);
        CHECK(objects.asks_for == (bench.map.find(number_at<Address>(objects.code[0].start)) ? std::set{number_at<Address>(objects.code[0].start)} : std::set<Address>()));
        return number_at<Address>(objects.code[0].start);
    };
    const auto why = [&](const std::string &name, bool is_exact = false) {
        try {
            bench.load(with(name, global, is_exact));
        } catch (const Unfit &unfit) {
            return unfit.why;
        }
        return Why::asks;
    };
    CHECK(gives("func_00100138") == 0x00100138 && gives("D_00200000") == 0x00200000 && gives("c_00100138", global, true) == 0x00100138); // the address on the PS2, not in the image
    CHECK(gives("func_00100139", weak) == 0 && gives("whatever", weak) == 0 && gives("ae3_not_yet", weak) == 0);
    CHECK(gives("D_01FFFFFF") == ram.end - 1 && gives("D_20100000") == ram_second.start && gives("D_30100000") == ram_third.start);
    CHECK(gives("D_70003FFF") == scratchpad.end - 1);
    for (const char *name : {"D_000FFFFF", "D_02000000", "D_70004000", "D_FFFFFFFF"})
        CHECK(bench.says(with(name)) == "made.o: " + shown(name) + " lies outside the game's memory.");
    CHECK(bench.says(with("func_00100139")) == "made.o: the American version has no function \"func_00100139\".");
    CHECK(bench.says(with("c_00100139")) == "made.o: the American version has no function at 00100139.");
    CHECK(bench.says(with("whatever")) == "made.o: it asks for \"whatever\", which nobody has.");
    CHECK(bench.says(with("func_0010013")) == "made.o: it asks for \"func_0010013\", which nobody has." && bench.says(with("func_0010013g")).ends_with("which nobody has."));
    CHECK(bench.says(with("ae3_not_yet")) == "It needs a newer version of the port." && why("ae3_not_yet") == Why::newer);
    CHECK(bench.says(with("ee_not_any_more", global, true)) == "It was made for an older version of the port and has to be built again." && why("ee_not_any_more", true) == Why::older);
    CHECK(bench.says(with("ae3_next_whatever")).ends_with("\"ae3_next_whatever\", which nobody has.") && why("whatever") == Why::broken);
    // What the image has: the helpers of the compiler for everybody, the rest for the exact form alone
    bench.map.symbols.push_back({0x03001000, 16, "memcpy"});
    bench.map.symbols.push_back({0x03001010, 16, "another"});
    bench.map.symbols.push_back({0x03001020, 16, "gb_va_slots"});
    CHECK(gives("gb_va_slots") == 0x03001020);
    CHECK(gives("ee_state", global, true) == std::find_if(bench.map.symbols.begin(), bench.map.symbols.end(), [](const auto &s) { return s.name == "ee_state"; })->start);
    CHECK(gives("memcpy") == 0x03001000 && gives("memcpy", global, true) == 0x03001000 && gives("another", global, true) == 0x03001010 && bench.says(with("another")).ends_with("which nobody has."));
    CHECK(gives("ae3_log", global, false, [](std::string_view name, bool exact) { return std::optional<Address>(name == "ae3_log" ? 0x06000040 + exact : 0); }) == 0x06000040);
    CHECK(gives("ae3_log", global, true, [](std::string_view name, bool exact) { return std::optional<Address>(name == "ae3_log" ? 0x06000040 + exact : 0); }) == 0x06000041);
}

void names_of_functions() // as a report shows them
{
    Bench bench;
    const auto shown = [&](const std::string &name) {
        Made made = ordinary();
        made.symbols[0].name = name;
        return bench.load(made.bytes()).functions.at(0).name;
    };
    for (const auto &[name, words] : {std::pair{"both_ways", "both_ways"}, {"_ZL9both_waysv", "both_ways"}, {"_Z9both_waysif", "both_ways"}, {"_ZN5Speed4giveEv", "Speed::give"}, {"_ZNK5Speed4giveEi", "Speed::give"},
                                      {"_ZN12_GLOBAL__N_15fallsEv", "falls"}, {"_ZN12_GLOBAL__N_15Speed4giveEv", "Speed::give"}, {"_ZN5SpeedC2Ev", "Speed::Speed"}, {"_ZN12_GLOBAL__N_15SpeedD0Ev", "Speed::~Speed"},
                                      {"_ZN3two5SpeedD1Ev", "two::Speed::~Speed"}, {"ae3_own_func_00100138", "func_00100138"}, {"_ZL21ae3_own_func_00100138i", "func_00100138"}, {"ae3_own_func_00100139", "func_00100139"},
                                      {"f_00100138", "func_00100138"}, {"func_00100138", "func_00100138"}})
        CHECK(shown(name) == words);
    // What nobody can read, and what only looks like C++, stays as it is
    for (const char *name : {"_Z", "_ZN", "_ZNK", "_ZN5Speed", "_ZN9Speed4giveEv", "_ZN99999999999999999999xEv", "_ZN-1xEv", "_ZplRK5SpeedS1_", "_ZN5SpeedplERKS_", "_ZTV5Speed", "_ZNSt6vectorIiE4sizeEv", "_ZNC1Ev", "_ZN12_GLOBAL__N_1C1Ev", "_ZN0C2Ev"})
        CHECK(shown(name) == name);
}

void names_of_other_versions()
{
    Bench bench;
    Places &places = bench.map.places;
    places.release = "SCPS_150.96";
    places.code = {{0x00100000, 0x30}};
    places.data = {{0x00200000, -0x10}};
    places.single = {{0x00100060, 0}};
    CHECK(address_of("func_00100000", "func_", places) == Address{0x00100030} && address_of("func_00100060", "func_", places) == Address{0});
    CHECK(address_of("func_JP_00100000", "func_", places) == Address{0x00100000} && address_of("func_PAL_00100000", "func_", places) == Address{0});
    CHECK(address_of("D_PAL_00200000", "D_", places) == Address{0} && address_of("D_JP_00200000", "D_", places) == Address{0x00200000} && address_of("D_00200010", "D_", places) == Address{0x00200000});
    for (const char *name : {"func_0010000", "func_001000000", "func_0010000a", "D_00200000", "func_", "", "func_US_00100000", "xfunc_00100000", "func_JP_0010000"})
        CHECK(!address_of(name, "func_", places));
    const auto with = [&](const std::string &name) {
        Made made = ordinary();
        made.relocations.push_back({1, 0, 10, made.add(Made::Symbol{name}), 0});
        return made.bytes();
    };
    const auto gives = [&](const std::string &name) { return number_at<Address>(bench.load(with(name)).code[0].start); };
    CHECK(gives("func_00100000") == 0x00100030 && gives("func_JP_00100000") == 0x00100000 && gives("D_00200010") == 0x00200000 && gives("c_00100000") == 0x00100000);
    CHECK(bench.says(with("func_00100060")) == "made.o: the Japanese version has no function \"func_00100060\".");
    CHECK(bench.says(with("func_PAL_00100000")) == "made.o: the Japanese version has no function \"func_PAL_00100000\"." && bench.says(with("D_PAL_00200000")) == "made.o: the Japanese version has nothing like \"D_PAL_00200000\".");
    // Rows of both forms, by the American address and by one that only this version has
    Made rows = ordinary();
    const auto next = rows.add(Made::Symbol{"ae3_next_func_00100000"}), tagged = rows.add(Made::Symbol{"ae3_next_func_JP_00100050"});
    rows.add(Made::Symbol{"f_00100030", 1, 0, 4, global, 2});
    rows.add(Made::Symbol{"f_00100050", 1, 16, 4, global, 2});
    rows.relocations = {{1, 0, 10, next, 0}, {1, 4, 10, tagged, 0}};
    const Objects objects = bench.load(rows.bytes());
    CHECK(objects.rows.size() == 2 && objects.rows[0].function == 0x00100030 && objects.rows[1].function == 0x00100050 && !objects.rows[0].replaces && !objects.rows[1].replaces);
    CHECK(objects.rows[0].next == number_at<Address>(objects.code[0].start) && objects.rows[1].next == number_at<Address>(objects.code[0].start + 4) && objects.rows[0].next != objects.rows[1].next);
    // Two names for the same function: only one of the two pointers could be filled
    rows.relocations.push_back({1, 8, 10, rows.add(Made::Symbol{"ae3_next_func_JP_00100030"}), 0});
    CHECK(bench.says(rows.bytes()) == "made.o: it asks for what is behind func_JP_00100030 under two names.");
}

// With the numbers of the symbols in ordinary(): 1 is code, 2 a constant, 3 a variable. The name of the function comes last
Made with_row(const std::string &function, std::uint32_t kind, std::uint32_t own, std::uint32_t next, std::uint8_t reach = global, std::uint32_t size = 16)
{
    Made made = ordinary();
    const auto list = made.add(Made::Section{"ae3_rows", Made::word(kind) + std::string(28, '\0'), in_memory, 1, 4});
    made.sections[list - 1].bytes.resize(size);
    const auto symbol = made.add(Made::Symbol{function, elsewhere, 0, 0, reach});
    made.relocations.push_back({list, 4, 10, symbol, 0});
    if (own)
        made.relocations.push_back({list, 8, 10, own, 0});
    if (next)
        made.relocations.push_back({list, 12, 10, next, 0});
    return made;
}

void rows()
{
    Bench bench;
    constexpr std::uint32_t code = 1, constant = 2, variable = 3;
    const Objects around = bench.load(with_row("func_00100138", 1, code, variable).bytes()), replaces = bench.load(with_row("func_00100138", 2, code, 0).bytes());
    CHECK(around.rows.size() == 1 && around.rows[0].function == 0x00100138 && around.rows[0].own == around.names.at("code") && around.rows[0].next == around.names.at("variable") && !around.rows[0].replaces);
    CHECK(around.asks_for == std::set<Address>{0x00100138} && replaces.rows[0].replaces && replaces.rows[0].next == 0 && replaces.rows[0].own == replaces.names.at("code"));
    const Objects missing = bench.load(with_row("func_00900000", 1, code, variable, weak).bytes()); // AE3_WRAP_IF_THERE
    CHECK(missing.rows.size() == 1 && missing.rows[0].function == 0 && missing.asks_for.empty());
    CHECK(bench.says(with_row("func_00900000", 1, code, variable).bytes()) == "made.o: the American version has no function \"func_00900000\".");

    const std::string wrong = "made.o: its list of functions is not possible.";
    for (const Made &made : {with_row("func_00100138", 0, code, variable), with_row("func_00100138", 3, code, variable), with_row("func_00100138", 1, 0, variable), with_row("func_00100138", 1, variable, variable),
                             with_row("func_00100138", 1, constant, variable), with_row("func_00100138", 1, code, code), with_row("func_00100138", 1, code, constant)})
        CHECK(bench.says(made.bytes()) == wrong);
    Made last = with_row("func_00100138", 1, code, variable);
    last.relocations.back().addend = 6; // three of its four bytes lie behind the variables, which end with a page
    last.symbols[2].value = 0, last.sections[2].bytes.resize(16);
    bench.load(last.bytes());
    last.relocations.back().addend = page - 3;
    CHECK(bench.says(last.bytes()) == wrong);
    Made nameless = with_row("func_00100138", 1, code, variable);
    nameless.relocations.erase(nameless.relocations.begin()); // a row without a function
    CHECK(bench.says(nameless.bytes()) == wrong);
    nameless = with_row("func_00100138", 1, code, variable);
    nameless.relocations[0].addend = 8;
    CHECK(bench.says(nameless.bytes()) == wrong);
    CHECK(bench.says(with_row("D_00100138", 1, code, variable).bytes()) == "made.o: \"D_00100138\" is no function of the game.");
    nameless = with_row("func_00100138", 1, code, variable);
    nameless.relocations[0].symbol = code;
    CHECK(bench.says(nameless.bytes()) == "made.o: \"code\" is no function of the game.");
    // A function of its own that is only called like one of the game's, a number in its place, and a second address that is written over the first one
    const std::string pretends = "made.o: \"func_00100138\" is no function of the game.";
    for (const auto &[section, value, reach] : {std::tuple{std::uint16_t{1}, 4u, local}, {plain_number, 0x0010013Au, local}, {plain_number, 0x00100138u, local}, {1, 4u, weak}, {plain_number, 0x0010013Au, global}}) {
        Made own = with_row("func_00100138", 1, code, variable);
        own.symbols.back().section = section, own.symbols.back().value = value, own.symbols.back().reach = reach;
        CHECK(bench.says(own.bytes()) == pretends);
    }
    Made twice = with_row("func_00100138", 1, code, variable);
    twice.relocations.push_back({twice.relocations[0].section, 4, 10, variable, 0});
    CHECK(bench.says(twice.bytes()) == pretends);
    CHECK(bench.says(with_row("func_00100138", 1, code, variable, global, 15).bytes()).starts_with("made.o: ") && bench.says(with_row("func_00100138", 1, code, variable, global, 24).bytes()) == "made.o: its list of functions is cut off.");

    // The exact form says it by its names
    const auto exact = [&](const std::string &own, std::uint32_t section, const std::string &next) {
        Made made = ordinary();
        made.add(Made::Symbol{own, section, 8, 4, global, 2});
        if (!next.empty())
            made.relocations.push_back({1, 0, 10, made.add(Made::Symbol{next}), 0});
        return made.bytes();
    };
    const Objects goes_around = bench.load(exact("f_00100138", 1, "ae3_next_func_00100138")), in_place = bench.load(exact("f_00100138", 1, ""));
    CHECK(goes_around.rows.size() == 1 && goes_around.rows[0].function == 0x00100138 && !goes_around.rows[0].replaces && goes_around.rows[0].own == goes_around.code[0].start + 8);
    CHECK(goes_around.rows[0].next == number_at<Address>(goes_around.code[0].start) && goes_around.variables[0].contains(goes_around.rows[0].next));
    CHECK(in_place.rows.size() == 1 && in_place.rows[0].replaces && in_place.rows[0].next == 0);
    const Objects not_there = bench.load(exact("func_00900000", 1, "ae3_next_func_00900000"));
    CHECK(not_there.rows.size() == 1 && not_there.rows[0].function == 0);
    CHECK(bench.says(exact("f_00100138", 3, "")) == "made.o: \"f_00100138\" is no function.");
    CHECK(bench.says(exact("f_00900000", 1, "")) == "made.o: the American version has no function at 00900000.");
    CHECK(bench.says(exact("f_00100130", 1, "ae3_next_func_00100138")) == "made.o: it asks for what is behind func_00100138, but does not go around that function.");
}

void several_files()
{
    Bench bench;
    const auto load = [&](std::initializer_list<std::string> all) {
        std::vector<ObjectFile> files;
        for (const std::string &bytes : all)
            files.push_back({"code/" + std::to_string(files.size() + 1) + ".o", bytes});
        return load_objects(files, bench.map, nobody, bench.free);
    };
    // A name that both have: one of them has to be weak. The first file asks for it, and gets the one that counts
    const auto file = [](const std::string &name, std::uint8_t reach, int value, bool asks) {
        Made made = ordinary();
        for (Made::Symbol &symbol : made.symbols)
            symbol.reach = local;
        made.sections[2].bytes = Made::word(static_cast<std::uint32_t>(value));
        made.sections[2].bytes.resize(16);
        const auto symbol = made.add(Made::Symbol{name, 3, 0, 4, reach, 1});
        if (asks)
            made.relocations.push_back({1, 0, 10, symbol, 0});
        return made.bytes();
    };
    const auto got = [&](const Objects &objects) { return number_at<int>(number_at<Address>(objects.code[0].start)); };
    CHECK(got(load({file("x", weak, 1, true), file("x", global, 2, false)})) == 2 && got(load({file("x", weak, 1, true), file("x", weak, 2, false)})) == 1);
    CHECK(got(load({file("x", global, 1, true), file("x", weak, 2, false)})) == 1 && got(load({file("x", 10, 1, true), file("x", 10, 2, false)})) == 1); // 10: one for the whole program
    CHECK(refused([&] { load({file("x", global, 1, true), file("x", global, 2, false)}); }) == "code/2.o: \"x\" stands in code/1.o as well.");
    CHECK(load({file("x", local, 1, true), file("x", local, 2, true)}).names.empty()); // two files that know nothing of each other

    // What nobody has: one file looks itself whether it is there, and the other one needs it. That says a sentence, whichever comes first
    const auto asks = [](const std::string &name, std::uint8_t reach) {
        Made made = ordinary();
        for (Made::Symbol &symbol : made.symbols)
            symbol.reach = local;
        made.relocations.push_back({1, 0, 10, made.add(Made::Symbol{name, elsewhere, 0, 0, reach}), 0});
        return made.bytes();
    };
    for (const auto &[name, sentence] : {std::pair{"func_00900000", "the American version has no function \"func_00900000\"."}, {"D_JP_00200000", "the American version has nothing like \"D_JP_00200000\"."},
                                         {"whatever", "it asks for \"whatever\", which nobody has."}}) {
        CHECK(number_at<Address>(load({asks(name, weak), asks(name, weak)}).code[0].start) == 0);
        CHECK(refused([&] { load({asks(name, global), asks(name, weak)}); }) == "code/1.o: " + std::string(sentence));
        CHECK(refused([&] { load({asks(name, weak), asks(name, global)}); }) == "code/2.o: " + std::string(sentence));
    }

    // A group that both have. The first one stays, and what the other file knows by this name leads there
    const auto group = [](const std::string &name, int value, bool names_a_member) {
        Made made = ordinary();
        for (Made::Symbol &symbol : made.symbols)
            symbol.reach = local;
        const auto section = made.add(Made::Section{".data.x", Made::word(static_cast<std::uint32_t>(value)), in_memory | written, 1, 4});
        const auto symbol = made.add(Made::Symbol{"x", section, 0, 4, weak, 1});
        made.groups.push_back({made.add(Made::Symbol{name, section, 0, 0, weak}), {section}});
        made.relocations.push_back({1, 0, 10, names_a_member ? made.add(Made::Symbol{"", section, 0, 0, local, 3}) : symbol, 0});
        return made.bytes();
    };
    const Objects both = load({group("g", 1, false), group("g", 2, false)});
    const Address first = number_at<Address>(both.code[0].start), second = number_at<Address>(both.code[0].start + 64);
    CHECK(first == second && number_at<int>(first) == 1);
    const Objects each = load({group("g", 1, false), group("h", 2, true)});
    CHECK(number_at<int>(number_at<Address>(each.code[0].start)) == 1 && number_at<int>(number_at<Address>(each.code[0].start + 64)) == 2);
    CHECK(refused([&] { load({group("g", 1, false), group("g", 2, true)}); }) == "code/2.o: it uses a part of itself that is not loaded.");

    // Constructors: the smallest number first, those without one last, and the files in their order
    const auto constructors = [](std::initializer_list<std::pair<const char *, std::uint32_t>> lists, std::uint32_t symbol = 1) {
        Made made = ordinary();
        for (Made::Symbol &one : made.symbols)
            one.reach = local;
        for (const auto &[name, place] : lists)
            made.relocations.push_back({made.add(Made::Section{name, Made::word(0), in_memory | written, std::string_view(name).starts_with(".fini") ? 15u : 14u, 4}), 0, 10, symbol, static_cast<std::int32_t>(place)});
        return made.bytes();
    };
    const Objects ordered = load({constructors({{".init_array", 1}, {".init_array.300", 2}}), constructors({{".init_array", 3}, {".init_array.200", 4}, {".init_array.300", 5}, {".fini_array", 6}})});
    std::vector<Address> offsets;
    for (const Address one : ordered.constructors)
        offsets.push_back((one - ordered.code[0].start) % 64 - 4);
    CHECK((offsets == std::vector<Address>{4, 2, 5, 1, 3}));
    CHECK(refused([&] { load({constructors({{".init_array", 0}}, 3)}); }) == "code/1.o: one of its constructors is no code.");
    Made odd = ordinary();
    odd.add(Made::Section{".init_array", "12345", in_memory | written, 14, 4});
    CHECK(refused([&] { load({odd.bytes()}); }) == "code/1.o: its list of constructors is cut off.");
    CHECK(refused([&] { load({ordinary().bytes(), "nothing"}); }) == "code/2.o: it is no object file."); // the first one is right, and still nothing is loaded
}

// ---- In the game

Fault last_fault;
int faults;

struct Game { // the tiny game with mods in it. Each has a folder of its own, as on the disk of a player
    GameMap map = load_tiny_game();
    Folder folder;
    List list;
    Keep keep;
    std::vector<std::string> begun;
    std::optional<Jumps> jumps;
    std::optional<Code> code;
    GameStack *stack = nullptr;
    std::string moments = "loader_moments.o"; // from tests/mods. Empty: the file is missing

    Game()
    {
        list.disc = Disc::us;
        for (Function &f : map.functions)
            f.in = {"a0"}, f.out = "v0", f.has_places = true;
    }
    std::string needs(const std::string &more = "") const
    {
        std::string forms;
        for (const Function &f : map.functions)
            forms += (forms.empty() ? "\"" : ", \"") + hex(f.address) + "\": { \"in\": [\"a0\"], \"out\": \"v0\" }";
        return "{ \"format\": 1, \"interface\": 0, \"discs\": [\"us\", \"eu\", \"jp\"], \"forms\": { " + forms + " }" + more + " }";
    }
    Mod mod(const std::string &id, std::initializer_list<const char *> objects, Changes changes = Changes::play) const
    {
        Mod result;
        result.id = id, result.name = "The mod " + id, result.version = "1.0.0", result.changes = changes, result.folder = folder.path / "mods" / id;
        folder.write("mods/" + id + "/mod.json", "{}");
        for (const char *object : objects) {
            folder.write("mods/" + id + "/code/" + object, content(argument("objects") / object));
            result.objects.push_back(result.folder / "code" / object);
        }
        if (objects.size())
            folder.write("mods/" + id + "/code/needs.json", needs()), result.code_sum = "1";
        return result;
    }
    Mod &add(const std::string &id, std::initializer_list<const char *> objects, Changes changes = Changes::play) { return list.on.emplace_back(mod(id, objects, changes)); } // the lowest so data
    void load() // as main.cpp does it
    {
        add_entry([](GameCall &call) { stop_game(call, Fault::Kind::missing_piece, "needs " + std::string(at<const char>(call.integers[0]))); });
        for (const Mod &mod : list.on) {
            const auto misfit = look_at_code(mod, map);
            if (misfit)
                std::fprintf(stderr, "%s: %s\n", mod.id.c_str(), misfit->sentence.c_str());
            CHECK(!misfit);
        }
        if (!moments.empty())
            folder.write("moments.o", content(argument("objects") / moments));
        code.emplace(list, map, keep, date, folder.path / "moments.o", [&](std::string_view id) { begun.emplace_back(id); });
    }
    void start()
    {
        load();
        clear_code(map);
        jumps.emplace(map);
        code->connect(*jumps);
        jumps->write_all();
        stack = &make_stack(0x10000);
        watch_faults(map);
        on_fault([](const Fault &fault) { last_fault = fault, faults++; });
        *at<char>(0x00201000) = 0;
    }
    std::optional<int> call(Address function, std::uint32_t a = 0, std::uint32_t b = 0) // empty: it has not come back
    {
        Registers r;
        r.integers[0] = a, r.integers[1] = b;
        if (!call_game(function, r, *stack))
            return {};
        CHECK(r.rax == static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(r.rax)))); // the whole register, as the game reads it
        return static_cast<int>(r.rax);
    }
    std::optional<int> tell(int moment) { return call(0x00100130, static_cast<std::uint32_t>(100 + moment)); }
    Address function(const std::string &name) const // of a mod
    {
        for (Address place = mods_range.start;; place += 16) // clang begins each function there
            if (const Function *const f = map.containing(place); f && f->at == place && f->name == name)
                return place;
    }
    static std::string written() { return at<char>(0x00201000); } // by loader_listens.cpp
};

Setting number_setting(const std::string &key, double value)
{
    Setting setting;
    setting.key = key, setting.kind = Setting::Kind::number, setting.from = -1e9, setting.to = 1e9, setting.step = 1, setting.value = value;
    return setting;
}

void nothing_there()
{
    GameMap map = load_tiny_game();
    const Folder folder;
    List list;
    list.disc = Disc::us;
    Keep keep;
    const auto nobody_begins = [](std::string_view) { CHECK(!"there is no mod"); };
    Code code(list, map, keep, date, folder.path / "moments.o", nobody_begins);
    Jumps jumps(map);
    code.connect(jumps);
    CHECK(!code.blame({}) && wins_of_code(list, map).empty() && list.left_out.empty());
    Mod mod;
    mod.id = mod.name = "moon-jump", mod.folder = folder.path;
    CHECK(!look_at_code(mod, map) && !is_service("ae3_nothing_like_this") && is_service("ae3_log"));
    mod.changes = Changes::look; // pictures alone need nothing from here, also without moments.o
    list.on = {mod};
    Code pictures(list, map, keep, date, folder.path / "moments.o", nobody_begins);
    pictures.connect(jumps);
    CHECK(list.on.size() == 1 && list.left_out.empty());
    for (const Function &f : map.functions)
        CHECK(jumps.go_on(f.address) == f.at);
}

void around_a_function()
{
    Game game;
    game.add("one-more", {"around.o"}); // gives one more than what is behind it
    game.add("exact", {"loader_exact.o"});
    game.add("one-more-again", {"around.o"});
    *at<int>(0x00200100) = 30;
    game.start();
    CHECK((game.begun == std::vector<std::string>{"one-more", "exact", "one-more-again"}) && game.list.on.size() == 3);
    CHECK(game.call(0x00100130, 5) == ((5 + 1) * 2 + 30) + 1 && game.call(0x00100130, static_cast<std::uint32_t>(-40)) == ((-40 + 1) * 2 + 30) + 1);
    CHECK(game.call(0x00100030, 50) == 50 - 7 + 1); // replaced by the exact one, which adds the first byte of ee_state
    Code moved = std::move(*game.code); // whoever moves it does not disturb what is loaded
    game.code.emplace(std::move(moved));
    CHECK(game.call(0x00100130, 5) == 43);
}

void small_results()
{
    Game game;
    game.add("small", {"small_results.o"});
    game.start();
    const auto whole = [&](Address function, std::uint32_t a) {
        Registers r;
        r.integers[0] = a;
        CHECK(call_game(function, r, *game.stack));
        return static_cast<std::int64_t>(r.rax);
    };
    CHECK(whole(0x00100130, 5) == 1 && whole(0x00100130, 4) == 0 && whole(0x00100138, 300) == ((300 + 200) & 255) && whole(0x00100060, 0) == -7 && whole(0x00100030, 0) == -1);
}

void several_files_in_the_game()
{
    Game game;
    game.add("parts", {"loader_part_1.o", "loader_part_2.o", "loader_part_3.o"});
    game.start();
    CHECK(game.call(0x00100130, 1) == 2000 + 41 + 8 && game.call(0x00100130, 2) == 4200 + 42 + 9);
    CHECK(game.call(0x00100130, 3) == 100 && game.call(0x00100030, 3) == 101 && game.call(0x00100130, 3) == 102 && game.call(0x00100030, 50) == 98);
    CHECK(game.call(0x00100130, 4) == 3);
}

void replacing()
{
    Game game;
    game.add("high", {"loader_replaces.o"});
    game.add("around", {"around.o"});
    game.add("low", {"small_results.o"});
    game.add("lowest", {"loader_replaces.o"});
    const std::vector<Win> wins = wins_of_code(game.list, game.map);
    std::string all;
    for (const Win &win : wins)
        all += win.mod + " over " + win.over + " in " + win.in + "\n";
    CHECK(all == "high over low in the function func_00100030\nhigh over low in the function func_00100130\n"
                 "high over lowest in the function func_00100030\nhigh over lowest in the function func_00100130\n" ||
          all == "high over low in the function func_00100130\nhigh over low in the function func_00100030\n"
                 "high over lowest in the function func_00100130\nhigh over lowest in the function func_00100030\n");
    *at<int>(0x00200100) = 7, *at<int>(0x00200108) = 9;
    game.start();
    CHECK(game.call(0x00100130, 5) == 35 && game.call(0x00100030, 50) == 41 && game.call(0x00100138, 300) == ((300 + 200) & 255) + 1);
}

// The lowest mod first, and in one mod the constructors in their order. saved: at last the port writes what the mods have given for this save.
void moments()
{
    Game game;
    game.add("high", {"loader_listens.o"}).settings = {number_setting("letter", 1)}; // B
    game.add("none", {"around.o"});
    game.add("low", {"loader_listens.o"}).settings = {number_setting("letter", 0)}; // A
    int changed = 0;
    std::filesystem::create_directories(game.folder.path / "cards");
    game.keep.use([&] { return game.folder.path / "cards"; }, [&] { changed++; });
    game.start();
    CHECK(Game::written().empty()); // nothing has run yet
    const auto line = [&](int moment, const std::string &text) {
        *at<char>(0x00201000) = 0;
        const auto count = game.tell(moment);
        CHECK(Game::written() == text);
        return count;
    };
    CHECK(line(ae3_moment_constructors, "A earliest object\nA early object\nA global object\nB earliest object\nB early object\nB global object\n") == 6);
    CHECK(line(ae3_moment_start, "A start\nB start\n") == 2); // and not one more: the moments lie outside of the mod in the middle, which goes around the same function
    CHECK(line(ae3_moment_step, "A step\nB step\n") && line(ae3_moment_input, "A input\nB input\n") && line(ae3_moment_area, "A seaside_a\nB seaside_a\n"));
    CHECK(line(ae3_moment_before_picture, "A before a picture\nB before a picture\n") && line(ae3_moment_after_picture, "A after a picture\nB after a picture\n"));
    CHECK(line(ae3_moment_loaded, "A loaded 3\nB loaded 3\n") == 2 && changed == 0);
    CHECK(line(ae3_moment_saved, "A saved 3\nB saved 3\n") == 3 && faults == 0);
    std::uint8_t kept[8]{};
    CHECK(game.keep.kept("high", 3, kept) == 5 && changed == 1 && std::memcmp(kept, "kept", 5) == 0);
    CHECK(game.keep.kept("low", 3, kept) == 5 && game.keep.kept("none", 3, kept) == 0 && game.keep.kept("low", 2, kept) == 0);
}

void best_times()
{
    const auto guard = [](Game &game) { // moments.o is loaded first, so it lies where a look at it says
        const Objects objects = look_at_objects(read_objects(game.folder.path, {game.folder.path / "moments.o"}), game.map, nobody);
        return number_at<int>(objects.names.at("ae3_guards_best_times"));
    };
    Game game;
    game.add("story", {}, Changes::mode);
    game.add("values", {}); // no code, but the course of the game is another one
    game.start();
    CHECK(guard(game) == 1 && game.list.on.size() == 2 && game.begun.empty());
    CHECK(game.tell(ae3_moment_saved) == 0 && game.call(0x00100130, 7) == 7); // nobody listens
    CHECK(game.map.describe(game.jumps->go_on(0x00100138)).starts_with("func_00100138 (moments.o of the port)"));
}

void best_times_in_a_mode()
{
    Game game;
    game.add("story", {"around.o"}, Changes::mode);
    game.start();
    const Objects objects = look_at_objects(read_objects(game.folder.path, {game.folder.path / "moments.o"}), game.map, nobody);
    CHECK(game.list.on.size() == 1 && number_at<int>(objects.names.at("ae3_guards_best_times")) == 0);
}

void best_times_apart()
{
    Game game;
    game.add("progress", {"around.o"}, Changes::progress).saves_apart = true;
    game.start();
    const Objects objects = look_at_objects(read_objects(game.folder.path, {game.folder.path / "moments.o"}), game.map, nobody);
    CHECK(number_at<int>(objects.names.at("ae3_guards_best_times")) == 0);
}

// Without moments.o nothing of a mod's code would be told anything. So whoever needs it is left out, with everything that needs those.
void no_moments()
{
    const std::string sentence = "It needs the file moments.o of the port, which is missing or damaged. Unpack the port once more, with all its files.";
    const GameMap tiny_game = load_tiny_game();
    for (const char *file : {"", "around.o", "loader_exact.o", "words"}) {
        GameMap map = tiny_game;
        const Folder folder;
        if (std::string(file) == "words")
            folder.write("moments.o", "words");
        else if (*file)
            folder.write("moments.o", content(argument("objects") / file));
        const auto left = [&](bool apart, bool with_code) {
            List list;
            list.disc = Disc::us;
            Keep keep;
            for (const auto &[id, changes] : {std::pair("pictures", Changes::look), {"values", Changes::play}, {"code", Changes::progress}, {"needs-code", Changes::look}}) {
                Mod mod;
                mod.id = mod.name = id, mod.changes = changes, mod.folder = folder.path / id;
                if (mod.id == "code") {
                    if (!with_code)
                        continue;
                    mod.objects = {argument("objects") / "around.o"}, mod.saves_apart = apart;
                }
                if (mod.id == "needs-code") {
                    if (!with_code)
                        continue;
                    mod.needs = {{"code", ""}};
                }
                list.on.push_back(mod);
            }
            Code code(list, map, keep, date, folder.path / "moments.o", [](std::string_view) { CHECK(!"no mod is loaded"); });
            Jumps jumps(map);
            code.connect(jumps);
            for (const Function &f : map.functions)
                CHECK(jumps.go_on(f.address) == f.at);
            CHECK(list.on.size() == 1 && list.on[0].id == "pictures" && !list.left_out.empty() && list.left_out[0].because.sentence == sentence && list.left_out[0].because.why == Why::broken);
            std::string ids;
            for (const LeftOut &one : list.left_out)
                ids += one.id + " ";
            return ids;
        };
        // The one with code keeps its saves apart. Without it the others would play in the normal ones, and nobody would watch the best times there
        CHECK(left(true, true) == "code needs-code values " && left(false, true) == "code needs-code values " && left(false, false) == "values ");
    }
}

void changed_code()
{
    Game game;
    const auto folder = game.mod("one", {"around.o"}).folder;
    game.folder.write("mods/one/mod.json", R"({"format":1,"id":"one","name":"One","version":"1.0.0","game":"ape-escape-3"})");
    Wish wish;
    std::filesystem::rename(folder / "code" / "needs.json", folder / "code" / "Needs.JSON");
    std::filesystem::rename(folder / "code", folder / "Code");
    wish.single = folder;
    game.list = read_list(wish);
    CHECK(game.list.on.size() == 1 && !look_at_code(game.list.on.front(), game.map));
    game.folder.write("moments.o", content(argument("objects") / game.moments));
    game.code.emplace(game.list, game.map, game.keep, date, game.folder.path / "moments.o", [&](std::string_view) {
        game.folder.write("mods/one/code/around.o", content(argument("objects") / "loader_replaces.o"));
    });
    CHECK(game.list.on.empty() && game.list.left_out.size() == 1 && game.list.left_out.front().because.why == Why::asks);
}

void no_room_for_all()
{
    Game game;
    Made large; // most of the 8 MB
    large.add(Made::Section{".bss", {}, in_memory | written, 8, 16, 5 * 1024 * 1024});
    for (const char *id : {"first", "second"}) {
        Mod mod = game.mod(id, {});
        game.folder.write("mods/" + mod.id + "/code/large.o", large.bytes());
        game.folder.write("mods/" + mod.id + "/code/needs.json", game.needs());
        mod.objects = {mod.folder / "code" / "large.o"}, mod.code_sum = "1";
        game.list.on.push_back(mod);
    }
    game.add("third", {}).needs = {{"second", ""}}; // has no code
    game.add("small", {"around.o"}).needs = {{"first", ""}};
    game.start();
    CHECK(game.list.on.size() == 2 && game.list.on[0].id == "first" && game.list.on[1].id == "small" && game.list.left_out.size() == 2);
    CHECK(game.list.left_out[0].id == "second" && game.list.left_out[0].because.sentence == "There is no room for its program code. All mods together have 8 MB.");
    CHECK(game.list.left_out[1].id == "third" && game.list.left_out[1].because.why == Why::needs);
    CHECK((game.begun == std::vector<std::string>{"first", "second", "small"}) && game.call(0x00100130, 5) == 6);
}

void just_no_room() // for the lists behind the mods: the last one that does not fit goes, although its own code would
{
    Game game;
    Made large;
    const Objects its_moments = look_at_objects({made_up_mod("loader_moments.o")}, game.map, nobody);
    large.add(Made::Section{".data", std::string(mods_range.end - its_moments.variables.back().end, '\1'), in_memory | written, 1, 16});
    Mod mod = game.mod("large", {});
    game.folder.write("mods/large/code/large.o", large.bytes());
    game.folder.write("mods/large/code/needs.json", game.needs());
    mod.objects = {mod.folder / "code" / "large.o"}, mod.code_sum = "1";
    game.list.on.push_back(mod);
    game.add("small", {"around.o", "loader_services.o"});
    game.start();
    CHECK(game.list.on.size() == 1 && game.list.on[0].id == "small" && game.list.left_out[0].because.sentence.starts_with("There is no room") && game.call(0x00100130, 5) == 6);
    // The large one has been there already, and what it has left is not what ae3_memory() promises
    const Address more = static_cast<Address>(*game.call(game.function("loader_memory"), 0x100000, 16));
    CHECK(more && std::all_of(at(more), at(more) + 0x100000, [](std::uint8_t byte) { return byte == 0; }));
}

void log_of_connect()
{
    Game game;
    game.add("one-more", {"around.o"});
    game.add("small", {"small_results.o"});
    open_log(game.folder.path / "log.txt");
    game.start();
    const std::string log = content(game.folder.path / "log.txt");
    CHECK(log.find("  Mod one-more goes around func_00100138\n") != log.npos && log.find("  Mod small takes the place of func_00100130\n") != log.npos && log.find("00900000") == log.npos);
    CHECK(std::count(log.begin(), log.end(), '\n') == 5);
    // With another name, and in another version
    for (Function &f : game.map.functions)
        if (f.address == 0x00100138)
            f.name = "Ape_first";
    Jumps again(game.map);
    game.code->connect(again);
    game.map.places.release = "SCES_536.42";
    Jumps european(game.map);
    game.code->connect(european);
    const std::string more = content(game.folder.path / "log.txt").substr(log.size());
    CHECK(more.find("  Mod one-more goes around Ape_first (00100138)\n") != more.npos && more.find("  Mod one-more goes around Ape_first (00100138 in this version)\n") != more.npos);
}

// ---- Whose mistake it was

void blame()
{
    Game game;
    game.add("other", {"around.o"});
    Mod &crash = game.add("crash", {"loader_crash.o"});
    game.folder.write("mods/crash/data/words.txt", "words");
    crash.name = "Crashes";
    game.start();
    CHECK(game.call(0x00100130, 5) == 6 && !game.code->blame({}));
    const auto stops = [&](std::uint32_t how, Fault::Kind kind, std::string sentence, bool sure, const std::string &function) {
        const int before = faults;
        const auto result = game.call(0x00100130, how);
        if (result)
            std::fprintf(stderr, "%u came back with %d\n", how, *result);
        CHECK(!result && faults == before + 1);
        if (const std::size_t place = sentence.find("(where)"); place != sentence.npos) // an address that only the compiler knows
            sentence.replace(place, 7, "0x" + hex(static_cast<Address>(last_fault.address)));
        if (last_fault.kind != kind || last_fault.sentence != sentence)
            std::fprintf(stderr, "%u: %s\n", how, last_fault.report.c_str());
        CHECK(last_fault.kind == kind && last_fault.sentence == sentence);
        const auto its = game.code->blame(last_fault);
        CHECK(its && its->mod == "crash" && its->sure == sure);
        if (last_fault.report.find(function) == std::string::npos)
            std::fprintf(stderr, "%u: %s\n", how, last_fault.report.c_str());
        CHECK(last_fault.report.find(function) != std::string::npos);
    };
    const std::string own = "Function: func_00100138 (mod crash) +0x", nowhere = "0x40000000, which is no memory of the game";
    stops(11, Fault::Kind::write, "writes to " + nowhere, true, own);
    stops(12, Fault::Kind::read, "reads " + nowhere, true, own);
    stops(13, Fault::Kind::write, "writes to (where), which is the code or a constant of a mod", true, own);
    CHECK(mods_range.contains(last_fault.address));
    stops(14, Fault::Kind::write, "writes to 0x00100138, the place of its own code", true, own);
    stops(15, Fault::Kind::jump, "jumps to 0x40000000, which is not code", true, own);
    stops(16, Fault::Kind::jump, "jumps to (where), which is not code", true, own); // to one of its variables
    stops(17, Fault::Kind::instruction, "reaches a place where the mod stops by itself, or that its compiler held for unreachable", true, own);
    stops(19, Fault::Kind::write, "writes to (where), which is the end of the game's stack", true, "(mod crash) +0x");
    const std::string failed = "called a function of this program that failed: ";
    stops(20, Fault::Kind::service, failed + "The file with the levels is missing.", true, own);
    stops(21, Fault::Kind::service, failed + "it has given up and does not say why", true, own);
    stops(24, Fault::Kind::instruction, "divides by zero", true, own);
    stops(25, Fault::Kind::service, failed + "ae3_file_read was given the place 40000000 for 5 bytes, where nobody can write", true, own);
    stops(27, Fault::Kind::instruction, "reaches a place where the mod stops by itself, or that its compiler held for unreachable", true, own); // int3
    stops(28, Fault::Kind::jump, "jumps to (where), where no function starts", true, own); // behind its last function
    // The game was at work, and the mod had called it
    stops(22, Fault::Kind::read, "reads " + nowhere, false, "func_00100138 (mod crash) +0x");
    stops(23, Fault::Kind::jump, "jumps to 0x00000000, which is not code", false, "func_00100138 (mod crash) +0x");
    // The other mod is on the stack each time as well, further out. The first one that is found counts
    CHECK(last_fault.stack.size() >= 2 && last_fault.report.find("func_00100138 (mod other) +0x") != std::string::npos);
    Fault of_the_game;
    of_the_game.place = of_the_game.stack.emplace_back(game.map.find(0x00100000)->at, 0).place;
    CHECK(!game.code->blame(of_the_game));
    oddities.go_on([](const std::string &) {}); // a player's game goes on behind a null pointer, also in a mod
    CHECK(game.call(0x00100130, 26) == 1);
    oddities.be_strict();
    CHECK(game.call(0x00100130, 5) == 6); // and the next call is right again
}

// A function that ends with a jump to another one is not on the stack any more. Its mod has to do with it all the same.
void blame_without_a_trace()
{
    Game game;
    game.add("other", {"around.o"});
    game.add("leaves", {"loader_leaves.o"});
    game.add("below", {"loader_listens.o"});
    game.start();
    const auto stops = [&](Address function, std::uint32_t a, const std::string &sentence) {
        CHECK(!game.call(function, a) && last_fault.sentence == sentence);
        const auto its = game.code->blame(last_fault);
        CHECK(its && its->mod == "leaves" && !its->sure);
        CHECK(last_fault.report.find("(mod leaves)") == std::string::npos); // otherwise this tests nothing
    };
    *at<std::uint32_t>(0x00201040) = 4;
    CHECK(game.call(0x001000E8, 0x00201040) == 6 && !game.code->blame({})); // it reads there, and comes back
    stops(0x001000E8, 0x40000000, "reads 0x40000000, which is no memory of the game");
    stops(0x00100130, 100 + ae3_moment_step, "reads 0x40000000, which is no memory of the game");
    stops(0x00100130, 100 + ae3_moment_input, "jumps to 0x40000000, which is not code");
}

// The watchdog stops a game that stands still from outside, and says where it was.
void circle()
{
    Game game;
    game.add("circle", {"loader_crash.o"});
    game.start();
    static HANDLE thread;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    CloseHandle(CreateThread(nullptr, 0, [](void *) -> DWORD {
        for (Sleep(200); !faults; Sleep(20))
            interrupt_game(thread, "has stood still for too long");
        return 0;
    }, nullptr, 0, nullptr));
    CHECK(!game.call(0x00100130, 18) && last_fault.kind == Fault::Kind::interrupted);
    const auto its = game.code->blame(last_fault);
    CHECK(its && its->mod == "circle" && its->sure && last_fault.report.find("Function: func_00100138 (mod circle) +0x") != std::string::npos);
}

// A thread, an interrupt and loops that wait, all of them in a mod: the kernel runs them as those of the game, and the log says whose they are.
void threads()
{
    class Silent final : public SecondProcessor { // it has to be there, and has nothing to say
    public:
        std::span<std::uint8_t> memory() override { return bytes_; }
        void run_to(std::uint64_t) override {}
        std::uint64_t next_event() const override { return ~0ull; }
        bool offers(std::uint32_t) const override { return false; }
        std::uint32_t call(std::uint32_t, std::uint32_t, std::span<const std::uint8_t>, std::uint32_t) override { return 0; }
        void command(std::uint32_t, std::span<const std::uint8_t>) override {}
        std::vector<Event> take_events() override { return {}; }
        void restart(const std::string &) override {}
        std::vector<std::int16_t> take_sound() override { return {}; }

    private:
        std::vector<std::uint8_t> bytes_ = std::vector<std::uint8_t>(memory_size);
    } silent;

    Game game;
    for (Address address = 0x004356C0; address < 0x00435F60; address += 16) { // the kernel's calls, which this program answers for
        Function &f = game.map.functions.emplace_back();
        f.address = address, f.at = game.map.functions.front().at, f.size = 16, f.name = "func_" + hex(address), f.in = {"a0"}, f.out = "v0", f.has_places = true;
    }
    game.map.sort();
    game.add("threads", {"loader_threads.o"});
    game.load();
    clear_code(game.map);
    Jumps jumps(game.map);
    answer_kernel_calls(game.map, jumps);
    game.code->connect(jumps);
    kernel.install(game.map);
    hardware.install();
    sif.connect(silent);
    jumps.write_all();
    watch_faults(game.map);
    watch_loops();
    open_log(game.folder.path / "log.txt");
    CHECK(kernel.run({{game.function("loader_threads"), {20}, "", false}}, 0x4000) && kernel.ended_with() == 20);
    stop_watching_loops();
    const std::string log = content(game.folder.path / "log.txt");
    CHECK(log.find("  Interrupt 3 calls on_a_picture (mod threads)\n") != log.npos && log.find("  Thread 2 is made: looks_on (mod threads), priority 5\n") != log.npos);
    CHECK(hardware.fields() == 19 || hardware.fields() == 20);
    CHECK(!loops().empty());
    for (const Loop &loop : loops())
        CHECK(game.map.containing(loop.place)->source == "mod threads");
}

// ---- Whether it fits

void needs()
{
    GameMap map;
    const JsonText functions = JsonText::read_file(argument("examples") / "needs" / "game.json");
    for (const auto &[address, form] : functions.members()) {
        Function &f = map.functions.emplace_back();
        f.address = static_cast<Address>(std::stoul(address, nullptr, 16)), f.name = "func_" + address, f.out = form.find("out")->text(), f.has_places = true;
        for (const JsonText &one : form.find("in")->items())
            f.in.push_back(one.text());
    }
    map.sort();
    const Folder folder;
    Mod mod;
    mod.id = mod.name = "moon-jump", mod.folder = folder.path, mod.code_sum = "1", mod.objects = {folder.path / "code" / "moon.o"};
    folder.write("code/moon.o", ordinary().bytes());
    const auto says = [&](const std::string &text) {
        folder.write("code/needs.json", text);
        const auto misfit = look_at_code(mod, map);
        return misfit ? word_for(misfit->why) + (": " + misfit->sentence) : std::string("fits");
    };
    for (const auto &cells : examples("needs")) {
        const std::string expected = cells[1] == "fits" ? "fits" : cells[2] + ": " + cells[3], got = says(content(argument("examples") / cells[0]));
        if (got != expected)
            std::fprintf(stderr, "%s: %s\n", cells[0].c_str(), got.c_str());
        CHECK(got == expected);
    }
    const std::string rest = ", \"forms\": {} }", older = "older: It was made for an older version of the port and has to be built again.", newer = "newer: It needs a newer version of the port.";
    const std::string start = "{ \"format\": 1, \"interface\": 0, \"discs\": [\"us\"]";
    CHECK(says("{ \"format\": 1000, \"discs\": 5 }") == newer && says("{ \"format\": 0, \"interface\": 0, \"discs\": [\"us\"]" + rest) == "broken: code/needs.json, line 1, column 13: this has to be 1.");
    CHECK(says("{ \"format\": 1, \"interface\": -1, \"discs\": [\"us\"]" + rest) == "broken: code/needs.json, line 1, column 29: this has to be 0 or more.");
    CHECK(says("{ \"format\": 1, \"discs\": [\"us\"]" + rest) == "broken: code/needs.json, line 1, column 1: \"interface\" is missing.");
    CHECK(says("{ \"format\": 1, \"interface\": 0" + rest) == "broken: code/needs.json, line 1, column 1: \"discs\" is missing.");
    CHECK(says("{ \"format\": 1, \"interface\": 0, \"discs\": [\"kr\"]" + rest) == "broken: code/needs.json, line 1, column 41: one of us, eu and jp has to stand here at least.");
    CHECK(says("{ \"format\": 1, \"interface\": 0, \"discs\": [\"eu\", \"kr\", \"jp\"]" + rest) == "disc: Its program code is for the European and the Japanese disc, and yours is American.");
    CHECK(says(start + rest) == "fits" && says(start + ", \"forms\": [] }").starts_with("broken: code/needs.json, line 1, column ") && says("[]").starts_with("broken: code/needs.json, line 1"));
    CHECK(says(start + ", \"forms\": { \"0051e198\": { \"in\": [\"a0\"], \"out\": \"left\" } } }").ends_with(
        "this is about \"0051e198\", and a function of the game is named by its American address here, with eight hexadecimal digits."));
    CHECK(says(start + ", \"forms\": { \"func_0051E198\": { \"in\": [\"a0\"], \"out\": \"left\" } } }").starts_with("broken: ") && says(start + ", \"forms\": { \"0051E198\": { \"in\": [\"a0\"] } } }").ends_with("\"out\" is missing."));
    CHECK(says(start + ", \"forms\": { \"0051E198\": { \"in\": [\"a0\", \"a1\"], \"out\": \"left\" } } }") == older && says(start + ", \"forms\": { \"0051E198\": { \"in\": [], \"out\": \"left\" } } }") == older);
    CHECK(says(start + ", \"forms\": { \"0051E198\": 5 } }").starts_with("broken: code/needs.json, line 1, column ") && says("") == "broken: code/needs.json, line 1, column 1: there is nothing in it.");
    const std::string unknown = ", \"forms\": { \"func_JP_00123450\": { \"in\": [], \"out\": \"\" } }";
    CHECK(says(start + unknown + " }") == "broken: code/needs.json: the American version has no function at func_JP_00123450.");
    CHECK(says(start + unknown + ", \"may_be_missing\": [\"func_JP_00123450\"] }") == "fits");
    map.functions[0].has_places = false; // an image from before anybody wrote them down
    CHECK(says(start + ", \"forms\": { \"" + map.functions[0].name.substr(5) + "\": { \"in\": [], \"out\": \"\" } } }") == older);
    std::filesystem::remove(folder.path / "code" / "needs.json");
    CHECK(look_at_code(mod, map)->why == Why::older && look_at_code(mod, map)->sentence == older.substr(7));
    // That of its own folder is the one that counts
    folder.write("code/needs.json", start + rest);
    folder.write("code/SCUS_975.01/moon.o", ordinary().bytes());
    folder.write("code/SCUS_975.01/needs.json", "{}");
    mod.objects = {folder.path / "code" / "SCUS_975.01" / "moon.o"};
    CHECK(look_at_code(mod, map)->sentence == "code/SCUS_975.01/needs.json, line 1, column 1: \"format\" is missing.");
    folder.write("code/SCUS_975.01/moon.o", "words");
    folder.write("code/SCUS_975.01/needs.json", start + rest);
    CHECK(look_at_code(mod, map)->sentence == "code/SCUS_975.01/moon.o: it is no object file.");
}

void fits_or_not()
{
    Game game;
    const auto says = [&](const Mod &mod) {
        const auto misfit = look_at_code(mod, game.map);
        return misfit ? word_for(misfit->why) + (": " + misfit->sentence) : std::string("fits");
    };
    for (const char *object : {"around.o", "small_results.o", "loader_services.o", "loader_listens.o", "loader_crash.o", "loader_replaces.o", "loader_exact.o"})
        CHECK(says(game.mod("moon-jump", {object})) == "fits");
    Function &waits = *std::find_if(game.map.functions.begin(), game.map.functions.end(), [](const Function &f) { return f.address == 0x00100000; });
    waits.name = "WaitSema";
    CHECK(says(game.mod("moon-jump", {"closed.o"})) == "closed: It wants to change a part of the game that the port does itself (WaitSema).");
    CHECK(says(game.mod("moon-jump", {"loader_replaces.o"})) == "fits"); // it only calls it

    // The European port replaces palFieldsToNtscFields without calling the next link.
    const auto release = game.map.places.release;
    game.map.places.single[0x0024B840] = 0x00100138;
    for (const auto *disc : {"SCUS_975.01", "SCPS_150.96", "SCES_536.42"}) {
        game.map.places.release = disc;
        const auto answer = says(game.mod("timing", {"around.o"}));
        if (game.map.places.release == "SCES_536.42")
            CHECK(answer.starts_with("closed:"));
        else
            CHECK(answer == "fits");
    }
    game.map.places.single.erase(0x0024B840);
    game.map.places.release = release;

    // needs.json says nothing about a function that the code goes around, or calls
    const auto without = [&](const char *object, const std::string &function) {
        const Mod mod = game.mod("moon-jump", {object});
        std::string text = game.needs();
        const std::size_t place = text.find("\"" + function + "\": {"), end = text.find('}', place) + 3;
        text.erase(place, end - place);
        game.folder.write("mods/moon-jump/code/needs.json", text);
        return says(mod);
    };
    CHECK(without("around.o", "00100138") == "broken: code/needs.json: \"forms\" says nothing about func_00100138, and the code uses it.");
    CHECK(without("loader_replaces.o", "00100000") == "broken: code/needs.json: \"forms\" says nothing about WaitSema, and the code uses it.");
    CHECK(without("around.o", "00100030") == "fits");

    // Moments: one that this port does not know, and one that is no function
    const auto with = [&](const std::string &name, std::uint32_t section) {
        const Mod mod = game.mod("moon-jump", {"around.o"});
        Made made = ordinary();
        made.add(Made::Symbol{name, section, 0, 4});
        game.folder.write("mods/moon-jump/code/around.o", made.bytes());
        return says(mod);
    };
    CHECK(with("ae3_on_step", 1) == "fits" && with("ae3_on_saved", 1) == "fits" && with("ae3_on_something", 1) == "newer: It needs a newer version of the port.");
    CHECK(with("ae3_on_step", 3) == "broken: code: ae3_on_step is no function." && with("ae3_on_constructors", 1).starts_with("newer: "));

    // A function of its own that is only called like one of the game's
    Mod pretends = game.mod("moon-jump", {"around.o"});
    Made own = with_row("func_00100138", 2, 1, 0);
    own.symbols.back().section = 1, own.symbols.back().reach = local;
    game.folder.write("mods/moon-jump/code/around.o", own.bytes());
    CHECK(says(pretends) == "broken: code/around.o: \"func_00100138\" is no function of the game.");
    game.list.on = {pretends, pretends};
    CHECK(wins_of_code(game.list, game.map).empty());

    // Code for other versions alone, or none
    Mod other = game.mod("moon-jump", {});
    std::filesystem::remove_all(other.folder / "code");
    CHECK(says(other) == "fits");
    other.code_sum = "1"; // it has a script
    CHECK(says(other) == "fits");
    game.folder.write("mods/moon-jump/code/needs.json", "{}");
    CHECK(says(other) == "broken: There is no program code in its folder \"code\".");
    game.folder.write("mods/moon-jump/code/scps_150.96/Moon.O", "");
    CHECK(says(other) == "disc: Its program code is for the Japanese disc, and yours is American.");
    game.folder.write("mods/moon-jump/code/SCES_536.42/moon.o", "");
    CHECK(says(other) == "disc: Its program code is for the European and the Japanese disc, and yours is American.");
    game.map.places.release = "SCPS_150.96";
    std::filesystem::remove_all(other.folder / "code" / "SCPS_150.96");
    CHECK(says(other) == "disc: Its program code is for the European disc, and yours is Japanese.");
}

// ---- What the port does for a mod

struct Services { // one mod with loader_services.c, called from here
    static const GameMap &tiny_game()
    {
        static const GameMap map = load_tiny_game();
        return map;
    }
    DrawingRoom drawing;
    GameMap map = tiny_game();
    Folder folder;
    List list;
    Keep keep;
    Address free = mods_range.start;
    std::function<bool(std::string_view)> has_file;
    GameStack *stack = nullptr;
    Objects objects;

    explicit Services(Mod mod = {}, const DateTime &start = date, bool is_exact = false)
    {
        if (!call_count_++) {
            add_entry([](GameCall &) {});
            watch_faults(map);
            on_fault([](const Fault &fault) { last_fault = fault, faults++; });
        }
        stack = &make_stack(0x10000);
        if (mod.id.empty())
            mod.id = mod.name = "moon-jump";
        mod.folder = folder.path;
        list.on = {mod};
        load(is_exact ? "loader_exact.o" : "loader_services.o", mod, start);
    }
    void load(const char *object, const Mod &mod, const DateTime &start)
    {
        const auto asker = asker_for(mod, {list, map, keep, start, free, &has_file, &drawing});
        objects = load_objects({made_up_mod(object)}, map, [&](std::string_view name, bool exact) { return make_service(name, exact, asker); }, free);
    }
    Registers call(const std::string &name, std::initializer_list<std::uint32_t> arguments = {})
    {
        Registers r;
        std::copy(arguments.begin(), arguments.end(), r.integers);
        for (std::uint64_t &one : r.integers)
            one |= 0xDEAD00000000; // a compiler leaves anything in the upper half of a register with 32 bits
        r.vectors[0].lane[1] = 5;
        came_back = call_game(objects.names.at(name), r, *stack);
        return r;
    }
    int number(const std::string &name, std::initializer_list<std::uint32_t> arguments = {}) { return static_cast<int>(call(name, arguments).rax); }
    Address text(const std::string &words) // somewhere in the memory of the game
    {
        const Address place = 0x00300000 + 0x1000 * (texts_++ % 64);
        std::memcpy(at<char>(place), words.c_str(), words.size() + 1);
        return place;
    }
    std::string said() // the lines in the log since the last time, without the time in front
    {
        const std::string all = content(folder.path / "log.txt");
        std::string result;
        for (std::size_t from = seen_, end; (end = all.find('\n', from)) != all.npos; from = end + 1)
            result += all.substr(from + 13, end + 1 - from - 13);
        seen_ = all.size();
        return result;
    }
    bool came_back = true;

private:
    static inline int call_count_ = 0;
    int texts_ = 0;
    std::size_t seen_ = 0;
};

void answers()
{
    Mod mod;
    mod.id = "moon-jump", mod.name = "Moon jump";
    Setting tick, choice;
    tick.key = "red", tick.value = true;
    choice.key = "level", choice.kind = Setting::Kind::choice, choice.choices = {"low", "middle", "high"}, choice.value = "high";
    mod.settings = {tick, choice, number_setting("fall", 0.3), number_setting("large", 1e9), number_setting("small", -2.75), number_setting("tiny", 1e-40)};
    Services port(mod);
    open_log(port.folder.path / "log.txt");
    CHECK(port.number("loader_interface") == interface_number && port.number("loader_disc") == 1 && port.number("loader_field") == 0);
    port.map.places.release = "SCES_536.42";
    CHECK(port.number("loader_disc") == 2);
    port.map.places.release = "SCPS_150.96";
    CHECK(port.number("loader_disc") == 3);
    Mod other;
    other.id = "slow-swim";
    port.list.on.push_back(other);
    CHECK(port.number("loader_is_on", {port.text("slow-swim")}) == 1 && port.number("loader_is_on", {port.text("moon-jump")}) == 1 && port.number("loader_is_on", {port.text("fast-swim")}) == 0);
    CHECK(port.number("loader_is_on", {port.text("")}) == 0 && port.number("loader_is_on", {0x40000000}) == 0 && port.number("loader_is_on", {0}) == 0);

    const auto setting = [&](const char *key) { return port.number("loader_setting", {port.text(key)}); };
    const auto with_fraction = [&](const char *key) { return std::bit_cast<float>(port.call("loader_setting_number", {port.text(key)}).xmm0.lane[0]); };
    const auto is = [&](const char *key, const char *wanted) { return port.number("loader_setting_is", {port.text(key), port.text(wanted)}); };
    CHECK(setting("red") == 1 && setting("level") == 2 && setting("fall") == 0 && setting("large") == 1'000'000'000 && setting("small") == -2);
    CHECK(with_fraction("red") == 1.0f && with_fraction("level") == 2.0f && with_fraction("fall") == 0.3f && with_fraction("small") == -2.75f && with_fraction("tiny") == 0.0f);
    CHECK(is("level", "high") == 1 && is("level", "low") == 0 && port.said().empty());
    CHECK(setting("green") == 0 && setting("green") == 0 && with_fraction("green") == 0.0f && is("green", "high") == 0); // one line for all of them
    CHECK(port.said() == "Mod moon-jump, field 0: mod.json has no setting \"green\"\n");
    CHECK(is("level", "highest") == 0 && is("level", "highest") == 0 && is("red", "yes") == 0);
    CHECK(port.said() == "Mod moon-jump, field 0: the setting level in mod.json has no choice \"highest\"\nMod moon-jump, field 0: the setting red in mod.json has no choice \"yes\"\n");
    CHECK(port.number("loader_setting", {0x40000000}) == 0 && port.said().find("40000000") != std::string::npos && faults == 0);
}

void lines()
{
    Services port;
    open_log(port.folder.path / "log.txt");
    const std::string head = "Mod moon-jump, field 0: ";
    port.call("loader_log", {port.text("words")});
    const std::string expected[] = {"-5 4000000000 beef BEEF 10 c % words wo", "-5000000000 5000000000 123456789a", "-3 -300 -70000    42|42   |00042|+42| 42|0xff",
                                    "1.500000 2.3 1.500000e+03 0.0001    3.142|3 0x1.0000000000000p+0", "1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 words", "00200000"};
    std::string all;
    for (const std::string &line : expected)
        all += head + line + "\n";
    const std::string said = port.said();
    if (said != all)
        std::fprintf(stderr, "%s", said.c_str());
    CHECK(said == all);

    const auto line = [&](const std::string &format, std::uint32_t a = 0, std::uint32_t b = 0) {
        port.call("loader_log_these", {port.text(format), a, b});
        CHECK(port.came_back);
        const std::string its = port.said();
        CHECK(its.starts_with(head) && its.ends_with("\n") && its.find('\n') == its.size() - 1);
        return its.substr(head.size(), its.size() - 1 - head.size());
    };
    CHECK(line("a line\nand another\t.\n\n") == "a line and another ." && line("") == "" && line("%d%%", 50) == "50%" && line("100 %") == "100 %" && line("%") == "%");
    CHECK(line("%d %n %d", 1, 2) == "1 %n %d" && line("%*d", 1, 2) == "%*d" && line("%.*s", 1, 2) == "%.*s" && line("%1$d", 1) == "%1$d" && line("%k %d", 1) == "%k %d" && line("%5") == "%5");
    CHECK(line("%s and %s", 0x10, 0x40000000) == "(no text at 00000010) and (no text at 40000000)" && line("%s", port.text("")) == "");
    CHECK(line("%c|%c", 0, 'x') == " |x" && line("%hhu %hu", 0x1FF, 0x1FFFF) == "255 65535" && line("%llu").size() > 0);
    CHECK(line("Affe \xC3\xA4 \xE7\x8C\xBF \xF0\x9F\x90\xB5") == "Affe \xC3\xA4 \xE7\x8C\xBF \xF0\x9F\x90\xB5" && line("\xFF|\xC3|\xE7\x8C|\xED\xA0\x80|\xC0\x80|\xF5\x80\x80\x80") == "?|?|??|???|??|????");
    CHECK(line("%5000d", 7).size() == 1000 && line("%.5000d", 7) == std::string(999, '0') + "7" && line(std::string(3000, 'x')) == std::string(1000, 'x'));
    CHECK(line("%s", port.text(std::string(4000, 'y'))) == std::string(1000, 'y') && line("%99999999999999999999d", 7).size() == 1000);
    const Address end = ram.end - 4; // a text that goes up to the end of the memory, without a 0
    std::memcpy(at<char>(end), "ends", 4);
    CHECK(line("%.4s %s", end, end) == "ends (no text at 01FFFFFC)");
    port.call("loader_log_these", {0x40000000});
    CHECK(port.said() == head + "ae3_log was given the place 40000000, where no text is\n" && faults == 0);

    int count = 0;
    for (; count < 1100; count++)
        port.call("loader_log_these", {port.text("again")});
    const std::string rest = port.said();
    CHECK(rest.ends_with(head + "again\n" + head + "that were 1000 lines, and a mod gets no more in one start\n") && std::count(rest.begin(), rest.end(), '\n') < 1000);
}

void lines_of_the_exact_form()
{
    Services port({}, date, true);
    open_log(port.folder.path / "log.txt");
    port.call("ae3_on_step");
    CHECK(port.said() == "Mod moon-jump, field 0: -78187493530 78187493530 beef\n");
}

void random_numbers()
{
    const auto row = [](const std::string &id, const DateTime &start) {
        Mod mod;
        mod.id = mod.name = id;
        Services port(mod, start);
        std::vector<std::int64_t> result;
        for (int i = 0; i < 200; i++)
            result.push_back(static_cast<std::int64_t>(port.call("loader_random").rax));
        return result;
    };
    const auto first = row("moon-jump", date);
    CHECK(first == row("moon-jump", date) && first != row("moon-jumq", date) && first != row("moon-jump", {2026, 12, 27, 21, 30, 1}));
    CHECK(std::set<std::int64_t>(first.begin(), first.end()).size() == 200);
    int bits[32]{};
    for (const std::int64_t number : first) {
        CHECK(number == static_cast<std::int32_t>(number));
        for (int bit = 0; bit < 32; bit++)
            bits[bit] += number >> bit & 1;
    }
    CHECK(*std::min_element(bits, bits + 32) > 60 && *std::max_element(bits, bits + 32) < 140);
}

void files()
{
    Services port; // the folder is only known now
    port.folder.write("data/levels/One.txt", "The first level");
    port.folder.write("data/x.bin", std::string("\0\1\2\3", 4));
    port.folder.write("data/empty", "");
    port.folder.write("mod.json", "secret");
    port.folder.write("code/x.o", "secret");
    std::filesystem::create_directories(port.folder.path / "data" / "folder");
    port.load("loader_services.o", port.list.on[0], date);
    open_log(port.folder.path / "log.txt");
    const auto size = [&](const std::string &name) { return port.number("loader_file_size", {port.text(name)}); };
    CHECK(size("levels/one.txt") == 15 && size("LEVELS/ONE.TXT") == 15 && size("x.bin") == 4 && size("empty") == 0);
    // No name leads out of the folder, and none means something else than it says
    for (const char *name : {"", ".", "..", "/", "folder", "levels", "one.txt", "../mod.json", "..\\mod.json", "levels\\one.txt", "levels/../../mod.json", "levels/../x.bin", "./x.bin", "levels//one.txt", "/x.bin", "x.bin/",
                             "x.bin.", "x.bin ", "x.bin::$DATA", "x.bin:", "data/x.bin", "C:/Windows/win.ini", "C:x.bin", "\\\\?\\C:\\Windows\\win.ini", "//./x.bin", "x.bi", "x.bin\n", "x.b?n", "*", "CON", "NUL"})
        CHECK(size(name) == -1 && port.number("loader_file_read", {port.text(name), 0x00200000, 0, 4}) == 0);
    CHECK(port.number("loader_file_size", {0x40000000}) == -1 && port.number("loader_file_size", {0}) == -1);

    constexpr Address to = 0x00200000;
    const auto read = [&](const std::string &name, int from, int count, Address where = to) {
        std::memset(at(to), '-', 32);
        const int got = port.number("loader_file_read", {port.text(name), where, static_cast<std::uint32_t>(from), static_cast<std::uint32_t>(count)});
        return std::pair(got, std::string(at<char>(to), 20));
    };
    CHECK(read("levels/one.txt", 0, 100) == std::pair(15, std::string("The first level-----")) && read("levels/one.txt", 4, 5) == std::pair(5, std::string("first---------------")));
    CHECK(read("levels/one.txt", 14, 100) == std::pair(1, std::string("l-------------------")));
    for (const auto &[from, count] : {std::pair(15, 1), {16, 1}, {INT_MAX, INT_MAX}, {-1, 5}, {INT_MIN, INT_MAX}, {0, 0}, {0, -1}, {0, INT_MIN}})
        CHECK(read("levels/one.txt", from, count) == std::pair(0, std::string(20, '-')));
    CHECK(read("empty", 0, 10).first == 0 && port.came_back && port.said().empty());
    const Address end = ram.end - 4; // exactly as much room as the file needs, and one byte less
    CHECK(read("x.bin", 0, INT_MAX, end).first == 4 && std::memcmp(at(end), "\0\1\2\3", 4) == 0 && faults == 0);
    for (const Address wrong : {end + 1, Address{0}, Address{0x00100000 - 2}, Address{0x40000000}, Address{0xFFFFFFFE}, port.objects.code[0].start}) {
        const int before = faults;
        read("x.bin", 0, 4, wrong);
        CHECK(!port.came_back && faults == before + 1 && last_fault.kind == Fault::Kind::service && last_fault.sentence.find("ae3_file_read was given the place ") != std::string::npos);
    }
    port.folder.write("data/x.bin", "01"); // somebody has changed it since the start
    CHECK(read("x.bin", 0, 4) == std::pair(2, std::string("01------------------")) && port.came_back);
    CHECK(port.said() == "Mod moon-jump, field 0: the file data/x.bin cannot be read as it was at the start\n");
    std::filesystem::remove(port.folder.path / "data" / "x.bin");
    CHECK(read("x.bin", 0, 4).first == 0 && size("x.bin") == 4);

    // ae3_has_file: what the program says about the files of the game. It gets the path as it is
    const auto has = [&](const std::string &name) { return port.number("loader_has_file", {port.text(name)}); };
    CHECK(has("stage/new_a/area.luc") == 0); // nobody has said yet what is there
    std::string asked;
    port.has_file = [&](std::string_view path) { return asked = path, path == "stage/new_a/area.luc"; };
    CHECK(has("stage/new_a/area.luc") == 1 && has("stage/new_a/text.bin") == 0 && asked == "stage/new_a/text.bin" && has("../x") == 0 && asked == "../x");
    CHECK(has("") == 0 && asked == "../x" && port.number("loader_has_file", {0}) == 0 && port.number("loader_has_file", {0x40000000}) == 0 && asked == "../x" && port.came_back);
}

void drawing_commands()
{
    Services port;
    const auto ask = [&](Address n) { return port.number("loader_drawing_room", {n}); };
    CHECK(ask(0x400000) == 0 && drawing_memory().size() == 0); // no renderer in this image
    constexpr Address begin = 0x00100000, render = 0x00300000, pointer = 0x00210000;
    port.map.places.single[0x003B3F50] = begin; // the tiny game's subtraction stands in for I3dRender_beginFrame
    port.map.places.single[0x0064942C] = pointer;
    Jumps jumps(port.map);
    port.drawing.calls = &jumps;
    jumps.write_all();
    *at<Address>(pointer) = render;
    auto *const ring = at<Address>(render);
    ring[1] = 2;
    ring[3] = 0x01000000;
    ring[4] = 0x2E0000;
    const auto picture = [&](Address object) {
        Registers r;
        r.integers[0] = object;
        CHECK(call_game(begin, r, *port.stack) && r.rax == object);
    };
    MEMORY_BASIC_INFORMATION info{};
    CHECK(VirtualQuery(at(drawing_range.start), &info, sizeof info) && info.State == MEM_RESERVE);
    CHECK(ask(0) == 0 && ask(0xffffffff) == 0 && ask(0x800001) == 0);
    CHECK(ask(1) == 0x170000 && drawing_memory().size() == 0 && jumps.go_on(begin) == port.map.find(begin)->at);
    picture(render);
    CHECK(ring[3] == 0x01000000 && ring[4] == 0x2E0000);
    const auto list = [](Address where, Address count) { return graphics.run_first_unit({0x101, where, count, 0, {}}).bytes; };
    CHECK(refused([&] { list(drawing_third.start, 1); }).find("no memory") != std::string::npos);
    CHECK(ask(0x200001) == 0x200080 && ask(0x180000) == 0x200080);
    const Address end = drawing_memory().end;
    CHECK(list(end - 16, 1) == 16);
    CHECK(refused([&] { list(end - 16, 2); }).find("no memory") != std::string::npos); // in a page that Windows has made usable
    picture(render + 128);
    CHECK(ring[3] == 0x01000000 && ring[4] == 0x2E0000);
    picture(render);
    const Address first = ring[3], second = first + ring[4] / 2;
    CHECK(ring[4] == 0x400100 && second % 128 == 0);
    *at(second | 0x30000000) = 42;
    CHECK(*at(second) == 42 && ask(0x800000) == 0x800000);
    CHECK(ring[3] == first && ring[4] == 0x400100); // the picture being written keeps both ends
    picture(render);
    CHECK(ring[3] == drawing_range.start && ring[4] == drawing_range.size() && ring[3] + ring[4] / 2 == second);
    *at(second - 1) = 12;
    CHECK(*at((second - 1) | 0x30000000) == 12 && *at(second) == 42);
    CHECK(ask(0x800001) == 0 && ask(1) == 0x800000 && faults == 0);
    CHECK(drawing_memory().contains(drawing_range.end - 16, 16) && !drawing_memory().contains(drawing_range.end - 16, 17));
    CHECK(!drawing_memory().contains(drawing_range.start - 1, 1) && !drawing_memory().contains(drawing_range.start, UINT64_MAX));

    // Four full blocks, with a single MARK in the last word. Write through the third view and read by DMA address.
    constexpr Address block = 1 << 20, start = drawing_range.end - 4 * block;
    auto *const commands = at<>(start | 0x30000000);
    std::memset(commands, 0, 4 * block);
    for (Address i = 0; i < 4; i++)
        *at<Address>((start | 0x30000000) + i * block) = i < 3 ? 0x1000FFFF : 0x7000FFFF; // CNT, CNT, CNT, END
    *at<Address>(drawing_third.end - 4) = 0x07005101;
    const auto done = graphics.run_list({0x105, 0, 0, start, {}});
    CHECK(done.bytes == 4 * block && done.noticed.size() == 1 && done.noticed.front() == 0x07005101);

    // A channel sees the same bytes through either view, up to the last quadword.
    Dma dma;
    dma.write_common(0, 1);
    *at(drawing_range.end - 1) = 73;
    dma.write(Dma::to_scratchpad, Dma::address, drawing_third.end - 16);
    dma.write(Dma::to_scratchpad, Dma::count, 1);
    dma.write(Dma::to_scratchpad, Dma::control, 0x101);
    CHECK(*at(scratchpad.start + 15) == 73);
}

void memory()
{
    Services port;
    open_log(port.folder.path / "log.txt");
    const auto more = [&](std::uint32_t size, std::uint32_t alignment) { return static_cast<Address>(port.number("loader_memory", {size, alignment})); };
    const Address start = port.free, first = more(5, 1), second = more(8, 8), third = more(1, 4096), fourth = more(0x5000, 16);
    CHECK(first == start && second == start + 8 && third == start + page && fourth == third + 16 && port.free == fourth + 0x5000 && mods_range.contains(fourth));
    for (Address place = start; place < port.free; place++)
        CHECK(*at(place) == 0);
    std::memset(at(start), 1, port.free - start); // all of it can be written
    CHECK(more(0, 1) == port.free && more(4, 0x100000) % 0x100000 == 0 && port.said().empty());
    CHECK(more(16, 0) == 0 && more(16, 3) == 0 && more(16, 0xFFFFFFFF) == 0);
    const std::string wrong = port.said();
    CHECK(wrong.starts_with("Mod moon-jump, field 0: ae3_memory was asked for the alignment 0, which is no power of two\n") && std::count(wrong.begin(), wrong.end(), '\n') == 3);
    const Address before = port.free;
    CHECK(more(0xFFFFFFFF, 1) == 0 && more(mods_range.size(), 1) == 0 && more(1, 0x80000000) == 0 && port.free == before);
    CHECK(port.said().starts_with("Mod moon-jump, field 0: ae3_memory has no 4294967295 bytes any more. All mods together have 8 MB.\n"));
    const Address rest = more(mods_range.end - before, 1); // up to the last byte
    CHECK(rest == before && port.free == mods_range.end && more(1, 1) == 0 && more(0, 1) == mods_range.end);
    *at(mods_range.end - 1) = 1;
    CHECK(faults == 0);
}

void keeping()
{
    Services port;
    open_log(port.folder.path / "log.txt");
    const Address bytes = 0x00200000;
    const auto keep = [&](int where, int size, Address from = bytes) { port.call("loader_keep", {static_cast<std::uint32_t>(where), from, static_cast<std::uint32_t>(size)}); };
    const auto kept = [&](int where, int size, Address to = bytes) { return port.number("loader_kept", {static_cast<std::uint32_t>(where), to, static_cast<std::uint32_t>(size)}); };
    // Places and sizes that are not there: a line, and nothing else happens
    keep(6, 4), keep(-2, 4), keep(0, -1), keep(0, 64 * 1024 + 1);
    const std::string said = port.said();
    CHECK(port.came_back && std::count(said.begin(), said.end(), '\n') == 4 &&
          said.starts_with("Mod moon-jump, field 0: ae3_keep has not taken 4 bytes for the place 6. There are the places -1 to 5 with 65536 bytes each\n"));
    CHECK(kept(6, 4) == 0 && kept(-2, 4) == 0 && kept(0, 4) == 0 && kept(-1, 0, 0) == 0 && port.said().find("ae3_kept was asked for the place 6, which is not there") != std::string::npos && port.came_back);
    keep(0, 4, 0x40000000);
    CHECK(!port.came_back && last_fault.sentence.find("ae3_keep was given the place 40000000 for 4 bytes, where nobody can read") != std::string::npos);

    // There and back, over the files of the piece that writes them
    std::filesystem::create_directories(port.folder.path / "cards");
    port.keep.use([&] { return port.folder.path / "cards"; }, [] {});
    std::memcpy(at(bytes), "123456", 6);
    keep(2, 6), keep(Keep::always, 3), keep(3, 5);
    CHECK(kept(2, 6) == 0); // only a save of the game makes it stay
    port.keep.write(2);
    std::memset(at(bytes), '-', 8);
    CHECK(kept(2, 4) == 6 && std::memcmp(at(bytes), "1234--", 6) == 0 && kept(Keep::always, 100) == 3 && kept(3, 100) == 0 && kept(2, 0, 0) == 6 && kept(2, -5, 0) == 6);
    kept(2, 6, 0x40000000);
    CHECK(!port.came_back && last_fault.sentence.find("ae3_kept was given the place 40000000 for 6 bytes, where nobody can write") != std::string::npos);
}

void giving_up()
{
    Services port;
    const auto says = [&](Address text) {
        port.call("loader_give_up", {text});
        CHECK(!port.came_back && last_fault.kind == Fault::Kind::service);
        return last_fault.sentence.substr(std::string("called a function of this program that failed: ").size());
    };
    CHECK(says(port.text("I need the European disc.\n")) == "I need the European disc." && last_fault.report.find("failed: I need the European disc.\n") != std::string::npos);
    CHECK(says(port.text("")) == "it has given up and does not say why" && says(0x40000000) == "it has given up and does not say why" && last_fault.report.find("does not say why.\n") != std::string::npos);
    CHECK(says(port.text("two\nlines")) == "two lines" && says(port.text(std::string(2000, 'x'))) == std::string(1000, 'x'));
}

} // namespace

int main(int count, char **words)
{
    return run_cases(count, words,
                     {{"places_in_the_memory", places_in_the_memory},
                      {"room", room},
                      {"relocations", relocations},
                      {"wrong_numbers", wrong_numbers},
                      {"over_each_other", over_each_other},
                      {"reading", reading},
                      {"cut_off", cut_off},
                      {"damaged", damaged},
                      {"names", names},
                      {"names_of_functions", names_of_functions},
                      {"names_of_other_versions", names_of_other_versions},
                      {"rows", rows},
                      {"several_files", several_files},
                      {"nothing_there", nothing_there},
                      {"around_a_function", around_a_function},
                      {"small_results", small_results},
                      {"several_files_in_the_game", several_files_in_the_game},
                      {"replacing", replacing},
                      {"moments", moments},
                      {"best_times", best_times},
                      {"best_times_in_a_mode", best_times_in_a_mode},
                      {"best_times_apart", best_times_apart},
                      {"no_moments", no_moments},
                      {"changed_code", changed_code},
                      {"no_room_for_all", no_room_for_all},
                      {"just_no_room", just_no_room},
                      {"log_of_connect", log_of_connect},
                      {"blame", blame},
                      {"blame_without_a_trace", blame_without_a_trace},
                      {"circle", circle},
                      {"threads", threads},
                      {"needs", needs},
                      {"fits_or_not", fits_or_not},
                      {"answers", answers},
                      {"lines", lines},
                      {"lines_of_the_exact_form", lines_of_the_exact_form},
                      {"random_numbers", random_numbers},
                      {"files", files},
                      {"drawing_commands", drawing_commands},
                      {"memory", memory},
                      {"keeping", keeping},
                      {"giving_up", giving_up}});
}
