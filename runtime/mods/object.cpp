#include "mods/object.h"

#include "mods/json_text.h"
#include "mods/mod_json.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <memory>
#include <unordered_map>
#include <utility>

namespace ae3::mods {
namespace {

constexpr Address page = 0x1000;
constexpr std::uint64_t most_bytes = 16 * 1024 * 1024; // of all files of a mod
constexpr std::size_t longest_name = 4000, most_symbols = 100'000; // so that a file that is made for it cannot hold up the start

// ---- What such a file holds, as the ELF specification and its supplement for x86-64 have it

struct ElfHeader {
    std::uint8_t mark[4], width, order, version, system, rest[8];
    std::uint16_t type, machine;
    std::uint32_t file_version, entry, segments, sections, flags;
    std::uint16_t header_size, segment_size, segment_count, section_size, section_count, section_names;
};
struct ElfSection {
    std::uint32_t name, kind, flags, address, offset, size, link, info, alignment, entry_size;
};
struct ElfSymbol {
    std::uint32_t name, value, size;
    std::uint8_t info, visibility;
    std::uint16_t section;
};
struct ElfRelocation {
    std::uint32_t place, info;
    std::int32_t addend;
};
static_assert(sizeof(ElfHeader) == 52 && sizeof(ElfSection) == 40 && sizeof(ElfSymbol) == 16 && sizeof(ElfRelocation) == 12);

constexpr std::uint16_t relocatable = 1, machine_x86_64 = 62;
constexpr std::uint8_t stops_there = 0xCC; // int3
namespace kind { // of a section
constexpr std::uint32_t bytes = 1, symbols = 2, names = 3, relocations = 4, note = 7, no_bytes = 8, short_relocations = 9, constructors = 14, destructors = 15, group = 17,
                        unwinding = 0x70000001;
}
namespace flag { // of a section
constexpr std::uint32_t written = 1, in_memory = 2, code = 4, for_each_thread = 0x400, compressed = 0x800;
}
namespace place { // of a symbol, if it is not the number of a section
constexpr std::uint16_t elsewhere = 0, first_special = 0xFF00, plain_number = 0xFFF1, common = 0xFFF2;
}
namespace reach { // of a symbol
constexpr std::uint8_t local = 0, global = 1, weak = 2, unique = 10;
}
namespace symbol { // what it is
constexpr std::uint8_t function = 2, for_each_thread = 6, chooses_a_function = 10;
}
namespace relocation { // S: what the symbol stands for, A: the addend, P: the place itself, T: a place in a table that holds S
constexpr std::uint32_t whole_number = 1,  // S + A in 8 bytes. All others have 4
    distance = 2, distance_of_call = 4,    // S + A - P
    number = 10, signed_number = 11,       // S + A
    through_table = 9, through_table_short = 41, through_table_long = 42; // T + A - P
constexpr std::array known{whole_number, distance, distance_of_call, number, signed_number, through_table, through_table_short, through_table_long};
constexpr bool needs_table(std::uint32_t kind) { return kind == through_table || kind == through_table_short || kind == through_table_long; }
} // namespace relocation

struct Section {
    std::string_view name;
    ElfSection header{};
    enum class Part { none, code, constants, variables } part = Part::none; // where it goes in the memory
    bool given_up = false; // an earlier file has brought the same: of a group only one stays
    Address at = 0;

    bool counts() const { return part != Part::none && !given_up; }
};
struct Symbol {
    std::string_view name;
    std::uint32_t value = 0, size = 0;
    std::uint8_t kind = 0, reach = reach::local;
    std::uint16_t section = place::elsewhere;
};
struct Relocation {
    std::uint32_t section, place, kind, symbol; // `place` counts from the start of the section
    std::int32_t addend;
};

// The number in a name like f_0051E198: it begins with `start`, and has exactly eight digits behind it.
std::optional<Address> address_in(std::string_view name, std::string_view start)
{
    if (name.size() != start.size() + 8 || !name.starts_with(start) || name.find_first_not_of("0123456789ABCDEF", start.size()) != name.npos)
        return {};
    Address result = 0;
    std::from_chars(name.data() + start.size(), name.data() + name.size(), result, 16);
    return result;
}

// One file, with everything in it compared with its size. What it points to outside of itself is looked up later.
class File {
public:
    explicit File(ObjectFile file) : name(std::move(file.name)), bytes_(std::move(file.bytes))
    {
        read_sections();
        read_symbols();
        read_groups();
        read_relocations();
    }
    File(const File &) = delete; // the names lie in the bytes

