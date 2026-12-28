#include "mods/code.h"

#include "../game/mods/moments.h"
#include "call.h"
#include "kernel_calls.h"
#include "log.h"
#include "mods/json_text.h"
#include "mods/mod_json.h"
#include "mods/object.h"
#include "mods/services.h"
#include "mods/sums.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace ae3::mods {
namespace {

#define AE3_LISTENER(moment) "ae3_on_" #moment,
constexpr const char *listeners[] = {AE3_EACH_MOMENT(AE3_LISTENER)}; // what AE3_ON makes, by the numbers of moments.h
#undef AE3_LISTENER
static_assert(std::size(listeners) == ae3_moment_constructors && sizeof(ae3_moment_table) == 8 * ae3_moments_in_all);

constexpr Address page = 0x1000;
constexpr Address up(std::uint64_t address) { return static_cast<Address>((address + page - 1) & ~std::uint64_t{page - 1}); }

// ---- Whether the code of a mod fits

const char *too_new = "It needs a newer version of the port.";
const char *too_old = "It was made for an older version of the port and has to be built again.";

Disc disc_of(const GameMap &map) { return mods::disc_of(map.places.release).value_or(Disc::us); }

Misfit for_others(const std::vector<Disc> &discs, const GameMap &map)
{
    return {Why::disc, "Its program code is for " + names_of(discs) + " disc, and yours is " + name_of(disc_of(map)) + "."};
}

// needs.json: for which versions the code is, and how it takes the functions of the game to pass their arguments (docs/mods/FORMATS.md, section 9). Gives
// the functions that it speaks of, by their addresses in the version that runs. What stands in it for people is not looked at.
class Needs {
public:
    Needs(const JsonText &all, const GameMap &map) : map_(map)
    {
        const double format = needed(all, "format").number();
        if (format > 1 || needed(all, "interface").number() > interface_number) // whatever else is in it: nobody here knows how to read that
            throw Unfit(Why::newer, too_new);
        if (format != 1)
            all.find("format")->fail("this has to be 1");
        if (all.find("interface")->whole_number() < 0)
            all.find("interface")->fail("this has to be 0 or more");
        look_at_discs(needed(all, "discs"));
        std::set<std::string> may_be_missing;
        if (const JsonText *list = all.find("may_be_missing"))
            for (const JsonText &one : list->items())
                may_be_missing.insert(one.text());
        const JsonText &forms = needed(all, "forms");
        for (const auto &[name, form] : forms.members())
            look_at_form(name, form, may_be_missing.contains(name));
    }

    std::set<Address> functions;

private:
    void look_at_discs(const JsonText &list)
    {
        std::vector<Disc> discs;
        for (const Disc disc : {Disc::us, Disc::eu, Disc::jp})
            if (std::any_of(list.items().begin(), list.items().end(), [&](const JsonText &one) { return one.text() == word_for(disc); }))
                discs.push_back(disc);
        if (discs.empty())
            list.fail("one of us, eu and jp has to stand here at least");
        if (std::find(discs.begin(), discs.end(), disc_of(map_)) == discs.end())
            throw Unfit(Why::disc, for_others(discs, map_).sentence);
    }

    void look_at_form(const std::string &name, const JsonText &form, bool may_be_missing)
    {
        // By its American address. What only another version has stands there with its whole name, as func_JP_001E80D0.
        const bool has_tag = name.starts_with("func_") && name.size() > std::string_view("func_001E80D0").size();
        const auto address = address_of(has_tag ? name : "func_" + name, "func_", map_.places);
        if (!address)
            form.fail("this is about " + shown(name) + ", and a function of the game is named by its American address here, with eight hexadecimal digits");
        std::vector<std::string> in;
        for (const JsonText &one : needed(form, "in").items())
            in.push_back(one.text());
        const std::string &out = needed(form, "out").text();
        const Function *const function = map_.find(*address);
        if (!function) {
            if (may_be_missing)
                return;
            throw std::runtime_error(std::string("the ") + name_of(disc_of(map_)) + " version has no function at " + name);
        }
        if (!function->has_places || function->in != in || function->out != out)
            throw Unfit(Why::older, too_old);
        functions.insert(*address);
    }

