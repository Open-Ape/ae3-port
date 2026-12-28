#include "options.h"

#include "player.h"
#include "version.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <stdexcept>
#include <vector>

namespace ae3 {
namespace {

namespace fs = std::filesystem;

constexpr const char *usage =
    "ae3-port [--settings <file>] reads ae3-port.ini beside the program and starts the game. Instead of what stands there:\n"
    "  --disc <image of the disc>   --image <folder with game.elf and game.json, or with such a folder for each release of the game>\n"
    "  --patches <folder with corrected functions for one release of the game: release.txt in it says which, the American one without it>\n"
    "  --cards <folder for memory cards>   --date \"2026-12-22 19:30:00\"   --log <file>\n"
    "  --card <a part of the name of the graphics card that draws>\n"
    "  --again <the folder of an earlier start in logs: goes through it once more and then on>\n"
    "  --version   --help   --write-settings <file: the usual settings, with explanations>\n"
    "For looking for mistakes:\n"
    "  --draw window | hidden | slow | none   --input <recorded buttons; -: another program steers>   --record <file for the buttons>\n"
    "  --fields <the game is stopped after so many>\n"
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
    static constexpr const char *known[] = {"--again", "--settings", "--card", "--disc", "--image", "--patches", "--cards", "--date", "--log", "--draw", "--input", "--record", "--fields",
                                            "--seconds", "--oddities", "--lose-card", "--pictures", "--every", "--sound", "--memory", "--watch", "--profile", "--profile-from", "--pictures-from", "--coverage"};
    std::map<std::string, std::string> result;
    for (std::size_t i = 0; i < all.size(); i += 2) {
        if (std::find(std::begin(known), std::end(known), all[i]) == std::end(known))
            throw std::runtime_error("The option \"" + all[i] + "\" is not known here.\n\n" + usage);
        if (i + 1 == all.size())
            throw std::runtime_error("Something has to stand behind \"" + all[i] + "\".\n\n" + usage);
        result[all[i]] = all[i + 1];
    }
    return result;
}

} // namespace

fs::path path_from(const std::string &utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

std::string text_of(const fs::path &path)
{
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

// For a person at a prompt, for a script that reads it, or in a window for somebody who has neither.
static void print(const std::string &text)
{
    std::FILE *prompt = nullptr;
    if (const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE); out && out != INVALID_HANDLE_VALUE)
        std::printf("%s\n", text.c_str());
    else if (AttachConsole(ATTACH_PARENT_PROCESS) && freopen_s(&prompt, "CONOUT$", "w", stdout) == 0)
        std::printf("\n%s\n", text.c_str());
    else
        return show_message(text);
    std::fflush(stdout);
}

bool only_answers()
{
    const std::vector<std::string> all = words();
    const std::string first = all.empty() ? std::string() : all[0];
    if (first == "--version")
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
    const auto draw = std::find(all.begin(), all.end(), "--draw");
    const bool window = draw != all.end() && draw + 1 != all.end() && draw[1] == "window";
    if (has("--fields") || has("--seconds") || (draw != all.end() && !window))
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
    o.image = path(o.settings.image, "--image", program_folder() / "image");
    o.patches = path(o.settings.patches, "--patches", reads && fs::exists(program_folder() / "patches") ? program_folder() / "patches" : fs::path());
    o.cards = path(reads ? o.settings.cards : std::string(), "--cards", {});
    o.date = from_line("--date") ? *from_line("--date") : o.settings.date;
    if (const std::string *card = from_line("--card"))
        o.settings.card = *card;
    if (const std::string *folder = from_line("--again")) {
        o.again = fs::absolute(path_from(*folder));
        if (!o.again.has_filename()) // a slash at its end: the next start looks for the name of this folder in the log
            o.again = o.again.parent_path();
    }
    if (const std::string *log = from_line("--log"))
        o.log = path_from(*log);
    else if (!reads)
        o.log = "ae3-port.log";
    else
        o.session = (file.parent_path() / path_from(o.settings.logs)).lexically_normal();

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
    if (o.draw != "window" && o.draw != "hidden" && o.draw != "slow" && o.draw != "none")
        throw std::runtime_error("There is no way of drawing with the name \"" + o.draw + "\".");
    if (o.disc.empty() && !o.plays()) // a player is asked (first_start.h)
        throw std::runtime_error("The program does not know yet where the image of your disc is. Write its path behind \"disc =\" in " + text_of(file) + ".");
    return o;
}

void make_session(Options &options, const fs::path &kept)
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

    const auto ours = [](const fs::path &folder) { return fs::exists(folder / "ae3-port.log"); }; // nothing else in there is ever removed
    std::vector<fs::path> old;
    for (const auto &entry : fs::directory_iterator(all, ignored))
        if (entry.is_directory(ignored) && ours(entry.path()) && !fs::equivalent(entry.path(), kept, ignored))
            old.push_back(entry.path());
    std::sort(old.begin(), old.end());
    for (std::size_t i = 0; old.size() - i > options.settings.keep - 1; i++)
        fs::remove_all(old[i], ignored);
}

} // namespace ae3