    std::string name; // for people: code/moon.o
    std::vector<Section> sections;
    std::vector<Symbol> symbols;
    std::vector<Relocation> relocations;
    std::vector<std::pair<std::string_view, std::vector<std::uint32_t>>> groups; // the name of each, and the numbers of its sections
    // It has the exact form. A file says that by its names: only there do functions of the game have these, and only there is arithmetic a call. One that has
    // none of them counts as the usual form, which makes no difference but for a long in ae3_log().
    bool exact = false;

    [[noreturn]] void fail(const std::string &what) const { throw Unfit(Why::broken, name + ": " + what + "."); }

    std::string_view piece(std::uint64_t offset, std::uint64_t size) const
    {
        if (offset + size > bytes_.size())
            fail("it is cut off");
        return std::string_view(bytes_).substr(offset, size);
    }

private:
    template <class T> T get(std::uint64_t offset) const
    {
        T value;
        std::memcpy(&value, piece(offset, sizeof value).data(), sizeof value);
        return value;
    }
    const Section &section(std::uint32_t number) const
    {
        if (number >= sections.size())
            fail("it names a section that is not there");
        return sections[number];
    }
    std::string_view text(const ElfSection &table, std::uint32_t offset)
    {
        if (table.kind != kind::names || offset >= table.size)
            fail("a name in it is not where it should be");
        const std::string_view rest = piece(table.offset, table.size).substr(offset, longest_name + 1);
        const std::size_t end = rest.find('\0');
        if (end == rest.npos)
            fail("a name in it is too long or has no end");
        // A compiler lets names share their end, as .text.speed and speed. So together they can be longer than their table, but not by any number: then a
        // small file would be as much work as a huge one.
        if ((length_of_names_ += end) > 8 * bytes_.size())
            fail("its names lie over each other");
        return rest.substr(0, end);
    }

    void read_sections()
    {
        constexpr std::string_view mark("\x7F" "ELF");
        if (!std::string_view(bytes_).starts_with(mark))
            fail(mark.starts_with(bytes_) ? "it is cut off" : "it is no object file");
        const auto file = get<ElfHeader>(0);
        if (file.width != 1 || file.machine != machine_x86_64)
            fail("it is made for another kind of program, and not for the port");
        if (file.order != 1 || file.version != 1 || file.type != relocatable || file.header_size != sizeof file || file.section_size != sizeof(ElfSection))
            fail("it is no object file as the kit makes them");
        if (!file.section_count || file.section_count >= place::first_special)
            fail("it has no sections, or too many");
        piece(file.sections, std::uint64_t{file.section_count} * sizeof(ElfSection));
        sections.resize(file.section_count);
        for (std::uint32_t i = 0; i < sections.size(); i++)
            sections[i].header = get<ElfSection>(file.sections + std::uint64_t{i} * sizeof(ElfSection));
        const ElfSection &names = section(file.section_names).header;
        std::uint64_t all = 0;
        for (std::uint32_t i = 1; i < sections.size(); i++) { // the first one is always empty
            Section &s = sections[i];
            s.name = text(names, s.header.name);
            if (s.header.kind != kind::no_bytes)
                all += piece(s.header.offset, s.header.size).size();
            if (s.header.flags & flag::in_memory)
                s.part = part_of(s);
        }
        if (all > bytes_.size()) // no compiler does that, and 60,000 tables at the same place would take all the memory of a PC
            fail("its sections lie over each other");
    }

