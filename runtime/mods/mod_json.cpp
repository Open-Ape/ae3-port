#include "mods/mod_json.h"

#include "mods/json_text.h"
#include "mods/sums.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <set>
#include <stdexcept>
#include <utility>

namespace ae3::mods {
namespace {

constexpr std::size_t most_settings = 100, most_choices = 100, most_others = 100; // of a mod, of a setting, and in `needs` or `not_with`
constexpr std::size_t most_from_disc = 100, most_without = 1000; // paths of files on another disc
constexpr std::size_t longest_name = 80; // characters of a name in the sentences and lines of the port

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_small(char c) { return c >= 'a' && c <= 'z'; }

bool is_word(std::string_view text, std::size_t least, std::size_t most, char sign) // ids and keys: a letter first, then letters, digits and this sign
{
    return text.size() >= least && text.size() <= most && is_small(text[0]) &&
           std::all_of(text.begin(), text.end(), [&](char c) { return is_small(c) || is_digit(c) || c == sign; });
}

bool is_version(std::string_view text)
{
    for (int i = 0; i < 3; i++) {
        const std::size_t digits = std::min(text.size(), static_cast<std::size_t>(std::find_if_not(text.begin(), text.end(), is_digit) - text.begin()));
        if (digits < 1 || digits > 6)
            return false;
        text.remove_prefix(digits);
        if (i < 2) {
            if (!text.starts_with('.'))
                return false;
            text.remove_prefix(1);
        }
    }
    if (text.empty())
        return true;
    const auto letter = [](char c) { return is_digit(c) || is_small(c) || (c >= 'A' && c <= 'Z'); };
    const std::string_view suffix = text.substr(1);
    return text[0] == '-' && !suffix.empty() && suffix.size() <= 32 && letter(suffix.front()) && letter(suffix.back()) &&
           std::all_of(suffix.begin(), suffix.end(), [&](char c) { return letter(c) || c == '.' || c == '-'; });
}

std::string for_the_menu(std::string text)
{
    for (char &c : text)
        if (c == '\n' || c == '\r' || c == '\t')
            c = ' ';
    return in_one_line(text, 160);
}

const std::string &one_line(const JsonText &value)
{
    if (!is_one_line(value.text()))
        value.fail("this has to be one line");
    if (value.text().find_first_not_of(' ') == std::string::npos)
        value.fail("this cannot be empty");
    return value.text();
}

const std::string &version_in(const JsonText &value)
{
    if (!is_version(value.text()))
        value.fail("a version has three numbers of up to six digits, as 1.0.0 or 1.0.0-beta.2");
    return value.text();
}

const std::string &key_in(const JsonText &value)
{
    if (!is_word(value.text(), 1, 40, '_'))
        value.fail("a key has 1 to 40 of a-z, 0-9 and _, a letter first");
    return value.text();
}

double number_in(const JsonText &value)
{
    const std::string text = text_of(value.number());
    const std::size_t point = std::min(text.find('.'), text.size()), sign = text.starts_with('-');
    if (point - sign > 9 || text.size() > point + 7)
        value.fail("a number here has at most nine digits before the point and six behind it");
    return value.number() + 0.0; // -0 becomes 0
}

class Reader {
public:
    explicit Reader(ModJson &to) : to_(to) {}

    void read(const JsonText &all)
    {
        const double format = needed(all, "format").number();
        if (format > 1) { // whatever else is in it: nobody here knows how to read that
            to_.misfit = {Why::newer, "It needs a newer version of the port."};
            return;
        }
        if (format != 1)
            all.find("format")->fail("this has to be 1");
        Mod &mod = to_.mod;
        std::string game;
        // The rest is read although something is wrong, so that the page can say the name of the mod.
        part([&] { mod.id = id_in(needed(all, "id")); });
        part([&] { mod.name = in_one_line(one_line(needed(all, "name")), longest_name); });
        part([&] { mod.version = version_in(needed(all, "version")); });
        part([&] { game = needed(all, "game").text(); });
        part([&] { if (const JsonText *author = all.find("author")) to_.by_open_ape = one_line(*author) == "Open-Ape"; });
        part([&] { if (const JsonText *about = all.find("about")) mod.about = for_the_menu(about->text()); });
        part([&] {
            if (const JsonText *page = all.find("page"); page && !page->text().starts_with("https://"))
                remark(*page, "the address of a page has to begin with https://, so this one is not shown");
        });
        part([&] { discs(all.find("discs")); });
        part([&] { changes(all.find("changes")); });
        part([&] { needs(all.find("needs"), all.find("not_with")); });
        part([&] { settings(all.find("settings")); });
        part([&] { from_disc(all.find("from_disc")); });
        part([&] { words(all.find("words")); });
        unknown(all, {"format", "id", "name", "version", "game", "author", "about", "page", "discs", "changes", "needs", "not_with", "settings", "from_disc",
                      "words"});
        if (!wrong_.empty())
            throw std::runtime_error(wrong_);
        if (game != "ape-escape-3")
            to_.misfit = {Why::broken, "It is for another game."};
        else if (needs_newer_)
            to_.misfit = {Why::newer, "It needs a newer version of the port."};
    }

private:
    template <class Action> void part(Action action)
    {
        try {
            action();
        } catch (const std::runtime_error &problem) {
            if (wrong_.empty())
                wrong_ = problem.what();
        }
    }

