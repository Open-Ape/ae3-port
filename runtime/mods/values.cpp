#include "mods/values.h"

#include "log.h"
#include "mods/json_text.h"
#include "mods/mod_json.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

namespace ae3::mods {

struct CheckedValues {
    struct Write {
        Address here;
        std::uint32_t bits, size;
    };
    std::vector<Write> writes;
    std::vector<std::string> remarks;
};

namespace {

// ---- Numbers -------------------------------------------------------------------------------------------------------------------

struct Kind {
    std::string_view word; // for it in the file
    std::uint32_t size;    // in bytes
    bool whole;
    double lowest, highest;
};
constexpr double largest_f32 = 0x1.fffffefffffffp127; // the largest double that does not become infinite as an f32
constexpr Kind kinds[] = {{"u8", 1, true, 0, 255},        {"s8", 1, true, -128, 127},       {"u16", 2, true, 0, 65535},
                          {"s16", 2, true, -32768, 32767}, {"u32", 4, true, 0, 4294967295.0}, {"s32", 4, true, -2147483648.0, 2147483647.0},
                          {"f32", 4, false, -largest_f32, largest_f32}};

using Bits = std::uint32_t; // a number as it stands in the memory; a shorter one in the lowest bytes

bool fits(const Kind &kind, double value) { return value >= kind.lowest && value <= kind.highest && (!kind.whole || value == std::trunc(value)); }

Bits bits_of(const Kind &kind, double value) // one that fits
{
    if (!kind.whole)
        return std::bit_cast<Bits>(static_cast<float>(value));
    return static_cast<Bits>(static_cast<std::int64_t>(value)) & 0xFFFFFFFF >> (32 - 8 * kind.size);
}

bool same(const Kind &kind, Bits one, Bits other)
{
    return one == other || (!kind.whole && std::bit_cast<float>(one) == std::bit_cast<float>(other)); // 0 and -0
}

std::string text_of(const Kind &kind, Bits bits)
{
    if (!kind.whole) {
        const float number = std::bit_cast<float>(bits), size = std::abs(number);
        if (!std::isfinite(number)) // the console has a number there, and a PC has none
            return "0x" + hex(bits);
        char text[64]; // as few digits as give the same number again
        const bool usual = size == 0 || (size >= 1e-5f && size < 1e15f);
        return {text, std::to_chars(text, text + sizeof text, number, usual ? std::chars_format::fixed : std::chars_format::scientific).ptr};
    }
    const std::uint32_t free = 32 - 8 * kind.size;
    return kind.lowest < 0 ? std::to_string(static_cast<std::int32_t>(bits << free) >> free) : std::to_string(bits);
}

std::string range_of(const Kind &kind)
{
    return (kind.word[0] == 'u' ? "a " : "an ") + std::string(kind.word) + (kind.whole ? " is a whole number from " : " is a number from ") +
           text_of(kind, bits_of(kind, kind.lowest)) + " to " + text_of(kind, bits_of(kind, kind.highest));
}

// ---- The file ------------------------------------------------------------------------------------------------------------------
//
// Whatever is wrong in it is a std::runtime_error that begins with the place, as JsonText words it.

struct Entry {
    Address start = 0; // of its first number, in the American version
    const Kind *kind = nullptr;
    std::vector<Bits> was, is; // as many in both; `is` with the settings of this start
    std::string about;
    const JsonText *place = nullptr; // where the address stands. The file has to stay in the memory