    Section::Part part_of(const Section &s) const
    {
        const ElfSection &h = s.header;
        const std::string called = "its section " + shown(s.name);
        if (h.kind == kind::note || h.kind == kind::unwinding || s.name == ".eh_frame") // for people, and for programs that catch exceptions
            return Section::Part::none;
        if (h.kind != kind::bytes && h.kind != kind::no_bytes && h.kind != kind::constructors && h.kind != kind::destructors)
            fail(called + " is of a kind that is not possible here");
        if (s.name.starts_with(".ctors")) // nobody would call them
            fail("its constructors are written down in an old form");
        if (h.flags & flag::for_each_thread)
            fail("it has variables that every thread of a PC has for itself, and the game knows no such threads");
        if (h.flags & flag::compressed || (h.flags & flag::code && h.flags & flag::written))
            fail(called + (h.flags & flag::compressed ? " is compressed" : " could be written and run at once"));
        if (h.alignment > page || h.alignment & (h.alignment - 1))
            fail(called + " has an alignment that is not possible");
        return h.flags & flag::code ? Section::Part::code : h.flags & flag::written ? Section::Part::variables : Section::Part::constants;
    }

    void read_symbols()
    {
        for (std::uint32_t i = 1; i < sections.size(); i++)
            if (sections[i].header.kind == kind::symbols && std::exchange(table_of_symbols_, i))
                fail("it has two tables of symbols");
        if (!table_of_symbols_)
            return;
        const ElfSection &h = sections[table_of_symbols_].header, &names = section(h.link).header;
        if (h.size % sizeof(ElfSymbol) || h.size / sizeof(ElfSymbol) > most_symbols)
            fail("its table of symbols is not possible");
        symbols.resize(h.size / sizeof(ElfSymbol));
        for (std::uint32_t i = 1; i < symbols.size(); i++) {
            const auto from = get<ElfSymbol>(h.offset + std::uint64_t{i} * sizeof(ElfSymbol));
            Symbol &s = symbols[i];
            s = {text(names, from.name), from.value, from.size, static_cast<std::uint8_t>(from.info & 15), static_cast<std::uint8_t>(from.info >> 4), from.section};
            check(s);
            exact |= s.reach != reach::local && (s.name == "ps2" || s.name.starts_with("ee_") || s.name.starts_with("gb_") ||
                                                 s.name.starts_with("ae3_next_") || address_in(s.name, "f_") || address_in(s.name, "c_"));
        }
    }

    void check(const Symbol &s) const
    {
        if (s.reach != reach::local && s.reach != reach::global && s.reach != reach::weak && s.reach != reach::unique)
            fail(shown(s.name) + " is a symbol of a kind that is not possible here");
        if (s.kind == symbol::for_each_thread || s.kind == symbol::chooses_a_function)
            fail(shown(s.name) + " needs a system that the game does not have");
        if (s.section == place::common)
            fail(shown(s.name) + " has no place of its own (-fno-common is missing)");
        if (s.section >= place::first_special ? s.section != place::plain_number : s.section >= sections.size())
            fail(shown(s.name) + " lies in a section that is not there");
        if (s.section != place::elsewhere && s.section < place::first_special && std::uint64_t{s.value} + s.size > sections[s.section].header.size)
            fail(shown(s.name) + " reaches beyond the end of its section");
    }

    void read_groups()
    {
        constexpr std::uint32_t stays_only_once = 1;
        for (const Section &s : sections) {
            const ElfSection &h = s.header;
            if (h.kind != kind::group)
                continue;
            if (h.size % 4 || !h.size || h.link != table_of_symbols_ || h.info >= symbols.size())
                fail("a group of sections in it is not possible");
            std::vector<std::uint32_t> members;
            for (std::uint32_t i = 4; i < h.size; i += 4) {
                members.push_back(get<std::uint32_t>(std::uint64_t{h.offset} + i));
                section(members.back());
            }
            if (get<std::uint32_t>(h.offset) & stays_only_once && !symbols[h.info].name.empty())
                groups.emplace_back(symbols[h.info].name, std::move(members));
        }
    }