    void remark(const JsonText &at, const std::string &what)
    {
        if (to_.remarks.size() < 20)
            to_.remarks.push_back(at.place() + ": " + what);
        else if (to_.remarks.size() == 20)
            to_.remarks.push_back("and more");
    }
    void unknown(const JsonText &object, const std::set<std::string_view> &known)
    {
        for (const auto &[name, value] : object.members())
            if (!known.contains(name))
                remark(value, "format 1 has no entry " + shown(name) + " here");
    }

    static const std::string &id_in(const JsonText &value)
    {
        if (!is_word(value.text(), 2, 40, '-'))
            value.fail("an id has 2 to 40 of a-z, 0-9 and -, a letter first");
        if (!is_id(value.text()))
            value.fail("Windows keeps this name for itself");
        return value.text();
    }
    const std::string &another_id_in(const JsonText &value) const
    {
        if (id_in(value) == to_.mod.id)
            value.fail("this is the mod itself");
        return value.text();
    }

    void discs(const JsonText *list)
    {
        to_.discs = {Disc::us, Disc::eu, Disc::jp};
        if (!list)
            return;
        std::vector<Disc> wanted;
        for (const JsonText &one : list->items()) {
            const auto disc = std::find_if(to_.discs.begin(), to_.discs.end(), [&](Disc d) { return one.text() == word_for(d); });
            if (disc == to_.discs.end())
                one.fail("this has to be us, eu or jp");
            wanted.push_back(*disc);
        }
        if (wanted.empty())
            list->fail("one of us, eu and jp has to stand here at least");
        std::erase_if(to_.discs, [&](Disc d) { return std::find(wanted.begin(), wanted.end(), d) == wanted.end(); });
    }

    void changes(const JsonText *word)
    {
        if (!word)
            return;
        for (const Changes one : {Changes::look, Changes::play, Changes::mode, Changes::progress})
            if (word->text() == word_for(one)) {
                to_.mod.changes = one;
                to_.says_changes = true;
                return;
            }
        word->fail("this has to be look, play, mode or progress");
    }

    void needs(const JsonText *needs, const JsonText *not_with)
    {
        for (const JsonText *list : {needs, not_with})
            if (list && list->items().size() > most_others)
                list->fail("at most 100 mods can stand here");
        if (needs)
            for (const JsonText &one : needs->items()) {
                const JsonText *const from = one.find("from");
                to_.mod.needs.push_back({another_id_in(needed(one, "id")), from ? version_in(*from) : std::string()});
                unknown(one, {"id", "from"});
            }
        if (not_with)
            for (const JsonText &one : not_with->items())
                to_.mod.not_with.push_back(another_id_in(one));
    }

    void settings(const JsonText *list)
    {
        if (!list)
            return;
        if (list->items().size() > most_settings)
            list->fail("a mod has at most 100 settings");
        std::vector<Setting> all;
        for (const JsonText &one : list->items()) {
            Setting setting = read_setting(one);
            if (std::any_of(all.begin(), all.end(), [&](const Setting &other) { return other.key == setting.key; }))
                one.find("key")->fail("there is a setting with this key already");
            all.push_back(std::move(setting));
        }
        to_.mod.settings = std::move(all);
    }