    const GameMap &map_;
};

// The files may have changed since the player allowed this code. Check the very bytes the linker and the reader of needs.json get.
void verify(const Mod &mod, const std::string &path, const std::string &bytes)
{
    if (!mod.code_files)
        return;
    const auto &files = *mod.code_files;
    auto found = files.find(path);
    if (found == files.end() && path.ends_with("/needs.json")) // the name in the folder can have other capitals
        found = std::find_if(files.begin(), files.end(), [&](const auto &file) { return _stricmp(file.first.c_str(), path.c_str()) == 0; });
    if (found == files.end() || found->second.first != bytes.size() || found->second.second != sha256(bytes))
        throw Unfit(Why::asks, "Its program code has changed since you allowed it.");
}

std::vector<ObjectFile> checked_objects(const Mod &mod)
{
    auto files = read_objects(mod.folder, mod.objects);
    for (const auto &file : files)
        verify(mod, file.name, file.bytes);
    return files;
}

std::set<Address> functions_in_needs(const Mod &mod, const std::filesystem::path &file, const GameMap &map)
{
    std::error_code ignored;
    if (!std::filesystem::exists(file, ignored))
        throw Unfit(Why::older, too_old);
    try {
        const auto bytes = read_whole(file, JsonText::largest);
        verify(mod, name_in(mod.folder, file), bytes);
        return Needs(JsonText::read(bytes), map).functions;
    } catch (const Unfit &) {
        throw;
    } catch (const std::runtime_error &problem) {
        throw Unfit(Why::broken, sentence_about(name_in(mod.folder, file), problem.what()));
    }
}

// Most mods have no code at all. One that has some may have it for other versions alone.
std::optional<Misfit> without_objects(const Mod &mod, const GameMap &map)
{
    if (mod.code_sum.empty())
        return {};
    std::set<Disc> others;
    bool has_folder = false;
    for (const FileInMod &file : files_in(mod.folder)) {
        if (!file.is_in("code"))
            continue;
        has_folder = true;
        std::string path = file.path; // code/SCES_536.42/moon.o
        for (char &letter : path)
            letter = letter >= 'a' && letter <= 'z' ? static_cast<char>(letter - 32) : letter;
        const std::size_t first = path.find('/'), last = path.rfind('/');
        if (first != last && path.ends_with(".O"))
            if (const auto disc = mods::disc_of(path.substr(first + 1, last - first - 1)); disc && *disc != disc_of(map))
                others.insert(*disc);
    }
    if (!others.empty())
        return for_others({others.begin(), others.end()}, map);
    if (has_folder)
        return Misfit{Why::broken, "There is no program code in its folder \"code\"."};
    return {};
}

// What the names in an object can lead to. Here nobody calls anything yet, so any address does for a function of the port.
std::optional<Address> known_service(std::string_view name, bool) { return is_service(name) ? std::optional(entry_range.start) : std::nullopt; }

void look_at_names(const Mod &mod, const Objects &objects)
{
    for (const auto &[name, place] : objects.names) {
        if (!name.starts_with("ae3_on_"))
            continue;
        if (std::find(std::begin(listeners), std::end(listeners), name) == std::end(listeners))
            throw Unfit(Why::newer, too_new);
        if (std::none_of(objects.code.begin(), objects.code.end(), [&](const Range &range) { return range.contains(place); }))
            throw Unfit(Why::broken, name_in(mod.folder, mod.objects.front().parent_path()) + ": " + name + " is no function.");
    }
}

void look_at_functions(const std::string &needs, const std::set<Address> &described, const Objects &objects, const GameMap &map)
{
    std::set<Address> used = objects.asks_for, closed;
    for (const Address american : closed_for_mods())
        closed.insert(map.places.here(american));
    if (disc_of(map) == Disc::eu) // frame_rate.cpp replaces palFieldsToNtscFields and never calls through
        closed.insert(map.places.here(0x0024B840));
    for (const Row &row : objects.rows) {
        if (!row.function)
            continue; // this version does not have it
        if (closed.contains(row.function))
            throw Unfit(Why::closed, "It wants to change a part of the game that the port does itself (" + map.find(row.function)->name + ").");
        used.insert(row.function);
    }
    for (const Address function : used)
        if (!described.contains(function)) // so nobody has compared how it passes its arguments
            throw Unfit(Why::broken, needs + ": \"forms\" says nothing about " + map.find(function)->name + ", and the code uses it.");
}

} // namespace

