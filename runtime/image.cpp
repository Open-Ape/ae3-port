#include "image.h"

#include "json.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <numeric>
#include <stdexcept>

namespace ae3 {
namespace {

constexpr std::uint32_t page = 0x1000;

// The parts of a 32-bit ELF file that are needed here
struct ElfHeader {
    std::uint8_t ident[16];
    std::uint16_t type, machine;
    std::uint32_t version, entry, segments, sections, flags;
    std::uint16_t header_size, segment_size, segment_count, section_size, section_count, names;
};
struct ElfSegment {
    std::uint32_t type, offset, address, physical, file_size, memory_size, flags, align;
};
struct ElfSection {
    std::uint32_t name, type, flags, address, offset, size, link, info, align, entry_size;
};
struct ElfSymbol {
    std::uint32_t name, value, size;
    std::uint8_t info, other;
    std::uint16_t section;
};
static_assert(sizeof(ElfHeader) == 52 && sizeof(ElfSegment) == 32 && sizeof(ElfSection) == 40 && sizeof(ElfSymbol) == 16);

constexpr std::uint16_t machine_mips = 8, machine_x86_64 = 62;
constexpr std::uint32_t segment_load = 1, may_execute = 1, may_write = 2, section_symbols = 2;

class Elf {
public:
    Elf(std::string name, std::string bytes, std::uint16_t machine, const char *what) : name_(std::move(name)), bytes_(std::move(bytes))
    {
        const auto magic = std::string_view("\x7f" "ELF\x01\x01", 6); // 32 bits, little endian
        if (bytes_.size() < sizeof header_ || !bytes_.starts_with(magic))
            fail(std::string("is not ") + what);
        header_ = get<ElfHeader>(0);
        if (header_.machine != machine || header_.type != 2 || header_.segment_size != sizeof(ElfSegment))
            fail(std::string("is not ") + what);
    }
    [[noreturn]] void fail(const std::string &why) const { throw std::runtime_error(name_ + " " + why + "."); }

    template <class T> T get(std::uint64_t offset) const
    {
        T result;
        std::memcpy(&result, piece(offset, sizeof result), sizeof result);
        return result;
    }
    const char *piece(std::uint64_t offset, std::uint64_t size) const
    {
        if (offset + size > bytes_.size())
            fail("ends too early");
        return bytes_.data() + offset;
    }
    std::vector<ElfSegment> load_segments() const
    {
        std::vector<ElfSegment> result;
        for (std::uint32_t i = 0; i < header_.segment_count; i++) {
            auto s = get<ElfSegment>(header_.segments + std::uint64_t{i} * sizeof(ElfSegment));
            if (s.type == segment_load && s.memory_size) {
                if (s.file_size > s.memory_size)
                    fail("has a segment that is larger in the file than in memory");
                result.push_back(s);
            }
        }
        if (result.empty())
            fail("has nothing to load");
        return result;
    }
    void copy(const ElfSegment &s) const
    {
        if (s.file_size)
            std::memcpy(at(s.address), piece(s.offset, s.file_size), s.file_size);
        std::memset(at(std::uint64_t{s.address} + s.file_size), 0, s.memory_size - s.file_size);
    }
    std::vector<GameMap::Symbol> symbols() const
    {
        std::vector<GameMap::Symbol> result;
        for (std::uint32_t i = 0; i < header_.section_count; i++) {
            auto table = get<ElfSection>(header_.sections + std::uint64_t{i} * sizeof(ElfSection));
            if (table.type != section_symbols)
                continue;
            auto names = get<ElfSection>(header_.sections + std::uint64_t{table.link} * sizeof(ElfSection));
            std::string_view text(piece(names.offset, names.size), names.size);
            for (std::uint32_t o = 0; o < table.size; o += sizeof(ElfSymbol)) {
                auto s = get<ElfSymbol>(std::uint64_t{table.offset} + o);
                if (s.name >= text.size() || !image_range.contains(s.value))
                    continue;
                std::string_view name = text.substr(s.name);
                result.push_back({s.value, s.size, std::string(name.substr(0, name.find('\0')))});
            }
        }
        std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) { return a.start < b.start; });
        return result;
    }

private:
    std::string name_, bytes_;
    ElfHeader header_{};
};

bool inside(const Range &range, const ElfSegment &s)
{
    return s.address >= range.start && std::uint64_t{s.address} + s.memory_size <= range.end;
}

Range pages_of(std::uint32_t start, std::uint32_t size)
{
    return {start & ~(page - 1), (start + size + page - 1) & ~(page - 1)};
}

} // namespace