    void read_relocations()
    {
        for (const Section &s : sections) {
            if (s.header.kind == kind::short_relocations)
                fail("its relocations are those of another processor");
            if (s.header.kind != kind::relocations)
                continue;
            const Section &target = section(s.header.info);
            if (s.header.size % sizeof(ElfRelocation) || s.header.link != table_of_symbols_)
                fail("its table of relocations is not possible");
            if (target.part == Section::Part::none)
                continue; // for a debugger
            for (std::uint32_t i = 0; i < s.header.size; i += sizeof(ElfRelocation)) {
                const auto r = get<ElfRelocation>(std::uint64_t{s.header.offset} + i);
                const std::uint32_t kind = r.info & 0xFF, symbol = r.info >> 8;
                const auto wrong = [&](const char *why) { fail("the relocation " + std::to_string(kind) + " at " + shown(target.name) + " +0x" + hex(r.place) + why); };
                if (kind == 0) // nothing to do
                    continue;
                if (std::find(relocation::known.begin(), relocation::known.end(), kind) == relocation::known.end())
                    wrong(" is none that the port knows");
                if (symbol >= symbols.size())
                    wrong(" names a symbol that is not there");
                if (target.header.kind == kind::no_bytes || std::uint64_t{r.place} + (kind == relocation::whole_number ? 8 : 4) > target.header.size)
                    wrong(" lies outside of its section");
                relocations.push_back({s.header.info, r.place, kind, symbol, r.addend});
            }
        }
    }

    std::string bytes_;
    std::uint64_t length_of_names_ = 0;  // of all that have been read so far
    std::uint32_t table_of_symbols_ = 0; // the number of its section. 0: there is none
};

// All files of one mod. Everything is put together in a memory of its own at first, with the addresses that it will have in the game: so nothing in the game has
// changed if something turns out to be wrong at the end.
class Together {
public:
    Together(const GameMap &map, const Look &services) : map_(map), services_(services) {}

    Objects result;

    void put_together(std::vector<ObjectFile> files, Address from)
    {
        for (ObjectFile &file : files)
            files_.push_back(std::make_unique<File>(std::move(file)));
        give_up_repeated_groups();
        define();
        plan_additions();
        lay_out(from);
        relocate();
        for (const auto &[name, own] : definitions_)
            result.names.emplace(name, value_of(*own.file, own.number));
        read_rows();
        read_exact_rows();
        read_constructors();
        read_functions();
    }

    // Into the memory of the game. Returns the first address behind it.
    Address place() const
    {
        for (const auto &[ranges, access] : {std::pair(&result.code, Access::execute), {&result.constants, Access::read}, {&result.variables, Access::read_write}})
            for (const Range &range : *ranges) {
                commit(range, Access::read_write);
                std::memcpy(at(range.start), &bytes_[range.start - start_], range.size());
                protect(range, access);
            }
        return start_ + static_cast<Address>(bytes_.size());
    }

private:
    struct Definition {
        const File *file;
        std::uint32_t number; // of its symbol
        bool is_weak;
    };
    struct Next { // where a function of the mod finds what it goes around, in the exact form
        const File *file; // that asks for it
        Address at;
    };

    // Inline functions of C++ and the like stand in every file that uses them, each in a group with a name. The first one stays.
    void give_up_repeated_groups()
    {
        std::set<std::string_view> known;
        for (const auto &file : files_)
            for (const auto &[name, members] : file->groups)
                if (!known.insert(name).second)
                    for (const std::uint32_t member : members)
                        file->sections[member].given_up = true;
    }

    static bool is_here(const File &file, const Symbol &s) // the file defines it, and that part of the file counts
    {
        return s.section != place::elsewhere && (s.section == place::plain_number || file.sections[s.section].counts());
    }

    void define()
    {
        for (const auto &file : files_)
            for (std::uint32_t i = 1; i < file->symbols.size(); i++) {
                const Symbol &s = file->symbols[i];
                if (s.reach == reach::local || s.name.empty() || !is_here(*file, s))
                    continue;
                const Definition here{file.get(), i, s.reach != reach::global};
                Definition &first = definitions_.emplace(s.name, here).first->second;
                if (first.is_weak)
                    first = here.is_weak ? first : here;
                else if (!here.is_weak && first.file != file.get())
                    file->fail(shown(s.name) + " stands in " + first.file->name + " as well");
            }
    }