std::optional<Misfit> look_at_code(const Mod &mod, const GameMap &map)
{
    try {
        if (mod.objects.empty())
            return without_objects(mod, map);
        const auto needs = mod.objects.front().parent_path() / "needs.json";
        const auto described = functions_in_needs(mod, needs, map);
        const Objects objects = look_at_objects(checked_objects(mod), map, known_service);
        look_at_names(mod, objects);
        look_at_functions(name_in(mod.folder, needs), described, objects, map);
    } catch (const Unfit &unfit) {
        return Misfit{unfit.why, unfit.what()};
    } catch (const std::exception &problem) {
        return Misfit{Why::broken, problem.what()};
    }
    return {};
}

std::vector<Win> wins_of_code(const List &list, const GameMap &map)
{
    std::map<Address, const Mod *> highest; // of those that take the place of a function
    std::vector<Win> wins;
    for (const Mod &mod : list.on) {
        if (mod.objects.empty())
            continue;
        try {
            for (const Row &row : look_at_objects(checked_objects(mod), map, known_service).rows)
                if (row.function && row.replaces)
                    if (const auto [its, is_first] = highest.emplace(row.function, &mod); !is_first && its->second != &mod)
                        wins.push_back({its->second->id, mod.id, "the function " + map.find(row.function)->name});
        } catch (const std::exception &) { // look_at_code() says what is wrong with it
        }
    }
    return wins;
}

// ---- In the game

namespace {

std::map<Address, Keep *> kept_by; // for the entry points that end the moment `saved`: each has the Keep of its Code

void write_what_mods_keep(GameCall &call) { kept_by.at(call.address())->write(static_cast<std::int32_t>(call.integers[0])); }

} // namespace

struct Code::Parts {
    struct Loaded {
        std::string id;
        Objects objects;

        bool has(Address place) const
        {
            for (const auto *some : {&objects.code, &objects.constants, &objects.variables})
                if (std::any_of(some->begin(), some->end(), [&](const Range &range) { return range.contains(place); }))
                    return true;
            return false;
        }
        std::size_t calls() const // that the moments make to it
        {
            return objects.constructors.size() +
                   static_cast<std::size_t>(std::count_if(std::begin(listeners), std::end(listeners), [&](const char *name) { return objects.names.contains(name); }));
        }
    };

    Parts(List &list, GameMap &map) : list(list), map(map) {}

    List &list;
    GameMap &map;
    Address free = mods_range.start; // behind everything that lies there. ae3_memory() goes on from here
    Objects moments;                 // moments.o. Empty: nobody needs it
    std::vector<Loaded> mods;        // the highest one first
    std::function<bool(std::string_view)> has_file;
    DrawingRoom drawing;

    bool guards_best_times() const
    {
        // A mode keeps its own stories apart. Only a change to ordinary play needs the guard on normal saves.
        return !saves_apart(list) && std::any_of(list.on.begin(), list.on.end(), [](const Mod &mod) { return effect_of(mod.changes).guards_best_times; });
    }
    bool is_on(std::string_view id) const
    {
        return std::any_of(list.on.begin(), list.on.end(), [&](const Mod &mod) { return mod.id == id; });
    }