std::string read_file(const std::filesystem::path &file)
{
    std::ifstream in(file, std::ios::binary);
    std::string bytes;
    if (in) {
        bytes.resize(std::filesystem::file_size(file));
        in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    if (!in)
        throw std::runtime_error("Cannot read " + file.string() + ".");
    return bytes;
}

Address Places::here(Address american) const
{
    if (const auto known = single.find(american); known != single.end())
        return known->second;
    const auto &parts = !data.empty() && american >= data.front().start ? data : code;
    if (parts.empty())
        return american;
    auto next = std::upper_bound(parts.begin(), parts.end(), american, [](Address a, const Part &p) { return a < p.start; });
    const Part &part = next == parts.begin() ? *next : *(next - 1);
    return part.distance ? static_cast<Address>(american + *part.distance) : 0;
}

const Function *GameMap::find(Address address) const
{
    auto f = std::lower_bound(functions.begin(), functions.end(), address,
                              [](const Function &a, Address b) { return a.address < b; });
    return f != functions.end() && f->address == address ? &*f : nullptr;
}

const Function *GameMap::containing(Address image) const
{
    if (mods_range.contains(image)) {
        const auto next = std::upper_bound(of_mods_.begin(), of_mods_.end(), image, [](Address a, const Function &f) { return a < f.at; });
        return next != of_mods_.begin() && image - (next - 1)->at < std::max((next - 1)->size, 1u) ? &*(next - 1) : nullptr;
    }
    auto next = std::upper_bound(by_image_.begin(), by_image_.end(), image,
                                 [this](Address a, std::uint32_t i) { return a < functions[i].at; });
    if (next == by_image_.begin())
        return nullptr;
    const Function &f = functions[*(next - 1)];
    return image < f.at + std::max(f.size, 1u) ? &f : nullptr;
}

std::string GameMap::describe(Address image) const
{
    char distance[24];
    if (const Function *f = containing(image)) {
        char start[24] = "";
        if (f->address) // a function of a mod has none
            std::snprintf(start, sizeof start, "%08X ", f->address);
        std::snprintf(distance, sizeof distance, " +0x%X", image - f->at);
        return start + f->name + " (" + f->source + ")" + distance;
    }
    auto next = std::upper_bound(symbols.begin(), symbols.end(), image,
                                 [](Address a, const Symbol &s) { return a < s.start; });
    while (next != symbols.begin()) {
        const Symbol &s = *--next;
        if (image < s.start + s.size) {
            std::snprintf(distance, sizeof distance, " +0x%X", image - s.start);
            return s.name + " (a helper inside the image)" + distance;
        }
        if (s.size)
            break;
    }
    std::snprintf(distance, sizeof distance, "0x%08X", image);
    return std::string(distance) + " (no function of the game)";
}

std::string GameMap::describe_start(Address address) const
{
    char number[12];
    std::snprintf(number, sizeof number, "%08X", address);
    const Function *f = find(address);
    if (!f)
        return std::string(number) + " (no function of the game)";
    return f->name.starts_with("func_") ? std::string(number) : f->name + " (" + number + ")";
}

void GameMap::sort()
{
    std::sort(functions.begin(), functions.end(), [](const Function &a, const Function &b) { return a.address < b.address; });
    by_image_.resize(functions.size());
    std::iota(by_image_.begin(), by_image_.end(), 0u);
    std::sort(by_image_.begin(), by_image_.end(), [this](std::uint32_t a, std::uint32_t b) { return functions[a].at < functions[b].at; });
}

void GameMap::add_functions_of_mods(std::vector<Function> more)
{
    of_mods_.insert(of_mods_.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
    std::sort(of_mods_.begin(), of_mods_.end(), [](const Function &a, const Function &b) { return a.at < b.at; });
}

// An image from before there were several says nothing, and is American.
static Places places_from(const Json &json)
{
    Places places;
    if (const Json *release = json.find("version"))
        places.release = release->text();
    const Json &all = json["places"];
    for (const auto &[parts, name] : {std::pair{&places.code, "text"}, {&places.data, "data"}})
        for (const Json &part : all[name].items()) {
            if (part.items().size() != 2)
                throw std::runtime_error("the places of this release of the game are not pairs");
            const Json &distance = part.items()[1];
            parts->push_back({static_cast<Address>(part.items()[0].hex()),
                              distance.is_null() ? std::nullopt : std::optional(distance.signed_number())});
            if (parts->size() > 1 && parts->back().start <= (parts->end() - 2)->start)
                throw std::runtime_error("the places of this release of the game are not in order");
        }
    for (const auto &[american, here] : all["single"].members())
        places.single.emplace(static_cast<Address>(parse_hex(american)), static_cast<Address>(here.hex()));
    return places;
}

static GameMap map_from(std::string_view text)
{
    const Json json = Json::read(text);
    GameMap map;
    map.places = places_from(json);
    map.arithmetic = json["arithmetic"].text();
    map.link = json["link"].text();
    if (json["image_base"].text() != "03000000" || json["runtime_missing"].hex() != entry_range.start)
        throw std::runtime_error("it was made for another runtime");
    for (const auto &[address, entry] : json["functions"].members()) {
        Function f;
        f.address = static_cast<Address>(parse_hex(address));
        f.at = static_cast<Address>(entry["at"].hex());
        f.size = static_cast<std::uint32_t>(entry["size"].number());
        f.name = entry["name"].text();
        f.source = entry["source"].text();
        f.type = entry["type"].text();
        for (const Json &piece : entry["missing"].items())
            f.missing.emplace_back(piece.text());
        if (const Json *places = entry.find("in")) {
            for (const Json &place : places->items())
                f.in.emplace_back(place.text());
            f.out = entry["out"].text();
            f.has_places = true;
        }
        if (!ram.contains(f.address) || !image_range.contains(f.at))
            throw std::runtime_error("it has a function outside of the game's memory: " + f.name);
        map.functions.push_back(std::move(f));
    }
    // A function that only exists as assembly: a piece called f_ and its PS2 address, which stops the program.
    for (const auto &[name, entry] : json["missing"].members())
        if (name.size() == 10 && name.starts_with("f_")) {
            Function f;
            f.address = static_cast<Address>(parse_hex(name.substr(2)));
            if (!ram.contains(f.address)) // f_00000000 stands for calls of a null pointer
                continue;
            f.at = static_cast<Address>(entry["at"].hex());
            f.size = 1;
            f.name = name;
            f.source = entry["reason"].text();
            f.missing.push_back(f.name);
            map.functions.push_back(std::move(f));
        }
    for (const Json &range : json["constants"].items()) {
        if (range.items().size() != 2)
            throw std::runtime_error("the places of the numbers in its calculations are not pairs");
        map.constants.push_back({static_cast<Address>(range.items()[0].hex()), static_cast<Address>(range.items()[1].hex())});
    }
    std::sort(map.constants.begin(), map.constants.end(), [](const Range &a, const Range &b) { return a.start < b.start; });
    map.sort();
    return map;
}

GameMap read_map(const std::filesystem::path &game_json)
{
    const std::string text = read_file(game_json);
    try {
        return map_from(text);
    } catch (const std::exception &problem) {
        throw std::runtime_error(game_json.string() + " cannot be used: " + problem.what() + ".");
    }
}

std::optional<GameImage> find_image(const std::filesystem::path &folder, std::string_view release)
{
    const std::string file = "game.json";
    for (const auto &place : {folder / release, folder})
        if (std::error_code ignored; std::filesystem::exists(place / file, ignored)) {
            GameImage image{place, read_map(place / file)};
            if (image.map.places.release == release)
                return image;
        }
    return {};
}

void load_image(const std::filesystem::path &game_elf, GameMap &map)
{
    Elf elf(game_elf.filename().string(), read_file(game_elf), machine_x86_64, "a game image");
    Range code{0, 0};
    const auto segments = elf.load_segments();
    for (const ElfSegment &s : segments) {
        if (!inside(image_range, s) || s.address % page != s.offset % page)
            elf.fail("has a segment at the wrong place");
        if ((s.flags & may_execute) && (s.flags & may_write))
            elf.fail("has code that can be changed");
        commit(pages_of(s.address, s.memory_size), Access::read_write);
        elf.copy(s);
        if (s.flags & may_execute)
            code = {s.address, s.address + s.memory_size};
    }
    for (const ElfSegment &s : segments)
        protect(pages_of(s.address, s.memory_size),
                s.flags & may_execute ? Access::execute : s.flags & may_write ? Access::read_write : Access::read);
    for (const Function &f : map.functions)
        if (!code.contains(f.at))
            elf.fail("does not belong to its game.json: " + f.name + " would lie outside of the code");
    map.symbols = elf.symbols();
    for (const GameMap::Symbol &s : map.symbols) // the function with the PS2 address X has the name f_X in both files
        if (s.name.size() == 10 && s.name.starts_with("f_") && s.name.find_first_not_of("0123456789ABCDEFabcdef", 2) == s.name.npos)
            if (const Function *f = map.find(static_cast<Address>(parse_hex(std::string_view(s.name).substr(2)))); f && f->at != s.start)
                elf.fail("does not belong to its game.json: " + f->name + " lies elsewhere");
}

void load_program(const std::filesystem::path &program) { load_program(program.filename().string(), read_file(program)); }

static Range contents;
Range contents_of_program() { return contents; }

void load_program(std::string name, std::string bytes)
{
    Elf elf(std::move(name), std::move(bytes), machine_mips, "a PlayStation 2 program");
    contents = {ram.end, ram.start};
    for (const ElfSegment &s : elf.load_segments()) {
        if (!inside(ram, s))
            elf.fail("has a segment outside of the PS2's memory");
        elf.copy(s);
        contents = {std::min(contents.start, s.address), std::max(contents.end, s.address + s.file_size)};
    }
}

Range jump_pages(const GameMap &map)
{
    if (map.functions.empty())
        return {ram.start, ram.start};
    return {ram.start, pages_of(map.functions.back().address, 5).end};
}

void clear_code(const GameMap &map)
{
    if (!map.functions.empty()) // 8 bytes: the shortest function. What follows the last one can already be data.
        std::memset(at(ram.start), 0xCC, map.functions.back().address + 8 - ram.start);
}

} // namespace ae3