    void plan_additions() // what the files want to have made for them
    {
        for (const auto &file : files_) {
            for (const Relocation &r : file->relocations)
                if (file->sections[r.section].counts() && relocation::needs_table(r.kind))
                    table_.emplace(std::pair(file.get(), r.symbol), Address{});
            for (const Symbol &s : file->symbols)
                if (s.reach != reach::local && address_of(s.name, "ae3_next_func_", map_.places) && !definitions_.contains(s.name))
                    next_.emplace(s.name, Next{file.get(), 0});
        }
    }

    void lay_out(Address from)
    {
        const auto up = [](std::uint64_t place, std::uint64_t alignment) { return (place + alignment - 1) & ~(alignment - 1); };
        std::uint64_t next = up(from, page);
        start_ = static_cast<Address>(next);
        const auto room = [&](std::uint64_t size, std::uint64_t alignment) {
            const std::uint64_t place = up(next, std::max<std::uint64_t>(alignment, 1));
            next = place + size;
            if (next > mods_range.end)
                throw no_room();
            return static_cast<Address>(place);
        };
        const auto fill = [&](Section::Part part, std::vector<Range> &pages) {
            const auto begin = static_cast<Address>(next);
            for (const auto &file : files_)
                for (Section &s : file->sections)
                    if (s.part == part && s.counts())
                        s.at = room(s.header.size, s.header.alignment);
            if (part == Section::Part::constants)
                for (auto &[symbol, at] : table_)
                    at = room(8, 8);
            if (part == Section::Part::variables)
                for (auto &[name, one] : next_)
                    one.at = room(4, 4);
            next = up(next, page);
            if (next != begin)
                pages.push_back({begin, static_cast<Address>(next)});
        };
        fill(Section::Part::code, result.code);
        fill(Section::Part::constants, result.constants);
        fill(Section::Part::variables, result.variables);
        bytes_.resize(next - start_);
        for (const Range &pages : result.code) // a jump to somewhere between two functions stops there (faults.cpp), as in the memory of the game itself
            std::memset(&bytes_[pages.start - start_], stops_there, pages.size());
        for (const auto &file : files_)
            for (const Section &s : file->sections)
                if (s.counts() && s.header.kind != kind::no_bytes)
                    file->piece(s.header.offset, s.header.size).copy(reinterpret_cast<char *>(bytes_.data()) + (s.at - start_), s.header.size);
    }

    Address value_of(const File &file, std::uint32_t number)
    {
        const Symbol &s = file.symbols[number];
        if (number == 0)
            return 0;
        if (s.reach != reach::local) // the one that counts can be in another file, although this one has it too
            if (const auto own = definitions_.find(s.name); own != definitions_.end() && (own->second.file != &file || own->second.number != number))
                return value_of(*own->second.file, own->second.number);
        if (is_here(file, s))
            return s.section == place::plain_number ? s.value : file.sections[s.section].at + s.value;
        if (s.reach == reach::local)
            file.fail("it uses a part of itself that is not loaded");
        if (const auto next = next_.find(s.name); next != next_.end())
            return next->second.at;
        const std::pair asked(s.name, file.exact);
        if (const auto known = others_.find(asked); known != others_.end())
            return known->second;
        std::optional<Address> other = services_(s.name, file.exact);
        if (!other)
            other = in_the_game(file, s);
        if (s.reach == reach::weak && !other.value_or(0))
            return 0; // the code looks itself whether it is there. Another file can need it all the same, so nobody remembers this
        if (!other && s.name.starts_with("ae3_") && !s.name.starts_with("ae3_next_"))
            throw Unfit(Why::newer, "It needs a newer version of the port.");
        if (!other && file.exact && s.name.starts_with("ee_"))
            throw Unfit(Why::older, "It was made for an older version of the port and has to be built again.");
        if (!other)
            file.fail("it asks for " + shown(s.name) + ", which nobody has");
        return others_.emplace(asked, *other).first->second;
    }

