#include "mods/list.h"

#include "mods/json_text.h"
#include "mods/mod_json.h"
#include "mods/sums.h"
#include "program/which_disc.h"

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace ae3::mods {

namespace fs = std::filesystem;

std::optional<Disc> disc_of(std::string_view release)
{
    if (release == american)
        return Disc::us;
    if (release == european)
        return Disc::eu;
    if (release == japanese)
        return Disc::jp;
    return {};
}

const char *word_for(Disc disc) { return disc == Disc::us ? "us" : disc == Disc::eu ? "eu" : "jp"; }
Effect effect_of(Changes changes)
{
    switch (changes) { // recorded, separate saves, guard best times
    case Changes::look:     return {"look",     false, false, false};
    case Changes::play:     return {"play",     true,  false, true};
    case Changes::mode:     return {"mode",     true,  false, false};
    case Changes::progress: return {"progress", true,  true,  false};
    }
    return {};
}

const char *word_for(Why why)
{
    switch (why) {
    case Why::disc: return "disc";
    case Why::needs: return "needs";
    case Why::not_with: return "not_with";
    case Why::newer: return "newer";
    case Why::older: return "older";
    case Why::broken: return "broken";
    case Why::value: return "value";
    case Why::closed: return "closed";
    case Why::asks: return "asks";
    case Why::this_time: return "this_time";
    case Why::other_disc: return "other_disc";
    }
    return "";
}

const char *word_for(DiscState state)
{
    switch (state) {
    case DiscState::own: return "own";
    case DiscState::here: return "here";
    case DiscState::none:
    case DiscState::not_this_time: return "none";
    case DiscState::gone: return "gone";
    case DiscState::wrong: return "wrong";
    }
    return "";
}

static constexpr const char *make_it_again = "Make the image again from your disc.";
static std::string not_found(const SecondDisc &disc) { return disc.why.empty() ? "cannot be found" : "cannot be read, because " + disc.why; }

std::string why_not_there(const SecondDisc &disc)
{
    switch (disc.state) {
    case DiscState::own: return {};
    case DiscState::here:
        return disc.damaged.empty() ? std::string() : "A part of the image of the Japanese disc is damaged. " + std::string(make_it_again);
    case DiscState::none: return "No image of the Japanese disc is chosen.";
    case DiscState::gone: return "The image of the Japanese disc " + not_found(disc) + ".";
    case DiscState::wrong: return "The chosen image of the Japanese disc cannot be used. " + disc.why;
    case DiscState::not_this_time: return "The game goes on from a start that did not have the Japanese disc.";
    }
    return {};
}

std::string what_is_missing(const FromDisc &from)
{
    const std::string why = why_not_there(from.disc);
    if (why.empty())
        return {};
    const bool is_a_part = from.disc.state == DiscState::here;
    const std::size_t end = why.find(". "); // what the player can do stands last
    return why.substr(0, end == why.npos ? why.size() - 1 : end) + (is_a_part ? ", so a part of this is missing: " : ", so this is missing: ") + from.what + "." +
           (end == why.npos ? "" : why.substr(end + 1));
}

SecondDisc look_for_disc(const FromDisc &from, const Wish &wish)
{
    return disc_of(wish.release) == Disc::jp ? SecondDisc{DiscState::own} : wish.second_disc ? wish.second_disc(from) : SecondDisc();
}

static void leave_out_without_disc(List &list)
{
    const auto lacks = [](const SecondDisc &disc) -> std::string { // empty: nothing
        switch (disc.state) {
        case DiscState::own:
        case DiscState::not_this_time: return {};
        case DiscState::here: return disc.damaged.empty() ? std::string() : "a part of the chosen image is damaged. " + std::string(make_it_again);
        case DiscState::none: return "no image of it is chosen.";
        case DiscState::gone: return "its image " + not_found(disc) + ".";
        case DiscState::wrong: return "the chosen image cannot be used. " + disc.why;
        }
        return {};
    };
    const std::vector<Mod> all = list.on;
    for (const Mod &mod : all)
        if (mod.from_disc && mod.from_disc->needed)
            if (const std::string what = lacks(mod.from_disc->disc); !what.empty())
                leave_out(list, mod.id, {Why::other_disc, "It needs the Japanese disc as well, and " + what});
}

double Setting::number() const
{
    if (const bool *tick = std::get_if<bool>(&value))
        return *tick;
    if (const double *number = std::get_if<double>(&value))
        return *number;
    return static_cast<double>(std::find(choices.begin(), choices.end(), std::get<std::string>(value)) - choices.begin());
}

std::string Setting::text() const
{
    if (const bool *tick = std::get_if<bool>(&value))
        return *tick ? "yes" : "no";
    if (const double *number = std::get_if<double>(&value))
        return text_of(*number);
    return std::get<std::string>(value);
}

std::string Setting::json() const
{
    if (kind == Kind::tick)
        return number() != 0 ? "true" : "false";
    return kind == Kind::choice ? in_quotes(text()) : text();
}

const Setting *Mod::setting(std::string_view key) const
{
    const auto found = std::find_if(settings.begin(), settings.end(), [&](const Setting &setting) { return setting.key == key; });
    return found == settings.end() ? nullptr : &*found;
}

void leave_out(List &list, std::string_view id, const Misfit &because)
{
    const auto goes = [&](std::vector<Mod>::iterator mod, const Misfit &why) { // gives the one behind it
        list.left_out.push_back({mod->id, mod->name, why});
        return list.on.erase(mod);
    };
    const auto first = std::find_if(list.on.begin(), list.on.end(), [&](const Mod &mod) { return mod.id == id; });
    if (first == list.on.end())
        return;
    std::size_t next = list.left_out.size();
    goes(first, because);
    for (; next < list.left_out.size(); next++) { // each one that goes can take others with it, and they stand behind it then
        const LeftOut gone = list.left_out[next];
        const Misfit why{Why::needs, "It needs " + gone.name + (gone.because.why == Why::asks ? ", whose program code you have not allowed yet." : ", which is left out.")};
        for (auto mod = list.on.begin(); mod != list.on.end();)
            mod = std::any_of(mod->needs.begin(), mod->needs.end(), [&](const Need &need) { return need.id == gone.id; }) ? goes(mod, why) : mod + 1;
    }
}

static bool go_together(const Mod &a, const Mod &b)
{
    const auto names = [](const Mod &mod, const Mod &other) { return std::find(mod.not_with.begin(), mod.not_with.end(), other.id) != mod.not_with.end(); };
    return !names(a, b) && !names(b, a);
}

void leave_out_the_lower(List &list)
{
    for (std::size_t low = 1; low < list.on.size();) {
        const Mod &mod = list.on[low];
        const auto end = list.on.begin() + static_cast<std::ptrdiff_t>(low);
        const auto high = std::find_if(list.on.begin(), end, [&](const Mod &other) { return !go_together(other, mod); });
        if (high == end) {
            low++;
            continue;
        }
        leave_out(list, std::string(mod.id), {Why::not_with, "It does not work together with " + high->name + ", which is higher in the list."});
        low = 1; // others can be gone with it, also higher ones
    }
}

bool changes_the_game(const List &list)
{
    return std::any_of(list.on.begin(), list.on.end(), [](const Mod &mod) { return effect_of(mod.changes).recorded; });
}

bool saves_apart(const List &list)
{
    if (list.recorded_apart)
        return *list.recorded_apart || std::any_of(list.on.begin(), list.on.end(), [](const Mod &mod) { return effect_of(mod.changes).saves_apart; });
    return std::any_of(list.on.begin(), list.on.end(), [](const Mod &mod) { return mod.saves_apart; });
}

namespace {

// ---- What the player has chosen: list.json

struct Entry { // of one mod
    std::string id;
    bool on = false, saves_apart = false;
    JsonText settings; // an object, or nothing
};
Entry read_entry(const JsonText &one)
{
    Entry entry;
    if (const auto *id = one.find("id"))
        entry.id = id->text();
    if (const auto *settings = one.find("settings"); settings && settings->kind() != JsonText::Kind::nothing) {
        settings->members();
        entry.settings = *settings;
    }
    return entry;
}

struct PlayersList {
    std::vector<Entry> entries;
    std::string problem;
    std::vector<std::string> remarks;
};

// Empty: the player has never chosen any. A list that is missing for a moment only must not look like that, or this start would go without his mods and with
// other saves: a new one is written as list.json.new first, and some programs remove the old one before they give it the name.
std::optional<JsonText> read_choices(const fs::path &file)
{
    std::error_code problem;
    const auto is_there = [&](const fs::path &one) { return fs::exists(one, problem) || problem; };
    fs::path fresh = file;
    fresh += ".new";
    if (file.empty() || (!is_there(file) && !is_there(fresh) && !is_there(file)))
        return {};
    try {
        return JsonText::read_file(file); // waits for one that is missing
    } catch (const std::exception &) {
        if (is_there(file))
            throw;
        return {}; // somebody has begun his first list and never finished it
    }
}

PlayersList read_players_list(const fs::path &file)
{
    PlayersList list;
    const auto remark = [&](const JsonText &at, const std::string &what) {
        if (list.remarks.size() < 20)
            list.remarks.push_back("list.json, " + at.place() + ": " + what);
    };
    const auto look_for_unknown_ones = [&](const JsonText &object, const std::set<std::string_view> &known) {
        for (const auto &[name, value] : object.members())
            if (!known.contains(name))
                remark(value, "format 1 has no entry " + shown(name) + " here");
    };
    constexpr const char *cannot = "The list of mods cannot be read, so no mod runs. ";
    try {
        const std::optional<JsonText> all = read_choices(file);
        if (!all)
            return list;
        const JsonText *const format = all->find("format"), *const mods = all->find("mods");
        if (!format)
            all->fail("\"format\" is missing");
        if (format->number() > 1) { // whatever else is in it: nobody here knows how to read that
            list.problem = std::string(cannot) + "list.json is for a newer version of the port.";
            return list;
        }
        if (format->number() != 1)
            format->fail("this has to be 1");
        if (!mods)
            all->fail("\"mods\" is missing");
        look_for_unknown_ones(*all, {"format", "mods"});
        std::set<std::string> ids;
        for (const JsonText &one : mods->items()) {
            const JsonText *const on = one.find("on"), *const apart = one.find("saves_apart");
            Entry entry = read_entry(one);
            entry.on = on && on->yes_or_no();
            entry.saves_apart = apart && apart->yes_or_no();
            look_for_unknown_ones(one, {"id", "on", "saves_apart", "settings"});
            // The id of a mod whose mod.json cannot be read is the name of its folder, so it can be almost anything, but never more than one line.
            if (entry.id.empty() || !is_one_line(entry.id)) {
                remark(one, "this entry has no id, so nobody knows which mod it means");
                continue;
            }
            if (!ids.insert(entry.id).second)
                remark(*one.find("id"), shown(entry.id) + " stands higher in the list already, and that one counts");
            else
                list.entries.push_back(std::move(entry));
        }
    } catch (const std::exception &problem) {
        list.entries.clear();
        list.problem = cannot + sentence_about("list.json", problem.what());
    }
    return list;
}

// ---- One mod

struct Found : Candidate { // and what only this file has to know about it
    bool is_a_mod = false, says_changes = false; // it has a mod.json, and that says what the mod changes
    bool by_open_ape = false;
    const CodeFiles *shipped = nullptr;
    std::string mod_json_sum;
};

Found found_in(const fs::path &folder)
{
    ModJson json = read_mod_json(folder);
    Found result;
    result.mod = std::move(json.mod);
    result.misfit = std::move(json.misfit);
    result.is_a_mod = json.is_there;
    result.says_changes = json.says_changes;
    result.by_open_ape = json.by_open_ape;
    result.mod.discs = std::move(json.discs);
    result.mod_json_sum = std::move(json.sum);
    for (const std::string &remark : json.remarks)
        result.remarks.push_back("mod.json, " + remark);
    return result;
}

// What lies in its folder, and the sums over it
void look_closely(Found &one, const Wish &wish, std::optional<Disc> disc, KnownSums &known)
{
    Mod &mod = one.mod;
    std::vector<FileInMod> files;
    try {
        files = files_in(mod.folder);
    } catch (const std::exception &problem) { // this comes before whatever is wrong with mod.json
        one.misfit = {Why::broken, problem.what()};
        return;
    }
    if (one.shipped) // what an older release has left in its folder, or somebody has unpacked over it, is not its code
        std::erase_if(files, [&](const FileInMod &file) {
            const bool is_strange = file.is_code() && !one.shipped->contains(file.path);
            if (is_strange && one.remarks.size() < 40)
                one.remarks.push_back(shown(file.path) + " did not come with the port, so it is passed over");
            return is_strange;
        });
    const std::string of_this_version = "code/" + small_letters(wish.release) + "/";
    bool is_for_later = false, has_own_folder = false;
    std::vector<fs::path> for_all_versions;
    std::set<std::string> nobody_knows;
    for (const FileInMod &file : files) {
        const std::string top = file.path.substr(0, file.path.find('/')), path = small_letters(file.path);
        const auto in = [&](const char *name) { return file.is_in(name); };
        if (in("files") || in("files.us") || in("files.eu") || in("files.jp") || in("files.uk") || in("files.fr") || in("files.de") || in("files.es") ||
            in("files.it"))
            mod.has_files = true;
        else if (in("textures"))
            mod.has_textures = true;
        else if (in("values.json"))
            mod.has_values = true;
        else if (in("source"))
            mod.has_source = true;
        else if (in("texts") || in("scripts"))
            is_for_later = true, mod.has_scripts |= in("scripts");
        else if (in("code")) {
            const bool is_here = !wish.release.empty() && path.starts_with(of_this_version);
            has_own_folder |= is_here;
            if (path.ends_with(".o") && path.find('/', is_here ? of_this_version.size() : 5) == path.npos)
                (is_here ? mod.objects : for_all_versions)
                    .push_back(mod.folder / fs::path(std::u8string(file.path.begin(), file.path.end())).make_preferred());
        } else if (!in("mod.json") && !in("picture.png") && !in("readme.txt") && !in("license.txt") && !in("credits") && !in("data") &&
                   nobody_knows.insert(top).second && nobody_knows.size() <= 20)
            one.remarks.push_back("the port does not know what " + shown(top) + " in its folder is for");
    }
    if (!has_own_folder)
        mod.objects = std::move(for_all_versions);
    if (!one.misfit && is_for_later)
        one.misfit = {Why::newer, "It needs a newer version of the port."};
    if (!one.misfit && disc && std::find(mod.discs.begin(), mod.discs.end(), *disc) == mod.discs.end())
        one.misfit = {Why::disc, "It is for " + names_of(mod.discs) + " disc, and yours is " + name_of(*disc) + "."};
    try {
        Sums sums = sums_of(mod.folder, files, known);
        mod.sum = sums.all, mod.code_sum = sums.code;
        if (mod.has_values) {
            if (!one.misfit && one.mod_json_sum != sums.mod_json)
                one.misfit = {Why::broken, "Its mod.json changed while it was being checked. Start the game again."};
            mod.values_sum = std::move(sums.values_json);
        }
        if (one.shipped && *one.shipped != sums.files && !one.misfit)
            one.misfit = {Why::broken, "Its program code is not the one that came with the port. Unpack the port once more, with all its files."};
        if (!sums.files.empty())
            mod.code_files = std::make_shared<const CodeFiles>(std::move(sums.files));
    } catch (const std::exception &problem) {
        if (!one.misfit)
            one.misfit = {Why::broken, problem.what()};
    }
    const bool does_more = mod.has_files || mod.has_values || mod.from_disc || std::any_of(files.begin(), files.end(), [](const FileInMod &file) { return file.is_code(); });
    if (!one.says_changes)
        mod.changes = mod.has_textures && !does_more ? Changes::look : Changes::play;
    else if (does_more && mod.changes == Changes::look)
        mod.changes = Changes::play;
}

std::optional<decltype(Setting::value)> value_in(const JsonText &from)
{
    switch (from.kind()) {
    case JsonText::Kind::yes_or_no: return from.yes_or_no();
    case JsonText::Kind::number: return from.number() + 0.0; // -0 becomes 0
    case JsonText::Kind::text: return from.text();
    default: return {};
    }
}

void take_choices(Found &one, const Entry &entry)
{
    one.mod.saves_apart = entry.saves_apart;
    if (one.misfit || entry.settings.kind() == JsonText::Kind::nothing)
        return;
    const auto remark = [&](const JsonText &at, const std::string &what) {
        if (one.remarks.size() < 40)
            one.remarks.push_back("list.json, " + at.place() + ": " + what);
    };
    for (Setting &setting : one.mod.settings)
        if (const JsonText *const chosen = entry.settings.find(setting.key)) {
            if (auto value = value_in(*chosen); value && allows(setting, *value))
                setting.value = std::move(*value);
            else
                remark(*chosen, setting.key + " cannot have this value, so it keeps the usual one, " + setting.text());
        }
    for (const auto &[key, value] : entry.settings.members())
        if (!one.mod.setting(key))
            remark(value, "this mod has no setting " + shown(key));
}

// ---- All of them

std::vector<fs::path> folders_in(const fs::path &folder)
{
    std::vector<fs::path> result;
    std::error_code problem;
    for (fs::directory_iterator at(folder, problem), end; !problem && at != end; at.increment(problem)) {
        std::error_code ignored;
        if (at->is_directory(ignored) && !at->path().filename().native().starts_with(L'.'))
            result.push_back(at->path());
    }
    std::sort(result.begin(), result.end());
    return result;
}

// A missing manifest can also mean an incomplete installation. Only listed mods can run code without the player's permission.
using ShippedMods = std::map<std::string, CodeFiles>;
ShippedMods mods_of_the_release(const fs::path &manifest, std::vector<std::string> &remarks)
{
    std::error_code problem;
    if (!fs::exists(manifest, problem) && !problem)
        return {};
    ShippedMods result;
    try {
        const JsonText all = JsonText::read_file(manifest, std::size_t{16} << 20);
        if (const JsonText *files = all.find("files"))
            for (const JsonText &file : files->items())
                if (const JsonText *path = file.find("path"); path && path->text().starts_with("mods/"))
                    if (const auto end = path->text().find('/', 5); end != std::string::npos) {
                        auto &code = result[small_letters(path->text().substr(5, end - 5))];
                        const FileInMod part{path->text().substr(end + 1)};
                        if (part.is_code()) {
                            const auto *size = file.find("size"), *sum = file.find("sha256");
                            if (!size || !sum || !code.emplace(part.path, std::pair(size->whole_number(), sum->text())).second)
                                file.fail("missing or repeated information about a file with code");
                        }
                    }
    } catch (const std::exception &wrong) { // nobody knows whose they are, so the player is asked about each
        remarks.push_back(sentence_about("manifest.json beside the program", wrong.what()) + " So no mod counts as one of the port's own.");
        result.clear();
    }
    return result;
}

} // namespace

Misfit not_allowed(const Candidate &one)
{
    return {Why::asks,
            one.allowed_code.empty() ? "It has program code that you have not allowed yet." : "Its program code has changed since you allowed it."};
}

Candidates find_candidates(const Wish &wish, const std::function<bool(const Candidate &)> &closely)
{
    Candidates result;
    result.disc = disc_of(wish.release);
    if (!wish.on && wish.single.empty())
        return result;

    // Whoever comes first has the id. A mod of the port comes before one of the player, and --mod before both.
    std::vector<Found> found;
    if (!wish.single.empty()) {
        found.push_back(found_in(wish.single));
        found[0].is_single = found[0].on = true;
    }
    // Whoever starts the port without the launcher has his settings beside the program, and then both are the same folder.
    std::error_code ignored;
    const bool is_one_folder = fs::equivalent(wish.players, wish.ours, ignored);
    const std::vector<fs::path> ours = folders_in(wish.ours);
    const auto listed = ours.empty() ? ShippedMods{} : mods_of_the_release(wish.ours.parent_path() / "manifest.json", result.remarks);
    std::vector<fs::path> players = is_one_folder ? std::vector<fs::path>() : folders_in(wish.players);
    for (const fs::path &folder : ours) {
        if (const auto entry = listed.find(small_letters(utf8(folder.filename()))); entry != listed.end()) {
            found.push_back(found_in(folder));
            found.back().mod.is_ours = true;
            found.back().shipped = &entry->second;
        } else {
            players.push_back(folder); // somebody has put it there
        }
    }
    for (const fs::path &folder : players) {
        Found one = found_in(folder);
        // A release unpacked over another leaves old mods beside the program. The author can never give permission to run one.
        if (!listed.empty() && folder.parent_path() == wish.ours && one.by_open_ape) {
            if (folder != wish.single)
                result.remarks.push_back(utf8(folder.filename()) + " is left over from an older release, so it is ignored.");
            continue;
        }
        found.push_back(std::move(one));
    }

    std::map<std::string, std::size_t> by_id;
    std::set<std::size_t> gone, second; // `second`: another one has its id
    for (const bool has_its_name : {true, false}) // a mod in a folder with another name must not take the id of one that is right
        for (std::size_t i = 0; i < found.size(); i++) {
            Found &one = found[i];
            if ((one.is_single || small_letters(utf8(one.mod.folder.filename())) == small_letters(one.mod.id)) != has_its_name)
                continue;
            const auto [first, is_new] = by_id.emplace(one.mod.id, i);
            if (!has_its_name && !one.misfit)
                one.misfit = {Why::broken, "Its folder has to have the name of its id, " + one.mod.id + "."};
            if (is_new)
                continue;
            if (!one.misfit)
                one.misfit = {Why::broken,
                              found[first->second].mod.is_ours ? "The port has a mod with this id already." : "There is another mod with this id already."};
            second.insert(i);
            if (found[first->second].is_single)
                gone.insert(i);
        }

    // The player's list first. A removed mod stays in that file only, in case the player puts it back.
    const PlayersList list = wish.on ? read_players_list(wish.players.empty() ? fs::path() : wish.players / "list.json") : PlayersList();
    result.problem = list.problem;
    for (const std::string &remark : list.remarks)
        result.remarks.push_back(remark);
    std::vector<Found> all;
    std::set<std::size_t> placed;
    if (!wish.single.empty())
        all.push_back(found[0]), placed.insert(0);
    for (const Entry &entry : list.entries) {
        const auto its = by_id.find(entry.id);
        if (its == by_id.end())
            continue; // the folder is gone. The player's choices wait for it, even if it was on.
        if (found[its->second].is_single) {
            take_choices(all[0], entry);
        } else {
            all.push_back(found[its->second]);
            placed.insert(its->second);
            all.back().on = entry.on;
            take_choices(all.back(), entry);
        }
    }
    // For a fresh start the port brings a list with everything off. In a separate player folder it supplies only the order, never choices or permissions.
    if (!is_one_folder && !ours.empty())
        for (const Entry &entry : read_players_list(wish.ours / "list.json").entries) {
            const auto its = by_id.find(entry.id);
            if (its != by_id.end() && found[its->second].mod.is_ours && placed.insert(its->second).second)
                all.push_back(found[its->second]);
        }
    std::vector<std::size_t> rest;
    for (std::size_t i = 0; i < found.size(); i++)
        if (!placed.contains(i) && !gone.contains(i))
            rest.push_back(i);
    std::sort(rest.begin(), rest.end(), [&](std::size_t a, std::size_t b) {
        return std::pair(std::string_view(found[a].mod.id), second.contains(a)) < std::pair(std::string_view(found[b].mod.id), second.contains(b));
    });
    for (const std::size_t i : rest)
        all.push_back(std::move(found[i]));
    for (const std::string &id : wish.without)
        if (id != "-" && std::none_of(all.begin(), all.end(), [&](const Found &one) { return one.mod.id == id; })) // "-": nobody, and that is meant
            result.remarks.push_back("this start is to go without " + shown(id) + ", and there is no such mod");

    std::optional<KnownSums> known;
    for (Found &one : all) {
        if (one.on && !wish.allows(one.mod))
            one.misfit = {Why::this_time, "It is left out in this start."}; // and nobody looks into its files
        else if (one.is_a_mod && closely(one)) { // whatever lies in another folder is nobody's business, and could be a whole disk
            if (!known)
                known.emplace(wish.players.empty() ? fs::path() : wish.players / "sums.txt");
            look_closely(one, wish, result.disc, *known);
            if (const auto permission = wish.allowed_code.find(one.mod.id); permission != wish.allowed_code.end())
                one.allowed_code = permission->second;
        }
        one.mod.saves_apart |= effect_of(one.mod.changes).saves_apart;
        result.all.push_back(std::move(one));
    }
    return result;
}

bool Wish::allows(const Mod &mod) const
{
    return (on || mod.folder == single) && std::find(without.begin(), without.end(), mod.id) == without.end();
}

Wish Wish::choices() const
{
    Wish all = *this;
    all.on = true;
    all.without.clear();
    return all;
}

void finish_choice(List &list, const CheckMod &look)
{
    const std::vector<Mod> all = list.on;
    for (const Mod &mod : all) {
        const auto selected = std::find_if(list.on.begin(), list.on.end(), [&](const Mod &other) { return other.id == mod.id; });
        if (selected == list.on.end())
            continue; // it needs one that has just been left out
        if (const auto misfit = look(*selected)) // keep checked numbers on the mod that will run
            leave_out(list, mod.id, *misfit);
    }
    leave_out_the_lower(list);
}

// The disc of each mod that would run without it too. Its remarks go into the log with those of the mod.
static void look_for_discs(List &list, const Wish &wish)
{
    for (Mod &mod : list.on)
        if (mod.from_disc) {
            mod.from_disc->disc = look_for_disc(*mod.from_disc, wish);
            for (const std::string &remark : mod.from_disc->disc.remarks)
                list.remarks.push_back("Mod " + mod.id + ": " + remark);
        }
}

Candidates inspect_all(const Wish &wish)
{
    Candidates result = find_candidates(wish.choices(), [](const Candidate &) { return true; });
    for (auto &one : result.all)
        if (auto &from = one.mod.from_disc; from) {
            from->disc = look_for_disc(*from, wish);
            one.remarks.insert(one.remarks.end(), from->disc.remarks.begin(), from->disc.remarks.end());
        }
    return result;
}

void update_menu(Candidates &page, const Wish &wish, const List *running)
{
    // Changes can move a mod in list.json. Keep the displayed order and reuse the sums and disc checks.
    for (auto &one : page.all)
        if (one.misfit && (one.misfit->why == Why::needs || one.misfit->why == Why::not_with || one.misfit->why == Why::other_disc))
            one.misfit.reset();
    Candidates next = page;
    std::map<std::string, std::size_t> priority;
    if (!wish.players.empty())
        for (const auto &entry : read_players_list(wish.players / "list.json").entries)
            priority.emplace(entry.id, priority.size());
    const auto rank = [&](const Candidate &one) {
        const auto place = priority.find(one.mod.id);
        return one.is_single ? 0u : 1 + (place == priority.end() ? priority.size() : place->second);
    };
    std::stable_sort(next.all.begin(), next.all.end(), [&](const auto &a, const auto &b) { return rank(a) < rank(b); });
    const auto check = [&](const Mod &mod) -> std::optional<Misfit> {
        // The game's memory has changed. Only use checks that needed the original image.
        if (running)
            for (const auto &out : running->left_out)
                if (out.id == mod.id && (out.because.why == Why::value || out.because.why == Why::closed || out.because.why == Why::older || out.because.why == Why::broken))
                    return out.because;
        return {};
    };
    const List list = decide(next, {.game = check});
    for (auto &one : page.all)
        if (one.on && !one.misfit && one.is_allowed())
            for (const auto &out : list.left_out)
                if (out.id == one.mod.id)
                    one.misfit = out.because;
}

Candidates for_the_menu(const Wish &wish, const List *running)
{
    Candidates result = inspect_all(wish);
    update_menu(result, wish, running);
    // The order on this page never changes priority in the player's list.
    std::map<std::string, std::size_t> order;
    if (!wish.ours.empty())
        for (const auto &entry : read_players_list(wish.ours / "list.json").entries)
            order.emplace(entry.id, order.size());
    const auto place = [&](const Candidate &one) {
        const auto i = order.find(one.mod.id);
        return !one.mod.is_ours ? order.size() + 1 : i == order.end() ? order.size() : i->second;
    };
    std::stable_sort(result.all.begin(), result.all.end(), [&](const Candidate &a, const Candidate &b) { return place(a) < place(b); });
    return result;
}

List decide(const Candidates &candidates, const Checks &checks)
{
    const auto &[check, also, at_start, advice] = checks;
    List list;
    list.disc = candidates.disc;
    list.problem = candidates.problem;
    for (const std::string &remark : candidates.remarks)
        list.remarks.push_back("Mods: " + remark);
    const auto wanted = [&](const Candidate &one) { return one.on || &one == also; };
    std::map<std::string_view, const Candidate *> by_id; // the first one with an id has it
    std::map<const Candidate *, Misfit> out;
    for (const Candidate &one : candidates.all) {
        if (!one.mod.folder.empty())
            by_id.emplace(one.mod.id, &one);
        if (wanted(one) && one.misfit)
            out.emplace(&one, *one.misfit);
        else if (wanted(one) && !advice && &one != also && !one.is_allowed())
            out.emplace(&one, not_allowed(one));
    }
    const auto lacks = [&](const Mod &mod) -> std::string { // empty: nothing
        for (const Need &need : mod.needs) {
            const auto found = by_id.find(need.id);
            if (found == by_id.end())
                return need.id + (need.from.empty() ? "" : " " + need.from) + ", which is not here.";
            const Candidate &other = *found->second;
            if (!wanted(other))
                return other.mod.name + ", which is switched off.";
            if (!need.from.empty() && !other.mod.version.empty() && is_older(other.mod.version, need.from))
                return other.mod.name + " " + need.from + ", and version " + other.mod.version + " is here.";
            if (const auto why = out.find(&other); why != out.end())
                return other.mod.name + (why->second.why == Why::asks ? ", whose program code you have not allowed yet." : ", which is left out.");
        }
        return {};
    };
    for (bool again = true; again;) { // one that is left out can take others with it
        again = false;
        for (const Candidate &one : candidates.all)
            if (wanted(one) && !out.contains(&one))
                if (const std::string what = lacks(one.mod); !what.empty()) {
                    out.emplace(&one, Misfit{Why::needs, "It needs " + what});
                    again = true;
                }
    }
    for (const Candidate &one : candidates.all) {
        if (!wanted(one))
            continue;
        if (const auto why = out.find(&one); why != out.end()) {
            list.left_out.push_back({one.mod.id, one.mod.name, why->second});
            if (why->second.why == Why::asks)
                list.remarks.push_back("Mod code: [allowed code] " + one.mod.id + " = " + one.mod.code_sum);
        } else
            list.on.push_back(one.mod);
        for (const std::string &remark : one.remarks)
            list.remarks.push_back("Mod " + one.mod.id + ": " + remark);
    }
    if (at_start)
        look_for_discs(list, *at_start);
    if (at_start || check)
        leave_out_without_disc(list);
    if (check)
        finish_choice(list, check);
    return list;
}

List read_list(const Wish &wish)
{
    return decide(find_candidates(wish, [](const Candidate &one) { return one.on; }), {.at_start = &wish});
}

// ---- Going on from an earlier start

namespace {

struct Recorded {
    std::string id, version, sum;
    std::map<std::string, decltype(Setting::value)> settings;
    std::optional<std::vector<std::size_t>> jp;
};

std::vector<Recorded> read_recorded(std::string_view text)
{
    std::vector<Recorded> result;
    if (text.empty())
        return result;
    const auto all = JsonText::read(text);
    std::set<std::string> ids;
    for (const auto &one : all.items()) {
        const auto entry = read_entry(one);
        const auto *version = one.find("version"), *sum = one.find("sum");
        if (!is_id(entry.id) || !ids.insert(entry.id).second || !version || !sum || sum->text().empty())
            one.fail("no mod stands there");
        auto &mod = result.emplace_back();
        mod.id = entry.id, mod.version = version->text(), mod.sum = sum->text();
        if (entry.settings.kind() != JsonText::Kind::nothing)
            for (const auto &[key, choice] : entry.settings.members())
                mod.settings[key] = value_in(choice).value();
        if (const auto *jp = one.find("jp")) {
            auto &missing = mod.jp.emplace();
            for (const auto &item : jp->items()) {
                const auto index = item.whole_number();
                if (index <= 0 || (!missing.empty() && static_cast<std::size_t>(index) <= missing.back() + 1))
                    item.fail("the numbers of the missing paths have to go up from 1");
                missing.push_back(static_cast<std::size_t>(index - 1));
            }
        }
    }
    return result;
}

} // namespace

List read_list_again(const Wish &wish, std::string_view recorded, std::string &why_not)
{
    why_not.clear();
    const auto refuse = [&](const std::string &why) { // the first reason counts
        if (why_not.empty())
            why_not = "You cannot go on from that place" + why;
    };
    std::vector<Recorded> then;
    try {
        then = read_recorded(recorded);
    } catch (const std::exception &) {
        refuse(", because nobody can read which mods it had.");
        return {};
    }
    const auto place_of = [&](const std::string &id) { return std::find_if(then.begin(), then.end(), [&](const Recorded &one) { return one.id == id; }); };
    Candidates candidates = find_candidates(wish.choices(), [&](const Candidate &one) { return one.on || place_of(one.mod.id) != then.end(); });
    candidates.problem.clear(); // "so no mod runs" is true for today's list only
    std::vector<Candidate> theirs(then.size()); // in the order of that time
    for (Candidate &one : candidates.all) {
        const auto its = place_of(one.mod.id);
        const bool may_run = wish.allows(one.mod);
        if (its == then.end()) {
            one.on = one.on && may_run && !effect_of(one.mod.changes).recorded; // whatever else is on today counts from the next start
            continue;
        }
        Candidate &its_place = theirs[static_cast<std::size_t>(its - then.begin())];
        if (!its_place.mod.id.empty())
            continue; // another one has this id
        if (one.mod.folder.empty() || !may_run || !one.is_allowed())
            refuse(" without " + one.mod.name + ".");
        else if (one.misfit || one.mod.version != its->version || one.mod.sum != its->sum)
            refuse(", because " + one.mod.name + " is not the same any more.");
        bool knows_settings = one.mod.settings.size() == its->settings.size();
        for (Setting &setting : one.mod.settings) {
            const auto saved = its->settings.find(setting.key);
            if (saved == its->settings.end() || !allows(setting, saved->second))
                knows_settings = false;
            else
                setting.value = saved->second;
        }
        if (!knows_settings)
            refuse(", because nobody can read the settings that " + one.mod.name + " had.");
        one.on = true;
        its_place = one;
    }
    for (std::size_t i = 0; i < then.size(); i++)
        if (theirs[i].mod.id.empty())
            refuse(" without " + then[i].id + ".");
    if (!why_not.empty())
        return {};
    // They take the places that they have in today's list, but in their own order. The others have to go together with them.
    std::size_t next = 0;
    for (Candidate &one : candidates.all) {
        if (!one.on)
            continue;
        if (place_of(one.mod.id) != then.end()) {
            one = theirs[next++];
            continue;
        }
        for (const Candidate &other : theirs)
            if (!one.misfit && !go_together(one.mod, other.mod))
                one.misfit = {Why::not_with, "It does not work together with " + other.mod.name + "."};
    }
    List list = decide(candidates); // the recording supplies its own disc choices below
    for (const LeftOut &one : list.left_out)
        if (place_of(one.id) != then.end())
            refuse(" without " + one.name + ". " + one.because.sentence);
    if (!why_not.empty())
        return {};
    // Files from the Japanese disc that are missing now are no other mod, also if it needs them: for_the_recording() differs then, and whoever asks for this list
    // sees that. A start that did not have them goes without them once more, and then nobody looks for the disc.
    for (Mod &mod : list.on)
        if (mod.from_disc) {
            const auto its = place_of(mod.id);
            auto &disc = mod.from_disc->disc;
            if (list.disc == Disc::jp)
                disc = {DiscState::own};
            else if (its == then.end() || !its->jp)
                disc = {DiscState::not_this_time};
            else {
                disc = look_for_disc(*mod.from_disc, wish);
                const auto &missing = *its->jp;
                if (disc.state == DiscState::here && (missing.empty() || missing.back() < mod.from_disc->files.size()) &&
                    std::includes(missing.begin(), missing.end(), disc.damaged.begin(), disc.damaged.end()))
                    disc.damaged = missing;
            }
        }
    return list;
}

// ---- What others get to read

std::vector<std::string> lines_for_the_log(const List &list, const fs::path &cards)
{
    std::vector<std::string> lines;
    if (!list.problem.empty())
        lines.push_back("Mods: " + list.problem);
    if (!list.on.empty() || !list.left_out.empty()) {
        const fs::path folder = cards.has_filename() ? cards.filename() : cards.parent_path().filename(); // there can be a slash at the end
        lines.push_back("Mods: " + std::to_string(list.on.size()) + " on, " + std::to_string(list.left_out.size()) + " left out, interface " +
                        std::to_string(interface_number) + (cards.empty() ? ", no memory card" : ", saves in \"" + utf8(folder) + "\""));
    }
    for (std::size_t i = 0; i < list.on.size(); i++) {
        const Mod &mod = list.on[i];
        lines.push_back("Mod " + std::to_string(i + 1) + ": " + mod.id + " " + mod.version + ", " + word_for(mod.changes) + ", " + mod.sum);
    }
    for (const Mod &mod : list.on)
        for (const Setting &setting : mod.settings)
            lines.push_back("Mod setting: " + mod.id + "." + setting.key + " = " + setting.text());
    for (const LeftOut &one : list.left_out)
        lines.push_back("Mod left out: " + one.id + ": " + one.because.sentence);
    lines.insert(lines.end(), list.remarks.begin(), list.remarks.end());
    return lines;
}

SameMods compare_recorded(std::string_view one, std::string_view other)
{
    if (one == other)
        return SameMods::yes;
    try {
        const std::vector<Recorded> a = read_recorded(one), b = read_recorded(other);
        const auto same = [&](const auto &are) { return std::equal(a.begin(), a.end(), b.begin(), b.end(), are); };
        if (!same([](const Recorded &x, const Recorded &y) { return x.id == y.id && x.version == y.version && x.sum == y.sum && x.settings == y.settings; }))
            return SameMods::no;
        return same([](const Recorded &x, const Recorded &y) { return x.jp == y.jp; }) ? SameMods::yes : SameMods::but_for_the_disc;
    } catch (const std::exception &) {
        return SameMods::no;
    }
}

std::string why_the_disc_differs(const List &list, std::string_view recorded)
{
    const auto then = read_recorded(recorded);
    if (std::none_of(then.begin(), then.end(), [](const auto &one) { return one.jp.has_value(); }))
        return "They were recorded without the files that a mod takes from the Japanese disc, and this start has them.";
    for (const Mod &mod : list.on)
        if (mod.from_disc && mod.from_disc->disc.state != DiscState::here)
            if (const std::string why = why_not_there(mod.from_disc->disc); !why.empty())
                return "They were recorded with files from the Japanese disc. " + why;
    return "They were recorded with another image of the Japanese disc: a part of one of the two is damaged.";
}

std::string for_the_recording(const List &list)
{
    std::string line;
    for (const Mod &mod : list.on) {
        if (!effect_of(mod.changes).recorded)
            continue;
        line += (line.empty() ? "[" : ",") + std::string(R"({"id":)") + in_quotes(mod.id) + R"(,"version":)" + in_quotes(mod.version) + R"(,"sum":)" + in_quotes(mod.sum);
        if (mod.from_disc && mod.from_disc->disc.state == DiscState::here) {
            line += R"(,"jp":[)";
            for (const auto index : mod.from_disc->disc.damaged)
                line += (line.back() == '[' ? "" : ",") + std::to_string(index + 1);
            line += ']';
        }
        if (!mod.settings.empty()) {
            std::map<std::string, std::string> settings; // always in key order
            for (const auto &setting : mod.settings)
                settings[setting.key] = setting.json();
            line += R"(,"settings":{)";
            for (const auto &[key, value] : settings)
                line += (line.back() == '{' ? "" : ",") + in_quotes(key) + ":" + value;
            line += '}';
        }
        line += '}';
    }
    return line.empty() ? line : line + "]";
}

} // namespace ae3::mods