    // False: the file is missing or damaged. It lies beside game.elf and is ours, so this is an installation that is not whole.
    bool load_moments(const std::filesystem::path &file)
    {
        const Address before = free;
        try {
            const Look nothing = [](std::string_view, bool) { return std::optional<Address>(); };
            moments = load_objects(read_objects(file.parent_path(), {file}), map, nothing, free);
            place_in_moments("ae3_moments", sizeof(ae3_moment_table));
            place_in_moments("ae3_guards_best_times", sizeof(std::int32_t));
            if (std::any_of(moments.rows.begin(), moments.rows.end(), [](const Row &row) { return !row.function; }))
                throw std::runtime_error("moments.o is made for another version of the game");
            return true;
        } catch (const std::exception &) {
            moments = {}, free = before;
            return false;
        }
    }
    Address place_in_moments(const char *name, std::uint32_t size) const // of one of its variables
    {
        const auto found = moments.names.find(name);
        if (found == moments.names.end() || std::none_of(moments.variables.begin(), moments.variables.end(), [&](const Range &range) {
                return range.contains(found->second) && size <= range.end - found->second && found->second % 4 == 0;
            }))
            throw std::runtime_error("moments.o has no variable " + std::string(name));
        return found->second;
    }
    ae3_moment_table &table() const { return *at<ae3_moment_table>(place_in_moments("ae3_moments", sizeof(ae3_moment_table))); }
    // The function of a mod that a moment is calling. 0: none, or a moments.o that does not say it
    Address called_now() const { return moments.names.contains("ae3_moment_now") ? *at<Address>(place_in_moments("ae3_moment_now", sizeof(Address))) : 0; }

    // Whom each moment calls. The lists lie behind all mods, in pages that nobody can write.
    void write_lists(Keep &keep)
    {
        std::vector<Address> calls[ae3_moments_in_all];
        for (auto mod = mods.rbegin(); mod != mods.rend(); ++mod) { // the lowest one first
            for (std::size_t moment = 0; moment < std::size(listeners); moment++)
                if (const auto listener = mod->objects.names.find(listeners[moment]); listener != mod->objects.names.end())
                    calls[moment].push_back(listener->second);
            calls[ae3_moment_constructors].insert(calls[ae3_moment_constructors].end(), mod->objects.constructors.begin(), mod->objects.constructors.end());
        }
        const Address last = add_entry(write_what_mods_keep);
        kept_by.emplace(last, &keep);
        calls[ae3_moment_saved].push_back(last);

        ae3_moment_table &all = table();
        const Range pages{up(free), room_for_lists(free)};
        commit(pages, Access::read_write);
        free = pages.start;
        for (std::size_t moment = 0; moment < std::size(calls); moment++) {
            all.count[moment] = static_cast<int>(calls[moment].size());
            all.calls[moment] = free;
            for (const Address function : calls[moment])
                *at<Address>(std::exchange(free, free + 4)) = function;
        }
        protect(pages, Access::read);
        free = pages.end;
    }
    Address room_for_lists(Address from) const // the first address behind them, if they come there. The end of mods_range is the last one that is possible
    {
        std::size_t calls = 1; // Keep::write()
        for (const Loaded &mod : mods)
            calls += mod.calls();
        return up(std::uint64_t{up(from)} + 4 * calls);
    }

    void name_functions()
    {
        const auto add = [&](const Objects &objects, const std::string &source) {
            std::vector<Function> functions = objects.functions;
            for (Function &function : functions)
                function.source = source;
            map.add_functions_of_mods(std::move(functions));
        };
        add(moments, "moments.o of the port");
        for (const Loaded &mod : mods)
            add(mod.objects, "mod " + mod.id);
    }
};

Code::Code(List &list, GameMap &map, Keep &keep, const DateTime &start, const std::filesystem::path &moments, const std::function<void(std::string_view)> &begins)
    : parts_(std::make_unique<Parts>(list, map))
{
    Parts &p = *parts_;
    const std::vector<Mod> all = list.on; // leave_out() changes the list
    const bool has_code = std::any_of(all.begin(), all.end(), [](const Mod &mod) { return !mod.objects.empty(); });
    if (!has_code && !p.guards_best_times())
        return;
    if (!p.load_moments(moments)) {
        const Misfit because{Why::broken, "It needs the file moments.o of the port, which is missing or damaged. Unpack the port once more, with all its files."};
        for (const Mod &mod : all)
            if (!mod.objects.empty())
                leave_out(list, mod.id, because);
        if (p.guards_best_times()) // nobody would do it
            for (const Mod &mod : all)
                if (effect_of(mod.changes).guards_best_times)
                    leave_out(list, mod.id, because);
        return;
    }

    const Around around{list, map, keep, start, p.free, &p.has_file, &p.drawing};
    for (const Mod &mod : all) {
        if (mod.objects.empty() || !p.is_on(mod.id)) // it needs one that could not be loaded
            continue;
        begins(mod.id);
        const Address before = p.free;
        try {
            const Look services = [asker = asker_for(mod, around)](std::string_view name, bool exact) { return make_service(name, exact, asker); };
            p.mods.push_back({mod.id, load_objects(checked_objects(mod), map, services, p.free)});
            if (p.room_for_lists(p.free) > mods_range.end)
                throw no_room();
        } catch (const std::exception &problem) {
            if (!p.mods.empty() && p.mods.back().id == mod.id)
                p.mods.pop_back();
            p.free = before;
            const auto *const unfit = dynamic_cast<const Unfit *>(&problem);
            leave_out(list, mod.id, {unfit ? unfit->why : Why::broken, problem.what()});
        }
    }
    std::erase_if(p.mods, [&](const Parts::Loaded &mod) { return !p.is_on(mod.id); }); // it needs one that came behind it
    if (!p.mods.empty())
        p.write_lists(keep);
    *at<std::int32_t>(p.place_in_moments("ae3_guards_best_times", sizeof(std::int32_t))) = p.guards_best_times();
    p.name_functions();
}