    Setting read_setting(const JsonText &from)
    {
        Setting setting;
        setting.key = key_in(needed(from, "key"));
        const std::string kind = needed(from, "kind").text();
        setting.name = in_one_line(one_line(needed(from, "name")), longest_name);
        if (const JsonText *about = from.find("about"))
            setting.about = for_the_menu(about->text());
        if (const JsonText *disc = from.find("from_disc"))
            setting.from_disc = disc->yes_or_no();
        if (const JsonText *group = from.find("group"))
            setting.group = in_one_line(one_line(*group), longest_name);
        if (kind == "tick") {
            setting.kind = Setting::Kind::tick;
            setting.value = needed(from, "usual").yes_or_no();
            unknown(from, {"key", "kind", "name", "about", "group", "from_disc", "usual"});
        } else if (kind == "number") {
            setting.kind = Setting::Kind::number;
            setting.from = number_in(needed(from, "from"));
            setting.to = number_in(needed(from, "to"));
            if (setting.from >= setting.to)
                from.find("from")->fail("\"from\" has to be smaller than \"to\"");
            setting.step = number_in(needed(from, "step"));
            if (setting.step <= 0)
                from.find("step")->fail("a step has to be larger than 0");
            setting.value = number_in(needed(from, "usual"));
            if (!allows(setting, setting.value))
                from.find("usual")->fail("this has to be a number from " + text_of(setting.from) + " to " + text_of(setting.to));
            unknown(from, {"key", "kind", "name", "about", "group", "from_disc", "from", "to", "step", "usual"});
        } else if (kind == "choice") {
            setting.kind = Setting::Kind::choice;
            choices(needed(from, "choices"), setting);
            setting.value = needed(from, "usual").text();
            if (!allows(setting, setting.value))
                from.find("usual")->fail("this has to be the key of one of the choices");
            unknown(from, {"key", "kind", "name", "about", "group", "from_disc", "choices", "usual"});
        } else {
            from.find("kind")->fail("this has to be tick, number or choice");
        }
        return setting;
    }

    static void choices(const JsonText &list, Setting &setting)
    {
        if (list.items().empty() || list.items().size() > most_choices)
            list.fail("1 to 100 choices have to stand here");
        for (const JsonText &one : list.items()) {
            if (one.items().size() != 2)
                one.fail("a choice is a key and a name, as [\"low\", \"A little\"]");
            const std::string &key = key_in(one.items()[0]);
            setting.choice_names.push_back(in_one_line(one_line(one.items()[1]), longest_name));
            if (std::find(setting.choices.begin(), setting.choices.end(), key) != setting.choices.end())
                one.items()[0].fail("there is a choice with this key already");
            setting.choices.push_back(key);
        }
    }

    void from_disc(const JsonText *from)
    {
        if (!from)
            return;
        if (needed(*from, "disc").text() != word_for(Disc::jp)) { // whatever else is in it: nobody here knows how to read that
            needs_newer_ = true;
            return;
        }
        FromDisc wanted;
        const auto paths = [](const JsonText &list) {
            std::vector<std::string> result;
            for (const JsonText &one : list.items()) {
                if (!is_allowed_path(one.text()))
                    one.fail("this has to be a path as stage/asia_c, with / between its parts, without .. and *, and with at most 200 characters");
                result.push_back(one.text());
            }
            return result;
        };
        const JsonText &files = needed(*from, "files");
        if (files.items().empty() || files.items().size() > most_from_disc)
            files.fail("1 to 100 files or folders have to stand here");
        wanted.files = paths(files);
        if (const JsonText *const without = from->find("without")) {
            if (without->items().size() > most_without)
                without->fail("at most 1,000 files can stand here");
            wanted.without = paths(*without);
        }
        const JsonText &what = needed(*from, "what");
        wanted.what = in_one_line(one_line(what), longest_name);
        if (wanted.what.ends_with('.') && !wanted.what.ends_with("..") && wanted.what.size() > 1) {
            wanted.what.pop_back();
            remark(what, "this has no full stop at its end, because it stands in the middle of a sentence");
        }
        if (const JsonText *const needed_one = from->find("needed"))
            wanted.needed = needed_one->yes_or_no();
        unknown(*from, {"disc", "files", "without", "what", "needed"});
        to_.mod.from_disc = std::move(wanted);
    }

    // The words in other languages are for the launcher. Whatever is wrong with them does not matter here.
    void words(const JsonText *all)
    {
        const auto look_for_texts = [](const JsonText &object, std::initializer_list<const char *> names) {
            for (const char *name : names)
                if (const JsonText *text = object.find(name))
                    text->text();
        };
        try {
            if (all)
                for (const auto &[language, its] : all->members()) {
                    if (language.size() != 2 || !is_small(language[0]) || !is_small(language[1]))
                        its.fail("a language has two small letters");
                    look_for_texts(its, {"name", "about"});
                    if (const JsonText *settings = its.find("settings"))
                        for (const auto &[key, setting] : settings->members()) {
                            look_for_texts(setting, {"name", "about", "group"});
                            if (const JsonText *choices = setting.find("choices"))
                                for (const auto &[choice, name] : choices->members())
                                    name.text();
                        }
                }
        } catch (const std::runtime_error &problem) {
            to_.remarks.push_back(std::string(problem.what()) + ". So the words in other languages are not used");
        }
    }