    std::optional<Address> in_the_game(const File &file, const Symbol &s)
    {
        if (const auto here = address_of(s.name, "func_", map_.places)) {
            if (map_.find(*here))
                return *result.asks_for.insert(*here).first;
            if (s.reach == reach::weak)
                return 0;
            file.fail("the " + version() + " version has no function " + shown(s.name));
        }
        if (const auto here = address_of(s.name, "D_", map_.places)) {
            if (!*here && s.reach != reach::weak)
                file.fail("the " + version() + " version has nothing like " + shown(s.name));
            if (*here && !ram.contains(*here) && !ram_second.contains(*here) && !ram_third.contains(*here) && !scratchpad.contains(*here))
                file.fail(shown(s.name) + " lies outside the game's memory");
            return here;
        }
        if (const auto here = address_in(s.name, "c_")) { // a call in the exact form
            if (!map_.find(*here))
                file.fail("the " + version() + " version has no function at " + hex(*here));
            return *result.asks_for.insert(*here).first;
        }
        if (s.name == "ps2") // the memory of the game: the exact form counts every address from there
            return 0;
        if (!file.exact && s.name != "memcpy" && s.name != "memmove" && s.name != "memset")
            return {};
        if (helpers_.empty())
            for (const GameMap::Symbol &helper : map_.symbols)
                helpers_.emplace(helper.name, helper.start);
        const auto helper = helpers_.find(s.name);
        return helper == helpers_.end() ? std::nullopt : std::optional(helper->second);
    }

    std::string version() const { return name_of(disc_of(map_.places.release).value_or(Disc::us)); }

    void relocate()
    {
        for (const auto &file : files_)
            for (const Relocation &r : file->relocations) {
                const Section &target = file->sections[r.section];
                if (!target.counts())
                    continue;
                const Address place = target.at + r.place, value = value_of(*file, r.symbol);
                std::int64_t sum = std::int64_t{value} + r.addend, least = INT32_MIN, most = INT32_MAX;
                if (relocation::needs_table(r.kind)) {
                    const Address slot = table_.at({file.get(), r.symbol});
                    put(slot, value, 8);
                    sum = std::int64_t{slot} + r.addend - place;
                } else if (r.kind == relocation::distance || r.kind == relocation::distance_of_call) {
                    sum -= place;
                } else if (r.kind == relocation::number) {
                    most = UINT32_MAX; // pointers have 32 bits, and a small negative number is one as well
                }
                if (r.kind != relocation::whole_number && (sum < least || sum > most))
                    file->fail("an address at " + shown(target.name) + " +0x" + hex(r.place) + " does not fit into its place");
                put(place, static_cast<std::uint64_t>(sum), r.kind == relocation::whole_number ? 8 : 4);
                if (target.name == rows_section && r.kind == relocation::number && !r.addend)
                    named_in_rows_.emplace(place, &file->symbols[r.symbol]);
            }
    }

    void put(Address place, std::uint64_t value, std::size_t size) { std::memcpy(&bytes_[place - start_], &value, size); }
    std::uint32_t word(Address place) const
    {
        std::uint32_t value;
        std::memcpy(&value, &bytes_[place - start_], sizeof value);
        return value;
    }
    static bool inside(const std::vector<Range> &ranges, Address place, std::uint32_t size)
    {
        return std::any_of(ranges.begin(), ranges.end(), [&](const Range &r) { return place >= r.start && std::uint64_t{place} + size <= r.end; });
    }

    void read_rows() // of the usual form: struct ae3_row in ae3_mod.h
    {
        constexpr std::uint32_t size = 16, function = 4, own = 8, next = 12;
        for (const auto &file : files_)
            for (const Section &s : file->sections) {
                if (s.name != rows_section || !s.counts())
                    continue;
                if (s.header.size % size || s.header.kind != kind::bytes)
                    file->fail("its list of functions is cut off");
                for (Address row = s.at; row < s.at + s.header.size; row += size) {
                    const auto named = named_in_rows_.find(row + function);
                    if ((word(row) != 1 && word(row) != 2) || named == named_in_rows_.end() || !inside(result.code, word(row + own), 1) ||
                        (word(row + next) && !inside(result.variables, word(row + next), 4)))
                        file->fail("its list of functions is not possible");
                    // A file can have something of its own with the name of a function of the game, and more than one address can be written to this place
                    const Symbol &game = *named->second;
                    const Address here = word(row + function);
                    if (!address_of(game.name, "func_", map_.places) || game.section != place::elsewhere || definitions_.contains(game.name) || (here && !map_.find(here)))
                        file->fail(shown(game.name) + " is no function of the game");
                    result.rows.push_back({here, word(row + own), word(row + next), word(row) == 2});
                }
            }
    }

