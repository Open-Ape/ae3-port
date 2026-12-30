#include "options.h"

#include "mods/json_text.h"
#include "mods/cards.h"
#include "platform/setting_words.h"
#include "platform/controllers_list.h"
#include "question.h"
#include "version.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace ae3 {
namespace {

namespace fs = std::filesystem;

constexpr const char *usage =
    "ae3-port [--settings <file>] reads ae3-port.ini beside the program and starts the game. Instead of what stands there:\n"
    "  --disc <image of the disc>   --image <folder with game.elf and game.json, or with such a folder for each release of the game>\n"
    "  --patches <folder with corrected functions for one release of the game: release.txt in it says which, the American one without it>\n"
    "  --regional off   Use the main disc's own dialogue, voices, monkey texts, costumes and films this time.\n"
    "  --jp-disc <image of the Japanese disc, for the mods that take something from there>\n"
    "  --cards <folder for memory cards>   --date \"2026-12-22 19:30:00\"   --log <file>\n"
    "  --card <a part of the name of the graphics card that draws>\n"
    "  --again <the folder of an earlier start in logs: goes through it once more and then on>\n"
    "  --mods off | <folder with mods and with the list.json that says which are on>   --without <ids of mods that are left out this time, with commas>\n"
    "  --version   --help   --write-settings <file: the usual settings, with explanations>\n"
    "  --settings-list json   Names, choices and usual values for the menu and launcher\n"
    "  --controllers json     Connected controllers and their buttons, until input closes\n"
    "For makers of mods:\n"
    "  --mod <folder of a mod: it is on, above all others, and nobody is asked>   --check-mods json | text <says whether the mods fit, and starts no game>\n"
    "  --textures-out <folder that gets every texture which the game shows, under the name that a mod has to give to its own>\n"
    "For looking for mistakes:\n"
    "  --draw window | hidden | slow | none   --input <recorded buttons; -: another program steers>   --record <file for the buttons>\n"
    "  --fields <the game is stopped after so many>\n"
    "  --menu-test <file of menu presses by field, only with --draw hidden>\n"
    "  --seconds <the game is stopped after so much time of this PC>   --pictures <folder for PNG files>   --every <fields between them, 300>\n"
    "  --pictures-from <field>   --sound <WAV file>   --memory <file that gets the main memory when the game stops>\n"
    "  --lose-card <field at which the graphics card is taken for lost, as when its driver starts anew>\n"
    "  --oddities stop | \"go on\" <where the game does something that is not known here: a player's game goes on, a test stops>\n"
    "  --watch <PS2 addresses of functions whose calls go into the log, with commas; all: the last 60 calls of all>   --profile <file that says where the time goes>   --profile-from <field>\n"
    "  --coverage <file that gets the first call of each function>";

std::string narrow(const std::wstring &text)
{
    std::string result(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), static_cast<int>(result.size()), nullptr, nullptr);
    return result;
}

std::vector<std::string> words()
{
    int count = 0;
    wchar_t **all = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> result;
    for (int i = 1; i < count; i++)
        result.push_back(narrow(all[i]));
    LocalFree(all);
    return result;
}

fs::path program_folder()
{
    std::wstring name(32768, L'\0');
    name.resize(GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size())));
    return fs::path(name).parent_path();
}

double number(const std::string &name, const std::string &text)
{
    std::size_t used = 0;
    double value = -1;
    try {
        value = std::stod(text, &used);
    } catch (const std::exception &) {
    }
    if (used != text.size() || value < 0)
        throw std::runtime_error(name + " has to be a number, not \"" + text + "\".");
    return value;
}