    Address address(std::size_t number) const { return start + static_cast<Address>(number) * kind->size; }
    Address end() const { return address(is.size()); }
};

Address address_from(const JsonText &json)
{
    Address result = 0;
    const std::string &text = json.text();
    const auto [end, problem] = std::from_chars(text.data(), text.data() + text.size(), result, 16);
    if (text.size() != 8 || problem != std::errc{} || end != text.data() + text.size())
        json.fail("an address has eight hexadecimal digits");
    return result;
}

const Kind &kind_from(const JsonText &json)
{
    const auto found = std::find_if(std::begin(kinds), std::end(kinds), [&](const Kind &kind) { return kind.word == json.text(); });
    if (found == std::end(kinds))
        json.fail("this has to be u8, s8, u16, s16, u32, s32 or f32");
    return *found;
}

constexpr Disc all_discs[] = {Disc::us, Disc::eu, Disc::jp};

std::vector<Disc> discs_from(const JsonText &json)
{
    std::vector<Disc> result;
    for (const JsonText &one : json.items()) {
        const auto found = std::find_if(std::begin(all_discs), std::end(all_discs), [&](Disc disc) { return word_for(disc) == one.text(); });
        if (found == std::end(all_discs))
            one.fail("this has to be us, eu or jp");
        if (std::find(result.begin(), result.end(), *found) == result.end())
            result.push_back(*found);
    }
    if (result.empty())
        json.fail("one of us, eu and jp has to stand here at least");
    return result;
}

void check_count(const JsonText &json, std::size_t count, std::size_t wanted)
{
    if (count != wanted)
        json.fail(wanted == 1 ? "there has to be one number, as in \"was\""
                              : "there have to be as many numbers as in \"was\", which are " + std::to_string(wanted));
}

std::vector<Bits> numbers_from(const JsonText &json, const Kind &kind) // one, or a list
{
    std::vector<Bits> result;
    const auto add = [&](const JsonText &one) {
        if (!fits(kind, one.number()))
            one.fail(range_of(kind));
        result.push_back(bits_of(kind, one.number()));
    };
    if (json.kind() == JsonText::Kind::list)
        std::for_each(json.items().begin(), json.items().end(), add);
    else
        add(json);
    if (result.empty())
        json.fail("a number has to stand here");
    return result;
}

// What has to stand on the disc. If that is not the same everywhere, the numbers of all versions are looked at, and none of those that the entry is
// for can be missing: most makers have one disc, and so a mistake about another one shows there as well. Gives the numbers for this disc, or for any
// if there is none.
std::vector<Bits> was_from(const JsonText &json, const Kind &kind, const std::vector<Disc> &its_discs, std::optional<Disc> disc)
{
    if (json.kind() != JsonText::Kind::object)
        return numbers_from(json, kind);
    std::vector<Bits> result;
    std::size_t count = 0;
    for (const Disc one : all_discs) {
        const JsonText *there = json.find(word_for(one));
        if (!there && std::find(its_discs.begin(), its_discs.end(), one) != its_discs.end())
            json.fail("\"" + std::string(word_for(one)) + "\" is missing");
        if (!there)
            continue;
        auto numbers = numbers_from(*there, kind);
        if (count && numbers.size() != count)
            there->fail("each version has to have as many numbers as the others");
        count = numbers.size();
        if (!disc || one == *disc)
            result = std::move(numbers);
    }
    return result;
}

Bits value_of(const Setting &setting, const JsonText &json, const Kind &kind) // of a tick or a number
{
    const auto rounded = [&](double value) { return kind.whole ? std::round(value) : value; }; // halves away from 0
    if (setting.kind == Setting::Kind::number && (!fits(kind, rounded(setting.from)) || !fits(kind, rounded(setting.to))))
        json.fail(range_of(kind) + ", and the setting " + setting.key + " goes from " + mods::text_of(setting.from) + " to " +
                  mods::text_of(setting.to));
    return bits_of(kind, rounded(setting.number()));
}

std::vector<Bits> is_from(const JsonText &json, const Kind &kind, std::size_t count, const Mod &mod)
{
    const auto numbers_at = [&](const JsonText &place) {
        auto numbers = numbers_from(place, kind);
        check_count(place, numbers.size(), count);
        return numbers;
    };
    const bool alone = json.kind() == JsonText::Kind::text; // "$key", and not { "$key": { ... } }
    if (!alone && json.kind() != JsonText::Kind::object)
        return numbers_at(json);
    if (!alone && json.members().size() != 1)
        json.fail("only $ and the key of one setting can stand here");
    const std::string &name = alone ? json.text() : json.members().front().first;
    if (name.size() < 2 || name.size() > 41 || name[0] != '$' || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_", 1) != name.npos)
        json.fail("a number has to stand here, or $ and the key of a setting");
    const std::string key = name.substr(1);
    const Setting *setting = mod.setting(key);
    if (!setting)
        json.fail("mod.json has no setting with the key " + key);
    if (alone) {
        if (setting->kind == Setting::Kind::choice)
            json.fail("the setting " + key + " is a choice. Here the number for each of them has to stand");
        const Bits value = value_of(*setting, json, kind);
        check_count(json, 1, count);
        return {value};
    }
    if (setting->kind == Setting::Kind::number)
        json.fail("the setting " + key + " is a number. Here $" + key + " alone has to stand");
    const JsonText &each = json.members().front().second;
    const std::vector<std::string> names = setting->kind == Setting::Kind::tick ? std::vector<std::string>{"no", "yes"} : setting->choices;
    std::vector<Bits> result;
    for (std::size_t i = 0; i < names.size(); i++) { // all of them, so that a mistake does not wait for the player who chooses it
        const JsonText *there = each.find(names[i]);
        if (!there)
            each.fail("the number for " + names[i] + " is missing");
        auto numbers = numbers_at(*there);
        if (setting->number() == static_cast<double>(i))
            result = std::move(numbers);
    }
    return result;
}

// For people. The answer of --check-mods has it once for each lower mod that wants the same number, so it is as short and as plain as a name in
// mod.json.
const std::string &about_from(const JsonText &json)
{
    const std::string &text = json.text();
    const auto characters = std::count_if(text.begin(), text.end(), [](char byte) { return (static_cast<unsigned char>(byte) & 0xC0) != 0x80; });
    if (characters > 80 || !is_one_line(text))
        json.fail("this has to be one line of at most 80 characters");
    return text;
}

// Who has which number
class Owners {
public:
    // Gives this stretch to the owner, as far as nobody else has it. `not_free` gets each part that belongs to another one: that owner, and where it
    // begins.
    void take(Address start, Address end, std::size_t owner, const std::function<void(std::size_t, Address)> &not_free)
    {
        auto next = parts_.upper_bound(start);
        if (next != parts_.begin() && std::prev(next)->second.end > start)
            --next;
        while (start < end) {
            if (next != parts_.end() && next->first <= start) {
                not_free(next->second.owner, start);
                start = next++->second.end;
                continue;
            }
            const Address to = next == parts_.end() ? end : std::min(end, next->first);
            parts_.emplace_hint(next, start, Part{to, owner});
            start = to;
        }
    }

private:
    struct Part {
        Address end;
        std::size_t owner;
    };
    std::map<Address, Part> parts_; // by where they begin. No two of them have the same byte
};

// The entries that count for this version of the game, or for any if there is none. The others are looked at as well.
std::vector<Entry> entries_from(const JsonText &file, const Mod &mod, std::optional<Disc> disc)
{
    std::vector<Entry> result;
    std::map<Disc, Owners> owners;
    for (const JsonText &json : file.items()) {
        Entry entry;
        entry.place = &needed(json, "at");
        entry.start = address_from(*entry.place);
        entry.kind = &kind_from(needed(json, "kind"));
        if (const std::string size = std::to_string(entry.kind->size); entry.start % entry.kind->size)
            entry.place->fail("the address of a number of " + size + " bytes is a multiple of " + size);
        const JsonText *only = json.find("discs");
        const std::vector<Disc> its_discs = only ? discs_from(*only) : mod.discs;
        const bool counts = !disc || std::find(its_discs.begin(), its_discs.end(), *disc) != its_discs.end();
        entry.was = was_from(needed(json, "was"), *entry.kind, its_discs, counts ? disc : std::nullopt);
        entry.is = is_from(needed(json, "is"), *entry.kind, entry.was.size(), mod);
        if (const JsonText *about = json.find("about"))
            entry.about = about_from(*about);
        for (const Disc one : its_discs)
            owners[one].take(entry.start, entry.end(), 0,
                             [&](std::size_t, Address) { entry.place->fail("there is an entry for this number already"); });
        if (counts)
            result.push_back(std::move(entry));
    }
    return result;
}

// ---- The game ------------------------------------------------------------------------------------------------------------------

struct Place { // of one number in the version that runs
    const Kind *kind;
    Address american, here; // here: 0 if this version has nothing like it
    Bits was, is;
};

// Code cannot be changed in this way, nor can a number that the compiled game has in its own code: the one in the memory would be another one
// afterwards, and nothing would happen. The same goes for what is not on the disc, because the game clears it when it starts. All of these are
// mistakes of the file, with the place of the address.
std::vector<Place> places_of(const std::vector<Entry> &entries, const GameMap &map)
{
    const Range code = jump_pages(map);
    const Address data = map.places.data.empty() ? code.end : map.places.data.front().start; // of the American version, if another one runs
    const Range on_the_disc = contents_of_program(); // empty in a test that has filled the memory itself
    std::vector<Place> result;
    for (const Entry &entry : entries)
        for (std::size_t i = 0; i < entry.is.size(); i++) {
            const Address american = entry.address(i), size = entry.kind->size, here = map.places.here(american);
            const bool is_there = here >= ram.start && here <= ram.end - size;
            if ((american >= ram.start && american < data) || code.contains(here))
                entry.place->fail("at " + hex(american) + " there is code, and only numbers can be changed");
            const auto next = std::ranges::upper_bound(map.constants, here, {}, &Range::start);
            if ((next != map.constants.end() && next->start < here + size) || (next != map.constants.begin() && std::prev(next)->end > here))
                entry.place->fail("the number at " + hex(american) + " is part of a calculation, and changing that needs program code");
            if (is_there && on_the_disc.end && here + size > on_the_disc.end)
                entry.place->fail("the number at " + hex(american) +
                                  " is not on the disc: the game makes it while it runs, and changing that needs program code");
            result.push_back({entry.kind, american, is_there ? here : 0, entry.was[i], entry.is[i]});
        }
    return result;
}

constexpr const char *file_name = "values.json";

std::string about_the_file(const std::exception &problem) // values.json, line 3, column 11: an address has eight hexadecimal digits
{
    const std::string what = problem.what();
    return file_name + std::string(what.starts_with("line ") ? ", " : ": ") + what;
}

std::vector<std::string> unknown_entries(const JsonText &file)
{
    constexpr std::string_view known[] = {"at", "kind", "was", "is", "discs", "about"};
    std::vector<std::string> result;
    for (const JsonText &entry : file.items())
        for (const auto &[name, value] : entry.members())
            if (std::find(std::begin(known), std::end(known), name) == std::end(known) && result.size() < 10)
                result.push_back(std::string(file_name) + ", " + value.place() + ": nobody knows the entry " + shown(name));
    return result;
}

JsonText values_file(const Mod &mod)
{
    const std::string bytes = read_whole(mod.folder / file_name, JsonText::largest);
    if (!mod.sum.empty() && sha256(bytes) != mod.values_sum)
        throw std::runtime_error("it changed while the mod was being checked. Start the game again");
    return JsonText::read(bytes);
}

std::optional<Misfit> look(const Mod &mod, const GameMap *map, bool direct = false)
{
    if (map)
        mod.checked_values.reset();
    if (!mod.has_values)
        return {};
    try {
        const JsonText file = values_file(mod);
        const std::optional<Disc> disc = map ? disc_of(map->places.release) : std::nullopt;
        const auto entries = entries_from(file, mod, disc);
        if (!map)
            return {};
        const std::string version = std::string("It does not fit the ") + name_of(disc.value_or(Disc::us)) + " version";
        auto checked = std::make_shared<CheckedValues>();
        const auto places = places_of(entries, *map);
        checked->writes.reserve(places.size());
        for (const Place &place : places) {
            if (!place.here) {
                if (direct)
                    throw std::runtime_error("this version of the game has nothing at " + hex(place.american));
                return Misfit{Why::value, version + ", which has nothing at " + hex(place.american) + "."};
            }
            Bits there = 0;
            std::memcpy(&there, at(place.here), place.kind->size); // the lowest byte comes first, on the console as well
            if (!same(*place.kind, there, place.was))
                return Misfit{Why::value, version + ": at " + hex(place.american) + " there is " + text_of(*place.kind, there) + ", not " +
                                              text_of(*place.kind, place.was) + "."};
            checked->writes.push_back({place.here, place.is, place.kind->size});
        }
        checked->remarks = unknown_entries(file);
        mod.checked_values = std::move(checked);
    } catch (const std::exception &problem) {
        return Misfit{Why::broken, about_the_file(problem) + "."};
    }
    return {};
}

} // namespace

std::optional<Misfit> look_at_values(const Mod &mod, const GameMap &map) { return look(mod, &map); }
std::optional<Misfit> look_at_values(const Mod &mod) { return look(mod, nullptr); }

std::vector<std::string> remarks_about_values(const Mod &mod)
{
    try {
        return mod.has_values ? unknown_entries(values_file(mod)) : std::vector<std::string>();
    } catch (const std::exception &) { // look_at_values() says it to the player
        return {};
    }
}

void write_values(const List &list, const GameMap &map)
{
    // A directly constructed list has no sums and may not have been checked yet. Even then every comparison sees pristine memory.
    for (const Mod &mod : list.on)
        if (mod.has_values && !mod.checked_values && mod.sum.empty())
            if (const auto why = look(mod, &map, true))
                tell("Mod %s: its numbers are not used. %s", mod.id.c_str(), why->sentence.c_str());

    for (auto mod = list.on.rbegin(); mod != list.on.rend(); ++mod) {
        if (!mod->has_values || !mod->checked_values)
            continue;
        const auto &writes = mod->checked_values->writes;
        for (const auto &write : writes)
            std::memcpy(at(write.here), &write.bits, write.size);
        tell("Mod %s changes %zu %s of the game", mod->id.c_str(), writes.size(), writes.size() == 1 ? "number" : "numbers");
        for (const std::string &remark : mod->checked_values->remarks)
            tell("Mod %s: %s", mod->id.c_str(), remark.c_str());
    }
}

std::vector<Win> wins_of_values(const List &list)
{
    struct Owner {
        const Mod *mod;
        Entry entry;
    };
    std::vector<Win> result;
    std::set<std::tuple<std::string, std::string, std::string>> known; // two entries with the same `about` are one thing for a player
    for (const Disc disc : all_discs) {
        if (list.disc && disc != *list.disc)
            continue;
        Owners owners;
        std::vector<Owner> all;
        for (const Mod &mod : list.on) { // the highest one first: what it takes is its own
            std::vector<Entry> entries; // without their places, because the file does not stay
            try {
                if (mod.has_values)
                    entries = entries_from(values_file(mod), mod, disc);
            } catch (const std::exception &) { // look_at_values() says it to the player
            }
            for (Entry &entry : entries) {
                all.push_back({&mod, std::move(entry)});
                const Entry &lower = all.back().entry;
                owners.take(lower.start, lower.end(), all.size() - 1, [&](std::size_t owner, Address address) {
                    const Entry &higher = all[owner].entry;
                    const Address number = address - (address - higher.start) % higher.kind->size;
                    const std::string in = !higher.about.empty() ? higher.about : !lower.about.empty() ? lower.about : "the number at " + hex(number);
                    if (known.emplace(all[owner].mod->id, mod.id, in).second)
                        result.push_back({all[owner].mod->id, mod.id, in});
                });
            }
        }
    }
    return result;
}

} // namespace ae3::mods