Code::~Code() = default;
Code::Code(Code &&) noexcept = default;
Code &Code::operator=(Code &&) noexcept = default;

void Code::knows_files(std::function<bool(std::string_view)> has_file) { parts_->has_file = std::move(has_file); }

void Code::connect(Jumps &jumps) const
{
    Parts &p = *parts_;
    p.drawing.calls = &jumps;
    const std::string where = p.map.places.release == Places().release ? ")" : " in this version)";
    const auto add = [&](const Row &row, int order) {
        if (jumps.add(row.function, {.own = row.own, .next = at<Address>(row.next), .replaces = row.replaces, .order = order}) != Jumps::Answer::yes)
            throw std::runtime_error("Nobody can go around " + p.map.describe_start(row.function) + "."); // look_at_code() has seen that this cannot be
    };
    for (const Row &row : p.moments.rows)
        add(row, -1);
    int order = 0;
    for (const Parts::Loaded &mod : p.mods) {
        for (const Row &row : mod.objects.rows) {
            if (!row.function)
                continue; // AE3_WRAP_IF_THERE, and it is not there
            add(row, order);
            const std::string &name = p.map.find(row.function)->name;
            char address[12];
            std::snprintf(address, sizeof address, "%08X", row.function);
            tell("Mod %s %s %s%s", mod.id.c_str(), row.replaces ? "takes the place of" : "goes around", name.c_str(),
                 name.ends_with(address) ? "" : (" (" + std::string(address) + where).c_str());
        }
        order++;
    }
}

std::optional<Code::Blame> Code::blame(const Fault &fault) const
{
    const auto mod_at = [&](Address place) {
        const auto &mods = parts_->mods;
        const auto found = std::find_if(mods.begin(), mods.end(), [&](const Parts::Loaded &mod) { return mod.has(place); });
        return found == mods.end() ? nullptr : &*found;
    };
    if (const auto *mod = mod_at(fault.place))
        return Blame{mod->id, true};
    // A function that ends with a jump to another one is not on the stack any more: one that goes around another and hands on what it was given, or one that
    // a moment has called. So each call on the stack is also asked whom it went to. That call came to the highest of the mods around that function, and
    // nobody knows how much further.
    const auto first_around = [&](Address function) {
        const auto &mods = parts_->mods;
        const auto found = std::find_if(mods.begin(), mods.end(), [&](const Parts::Loaded &mod) {
            return function && std::any_of(mod.objects.rows.begin(), mod.objects.rows.end(), [&](const Row &row) { return row.function == function; });
        });
        return found == mods.end() ? nullptr : &*found;
    };
    const auto in_moments = [&](Address place) {
        const auto &code = parts_->moments.code;
        return std::any_of(code.begin(), code.end(), [&](const Range &range) { return range.contains(place); });
    };
    for (const Fault::Call &call : fault.stack) {
        const auto *mod = first_around(call.function);
        if (!mod)
            mod = mod_at(in_moments(call.place) ? parts_->called_now() : call.place);
        if (mod)
            return Blame{mod->id, false};
    }
    return {};
}

} // namespace ae3::mods