    void read_exact_rows()
    {
        std::map<Address, Address> goes_around; // the function in this version, and where the mod keeps what is behind it
        for (const auto &[name, next] : next_) {
            const std::string_view function = name.substr(std::string_view("ae3_next_").size());
            const Address here = *address_of(function, "func_", map_.places);
            const bool is_missing = !map_.find(here);
            const auto own = definitions_.find(is_missing ? std::string(function) : "f_" + hex(here));
            if (own == definitions_.end())
                next.file->fail("it asks for what is behind " + std::string(function) + ", but does not go around that function");
            if (is_missing)
                result.rows.push_back({0, value_of(*own->second.file, own->second.number), next.at});
            else if (!goes_around.emplace(here, next.at).second)
                next.file->fail("it asks for what is behind " + std::string(function) + " under two names");
        }
        for (const auto &[name, definition] : definitions_)
            if (const auto here = address_in(name, "f_")) {
                const Address own = value_of(*definition.file, definition.number);
                if (!map_.find(*here))
                    definition.file->fail("the " + version() + " version has no function at " + hex(*here));
                if (!inside(result.code, own, 1))
                    definition.file->fail(shown(name) + " is no function");
                const auto next = goes_around.find(*here);
                result.rows.push_back({*here, own, next == goes_around.end() ? 0 : next->second, next == goes_around.end()});
            }
    }

    void read_constructors()
    {
        constexpr std::string_view start = ".init_array";
        std::vector<std::pair<std::uint32_t, Address>> all; // they can have numbers, and the smallest comes first. Those without one are the last
        for (const auto &file : files_)
            for (const Section &s : file->sections) {
                if (!s.counts() || (s.header.kind != kind::constructors && !s.name.starts_with(start)))
                    continue;
                std::uint32_t number = 0x10000;
                if (s.name.starts_with(std::string(start) + "."))
                    std::from_chars(s.name.data() + start.size() + 1, s.name.data() + s.name.size(), number);
                if (s.header.size % 4)
                    file->fail("its list of constructors is cut off");
                for (Address place = s.at; place < s.at + s.header.size; place += 4) {
                    if (!inside(result.code, word(place), 1))
                        file->fail("one of its constructors is no code");
                    all.emplace_back(number, word(place));
                }
            }
        std::stable_sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        for (const auto &[number, function] : all)
            result.constructors.push_back(function);
    }

    void read_functions()
    {
        for (const auto &file : files_)
            for (const Symbol &s : file->symbols)
                if (s.kind == symbol::function && s.section < place::first_special && is_here(*file, s) && file->sections[s.section].part == Section::Part::code) {
                    Function &f = result.functions.emplace_back();
                    f.at = file->sections[s.section].at + s.value;
                    f.size = s.size;
                    f.name = readable(s.name);
                }
    }

    // The name as the maker has written it. What ae3_mod.h makes out of AE3_WRAP and AE3_REPLACE gets the name of the function that it stands for.
    std::string readable(std::string_view name) const
    {
        std::string plain = from_cpp(name);
        if (plain.empty())
            plain = name;
        if (plain.starts_with("ae3_own_"))
            plain.erase(0, std::string_view("ae3_own_").size());
        const auto named = address_of(plain, "func_", map_.places), here = address_in(plain, "f_");
        const Function *const game = named ? map_.find(*named) : here ? map_.find(*here) : nullptr;
        return game ? game->name : plain;
    }