std::map<std::string, std::string> by_name(const std::vector<std::string> &all)
{
    static constexpr const char *known[] = {
        "--mods", "--without", "--mod", "--check-mods", "--textures-out", "--again", "--settings", "--card", "--disc", "--regional", "--jp-disc", "--image", "--patches", "--cards",
        "--date", "--log", "--draw", "--input", "--record", "--fields", "--menu-test", "--seconds", "--oddities", "--lose-card", "--pictures", "--every",
        "--sound", "--memory", "--watch", "--profile", "--profile-from", "--pictures-from", "--coverage"};
    std::map<std::string, std::string> result;
    for (std::size_t i = 0; i < all.size(); i += 2) {
        if (std::find(std::begin(known), std::end(known), all[i]) == std::end(known))
            throw std::runtime_error("The option \"" + all[i] + "\" is not known here.\n\n" + usage);
        if (i + 1 == all.size())
            throw std::runtime_error("Something has to stand behind \"" + all[i] + "\".\n\n" + usage);
        if (all[i] == "--mod" && result.contains(all[i]))
            throw std::runtime_error("Give --mod only once.");
        result[all[i]] = all[i + 1];
    }
    return result;
}

} // namespace

fs::path path_from(const std::string &utf8)
{
    try {
        return fs::path(std::u8string(utf8.begin(), utf8.end()));
    } catch (const std::system_error &) { // some editors save a file in the alphabet of this Windows
        throw std::runtime_error("The path " + mods::shown(utf8) + " in the settings is not UTF-8. ae3-port.ini has to be saved as UTF-8.");
    }
}

std::string text_of(const fs::path &path)
{
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

void print(const std::string &text)
{
    std::FILE *prompt = nullptr;
    if (const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE); out && out != INVALID_HANDLE_VALUE)
        std::printf("%s\n", text.c_str());
    else if (AttachConsole(ATTACH_PARENT_PROCESS) && freopen_s(&prompt, "CONOUT$", "w", stdout) == 0)
        std::printf("\n%s\n", text.c_str());
    else
        return questions.tell(text);
    std::fflush(stdout);
}

bool only_answers()
{
    const std::vector<std::string> all = words();
    const std::string first = all.empty() ? std::string() : all[0];
    if (first == "--controllers") {
        if (all.size() != 2 || all[1] != "json")
            throw std::runtime_error("Use --controllers json to list the controllers.");
        if (platform::list_controllers())
            throw std::runtime_error("The controllers could not be listed.");
    } else if (first == "--settings-list") {
        if (all.size() != 2 || all[1] != "json")
            throw std::runtime_error("Use --settings-list json to list the settings.");
        std::puts(platform::settings_json().c_str());
    } else if (first == "--version")
        print(about_this_program());
    else if (first == "--help" || first == "-h" || first == "/?")
        print(about_this_program() + "\n\n" + usage);
    else if (first == "--write-settings" && all.size() == 2) {
        if (fs::exists(path_from(all[1])))
            throw std::runtime_error(all[1] + " is there already, and nothing is written over it.");
        if (const auto s = platform::Settings::load(path_from(all[1])); !s.complaints.empty())
            throw std::runtime_error(all[1] + ": " + s.complaints[0]);
    } else
        return false;
    return true;
}

bool somebody_plays()
{
    const std::vector<std::string> all = words();
    const auto has = [&](const char *name) { return std::find(all.begin(), all.end(), name) != all.end(); };
    if (has("--settings-list") || has("--controllers") || has("--menu-test"))
        return false;
    const auto draw = std::find(all.begin(), all.end(), "--draw");
    const bool window = draw != all.end() && draw + 1 != all.end() && draw[1] == "window";
    if (has("--fields") || has("--seconds") || has("--check-mods") || (draw != all.end() && !window))
        return false;
    return window || has("--settings") || !(has("--disc") && has("--image"));
}

