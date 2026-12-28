#include "mods/services.h"

#include "call.h"
#include "hardware.h"
#include "log.h"
#include "loops.h"
#include "mods/json_text.h"
#include "mods/sums.h"
#include "program/waiting.h"

#include <windows.h>

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ae3::mods {

constexpr std::size_t longest_line = 1000; // characters of one ae3_log(), and of whatever else a mod says
constexpr std::size_t longest_text = 4 * longest_line; // bytes: a character of UTF-8 has up to four
constexpr int most_lines = 1000;           // of one mod in one start
constexpr Address page = 0x1000;

struct Asker {
    Mod mod;
    Around around;
    std::uint64_t random;       // where its row of numbers stands
    int lines = 0;              // that it has in the log
    std::set<std::string> told; // what does not get a second line
    std::map<std::string, FileInMod> data; // the files in data/, by the names that ae3_file_size() gets, in small letters
    bool knows_data = false;
};

namespace {

struct Door {
    std::shared_ptr<Asker> asker;
    bool exact;
};
std::map<Address, Door> doors; // by entry point

Asker &asker_of(const GameCall &call) { return *doors.at(call.address()).asker; }

void give(GameCall &call, std::int32_t result) { call.rax = static_cast<std::uint64_t>(std::int64_t{result}); } // as in the game: the whole register, also for a u32
Address pointer(const GameCall &call, std::size_t place) { return static_cast<Address>(call.integers[place]); }
std::int32_t number(const GameCall &call, std::size_t place) { return static_cast<std::int32_t>(call.integers[place]); }

// ---- The memory that a mod names

// Whether the game itself could read all these bytes, or write them
bool can_be_used(Address start, std::uint64_t size, bool writes)
{
    constexpr Range all[] = {ram, ram_second, ram_third, scratchpad, image_range, stack_range, drawing_range, drawing_third};
    constexpr DWORD writable = PAGE_READWRITE | PAGE_EXECUTE_READWRITE, readable = writable | PAGE_READONLY | PAGE_EXECUTE_READ;
    for (std::uint64_t place = start; place < start + size;) {
        MEMORY_BASIC_INFORMATION info{};
        if (std::none_of(std::begin(all), std::end(all), [&](const Range &r) { return r.contains(place); }) || !VirtualQuery(at<void>(place), &info, sizeof info) ||
            info.State != MEM_COMMIT || info.Protect & PAGE_GUARD || !(info.Protect & (writes ? writable : readable)))
            return false;
        place = reinterpret_cast<std::uint64_t>(info.BaseAddress) + info.RegionSize;
    }
    return true;
}

void needs_place(const char *function, Address start, std::uint64_t size, bool writes)
{
    if (!can_be_used(start, size, writes))
        throw std::runtime_error(std::string(function) + " was given the place " + hex(start) + " for " + std::to_string(size) + " bytes, where nobody can " +
                                 (writes ? "write" : "read"));
}

// The bytes from there to the first 0, at most so many. Empty: the game cannot read them.
std::optional<std::string> text_at(Address start, std::size_t most)
{
    std::string text;
    while (text.size() < most) {
        const Address here = start + static_cast<Address>(text.size());
        const std::size_t rest = std::min<std::size_t>(most - text.size(), page - here % page);
        if (!can_be_used(here, rest, false))
            return {};
        const char *const from = at<const char>(here);
        const auto length = static_cast<std::size_t>(std::find(from, from + rest, '\0') - from);
        text.append(from, length);
        if (length < rest)
            break;
    }
    return text;
}

// ---- Lines in the log

// One line that everybody can read: valid UTF-8, no control characters, not too long. A text of the game can be anything.
std::string one_line(std::string_view text)
{
    std::string line;
    std::size_t characters = 0;
    for (std::size_t i = 0, length; i < text.size() && characters < longest_line; i += length, characters++) {
        const auto byte = [&](std::size_t n) { return i + n < text.size() ? static_cast<std::uint8_t>(text[i + n]) : std::uint8_t{0}; };
        const std::uint8_t first = byte(0);
        length = first < 0x80 ? 1 : first >= 0xC2 && first < 0xE0 ? 2 : first >= 0xE0 && first < 0xF0 ? 3 : first >= 0xF0 && first < 0xF5 ? 4 : 0;
        bool fits = length > 0;
        for (std::size_t n = 1; n < length; n++)
            fits &= (byte(n) & 0xC0) == 0x80;
        if ((first == 0xE0 && byte(1) < 0xA0) || (first == 0xED && byte(1) > 0x9F) || (first == 0xF0 && byte(1) < 0x90) || (first == 0xF4 && byte(1) > 0x8F))
            fits = false; // more bytes than the number needs, half of a pair, or beyond the last character
        if (!fits)
            length = 1, line += '?';
        else if (first < 0x20 || first == 0x7F)
            line += ' ';
        else
            line.append(text, i, length);
    }
    line.erase(line.find_last_not_of(' ') + 1); // many end their lines with \n
    return line;
}

void say(Asker &asker, std::string_view text)
{
    if (asker.lines > most_lines)
        return;
    const std::string line = asker.lines++ < most_lines ? one_line(text) : "that were " + std::to_string(most_lines) + " lines, and a mod gets no more in one start";
    tell("Mod %s, field %llu: %s", asker.mod.id.c_str(), static_cast<unsigned long long>(hardware.fields()), line.c_str());
}
void say_once(Asker &asker, const std::string &text)
{
    if (asker.told.size() < most_lines && asker.told.insert(text).second)
        say(asker, text);
}

// What stands behind the format of ae3_log(). It travels as C does it on a PC, and not as in the game, in both forms: a double has registers of its own, and what
// finds no room in either row lies on the stack in its order.
class Arguments {
public:
    explicit Arguments(const GameCall &call) : call_(call) {}
    std::uint64_t whole() { return integers_ < std::size(call_.integers) ? call_.integers[integers_++] : slot(); }
    double real()
    {
        if (vectors_ == std::size(call_.vectors))
            return std::bit_cast<double>(slot());
        double value;
        std::memcpy(&value, &call_.vectors[vectors_++], sizeof value);
        return value;
    }

private:
    std::uint64_t slot()
    {
        const std::uint64_t *const place = &call_.stack[slots_++];
        return reinterpret_cast<std::uint64_t>(place + 1) <= reinterpret_cast<std::uint64_t>(call_.game_stack) ? *place : 0; // the format can name more than there is
    }
    const GameCall &call_;
    std::size_t integers_ = 1, vectors_ = 0, slots_ = 0; // the first one is the format
};

// As printf. If something is not possible here, as %n or *, it stays as it is with all that comes behind it: nobody knows then which arguments belong to that.
std::string printed(const std::string &format, Arguments &arguments, bool long_is_wide)
{
    std::string text;
    for (std::size_t i = 0; i < format.size() && text.size() < longest_text;) {
        if (format[i] != '%') {
            text += format[i++];
            continue;
        }
        std::size_t end = i + 1;
        const auto one_of = [&](const char *letters) { return end < format.size() && std::strchr(letters, format[end]); };
        const auto digits = [&] {
            std::size_t value = 0;
            while (one_of("0123456789"))
                value = std::min(value * 10 + static_cast<std::size_t>(format[end++] - '0'), longest_line);
            return value;
        };
        std::string how = "%", size;
        while (one_of("-+ #0") && how.size() < 6)
            how += format[end++];
        if (one_of("123456789"))
            how += std::to_string(digits());
        std::size_t most = longest_text;
        if (one_of(".")) {
            end++;
            most = digits();
            how += "." + std::to_string(most);
        }
        while (one_of("hljzt") && size.size() < 2)
            size += format[end++];
        const auto add = [&](const std::string &letters, auto value) {
            const std::string wanted = how + letters;
            std::string part(static_cast<std::size_t>(std::max(0, std::snprintf(nullptr, 0, wanted.c_str(), value))) + 1, '\0');
            std::snprintf(part.data(), part.size(), wanted.c_str(), value);
            text.append(part, 0, part.size() - 1);
        };
        // A number lies in a whole register, and what stands above its own size in there is nobody's
        const int above = size == "ll" || size == "j" || (size == "l" && long_is_wide) ? 0 : size == "hh" ? 56 : size == "h" ? 48 : 32;
        if (one_of("%")) {
            text += '%';
        } else if (one_of("di")) {
            add("lld", static_cast<long long>(arguments.whole() << above) >> above);
        } else if (one_of("uoxX")) {
            add(std::string("ll") + format[end], static_cast<unsigned long long>(arguments.whole() << above >> above));
        } else if (one_of("aAeEfFgG")) {
            add(std::string(1, format[end]), arguments.real());
        } else if (one_of("c")) {
            text += static_cast<char>(arguments.whole());
        } else if (one_of("p")) {
            text += hex(static_cast<Address>(arguments.whole()));
        } else if (one_of("s")) {
            const auto from = static_cast<Address>(arguments.whole());
            const auto part = text_at(from, std::min(most, longest_text));
            add("s", part ? part->c_str() : ("(no text at " + hex(from) + ")").c_str());
        } else {
            return text + format.substr(i);
        }
        i = end + 1;
    }
    return text;
}

void write_line(GameCall &call)
{
    const Door &door = doors.at(call.address());
    const auto format = text_at(pointer(call, 0), longest_text);
    Arguments arguments(call);
    say(*door.asker, format ? printed(*format, arguments, door.exact) : "ae3_log was given the place " + hex(pointer(call, 0)) + ", where no text is");
}

void give_up(GameCall &call)
{
    const std::string why = one_line(text_at(pointer(call, 0), longest_text).value_or(""));
    throw std::runtime_error(why.empty() ? "it has given up and does not say why" : why); // call.cpp ends the game with that, and Code::blame() finds the mod
}

// ---- What a mod wants to know

void highest_interface(GameCall &call) { give(call, interface_number); }
void present_disc(GameCall &call) { give(call, static_cast<std::int32_t>(disc_of(asker_of(call).around.map.places.release).value_or(Disc::us))); }
void present_field(GameCall &call) { give(call, static_cast<std::int32_t>(hardware.fields())); }

std::uint64_t first_number(const Mod &mod, const DateTime &start) // FNV-1a of both
{
    std::uint64_t sum = 0xCBF29CE484222325;
    const auto add = [&](std::uint32_t value) { sum = (sum ^ value) * 0x100000001B3; };
    for (const int part : {start.year, start.month, start.day, start.hour, start.minute, start.second})
        add(static_cast<std::uint32_t>(part));
    for (const char letter : mod.id)
        add(static_cast<std::uint8_t>(letter));
    return sum;
}

void next_random(GameCall &call) // SplitMix64 by Sebastiano Vigna, which is in the public domain
{
    std::uint64_t value = asker_of(call).random += 0x9E3779B97F4A7C15;
    value = (value ^ value >> 30) * 0xBF58476D1CE4E5B9;
    value = (value ^ value >> 27) * 0x94D049BB133111EB;
    give(call, static_cast<std::int32_t>((value ^ value >> 31) >> 32));
}

void is_on(GameCall &call)
{
    const auto id = text_at(pointer(call, 0), longest_text);
    const auto &on = asker_of(call).around.list.on;
    give(call, id && std::any_of(on.begin(), on.end(), [&](const Mod &mod) { return mod.id == *id; }));
}

const Setting *setting_for(GameCall &call) // null: mod.json has none with this key, and the log says so
{
    Asker &asker = asker_of(call);
    const auto key = text_at(pointer(call, 0), longest_text);
    const Setting *const found = key ? asker.mod.setting(*key) : nullptr;
    if (!found)
        say_once(asker, "mod.json has no setting " + (key ? shown(*key) : "whose key lies at " + hex(pointer(call, 0)) + ", because no text is there"));
    return found;
}

void setting(GameCall &call)
{
    if (const Setting *const found = setting_for(call))
        give(call, static_cast<std::int32_t>(std::clamp(found->number(), double{INT32_MIN}, double{INT32_MAX})));
}

void setting_number(GameCall &call)
{
    const Setting *const found = setting_for(call);
    const double value = found ? std::clamp(found->number(), -double{FLT_MAX}, double{FLT_MAX}) : 0;
    call.xmm0.lane[0] = std::bit_cast<std::uint32_t>(std::fabs(value) < FLT_MIN ? 0.0F : static_cast<float>(value)); // the console knows no smaller ones
}

void setting_is(GameCall &call)
{
    const Setting *const found = setting_for(call);
    if (!found)
        return;
    const auto choice = text_at(pointer(call, 1), longest_text);
    if (choice && std::find(found->choices.begin(), found->choices.end(), *choice) != found->choices.end())
        give(call, std::get<std::string>(found->value) == *choice);
    else
        say_once(asker_of(call), "the setting " + found->key + " in mod.json has no choice " +
                                     (choice ? shown(*choice) : "whose key lies at " + hex(pointer(call, 1)) + ", because no text is there"));
}

// ---- The files in data/

// Only what stands in this list can be opened, so there is no name that leads out of the folder, whatever it is. files_in() takes no links.
std::map<std::string, FileInMod> files_in_data(const Mod &mod)
{
    std::map<std::string, FileInMod> result;
    try {
        for (FileInMod &file : files_in(mod.folder))
            if (file.is_in("data"))
                if (const std::size_t folder = file.path.find('/'); folder != file.path.npos)
                    result.emplace(small_letters(file.path.substr(folder + 1)), std::move(file));
    } catch (const std::runtime_error &) { // since the mod was looked at a moment ago, somebody has changed it
        result.clear();
    }
    return result;
}

const FileInMod *file_for(GameCall &call)
{
    const auto name = text_at(pointer(call, 0), longest_text);
    const auto &data = asker_of(call).data;
    const auto found = name ? data.find(small_letters(*name)) : data.end();
    return found == data.end() ? nullptr : &found->second;
}

void file_size(GameCall &call)
{
    const FileInMod *const file = file_for(call);
    give(call, file ? static_cast<std::int32_t>(std::min<std::uint64_t>(file->size, INT32_MAX)) : -1);
}

void has_file(GameCall &call)
{
    const auto path = text_at(pointer(call, 0), longest_text);
    const auto *const look = asker_of(call).around.has_file;
    give(call, path && !path->empty() && look && *look && (*look)(*path));
}

void file_read(GameCall &call)
{
    const FileInMod *const file = file_for(call);
    const std::int64_t from = number(call, 2), wanted = number(call, 3);
    if (!file || from < 0 || wanted <= 0 || static_cast<std::uint64_t>(from) >= file->size)
        return;
    const std::int64_t size = std::min(wanted, static_cast<std::int64_t>(file->size) - from);
    needs_place("ae3_file_read", pointer(call, 1), static_cast<std::uint64_t>(size), true);
    Asker &asker = asker_of(call);
    const Waiting waiting("The game waits for a file of the mod \"" + asker.mod.name + "\".");
    std::ifstream in(asker.mod.folder / std::filesystem::path(std::u8string(file->path.begin(), file->path.end())), std::ios::binary);
    in.seekg(from);
    in.read(at<char>(pointer(call, 1)), size);
    if (in.gcount() < size)
        say_once(asker, "the file " + file->path + " cannot be read as it was at the start");
    give(call, static_cast<std::int32_t>(in.gcount()));
}

// ---- Memory, and what stays for the next start

thread_local DrawingRoom *drawing;

void begin_picture(GameCall &call)
{
    crossings = crossings - 1;
    call.next = drawing->next;
    const Range room = drawing_memory();
    const Address render = pointer(call, 0);
    if (!room.size() || render != *at<Address>(drawing->renderer) || !ram.contains(render, 0x14) || render % 4)
        return;
    // The original allocation stays in the heap. The game itself selects the next half and sets both write pointers.
    auto *const ring = at<Address>(render);
    if (ring[1] == 2 && (ring[3] != room.start || ring[4] != room.size()) && can_be_used(render + 12, 8, true)) {
        ring[3] = room.start;
        ring[4] = room.size();
    }
}

void drawing_room(GameCall &call)
{
    const Around &around = asker_of(call).around;
    const auto bytes = number(call, 0);
    if (bytes <= 0 || bytes > static_cast<std::int32_t>(drawing_range.size() / 2))
        return give(call, 0);
    const Address size = (static_cast<Address>(bytes) + 127) & ~127u;
    const Address present = std::max(0x170000u, drawing_memory().size() / 2);
    if (size <= present)
        return give(call, static_cast<std::int32_t>(present));

    DrawingRoom *const room = around.drawing;
    const Address begin = around.map.places.here(0x003B3F50), renderer = around.map.places.here(0x0064942C);
    if (!room || !room->calls || !around.map.find(begin) || !ram.contains(renderer, 4) || renderer % 4)
        return give(call, 0);
    if (!room->next) {
        // Go around it like a mod, so a watch (including --coverage) and the mods around this function keep their places.
        if (room->calls->add(begin, {.own = add_entry(begin_picture), .next = &room->next, .order = -2}) != Jumps::Answer::yes)
            return give(call, 0);
        drawing = room;
        room->renderer = renderer;
        room->calls->renew({&begin, 1});
    }
    give(call, make_drawing_room(size) ? static_cast<std::int32_t>(size) : 0);
}

void more_memory(GameCall &call)
{
    Asker &asker = asker_of(call);
    Address &free = asker.around.free;
    const std::uint64_t size = pointer(call, 0), alignment = pointer(call, 1);
    if (!std::has_single_bit(alignment))
        return say_once(asker, "ae3_memory was asked for the alignment " + std::to_string(alignment) + ", which is no power of two");
    const auto up = [](std::uint64_t place, std::uint64_t to) { return (place + to - 1) & ~(to - 1); };
    const std::uint64_t start = up(free, alignment), end = start + size;
    try {
        if (end > mods_range.end)
            throw std::runtime_error("All mods together have " + std::to_string(mods_range.size() >> 20) + " MB.");
        // Up to the end of the page with `free` it is there already
        if (const Range more{static_cast<Address>(up(free, page)), static_cast<Address>(up(end, page))}; more.start < more.end)
            commit(more, Access::read_write);
        std::memset(at(start), 0, size); // a mod that had to go again, because it had no room, can have left something here
    } catch (const std::runtime_error &why) {
        return say_once(asker, "ae3_memory has no " + std::to_string(size) + " bytes any more. " + why.what());
    }
    free = static_cast<Address>(end);
    give(call, static_cast<std::int32_t>(start));
}

bool is_place(std::int32_t where) { return where == Keep::always || (where >= 0 && where < Keep::slots); }

void kept(GameCall &call)
{
    Asker &asker = asker_of(call);
    const std::int32_t where = number(call, 0);
    if (!is_place(where))
        return say_once(asker, "ae3_kept was asked for the place " + std::to_string(where) + ", which is not there");
    std::vector<std::uint8_t> bytes(std::min(static_cast<std::size_t>(std::max(0, number(call, 2))), Keep::largest));
    const std::size_t size = asker.around.keep.kept(asker.mod.id, where, bytes), count = std::min(size, bytes.size());
    needs_place("ae3_kept", pointer(call, 1), count, true); // only what is there: a mod can name more room than it has
    std::copy_n(bytes.begin(), count, at(pointer(call, 1)));
    give(call, static_cast<std::int32_t>(size));
}

void keep(GameCall &call)
{
    Asker &asker = asker_of(call);
    const std::int32_t where = number(call, 0), size = number(call, 2);
    const bool is_possible = is_place(where) && size >= 0 && static_cast<std::size_t>(size) <= Keep::largest;
    if (is_possible)
        needs_place("ae3_keep", pointer(call, 1), static_cast<std::uint64_t>(size), false);
    if (!is_possible || !asker.around.keep.keep(asker.mod.id, where, {at<const std::uint8_t>(pointer(call, 1)), static_cast<std::size_t>(size)}))
        say_once(asker, "ae3_keep has not taken " + std::to_string(size) + " bytes for the place " + std::to_string(where) + ". There are the places -1 to " +
                            std::to_string(Keep::slots - 1) + " with " + std::to_string(Keep::largest) + " bytes each");
}

constexpr struct Service {
    std::string_view name;
    Entry entry;
} services[] = {{"ae3_log", write_line},
                {"ae3_give_up", give_up},
                {"ae3_interface", highest_interface},
                {"ae3_disc", present_disc},
                {"ae3_field", present_field},
                {"ae3_random", next_random},
                {"ae3_is_on", is_on},
                {"ae3_setting", setting},
                {"ae3_setting_number", setting_number},
                {"ae3_setting_is", setting_is},
                {"ae3_file_size", file_size},
                {"ae3_file_read", file_read},
                {"ae3_has_file", has_file},
                {"ae3_memory", more_memory},
                {"ae3_drawing_room", drawing_room},
                {"ae3_kept", kept},
                {"ae3_keep", keep}};

const Service *service(std::string_view name)
{
    const auto found = std::find_if(std::begin(services), std::end(services), [&](const Service &one) { return one.name == name; });
    return found == std::end(services) ? nullptr : found;
}

} // namespace

bool is_service(std::string_view name) { return service(name); }

std::shared_ptr<Asker> asker_for(const Mod &mod, const Around &around)
{
    return std::make_shared<Asker>(Asker{.mod = mod, .around = around, .random = first_number(mod, around.start), .told = {}, .data = {}});
}

std::optional<Address> make_service(std::string_view name, bool exact, const std::shared_ptr<Asker> &asker)
{
    const Service *const found = service(name);
    if (!found)
        return {};
    if (name.starts_with("ae3_file_") && !std::exchange(asker->knows_data, true))
        asker->data = files_in_data(asker->mod);
    const Address entry = add_entry(found->entry);
    doors.emplace(entry, Door{asker, exact});
    return entry;
}

} // namespace ae3::mods