    // C++ writes _ZL9both_waysv and _ZNK5Speed4giveEv: before each part stands its length. Empty for anything else, also for operators and templates.
    static std::string from_cpp(std::string_view name)
    {
        if (!name.starts_with("_Z"))
            return {};
        name.remove_prefix(2);
        const bool has_parts = name.starts_with("N");
        name.remove_prefix(has_parts || name.starts_with("L") ? 1 : 0);
        name.remove_prefix(has_parts && name.starts_with("K") ? 1 : 0);
        std::string words;
        for (std::string_view part; !has_parts || !name.starts_with("E");) {
            // A constructor or a destructor has no name of its own
            if (!part.empty() && name.size() > 1 && (name[0] == 'C' || name[0] == 'D') && name[1] >= '0' && name[1] <= '9') {
                words += (name[0] == 'C' ? "::" : "::~") + std::string(part);
                name.remove_prefix(2);
                continue;
            }
            std::size_t length = 0;
            const auto [behind, problem] = std::from_chars(name.data(), name.data() + name.size(), length);
            const auto digits = static_cast<std::size_t>(behind - name.data());
            if (problem != std::errc{} || !length || length > name.size() - digits)
                return {};
            part = name.substr(digits, length);
            name.remove_prefix(digits + length);
            if (part == "_GLOBAL__N_1") // a namespace without a name
                part = {};
            else
                words += (words.empty() ? "" : "::") + std::string(part);
            if (!has_parts)
                break;
        }
        return words;
    }

    static constexpr std::string_view rows_section = "ae3_rows";

    const GameMap &map_;
    const Look &services_;
    std::vector<std::unique_ptr<File>> files_;
    std::map<std::string_view, Definition, std::less<>> definitions_;
    std::map<std::pair<const File *, std::uint32_t>, Address> table_; // by the symbol that a place in it leads to
    std::map<std::string_view, Next, std::less<>> next_;              // ae3_next_func_0051E198
    std::map<std::pair<std::string_view, bool>, Address> others_;     // names that no file defines
    std::unordered_map<std::string_view, Address> helpers_;           // of the image
    std::map<Address, const Symbol *> named_in_rows_;
    std::vector<std::uint8_t> bytes_;
    Address start_ = 0; // of `bytes_`
};

} // namespace

std::optional<Address> address_of(std::string_view name, std::string_view kind, const Places &places)
{
    if (const auto american = address_in(name, kind))
        return places.here(*american);
    for (const auto &[tag, disc] : {std::pair("JP_", Disc::jp), {"PAL_", Disc::eu}})
        if (const auto there = address_in(name, std::string(kind) + tag))
            return disc_of(places.release) == disc ? *there : 0;
    return {};
}

Unfit no_room() { return {Why::broken, "There is no room for its program code. All mods together have " + std::to_string(mods_range.size() >> 20) + " MB."}; }

std::string name_in(const std::filesystem::path &folder, const std::filesystem::path &file) { return utf8(file.lexically_relative(folder).generic_wstring()); }

std::vector<ObjectFile> read_objects(const std::filesystem::path &folder, const std::vector<std::filesystem::path> &files)
{
    std::vector<ObjectFile> result;
    std::uint64_t all = 0;
    for (const auto &path : files) {
        ObjectFile &file = result.emplace_back(ObjectFile{name_in(folder, path), {}});
        std::error_code problem;
        const std::uint64_t size = std::filesystem::file_size(path, problem);
        std::ifstream in(path, std::ios::binary);
        if (problem || !in)
            throw Unfit(Why::broken, file.name + ": it cannot be read.");
        if (size > most_bytes - all)
            throw Unfit(Why::broken, "Its files with program code are larger than " + std::to_string(most_bytes >> 20) + " MB together.");
        all += size;
        file.bytes.resize(static_cast<std::size_t>(size));
        in.read(file.bytes.data(), static_cast<std::streamsize>(size));
        file.bytes.resize(static_cast<std::size_t>(in.gcount()));
    }
    return result;
}

Objects load_objects(std::vector<ObjectFile> files, const GameMap &map, const Look &services, Address &free)
{
    Together all(map, services);
    all.put_together(std::move(files), free);
    free = all.place();
    return std::move(all.result);
}

Objects look_at_objects(std::vector<ObjectFile> files, const GameMap &map, const Look &services)
{
    Together all(map, services);
    all.put_together(std::move(files), mods_range.start);
    return std::move(all.result);
}

} // namespace ae3::mods