Options read_options()
{
    Options o;
    const auto line = by_name(words());
    const auto from_line = [&](const char *name) -> const std::string * {
        const auto found = line.find(name);
        return found == line.end() ? nullptr : &found->second;
    };
    // A start for a test names disc and image itself. Then the player's settings are not touched, and none are written.
    const bool reads = from_line("--settings") || !(from_line("--disc") && from_line("--image"));
    fs::path file = program_folder() / "ae3-port.ini";
    // Versions of the program can lie side by side, each in a folder of its own, with the settings and saves above them.
    if (const fs::path above = program_folder().parent_path() / "ae3-port.ini"; !fs::exists(file) && fs::exists(above))
        file = above;
    if (const std::string *name = from_line("--settings")) {
        std::error_code ignored;
        file = fs::absolute(path_from(*name));
        fs::create_directories(file.parent_path(), ignored); // the player's folder at the first start
    }
    if (reads) {
        o.settings = platform::Settings::load(file);
        o.settings_file = file;
    }
    const auto path = [&](const std::string &in_file, const char *name, const fs::path &beside_the_program) -> fs::path {
        if (const std::string *given = from_line(name))
            return given->empty() ? fs::path() : fs::absolute(path_from(*given));
        if (!in_file.empty())
            return (file.parent_path() / path_from(in_file)).lexically_normal();
        return beside_the_program;
    };
    o.disc = path(o.settings.disc, "--disc", {});
    o.disc_from_settings = !from_line("--disc");
    if (const auto *regional = from_line("--regional")) {
        if (*regional != "off") throw std::runtime_error("Behind --regional stands \"off\".");
        o.regional_off = true;
    }
    if (from_line("--jp-disc"))
        o.settings.jp_disc = text_of(path({}, "--jp-disc", {}));
    o.image = path(o.settings.image, "--image", program_folder() / "image");
    o.patches = path(o.settings.patches, "--patches", reads && fs::exists(program_folder() / "patches") ? program_folder() / "patches" : fs::path());
    o.cards = path(reads ? o.settings.cards : std::string(), "--cards", {});
    o.date = from_line("--date") ? *from_line("--date") : o.settings.date;
    if (const std::string *card = from_line("--card"))
        o.settings.card = *card;
    // A folder that somebody names on the command line, as a whole path. Empty: he has not. A slash at its end goes, because the names of some of them count:
    // that of a mod, and that of an earlier start, for which the next one looks in the log.
    const auto folder_behind = [&](const char *name, bool has_to_be_there) -> fs::path {
        const std::string *given = from_line(name);
        if (!given)
            return {};
        if (given->empty())
            throw std::runtime_error(std::string("A folder has to stand behind ") + name + ".");
        const fs::path folder = fs::absolute(path_from(*given));
        if (std::error_code ignored; has_to_be_there && !fs::is_directory(folder, ignored))
            throw std::runtime_error(std::string("The folder behind ") + name + " is not there: " + text_of(folder));
        return folder.has_filename() ? folder : folder.parent_path();
    };
    o.again = folder_behind("--again", false);
    if (const std::string *log = from_line("--log"))
        o.log = path_from(*log);
    else if (!reads)
        o.log = "ae3-port.log";
    else
        o.session = (file.parent_path() / path_from(o.settings.logs)).lexically_normal();

    // A start for a test has the mods that its command line names, and no others.
    const std::string *mods = from_line("--mods");
    const bool off = mods && *mods == "off";
    o.mods.on = mods ? !off : reads && o.settings.mods;
    if (mods && !off)
        o.mods.players = folder_behind("--mods", true);
    else if (reads) {
        const std::string &folder = o.settings.mods_folder; // the usual one is not there before the first mod
        o.mods.players = path(folder.empty() ? "mods" : folder, "", {});
        if (std::error_code ignored; o.mods.on && !folder.empty() && folder != "mods" && !fs::is_directory(o.mods.players, ignored))
            o.settings.complaints.push_back("the folder of the mods is not there: " + text_of(o.mods.players));
    }
    o.mods.ours = program_folder() / "mods";
    o.mods.port_version = version;
    o.mods.allowed_code = o.settings.allowed_code;
    o.mods.single = folder_behind("--mod", true);
    if (const std::string *ids = from_line("--without"))
        for (std::size_t from = 0, end = 0; end != ids->size(); from = end + 1) {
            end = std::min(ids->find(',', from), ids->size());
            o.mods.without.push_back(ids->substr(from, end - from));
        }
    if (const std::string *form = from_line("--check-mods"); form && *form != "json" && *form != "text")
        throw std::runtime_error("Behind --check-mods stands \"json\" or \"text\".");
    else if (form)
        o.check_mods = *form;
    o.textures_out = folder_behind("--textures-out", false);

    const auto test = [&](const char *name) -> std::string { // the name on the command line; without the two lines in the file
        const std::string *given = from_line(name);
        const auto in_file = o.settings.tests.find(name + 2);
        return given ? *given : in_file == o.settings.tests.end() ? std::string() : in_file->second;
    };
    const auto test_path = [&](const char *name) -> fs::path {
        const std::string text = test(name);
        return text.empty() ? fs::path() : from_line(name) ? path_from(text) : file.parent_path() / path_from(text);
    };
    o.input = test("--input") == "-" ? fs::path("-") : test_path("--input");
    o.menu_test = test_path("--menu-test");
    o.record = test_path("--record");
    o.memory = test_path("--memory");
    o.pictures = test_path("--pictures");
    o.sound = test_path("--sound");
    o.profile = test_path("--profile");
    o.coverage = test_path("--coverage");
    o.watch = test("--watch");
    o.oddities = test("--oddities");
    if (!o.oddities.empty() && o.oddities != "stop" && o.oddities != "go on")
        throw std::runtime_error("Behind --oddities stands \"stop\" or \"go on\".");
    if (const std::string text = test("--every"); !text.empty())
        o.every = std::max<std::uint64_t>(1, static_cast<std::uint64_t>(number("--every", text)));
    if (const std::string text = test("--pictures-from"); !text.empty())
        o.pictures_from = static_cast<std::uint64_t>(number("--pictures-from", text));
    if (const std::string text = test("--profile-from"); !text.empty())
        o.profile_from = static_cast<std::uint64_t>(number("--profile-from", text));
    if (const std::string text = test("--lose-card"); !text.empty())
        o.lose_card = static_cast<std::uint64_t>(number("--lose-card", text));
    if (const std::string text = test("--fields"); !text.empty())
        o.fields = static_cast<std::uint64_t>(number("--fields", text));
    if (const std::string text = test("--seconds"); !text.empty())
        o.seconds = number("--seconds", text);
    // Only a start without any test opens a window by itself.
    const bool tests = !reads || o.fields || o.seconds > 0;
    o.draw = test("--draw");
    if (o.draw.empty())
        o.draw = !tests ? "window" : o.pictures.empty() ? "none" : "slow";
    if (!o.menu_test.empty() && o.draw != "hidden")
        throw std::runtime_error("Use --menu-test only with --draw hidden.");
    if (o.draw != "window" && o.draw != "hidden" && o.draw != "slow" && o.draw != "none")
        throw std::runtime_error("There is no way of drawing with the name \"" + o.draw + "\".");
    if (o.disc.empty() && !o.plays() && o.check_mods.empty()) // a player is asked (first_start.h)
        throw std::runtime_error("The program does not know yet where the image of your disc is. Write its path behind \"disc =\" in " + text_of(file) + ".");
    if (!o.again.empty() && o.session.empty() && o.plays())
        throw std::runtime_error("Leave out --log with --again: going on needs the folder of a start for its copy of the memory cards.");
    return o;
}