    ModJson &to_;
    std::string wrong_; // the first thing that is
    bool needs_newer_ = false;
};

} // namespace

ModJson read_mod_json(const std::filesystem::path &folder)
{
    ModJson result;
    result.mod.folder = folder;
    const std::string name = in_one_line(utf8(folder.filename()), longest_name); // Windows lets a folder have marks in its name that turn the letters around
    try {
        std::error_code problem;
        result.is_there = std::filesystem::exists(folder / "mod.json", problem) || problem;
        if (result.is_there) {
            const std::string bytes = read_whole(folder / "mod.json", JsonText::largest);
            result.sum = sha256(bytes);
            Reader(result).read(JsonText::read(bytes));
        } else
            result.misfit = {Why::broken, "There is no mod.json in its folder."};
    } catch (const std::exception &problem) {
        result.misfit = {Why::broken, sentence_about("mod.json", problem.what())};
    }
    if (result.mod.id.empty()) { // that of the folder, so that the player's choices still find it
        result.mod.id = name;
        std::transform(name.begin(), name.end(), result.mod.id.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
        if (!is_id(result.mod.id))
            result.mod.id = name;
    }
    if (result.mod.name.empty())
        result.mod.name = name;
    return result;
}

bool is_id(std::string_view text)
{
    if (!is_word(text, 2, 40, '-') || text == "con" || text == "prn" || text == "aux" || text == "nul")
        return false;
    return text.size() != 4 || !is_digit(text[3]) || (!text.starts_with("com") && !text.starts_with("lpt"));
}

// As on semver.org
bool is_older(std::string_view version, std::string_view than)
{
    const auto parts = [](std::string_view &text) {
        std::vector<std::string_view> result;
        for (bool more = true; more;) {
            const std::size_t end = std::min(text.find('.'), text.size());
            result.push_back(text.substr(0, end));
            more = end < text.size();
            text.remove_prefix(end + more);
        }
        return result;
    };
    const auto compare_numbers = [](std::string_view a, std::string_view b) { // they can have more digits than any kind of number has room for
        a.remove_prefix(std::min(a.find_first_not_of('0'), a.size()));
        b.remove_prefix(std::min(b.find_first_not_of('0'), b.size()));
        return a.size() != b.size() ? (a.size() < b.size() ? -1 : 1) : a.compare(b);
    };
    const auto is_number = [](std::string_view part) { return std::all_of(part.begin(), part.end(), is_digit); };
    const std::size_t dash = std::min(version.find('-'), version.size()), other_dash = std::min(than.find('-'), than.size());
    std::string_view numbers = version.substr(0, dash), other_numbers = than.substr(0, other_dash);
    const auto a = parts(numbers), b = parts(other_numbers);
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); i++)
        if (const int order = compare_numbers(a[i], b[i]))
            return order < 0;
    std::string_view suffix = version.substr(dash), other_suffix = than.substr(other_dash);
    if (suffix.empty() || other_suffix.empty())
        return !suffix.empty() && other_suffix.empty();
    suffix.remove_prefix(1), other_suffix.remove_prefix(1);
    const auto c = parts(suffix), d = parts(other_suffix);
    for (std::size_t i = 0; i < std::min(c.size(), d.size()); i++) {
        const bool number = is_number(c[i]), other_number = is_number(d[i]);
        const int order = number != other_number ? (number ? -1 : 1) : number ? compare_numbers(c[i], d[i]) : c[i].compare(d[i]);
        if (order)
            return order < 0;
    }
    return c.size() < d.size();
}

std::string text_of(double number)
{
    char text[400]; // the longest one has 324 zeros behind the point and 17 digits
    const auto [end, problem] = std::to_chars(text, text + sizeof text, number + 0.0, std::chars_format::fixed);
    return problem == std::errc{} ? std::string(text, end) : std::string();
}

bool allows(const Setting &setting, const std::variant<bool, double, std::string> &value)
{
    if (value.index() != static_cast<std::size_t>(setting.kind))
        return false;
    if (const double *number = std::get_if<double>(&value))
        return *number >= setting.from && *number <= setting.to;
    const std::string *choice = std::get_if<std::string>(&value);
    return !choice || std::find(setting.choices.begin(), setting.choices.end(), *choice) != setting.choices.end();
}

std::string sentence_about(const std::string &file, const std::string &what) { return file + (what.starts_with("line ") ? ", " : ": ") + what + "."; }

const char *name_of(Disc disc) { return disc == Disc::us ? "American" : disc == Disc::eu ? "European" : "Japanese"; }

std::string names_of(const std::vector<Disc> &discs)
{
    std::string result;
    for (const Disc disc : discs)
        result += (result.empty() ? "the " : " and the ") + std::string(name_of(disc));
    return result;
}

} // namespace ae3::mods