void make_session(Options &options, const fs::path &kept, const fs::path &normal_cards)
{
    if (options.session.empty())
        return;
    const fs::path all = options.session;
    SYSTEMTIME now;
    GetLocalTime(&now);
    char name[40];
    std::snprintf(name, sizeof name, "%04d-%02d-%02d %02d-%02d-%02d", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    options.session = all / name;
    for (int again = 2; fs::exists(options.session); again++)
        options.session = all / (std::string(name) + " (" + std::to_string(again) + ")");
    std::error_code problem, ignored;
    fs::create_directories(options.session, problem);
    if (problem)
        throw std::runtime_error("The folder for the log cannot be made: " + text_of(options.session) + " (" + problem.message() +
                                 "). The program has to lie in a folder where it may write, or \"folder =\" in ae3-port.ini has to name one.");
    options.log = options.session / "ae3-port.log";

    // A player can have pointed the settings straight at a recording's
    // cards. Keep that recording even after they choose another folder.
    // Never follow a link while pruning. A card file can be a link too.
    std::vector<fs::path> protected_folders;
    const auto protect = [&](fs::path path, bool saves) {
        if (path.empty()) return;
        const auto absolute = fs::weakly_canonical(path, problem);
        if (problem) throw fs::filesystem_error("cards", path, problem);
        for (auto parent : {path, absolute}) {
            while (parent.has_relative_path()) {
                const auto up = parent.parent_path();
                if (fs::exists(up) && fs::equivalent(all, up)) {
                    if (saves && fs::exists(parent / "ae3-port.log") && !fs::exists(parent / "keep saves"))
                        fs::create_directory(parent / "keep saves");
                    protected_folders.push_back(parent);
                    break;
                }
                parent = up;
            }
        }
    };
    try {
        // Failure to inspect one link cancels deletion for this run.
        // Still mark all reachable saves, including those on the other card.
        bool complete = true;
        const auto inspect = [&](auto check) {
            try { check(); }
            catch (const fs::filesystem_error &) { complete = false; }
        };
        inspect([&] { protect(kept, false); });
        inspect([&] { protect(options.again, false); });
        if (!options.input.empty() && options.input != "-") inspect([&] { protect(fs::absolute(options.input), false); });
        auto configured = options.settings_file.empty() || options.settings.cards.empty()
            ? fs::path{} : (options.settings_file.parent_path() / path_from(options.settings.cards)).lexically_normal();
        std::vector<fs::path> inspected;
        for (const auto &normal : {configured, normal_cards, options.cards}) {
            if (normal.empty()) continue;
            for (const auto &cards : {normal, mods::cards_with_mods(normal)}) {
                if (std::ranges::find(inspected, cards) != inspected.end()) continue;
                inspected.push_back(cards);
                inspect([&] { protect(cards, true); });
                const auto mark_slot = [&](const fs::path &slot) {
                    if (!fs::exists(slot)) return;
                    protect(slot, true);
                    // A junction below the slot can lead back into an old
                    // recording. Remember that target before a folder change.
                    std::vector<fs::path> pending{slot}, visited;
                    while (!pending.empty()) {
                        auto root = std::move(pending.back());
                        pending.pop_back();
                        if (std::ranges::any_of(visited, [&](const auto &seen) { return fs::equivalent(seen, root); })) continue;
                        visited.push_back(root);
                        for (auto it = fs::recursive_directory_iterator(root); it != fs::recursive_directory_iterator(); ++it) {
                            const auto flags = GetFileAttributesW(it->path().c_str());
                            if (flags == INVALID_FILE_ATTRIBUTES) { complete = false; continue; }
                            if (!(flags & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
                            it.disable_recursion_pending();
                            inspect([&] {
                                auto target = fs::canonical(it->path());
                                protect(target, true);
                                if (fs::is_directory(target)) pending.push_back(std::move(target));
                            });
                        }
                    }
                };
                inspect([&] { mark_slot(cards / "card1"); });
                inspect([&] { mark_slot(cards / "card2"); });
                inspect([&] { mark_slot(cards / "mods"); });
            }
        }
        if (!complete) return;

        std::vector<fs::path> old;
        for (const auto &entry : fs::directory_iterator(all)) {
            const auto &folder = entry.path();
            if (!entry.is_directory() || !fs::exists(folder / "ae3-port.log") || fs::exists(folder / "keep saves")) continue;
            if (GetFileAttributesW(folder.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            if (std::ranges::none_of(protected_folders, [&](const auto &p) { return fs::exists(p) && fs::equivalent(folder, p); }))
                old.push_back(folder);
        }
        std::sort(old.begin(), old.end());
        for (std::size_t i = 0; i < old.size() && old.size() - i >= options.settings.keep; ++i)
            fs::remove_all(old[i], ignored);
    } catch (const fs::filesystem_error &) {
        // A drive or a link cannot be checked. Losing an old log can wait.
    }
}

} // namespace ae3
