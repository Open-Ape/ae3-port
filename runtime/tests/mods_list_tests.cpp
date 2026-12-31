#include "mods/json_text.h"
// Which mods run (mods/list.h), their sums, and how the last start went. The rules stand in docs/mods/FORMATS.md, and the examples beside it say what has to
// come of each case.
#include "log.h"
#include "mods/list.h"
#include "mods/mod_json.h"
#include "mods/patience.h"
#include "mods/start.h"
#include "mods/sums.h"
#include "mods_tests.h"

#include <winioctl.h>

#include <algorithm>
#include <atomic>
#include <sstream>
#include <thread>

using namespace ae3;
using namespace ae3::mods;
namespace fs = std::filesystem;

namespace {

std::string ids_of(const List &list) // of those that run
{
    std::string result;
    for (const Mod &mod : list.on)
        result += (result.empty() ? "" : ", ") + mod.id;
    return result;
}
std::string left_out_of(const List &list)
{
    std::string result;
    for (const LeftOut &one : list.left_out)
        result += (result.empty() ? "" : ", ") + one.id + ": " + word_for(one.because.why);
    return result;
}

// Compares what came with what should, and shows both if they differ.
void same(const std::string &where, const std::string &got, const std::string &wanted)
{
    if (got != wanted)
        std::fprintf(stderr, "%s: \"%s\" and not \"%s\"\n", where.c_str(), got.c_str(), wanted.c_str());
    CHECK(got == wanted);
}

// The player's folder with the mods of the examples, in a place where something can be written
struct Players {
    Folder folder;
    fs::path mods = folder.path / "mods";
    Wish wish{.on = true, .players = mods, .ours = folder.path / "ours", .single = {}, .without = {}, .release = "SCUS_975.01", .port_version = "0.1.4"};
    Players() { fs::copy(argument("examples") / "mods", mods, fs::copy_options::recursive); }
};

void lists() // docs/mods/examples/lists
{
    const Players players;
    for (const auto &row : examples("lists")) {
        CHECK(row.size() == 5);
        fs::copy_file(argument("examples") / row[0], players.mods / "list.json", fs::copy_options::overwrite_existing);
        const List list = read_list(players.wish);
        List all = list;
        leave_out_the_lower(all); // as check_against_game() does it at the end
        same(row[0], ids_of(all), row[1]);
        same(row[0], left_out_of(all), row[2]);
        same(row[0], !list.problem.empty() ? list.problem : all.left_out.empty() ? "" : all.left_out[0].because.sentence, row[3]);
        const auto moon = std::find_if(list.on.begin(), list.on.end(), [](const Mod &mod) { return mod.id == "moon-jump"; });
        std::string settings;
        if (moon != list.on.end() && !row[4].empty()) {
            List alone;
            alone.on = {*moon};
            const auto line = for_the_recording(alone);
            const auto object = JsonText::read(line);
            const auto *saved = object.items().at(0).find("settings");
            CHECK(saved);
            settings = line.substr(saved->begins(), saved->ends() - saved->begins());
        }
        same(row[0], settings, row[4]);
    }
}

void versions() // the list of them in docs/mods/examples/README.md
{
    std::ifstream in(argument("examples") / "README.md");
    std::vector<std::string> all;
    for (std::string line; std::getline(in, line) && !line.starts_with("Versions in their order");)
        ;
    for (std::string line; std::getline(in, line) && !line.starts_with("#");)
        if (line.starts_with("    "))
            all.push_back(line.substr(4));
    CHECK(all.size() == 10);
    for (std::size_t i = 0; i < all.size(); i++)
        for (std::size_t j = 0; j < all.size(); j++)
            CHECK(is_older(all[i], all[j]) == (i < j));
    CHECK(!is_older("1.0.0-007", "1.0.0-7") && !is_older("1.0.0-7", "1.0.0-007"));
}

void last_starts() // docs/mods/examples/start
{
    const std::map<std::string, LastStart::State> states{{"none", LastStart::State::none}, {"begins", LastStart::State::begins},
                                                         {"loads", LastStart::State::loads}, {"loaded", LastStart::State::loaded},
                                                         {"runs", LastStart::State::runs}, {"ended", LastStart::State::ended},
                                                         {"stopped", LastStart::State::stopped}};
    const std::map<std::string, Advice::Kind> kinds{
        {"starts", Advice::Kind::start}, {"asks", Advice::Kind::ask}, {"goes without", Advice::Kind::without_mods}};
    Players players;
    const auto choose = [&](const std::string &mods) {
        std::ofstream out(players.mods / "list.json");
        out << "{ \"format\": 1, \"mods\": [";
        std::istringstream in(mods);
        for (std::string mod; in >> mod;)
            out << "{ \"id\": \"" << mod << "\", \"on\": true }, ";
        out << "] }";
    };
    for (const auto &row : examples("start")) {
        CHECK(row.size() == 7);
        const LastStart last = read_last_start(argument("examples") / row[0]);
        CHECK(last.state == states.at(row[1]));
        same(row[0], last.mod, row[2]);
        same(row[0], std::to_string(last.bad_starts), row[3]);
        choose("moon-jump shared-menu");
        const Advice advice = advice_after(last, players.wish);
        CHECK(advice.kind == kinds.at(row[4]));
        CHECK(advice.other_saves == (advice.kind != Advice::Kind::start)); // moon-jump keeps its saves apart, and it goes in each case
        same(row[0], advice.kind == Advice::Kind::start ? "" : advice.without.empty() ? "all" : advice.without, row[5]);
        same(row[0], advice.sentence, row[6]);
        // Another mod is on now, or none: whoever has switched off the one in question, or one that it needs, has done something about it already.
        for (const char *mods : {"smallest", "smallest moon-jump"}) {
            choose(mods);
            const Advice now = advice_after(last, players.wish);
            CHECK((now.kind == Advice::Kind::start) == (advice.kind == Advice::Kind::start || !row[2].empty()) && !now.other_saves);
        }
        fs::remove(players.mods / "list.json");
        CHECK(advice_after(last, players.wish).kind == Advice::Kind::start);
        choose("moon-jump shared-menu");
        for (const auto change : {+[](Wish &wish) { wish.on = false; }, +[](Wish &wish) { wish.without = {"smallest"}; },
                                  +[](Wish &wish) { wish.without = {"-"}; }, +[](Wish &wish) { wish.single = wish.players / "smallest"; }}) {
            Wish decided = players.wish; // somebody has decided already
            change(decided);
            CHECK(advice_after(last, decided).kind == Advice::Kind::start);
        }
    }
}

void nothing_there()
{
    const Folder folder;
    const Wish wish{.on = true, .players = folder.path / "mods", .ours = folder.path / "ours", .single = {}, .without = {}, .release = "SCES_536.42",
                    .port_version = "0.1.4"};
    const List list = read_list(wish);
    CHECK(list.disc == Disc::eu && list.on.empty() && list.left_out.empty() && list.remarks.empty());
    CHECK(!changes_the_game(list) && !saves_apart(list) && lines_for_the_log(list, "cards").empty() && for_the_recording(list).empty());
    std::string why_not = "something";
    CHECK(read_list_again(wish, "", why_not).on.empty() && why_not.empty());
    CHECK(read_list_again(wish, "moon-jump 1.0.0 5f", why_not).on.empty() && !why_not.empty());
    CHECK(read_last_start(wish.players / "start.txt").state == LastStart::State::none && advice_after({}, wish).kind == Advice::Kind::start);
    CHECK(!std::filesystem::exists(wish.players)); // nobody makes it
}

void words()
{
    CHECK(disc_of("SCUS_975.01") == Disc::us && disc_of("SCES_536.42") == Disc::eu && disc_of("SCPS_150.96") == Disc::jp);
    CHECK(!disc_of("") && !disc_of("SCUS_975.02"));
    CHECK(std::string(word_for(Disc::jp)) == "jp" && std::string(word_for(Changes::progress)) == "progress");
    CHECK(std::string(word_for(Why::not_with)) == "not_with");
    const std::string header = content(argument("header")); // ae3_mod.h of the kit
    CHECK(header.find("\n#define AE3_INTERFACE " + std::to_string(interface_number) + "\n") != header.npos);
}

void settings()
{
    Mod mod;
    mod.settings = {{"extra", Setting::Kind::tick, 0, 0, 0, {}, true},
                    {"fall", Setting::Kind::number, 0, 1, 0.5, {}, 0.5},
                    {"height", Setting::Kind::choice, 0, 0, 0, {"low", "high", "moon"}, "moon"}};
    CHECK(mod.setting("extra")->number() == 1 && mod.setting("fall")->number() == 0.5 && mod.setting("height")->number() == 2 && !mod.setting("colour"));
    const auto grouped = read_mod_json(argument("examples") / "mods/settings-in-groups");
    CHECK(!grouped.misfit && grouped.mod.settings.size() == 4);
    const auto &all = grouped.mod.settings;
    CHECK(all[0].group.empty() && all[1].group == "Moving" && all[2].group == "Moving" && all[3].group == "Looks");
    CHECK(all[1].name == "Speed" && all[1].choice_names.at(1) == "Fast");
    CHECK(all[1].text() == "fast"); // the recording still names the key
}

void leaves_out() // one mod, and all that need it
{
    const auto mod = [](const char *id, std::vector<Need> needs) {
        Mod result;
        result.id = id, result.name = std::string("The ") + id, result.needs = std::move(needs);
        return result;
    };
    List list;
    list.on = {mod("a", {{"b", ""}}), mod("b", {{"d", "1.0.0"}}), mod("c", {}), mod("d", {})};
    leave_out(list, "nobody", {Why::broken, "?"});
    CHECK(list.on.size() == 4 && list.left_out.empty());
    leave_out(list, "d", {Why::value, "It does not fit the American version: at 0062A0F0 there is 1, not 2."});
    CHECK(list.on.size() == 1 && list.on[0].id == "c" && list.left_out.size() == 3);
    CHECK(list.left_out[0].id == "d" && list.left_out[0].because.why == Why::value);
    CHECK(list.left_out[1].id == "b" && list.left_out[1].because.sentence == "It needs The d, which is left out.");
    CHECK(list.left_out[2].id == "a" && list.left_out[2].because.why == Why::needs && list.left_out[2].name == "The a");
    list.on = {mod("e", {{"f", ""}}), mod("f", {})};
    leave_out(list, "f", {Why::asks, "?"});
    CHECK(list.on.empty() && list.left_out.back().because.sentence == "It needs The f, whose program code you have not allowed yet.");
}

void not_together() // the lower one goes, and with it those that need it
{
    const auto mod = [](const std::string &id, std::vector<std::string> not_with, std::vector<Need> needs) {
        Mod result;
        result.id = id, result.name = "The " + id, result.not_with = std::move(not_with), result.needs = std::move(needs);
        return result;
    };
    const auto ids = [](const List &list) {
        std::string result;
        for (const Mod &one : list.on)
            result += one.id;
        return result;
    };
    List list;
    list.on = {mod("a", {"c"}, {}), mod("b", {"golden-net"}, {{"d", ""}}), mod("c", {}, {}), mod("d", {"a"}, {}), mod("e", {}, {})};
    List without_a = list;
    leave_out_the_lower(list);
    CHECK(ids(list) == "ae" && list.left_out.size() == 3 && list.left_out[0].id == "c" && list.left_out[1].id == "d" && list.left_out[2].id == "b");
    CHECK(list.left_out[1].because.why == Why::not_with &&
          list.left_out[1].because.sentence == "It does not work together with The a, which is higher in the list.");
    leave_out(without_a, "a", {Why::value, "?"}); // for another reason: then the others can run
    leave_out_the_lower(without_a);
    CHECK(ids(without_a) == "bcde");
}

// ---- Mods that cannot lie in a repository

std::string json_for(const std::string &id, const std::string &more = "") // mod.json
{
    return "{ \"format\": 1, \"id\": \"" + id + "\", \"name\": \"The " + id + "\", \"version\": \"1.0.0\", \"game\": \"ape-escape-3\"" + more + " }";
}

struct Place { // the player's folder and the program's
    Folder folder;
    Wish wish{.on = true, .players = folder.path / "mods", .ours = folder.path / "port/mods", .single = {}, .without = {},
              .release = "SCUS_975.01", .port_version = "0.1.4"};
    void mod(const std::string &id, const std::string &more = "", const std::string &in = "mods/") const
    {
        folder.write(in + id + "/mod.json", json_for(id, more));
    }
    void list(const std::string &entries) const { folder.write("mods/list.json", "{ \"format\": 1, \"mods\": [" + entries + "] }"); }
    void on(const std::vector<std::string> &ids) const
    {
        std::string entries;
        for (const std::string &id : ids)
            entries += "{ \"id\": \"" + id + "\", \"on\": true }, ";
        list(entries);
    }
    std::string answer() const // what runs, and the sentences about the others
    {
        const List all = read_list(wish);
        std::string result = ids_of(all);
        for (const LeftOut &one : all.left_out)
            result += "; " + one.id + ": " + word_for(one.because.why) + ": " + one.because.sentence;
        return result;
    }
};

// A path for the functions of Windows that takes any name, also those that Windows does not like
std::wstring any_name(const fs::path &path) { return L"\\\\?\\" + fs::path(path).make_preferred().native(); }
void write_as(const std::wstring &path, const std::string &bytes = "x")
{
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(file != INVALID_HANDLE_VALUE);
    DWORD put = 0;
    CHECK(WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &put, nullptr) && CloseHandle(file));
}
void write_large(const fs::path &path, std::int64_t size) // without using the disk for it
{
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD got = 0;
    LARGE_INTEGER end;
    end.QuadPart = size;
    CHECK(file != INVALID_HANDLE_VALUE && DeviceIoControl(file, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &got, nullptr));
    CHECK(SetFilePointerEx(file, end, nullptr, FILE_BEGIN) && SetEndOfFile(file) && CloseHandle(file));
}

void names_and_sizes()
{
    const Place place;
    place.mod("one");
    place.on({"one"});
    const fs::path mod = place.folder.path / "mods/one";
    CHECK(place.answer() == "one");
    const auto with = [&](const std::wstring &name) { // a file with this name lies in it
        write_as(any_name(mod) + L"\\" + name);
        const std::string answer = place.answer();
        CHECK(DeleteFileW((any_name(mod) + L"\\" + name).c_str()));
        CHECK(answer.starts_with("; one: broken: "));
        return answer.substr(15);
    };
    same("a name", with(L"aux.txt"), "It has \"aux.txt\", a name that Windows keeps for itself.");
    same("a name", with(L"Com7"), "It has \"Com7\", a name that Windows keeps for itself.");
    same("a name", with(L"nul .png.txt"), "It has \"nul .png.txt\", a name that Windows keeps for itself.");
    same("a name", with(L"lpt\u00B2"), "It has \"lpt\xC2\xB2\", a name that Windows keeps for itself.");
    same("a name", with(L"dot."), "It has \"dot.\", a name that Windows does not allow.");
    same("a name", with(L"blank "), "It has \"blank \", a name that Windows does not allow.");
    same("a name", with(L"half\xD800"), "It has \"half\xEF\xBF\xBD\", a name that Windows does not allow.");
    for (const wchar_t *name : {L"com10", L"console.txt", L"\u732B \U0001F412.txt", L".hidden", L"a..b"}) {
        write_as(any_name(mod) + L"\\" + name);
        CHECK(place.answer() == "one");
        CHECK(DeleteFileW((any_name(mod) + L"\\" + name).c_str()));
    }

    // Paths of 200 and of 201 characters. In a deep folder Windows has its own limit before that.
    const std::wstring folders = L"a\\b\\c\\"; // the folders themselves must fit even under a long temporary path
    fs::create_directories(mod / folders);
    const auto name_of_length = [&](std::size_t length) { return folders + std::wstring(length - folders.size(), L'd'); };
    same("a path", with(name_of_length(201)), "It has a path with more than 200 characters.");
    const std::size_t room = 259 - (mod.native().size() + 1);
    if (room < 200)
        CHECK(with(name_of_length(room + 1)).ends_with(" is too long for Windows in this folder."));
    write_as(any_name(mod / name_of_length(std::min<std::size_t>(room, 200))));
    CHECK(place.answer() == "one");
    CHECK(RemoveDirectoryW(any_name(mod / "empty").c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND);

    write_large(mod / "large", (std::int64_t{4} << 30) + 1);
    same("4 GB", place.answer(), "; one: broken: It has more than 4 GB.");
    fs::remove(mod / "large");
    write_large(mod / "mod.json", std::int64_t{2} << 30);
    same("2 GB", place.answer(), "; one: broken: mod.json: it is larger than 1 MB.");
    fs::remove(mod / "mod.json");
    fs::create_directory(mod / "mod.json");
    same("a folder", place.answer(), "; one: broken: mod.json: it cannot be read.");
    fs::remove(mod / "mod.json");
    same("nothing", place.answer(), "; one: broken: There is no mod.json in its folder.");
    place.mod("one", ", \"settings\": 1e999");
    CHECK(place.answer().ends_with("this number is too large or too small."));
    place.mod("one", ", \"author\": \"\xC3(\"");
    CHECK(place.answer().ends_with("this is not UTF-8. The file has to be saved as UTF-8."));
    place.mod("one", R"(, "about": "A\nline\u202Eanother", "settings": [{"key":"up","kind":"tick","name":"Up","usual":true,"about":"First\tsecond"}])");
    const auto list = read_list(place.wish);
    CHECK(list.on.at(0).about == "A line?another" && list.on.at(0).settings.at(0).about == "First second");
}

void strange_names() // of a folder that has no mod.json, and an id in the list: the player reads both in one line, whatever they hold
{
    const Place place;
    const auto only_one = [&] {
        const Candidates all = find_candidates(place.wish, [](const Candidate &) { return true; });
        CHECK(all.all.size() == 1);
        return all.all[0].mod;
    };
    const auto called = [&](const std::wstring &name) {
        fs::create_directories(place.wish.players / name);
        const Mod mod = only_one();
        CHECK(fs::remove(place.wish.players / name) && mod.name == mod.id);
        return mod.name;
    };
    same("letters that go backwards", called(L"moon\u202Egnp.exe"), "moon?gnp.exe");
    same("a line end of another alphabet", called(L"two\u2028lines"), "two?lines");
    same("a long one", called(std::wstring(81, L'\u00F6')), [] {
        std::string eighty;
        for (int i = 0; i < 80; i++)
            eighty += "\xC3\xB6";
        return eighty + "...";
    }());
    place.mod("one");
    place.list(R"({ "id": "two\nlines", "on": true }, { "id": "\u202Eeno", "on": true }, { "id": "one", "on": true })");
    CHECK(place.answer() == "one");
    const std::vector<std::string> remarks = read_list(place.wish).remarks;
    CHECK(remarks.size() == 2 && remarks[0] == "Mods: list.json, line 1, column 25: this entry has no id, so nobody knows which mod it means");
}

// Somebody saves a new list while the game starts. He writes it beside the old one first, and then the old one is gone for a moment: with ReplaceFile of Windows, and
// longer if he removes it himself. A start that finds none then would go without the mods, and with other saves.
void list_is_replaced()
{
    const Place place;
    place.mod("one");
    place.on({"one"});
    const fs::path file = place.wish.players / "list.json", fresh = place.wish.players / "list.json.new";
    const std::string text = content(file);
    {
        std::atomic<int> replaced = 0;
        const std::jthread launcher([&](const std::stop_token &enough) {
            for (; !enough.stop_requested(); replaced++) {
                std::ofstream(fresh, std::ios::binary) << text;
                if (replaced % 2 && ReplaceFileW(file.c_str(), fresh.c_str(), nullptr, 0, nullptr, nullptr))
                    continue;
                DeleteFileW(file.c_str());
                while (!MoveFileExW(fresh.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING))
                    Sleep(1);
            }
        });
        for (int i = 0; i < 100 || replaced < 20; i++)
            same("while it is replaced", place.answer(), "one");
    }
    // Somebody has begun his first list, and the PC went out. That is no list, and nothing that a player has to read.
    fs::rename(file, fresh);
    CHECK(read_list(place.wish).problem.empty() && place.answer().empty());
}

void links()
{
    const Place place;
    place.mod("one");
    place.on({"one"});
    const auto link = [&](const char *from, const char *to) { // a junction, which needs no rights
        const std::string both = "\"" + (place.folder.path / from).make_preferred().string() + "\" \"" + (place.folder.path / to).make_preferred().string() + "\"";
        CHECK(std::system(("mklink /J " + both + " > nul").c_str()) == 0);
    };
    fs::create_directories(place.folder.path / "elsewhere");
    fs::create_directories(place.folder.path / "mods/one/files");
    link("mods/one/files/etc", "elsewhere");
    same("a link", place.answer(), "; one: broken: It has a link, \"files/etc\".");
    fs::remove(place.folder.path / "mods/one/files/etc");
    CHECK(place.answer() == "one");
    // The folder of the mod itself can be a link: so a maker works on it where he wants. One that leads nowhere is none.
    fs::rename(place.folder.path / "mods/one", place.folder.path / "elsewhere/one");
    link("mods/one", "elsewhere/one");
    CHECK(place.answer() == "one");
    fs::remove_all(place.folder.path / "elsewhere/one");
    same("a link into nothing", place.answer(), "");
}

void capitals() // two names that differ only in them: Windows can have a folder where they matter
{
    const Place place;
    place.mod("one");
    place.on({"one"});
    const fs::path files = place.folder.path / "mods/one/files";
    fs::create_directories(files);
    FILE_CASE_SENSITIVE_INFO they_matter{FILE_CS_FLAG_CASE_SENSITIVE_DIR};
    const HANDLE folder = CreateFileW(files.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    const bool can = SetFileInformationByHandle(folder, FileCaseSensitiveInfo, &they_matter, sizeof they_matter);
    CloseHandle(folder);
    if (!can)
        return void(std::puts("this Windows has no folders in which capitals matter: not tried"));
    for (const char *name : {"\xC3\xA4.txt", "\xC3\x84.txt"}) // small and large
        std::ofstream(files / fs::path(reinterpret_cast<const char8_t *>(name))) << name;
    const std::string answer = place.answer();
    CHECK(answer.starts_with("; one: broken: It has \"files/\xC3") && answer.ends_with(".txt\" twice, with other capitals."));
}

void many_files()
{
    const Place place;
    place.mod("one");
    place.on({"one"});
    const fs::path files = place.folder.path / "mods/one/files";
    fs::create_directories(files);
    for (int i = 0; i < 20'000; i++)
        CloseHandle(CreateFileW((files / std::to_string(i)).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    same("20,001 files", place.answer(), "; one: broken: It has more than 20,000 files."); // with mod.json
    CHECK(fs::remove(files / "7") && place.answer() == "one");
}

// ---- Whose mod it is, and which of two with the same id

void two_with_one_id()
{
    Place place;
    place.mod("one");
    place.folder.write("mods/another/mod.json", json_for("one"));
    place.on({"one"});
    CHECK(place.answer() == "one"); // the one in the folder with this name, whatever the order of the folders is
    fs::rename(place.folder.path / "mods/one", place.folder.path / "mods/third");
    same("no folder has the name", place.answer(), "; one: broken: Its folder has to have the name of its id, one.");
    place.mod("One", "", "port/mods/"); // capitals of a folder do not matter
    place.folder.write("port/manifest.json", R"({"files":[{"path":"mods/one/mod.json"}]})");
    place.folder.write("port/mods/One/mod.json", json_for("one"));
    List list = read_list(place.wish);
    CHECK(ids_of(list) == "one" && list.on[0].is_ours); // that of the port
    place.mod("one");
    list = read_list(place.wish);
    CHECK(ids_of(list) == "one" && list.on[0].is_ours && list.on[0].folder.parent_path() == place.wish.ours);
    const Candidates all = find_candidates(place.wish, [](const Candidate &) { return true; });
    std::string sentences;
    for (const Candidate &one : all.all)
        sentences += one.mod.folder.parent_path().parent_path().filename().string() + "/" + one.mod.folder.filename().string() + ": " +
                     (one.misfit ? one.misfit->sentence : "fits") + "\n";
    CHECK(sentences.starts_with("port/One: fits\n") && std::count(sentences.begin(), sentences.end(), '\n') == 4);
    CHECK(sentences.find("/one: The port has a mod with this id already.\n") != sentences.npos);
    CHECK(sentences.find("/third: Its folder has to have the name of its id, one.\n") != sentences.npos &&
          sentences.find("/another: Its folder has") != sentences.npos);
}

void single() // --mod
{
    Place place;
    place.mod("one", ", \"changes\": \"look\"");
    place.mod("two");
    place.folder.write(
        "work/moon/mod.json",
        json_for("one",
                 ", \"needs\": [{ \"id\": \"two\" }], \"settings\": [{ \"key\": \"a\", \"kind\": \"tick\", \"name\": \"A\", \"usual\": false }]"));
    place.folder.write("work/moon/code/a.o", "abc");
    place.wish.single = place.folder.path / "work/moon";
    place.list(R"({ "id": "two", "on": true }, { "id": "one", "on": false, "saves_apart": true, "settings": { "a": true } })");
    List list = read_list(place.wish);
    // It is on, above all others, in a folder with any name, and nobody has to allow its code. The other one with its id is not there at all. What the player
    // has chosen for this id counts for it.
    CHECK(ids_of(list) == "one, two" && list.left_out.empty() && list.on[0].folder == place.wish.single && !list.on[0].is_ours && list.on[0].saves_apart);
    CHECK(list.on[0].setting("a")->number() == 1 && list.on[0].objects.size() == 1);
    const auto lines = find_candidates(place.wish, [](const Candidate &) { return true; });
    CHECK(lines.all.size() == 2 && lines.all[0].is_single && lines.all[0].is_allowed() && lines.all[1].mod.id == "two");
    place.wish.on = false; // then it alone is on
    same("without the others", place.answer(), "; one: needs: It needs The two, which is switched off.");
    place.wish.single = place.folder.path / "work";
    same("no mod", place.answer(), "; work: broken: There is no mod.json in its folder.");
    place.wish.single.clear();
    CHECK(place.answer().empty());
}

void first_list()
{
    Place place;
    for (const char *id : {"one", "two"})
        place.mod(id, "", "port/mods/");
    place.mod("added");
    place.folder.write("port/manifest.json", R"({ "files": [{ "path": "mods/list.json" }, { "path": "mods/one/mod.json" }, { "path": "mods/two/mod.json" }] })");
    place.folder.write("port/mods/list.json", R"({ "format": 1, "mods": [{ "id": "two", "on": true }, { "id": "one" }] })");
    const auto order = [&] {
        std::string ids;
        for (const Candidate &one : find_candidates(place.wish, [](const Candidate &) { return true; }).all)
            ids += one.mod.id + " ";
        return ids;
    };
    CHECK(order() == "two one added " && place.answer().empty()); // the port can suggest the order, never switch one on
    place.on({"removed", "one"});
    CHECK(order() == "one two added " && place.answer() == "one");
    // Unpacked over an older copy. A player can still add a mod beside the program, and its code still has to be allowed.
    place.mod("removed", R"(, "author": "Open-Ape")", "port/mods/");
    place.mod("mine", R"(, "changes": "mode")", "port/mods/");
    place.folder.write("port/mods/mine/code/a.o", "abc");
    place.on({"removed", "one", "mine"});
    CHECK(order() == "one mine two added " && place.answer() == "one; mine: asks: It has program code that you have not allowed yet.");
    const auto old = read_list(place.wish).remarks;
    CHECK(!old.empty() && old.front().find("removed is left over from an older release") != std::string::npos);
    place.wish.single = place.wish.ours / "removed";
    CHECK(place.answer().starts_with("removed, one; mine: asks: "));
}

void whose() // a mod of the port needs no permission, so it matters which ones are the port's
{
    Place place;
    for (const char *id : {"one", "two"}) {
        place.mod(id, "", "port/mods/");
        place.folder.write(std::string("port/mods/") + id + "/code/a.o", "abc");
    }
    place.on({"one", "two"});
    const std::string asks = "It has program code that you have not allowed yet.";
    same("a missing manifest, separate player folder", place.answer(), "; one: asks: " + asks + "; two: asks: " + asks);
    place.folder.write(
        "port/manifest.json",
        R"({ "format": 1, "files": [{ "path": "ae3-port.exe", "size": 1 }, { "path": "mods/one/mod.json" }, { "path": "mods/one/code/a.o" }, { "path": 5 }] })");
    same("a broken list", place.answer(), "; one: asks: " + asks + "; two: asks: " + asks);
    CHECK(read_list(place.wish).remarks.at(0).starts_with("Mods: manifest.json beside the program, line 1, column "));
    place.folder.write(
        "port/manifest.json",
        R"({ "format": 1, "files": [{ "path": "ae3-port.exe", "size": 1 }, { "path": "mods/one/mod.json" }, { "path": "mods/one/code/a.o", "size": 3, "sha256": "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" }] })");
    same("somebody has put one there", place.answer(), "one; two: asks: " + asks);
    const auto listed = read_list(place.wish);
    CHECK(listed.on[0].is_ours && listed.remarks == std::vector{"Mod code: [allowed code] two = " + listed.on[0].code_sum});
    // The settings beside the program: one folder for both
    place.wish.players = place.wish.ours;
    fs::copy_file(place.folder.path / "mods/list.json", place.wish.players / "list.json");
    same("one folder", place.answer(), "one; two: asks: " + asks);
    // Program code in the folder of one of the port's mods that did not come with it: of somebody else, or of an older release
    const std::string not_ours = "; one: broken: Its program code is not the one that came with the port. Unpack the port once more, with all its files.";
    for (const fs::path &players : {place.folder.path / "mods", place.wish.ours}) {
        place.wish.players = players;
        place.folder.write("port/mods/one/README.txt", "nobody has to allow this");
        same("another text for people", place.answer(), "one; two: asks: " + asks);
        for (const std::string file : {"code/b.o", "code/SCUS_975.01/a.o", "Code/needs.json", "scripts/old.txt"}) {
            place.folder.write("port/mods/one/" + file, "abc");
            same("one more file", place.answer(), "one; two: asks: " + asks);
            const List list = read_list(place.wish);
            CHECK(list.on[0].is_ours && list.on[0].objects == std::vector{place.wish.ours / "one/code/a.o"}); // only its own code runs
            CHECK(_stricmp(list.remarks.at(0).c_str(), ("Mod one: \"" + file + "\" did not come with the port, so it is passed over").c_str()) == 0);
            fs::remove(place.folder.path / "port/mods/one" / file);
            fs::remove(place.folder.path / "port/mods/one/code/SCUS_975.01");
        }
        place.folder.write("port/mods/one/code/a.o", "abd");
        const auto changed = find_candidates(place.wish, [](const Candidate &) { return true; }).all[0].mod;
        CHECK(changed.is_ours);
        place.wish.allowed_code["one"] = changed.code_sum; // even an explicit grant cannot restore an altered built-in
        same("another one in its place", place.answer(), not_ours + "; two: asks: " + asks);
        place.wish.allowed_code.clear();
        fs::remove(place.folder.path / "port/mods/one/code/a.o");
        same("it is missing", place.answer(), not_ours + "; two: asks: " + asks);
        place.folder.write("port/mods/one/code/a.o", "abc");
        same("as it was", place.answer(), "one; two: asks: " + asks);
    }
    fs::remove(place.folder.path / "port/manifest.json");
    same("one folder, and no list of the release", place.answer(), "; one: asks: " + asks + "; two: asks: " + asks);
}

// ---- What a mod is treated as

void contents() // what lies in its folder
{
    Place place;
    const auto with = [&](const std::string &more, const std::vector<std::string> &files) {
        fs::remove_all(place.folder.path / "mods/one");
        place.mod("one", more);
        for (const std::string &file : files)
            place.folder.write("mods/one/" + file, "abc");
        const Candidates all = find_candidates(place.wish, [](const Candidate &) { return true; });
        CHECK(all.all.size() == 1);
        return all.all[0];
    };
    const std::string look = ", \"changes\": \"look\"";
    const auto changes = [&](const std::string &more, const std::vector<std::string> &files) { return std::string(word_for(with(more, files).mod.changes)); };
    CHECK(changes("", {}) == "play" && changes(look, {}) == "look" && changes("", {"textures/a.png"}) == "look" &&
          changes("", {"textures/a.png", "files/a"}) == "play");
    CHECK(changes(look, {"files.eu/a"}) == "play" && changes(look, {"values.json"}) == "play" && changes(look, {"code/a.o"}) == "play" &&
          changes(look, {"textures/a.png", "data/a"}) == "look");
    CHECK(changes(", \"changes\": \"progress\"", {"textures/a.png"}) == "progress" && changes(", \"changes\": \"play\"", {"textures/a.png"}) == "play");
    Mod mod = with("", {"files.de/a", "textures/a.png", "Values.json", "source/a.c", "picture.png", "README.txt"}).mod;
    CHECK(mod.has_files && mod.has_textures && mod.has_values && mod.has_source && !mod.has_scripts && mod.objects.empty() && mod.code_sum.empty());
    CHECK(with("", {"scripts/a.txt"}).misfit->why == Why::newer && with("", {"texts/a.txt"}).misfit->sentence == "It needs a newer version of the port.");
    CHECK(with("", {"CREDITS", "notes/a", "notes/b", "todo.txt"}).remarks ==
          (std::vector<std::string>{"the port does not know what \"notes\" in its folder is for",
                                    "the port does not know what \"todo.txt\" in its folder is for"}));

    // Program code: for all versions of the game, or a folder of its own for the one that runs, and then only what is in there
    const auto objects = [&](const std::vector<std::string> &files) {
        std::string result;
        for (const fs::path &object : with("", files).mod.objects)
            result += object.lexically_relative(place.folder.path / "mods/one/").generic_string() + " ";
        return result;
    };
    CHECK(objects({"code/b.o", "code/a.o", "code/C.o", "code/needs.json", "code/more/c.o", "a.o"}) == "code/C.o code/a.o code/b.o ");
    CHECK(objects({"code/a.o", "code/SCUS_975.01/b.o", "code/SCES_536.42/c.o"}) == "code/SCUS_975.01/b.o " &&
          objects({"code/a.o", "code/SCES_536.42/c.o"}) == "code/a.o ");
    CHECK(objects({"code/a.o", "code/scus_975.01/needs.json"}).empty() && objects({"code/SCPS_150.96/a.o"}).empty());
    // Capitals must not be a way around the question. The sum of the file abc in code/a.o is the one of FORMATS.md, section 5.
    CHECK(with("", {"code/a.o"}).mod.code_sum == "ddc0122df9fd074bcfbbea1221bdb751b9a936020c49a6cac19a60552409c3f9");
    const Candidate hidden = with("", {"CODE/A.O"});
    CHECK(hidden.mod.objects.size() == 1 && hidden.mod.code_sum.size() == 64 && !hidden.is_allowed());
    const auto unseen = find_candidates(place.wish, [](const Candidate &) { return false; });
    CHECK(!unseen.all.at(0).is_allowed());
    CHECK(with("", {"data/a.o"}).is_allowed());
}

void allowed() // the player has to allow program code, and exactly this one
{
    Place place;
    place.mod("one");
    place.mod("two", ", \"needs\": [{ \"id\": \"one\" }]");
    place.folder.write("mods/one/code/a.o", "abc");
    const auto with = [&](const std::string &sum) {
        place.wish.allowed_code["one"] = sum;
        place.on({"one", "two"});
        return place.answer();
    };
    const std::string its_sum = "ddc0122df9fd074bcfbbea1221bdb751b9a936020c49a6cac19a60552409c3f9",
                      needs = "; two: needs: It needs The one, whose program code you have not allowed yet.";
    same("allowed", with(its_sum), "one, two");
    same("never allowed", with(""), "; one: asks: It has program code that you have not allowed yet." + needs);
    const auto lines = lines_for_the_log(read_list(place.wish), {});
    CHECK(std::ranges::find(lines, "Mod code: [allowed code] one = " + its_sum) != lines.end());
    same("another one", with(std::string(64, '5')), "; one: asks: Its program code has changed since you allowed it." + needs);
    place.folder.write("mods/one/code/a.o", "abd"); // somebody has exchanged it
    same("it has changed", with(its_sum), "; one: asks: Its program code has changed since you allowed it." + needs);
    place.folder.write("mods/one/code/a.o", "abc");
    place.folder.write("mods/one/files/new", "anything else can change");
    same("the rest has changed", with(its_sum), "one, two");
    place.folder.write("mods/one/code/more/b.txt", "also what nobody loads");
    same("more code", with(its_sum), "; one: asks: Its program code has changed since you allowed it." + needs);
}

void needs()
{
    Place place;
    const auto need = [](const std::string &id) { return ", \"needs\": [{ \"id\": \"" + id + "\" }]"; };
    // Three that need each other in a circle run. If one of them needs something else that is not there, none does.
    place.mod("one", need("two")), place.mod("two", need("three")), place.mod("three", need("one"));
    place.on({"three", "one", "two"});
    CHECK(place.answer() == "three, one, two");
    place.mod("three", ", \"needs\": [{ \"id\": \"one\" }, { \"id\": \"golden-net\" }]");
    same(
        "a circle with a hole", place.answer(),
        "; three: needs: It needs golden-net, which is not here.; one: needs: It needs The two, which is left out."
        "; two: needs: It needs The three, which is left out.");
    place.mod("three", need("one"));
    place.wish.without = {"two", "nobody"};
    same(
        "without one", place.answer(),
        "; three: needs: It needs The one, which is left out.; one: needs: It needs The two, which is left out."
        "; two: this_time: It is left out in this start.");
    CHECK(read_list(place.wish).remarks == std::vector<std::string>{"Mods: this start is to go without \"nobody\", and there is no such mod"});
    place.wish.without = {"-"}; // the launcher has asked, and the player wants all of them
    same("without nobody", place.answer(), "three, one, two");
    CHECK(read_list(place.wish).remarks.empty());
    std::string many;
    for (int i = 0; i < 101; i++)
        many += "{ \"id\": \"m" + std::to_string(i) + "\" }, ";
    place.mod("three", ", \"needs\": [" + many + "]");
    CHECK(place.answer().find("; three: broken: mod.json, line 1, column ") != std::string::npos &&
          place.answer().find(": at most 100 mods can stand here.") != std::string::npos);
    // The one that goes can take any number of others with it, one after the other.
    List chain;
    constexpr int length = 20'000;
    for (int i = 0; i < length; i++) {
        Mod &mod = chain.on.emplace_back();
        mod.id = mod.name = "m" + std::to_string(i);
        mod.needs.push_back({"m" + std::to_string(i + 1), ""});
    }
    leave_out(chain, "m" + std::to_string(length - 1), {Why::asks, "It has program code that you have not allowed yet."});
    CHECK(chain.on.empty() && chain.left_out.size() == length && chain.left_out[1].because.sentence == "It needs m19999, whose program code you have not allowed yet." &&
          chain.left_out.back().because.sentence == "It needs m1, which is left out.");
}

// ---- Sums, and the file that keeps those of large mods

void sums()
{
    CHECK(sha256("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" &&
          sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    Place place;
    place.mod("one");
    place.on({"one"});
    const fs::path mod = place.folder.path / "mods/one", help = place.folder.path / "mods/sums.txt";
    place.folder.write("mods/one/code/a.o", "abc");
    for (int i = 0; i < 600; i++)
        place.folder.write("mods/one/textures/" + std::to_string(i) + ".png", "picture " + std::to_string(i));
    const auto sum = [&] { return find_candidates(place.wish, [](const Candidate &) { return true; }).all.at(0).mod.sum; };
    place.folder.write("mods/sums.txt.new", "leave this alone");
    const std::string right = sum();
    CHECK(right.size() == 64 && sum() == right);
    Sleep(2500); // what has just been written is not noted
    CHECK(sum() == right && fs::exists(help));
    CHECK(content(place.folder.path / "mods/sums.txt.new") == "leave this alone" && !fs::exists(place.folder.path / "mods/sums.txt.new.1"));

    // It is used: a wrong sum in it comes back. But not for program code, and only as long as the file is still the same.
    const auto rewrite = [&](std::string text) { // with the right sum at its end
        text.resize(text.rfind("end "));
        place.folder.write("mods/sums.txt", text + "end " + sha256(text) + "\n");
    };
    const std::string known = content(help), of_seven = sha256("picture 7");
    CHECK(known.find("code/a.o") == known.npos && known.find(" textures/7.png\n") != known.npos);
    std::string wrong = known;
    wrong.replace(wrong.find(of_seven), 64, std::string(64, '0'));
    rewrite(wrong);
    CHECK(sum() != right);
    const fs::path seven = mod / "textures/7.png";
    const auto when = fs::last_write_time(seven);
    place.folder.write("mods/one/textures/7.png", "picture 7"); // the same bytes again, and the same date: only Windows knows that something has happened
    fs::last_write_time(seven, when);
    CHECK(sum() == right);
    place.folder.write("mods/sums.txt", known);
    place.folder.write("mods/one/textures/7.png", "picture X");
    fs::last_write_time(seven, when);
    const std::string changed = sum();
    CHECK(changed != right);
    fs::remove(help);
    CHECK(sum() == changed);

    // Another program has a file open and lets nobody else in. For a moment that does not matter.
    for (const bool only_a_moment : {true, false}) {
        fs::remove(help);
        const HANDLE scanner = CreateFileW(seven.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(scanner != INVALID_HANDLE_VALUE);
        std::thread lets_go([&] {
            Sleep(200);
            if (only_a_moment)
                CloseHandle(scanner);
        });
        const Candidate one = find_candidates(place.wish, [](const Candidate &) { return true; }).all.at(0);
        same("a file in use", one.misfit ? one.misfit->sentence : one.mod.sum, only_a_moment ? changed : "Its file \"textures/7.png\" cannot be read.");
        lets_go.join();
        if (!only_a_moment)
            CloseHandle(scanner);
    }

    // Whatever is wrong with the file, it only takes longer.
    std::vector<std::string> broken{"", "\n", "sums 1\n", "sums 2\n" + known.substr(7), known + "\n", known.substr(0, known.size() - 1), known.substr(1)};
    for (std::size_t i = 0; i < known.size(); i += known.size() / 40)
        broken.push_back(known.substr(0, i));
    for (std::size_t i = 3; i < known.size(); i += known.size() / 40) {
        broken.push_back(known);
        broken.back()[i] ^= 1;
    }
    for (const std::string &text : broken) {
        place.folder.write("mods/sums.txt", text);
        CHECK(sum() == changed);
    }
    const std::string no_text = "folder \xFF\n" + std::string(64, '0') + " 1 1 1 a\n";
    for (const char *line : {"folder \n", "0 0 0 0 a\n", "x\n", "folder a\nx\n", "\n\n", no_text.c_str()}) { // with a right sum at its end
        rewrite(line + std::string("end "));
        CHECK(sum() == changed);
        rewrite("sums 1\n" + std::string(line) + "end ");
        CHECK(sum() == changed);
    }
}

// Whoever loses patience while the port looks at a large mod for the first time finds a part of the work done the next time.
void sums_on_the_way()
{
    Place place;
    place.mod("one");
    place.on({"one"});
    constexpr int files = 4'600; // so two whole parts of 2,000, and the rest
    fs::create_directories(place.folder.path / "mods/one/textures");
    for (int i = 0; i < files; i++)
        std::ofstream(place.folder.path / "mods/one/textures" / (std::to_string(i) + ".png")) << i;
    Sleep(2500); // what has just been written is not noted

    // Windows writes down what happens in the folder, from the first call on
    const HANDLE folder = CreateFileW(place.wish.players.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    alignas(DWORD) char notes[4096];
    OVERLAPPED wait{};
    wait.hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    const auto listen = [&] { CHECK(ReadDirectoryChangesW(folder, notes, sizeof notes, FALSE, FILE_NOTIFY_CHANGE_FILE_NAME, nullptr, &wait, nullptr)); };
    listen();
    const auto sum = [&] { return find_candidates(place.wish, [](const Candidate &) { return true; }).all.at(0).mod.sum; };
    const std::string right = sum();
    place.folder.write("mods/the-end", "");
    int written = 0;
    for (bool is_end = false; !is_end;) {
        DWORD size = 0;
        CHECK(GetOverlappedResult(folder, &wait, &size, TRUE) && size);
        for (const char *at = notes;;) {
            const auto &note = *reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(at);
            const std::wstring_view name(note.FileName, note.FileNameLength / sizeof(wchar_t));
            written += note.Action == FILE_ACTION_RENAMED_NEW_NAME && name == L"sums.txt";
            is_end |= name == L"the-end";
            if (!note.NextEntryOffset)
                break;
            at += note.NextEntryOffset;
        }
        if (!is_end)
            listen();
    }
    CloseHandle(folder);
    CloseHandle(wait.hEvent);
    CHECK(written == 3);

    // One that ended behind the first part: the sum is the same, and what was missing is noted
    const auto noted = [&] {
        const std::string text = content(place.wish.players / "sums.txt");
        return std::count(text.begin(), text.end(), '\n');
    };
    const auto all = noted();
    CHECK(all == files + 4); // with the first line, the folder, mod.json, and the last line
    std::string text = content(place.wish.players / "sums.txt");
    std::size_t cut = 0;
    for (int lines = 0; lines < 2'000; lines++)
        cut = text.find('\n', cut) + 1;
    text.resize(cut);
    place.folder.write("mods/sums.txt", text + "end " + sha256(text) + "\n");
    CHECK(noted() == 2'001 && sum() == right && noted() == all);
}

// ---- The log, recorded buttons, and going on from an earlier start

const std::string three_settings = R"(, "settings": [
    { "key": "under_score", "kind": "tick", "name": "A", "usual": false },
    { "key": "z", "kind": "number", "name": "B", "from": -5, "to": 5, "step": 0.000001, "usual": 0 },
    { "key": "a1", "kind": "choice", "name": "C", "usual": "x", "choices": [["x", "X"], ["y_2", "Y"]] },
    { "key": "a_", "kind": "tick", "name": "D", "usual": true }])";

void log_lines()
{
    Place place;
    place.mod("one", three_settings + ", \"changes\": \"progress\", \"colour\": 1");
    place.mod("pack");
    place.folder.write("mods/pack/textures/a.png", "abc");
    place.mod("three", ", \"discs\": [\"jp\"]");
    place.mod("off", ", \"colour\": 1");
    place.list(
        R"({ "id": "pack", "on": true }, { "id": "one", "on": true, "settings": { "z": -0.000001, "under_score": true, "a1": "nothing" } },
        { "id": "three", "on": true }, { "id": "off" })");
    const List list = read_list(place.wish);
    const std::string its = list.on.at(1).sum;
    const std::vector<std::string> lines = lines_for_the_log(list, "C:/somewhere/cards with mods");
    const std::vector<std::string> wanted{
        "Mods: 2 on, 1 left out, interface 0, saves in \"cards with mods\"",
        "Mod 1: pack 1.0.0, look, " + list.on[0].sum,
        "Mod 2: one 1.0.0, progress, " + its,
        "Mod setting: one.under_score = yes",
        "Mod setting: one.z = -0.000001",
        "Mod setting: one.a1 = x",
        "Mod setting: one.a_ = yes",
        "Mod left out: three: It is for the Japanese disc, and yours is American.",
        "Mod one: mod.json, line 4, column 193: format 1 has no entry \"colour\" here",
        "Mod one: list.json, line 1, column 150: a1 cannot have this value, so it keeps the usual one, x"};
    CHECK(lines.size() == wanted.size());
    for (std::size_t i = 0; i < lines.size(); i++)
        same("the log", std::string(lines[i], 0, lines[i].find(", column ") == std::string::npos ? std::string::npos : lines[i].find(", line ")),
             std::string(wanted[i], 0, wanted[i].find(", column ") == std::string::npos ? std::string::npos : wanted[i].find(", line ")));
    CHECK(lines[8].ends_with("format 1 has no entry \"colour\" here") && lines[9].ends_with("a1 cannot have this value, so it keeps the usual one, x"));
    // The settings by their keys, digits before _ before letters. A pack of textures changes nothing in the game, so it is not named.
    same("the recording", for_the_recording(list), R"([{"id":"one","version":"1.0.0","sum":")" + its + R"(","settings":{"a1":"x","a_":true,"under_score":true,"z":-0.000001}}])");
    CHECK(changes_the_game(list) && saves_apart(list));
    place.on({"pack"});
    CHECK(for_the_recording(read_list(place.wish)).empty() && !changes_the_game(read_list(place.wish)) &&
          lines_for_the_log(read_list(place.wish), "cards").size() == 2);
    place.list(R"({ "id": "one" }, { "id": "off" }, { "id": "golden-net" })"); // nothing is on, so there is not a line
    CHECK(lines_for_the_log(read_list(place.wish), "cards").empty());
    place.folder.write("mods/list.json", "{");
    const auto broken = lines_for_the_log(read_list(place.wish), "cards");
    CHECK(broken.size() == 1 &&
          broken[0].starts_with("Mods: The list of mods cannot be read, so no mod runs. list.json, line 1, column 2: it ends in the middle"));
}

void writing_choices()
{
    Place place;
    place.mod("story", three_settings + R"(, "changes": "mode")", "port/mods/");
    const fs::path file = place.wish.players / "list.json";
    auto all = for_the_menu(place.wish, {});
    CHECK(all.all.size() == 1 && !all.all[0].on && !fs::exists(file));
    Candidate &story = all.all[0];
    CHECK(save_choice(place.wish, story, nullptr).empty() && place.answer() == "story");
    story.on = true;
    // While this page was open the launcher has put another mod above ours. Even comments, large numbers and duplicate keys stay.
    const std::string before = "\xEF\xBB\xBF" R"({ "format":1, "other":1234567890123456789, "mods":[
        {"id":"absent","on":true}, /* here */
        {"id":"story","on":false,"on":true,"saves_apart":true,"code_allowed":"abc","settings":{"extra":1,},},
        {"id":"story","on":true},]})";
    place.folder.write("mods/list.json", before);
    Setting number = *story.mod.setting("z");
    number.value = 1.25;
    CHECK(save_choice(place.wish, story, &number).empty());
    const auto after = content(file);
    CHECK(after.starts_with(before.substr(0, before.find("1,},"))) && after.ends_with(before.substr(before.find(",},"))));
    const List now = read_list(place.wish);
    CHECK(ids_of(now) == "story" && saves_apart(now) && now.on[0].setting("z")->number() == 1.25);
    CHECK(save_choice(place.wish, story, nullptr).empty() && place.answer().empty());
    CHECK(!fs::exists(place.wish.players / "list.json.new") && !fs::exists(place.wish.players / "list.json.saving"));
    story.on = false;
    // Open-Ape is in the middle of changing the list. Its switch and its order must survive ours.
    const HANDLE saving = CreateFileW((place.wish.players / "list.json.saving").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    CHECK(saving != INVALID_HANDLE_VALUE);
    std::thread launcher([&] {
        Sleep(80);
        place.list(R"({"id":"latest","on":true})");
        CloseHandle(saving);
    });
    const auto problem = save_choice(place.wish, story, nullptr);
    launcher.join();
    CHECK(problem.empty() && content(file).find("latest") < content(file).find("story") && place.answer() == "story");
    place.folder.write("mods/list.json.new", "left over");
    CHECK(save_choice(place.wish, story, &number).empty());
    CHECK(!fs::exists(place.wish.players / "list.json.new"));
    for (const std::string bad : {"[", "{}", R"({"format":2,"mods":[]})", R"({"format":1,"mods":[{"id":"story","on":1}]})"}) {
        place.folder.write("mods/list.json", bad);
        CHECK(!save_choice(place.wish, story, nullptr).empty() && content(file) == bad);
    }
    place.folder.write("mods/list.json", before);
    CHECK(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_READONLY));
    CHECK(!save_choice(place.wish, story, nullptr).empty() && content(file) == before);
    CHECK(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL));
    place.mod("another", R"(, "changes": "mode")");
    place.folder.write("mods/another/code/a.o", "abc");
    all = for_the_menu(place.wish, {});
    CHECK(all.all.front().mod.id == "story" && all.all.back().mod.id == "another");
    Candidate &other = all.all.back();
    CHECK(!other.is_allowed() && !save_choice(place.wish, other, nullptr).empty() && content(file) == before);
    place.wish.allowed_code["another"] = other.mod.code_sum;
    place.list(R"({"id":"another","code_allowed":42})");
    CHECK(save_choice(place.wish, other, nullptr).empty() && place.answer() == "another");
    place.folder.write("mods/another/code/a.o", "different");
    place.on({});
    CHECK(!save_choice(place.wish, other, nullptr).empty() && place.answer().empty());
    // A mod has stopped the game twice, so this start goes without all of them. The page still shows them, and there the player switches it off.
    place.on({"story"});
    Wish without = place.wish;
    without.on = false;
    const List none = read_list(without);
    all = for_the_menu(without, &none);
    CHECK(none.on.empty() && all.all.size() == 2 && all.all[0].on && !all.all[0].misfit && !all.all[1].misfit);
    CHECK(save_choice(without, all.all[0], nullptr).empty() && place.answer().empty());
    all.all[0].on = false; // and on again, for the next one
    CHECK(save_choice(without, all.all[0], nullptr).empty() && place.answer() == "story" && read_list(without).on.empty());
}

void priority_on_the_page()
{
    Place place;
    place.mod("base");
    place.mod("top", R"(, "needs":[{"id":"base"}])");
    place.on({"base"});
    for (bool listed : {false, true}) {
        if (listed)
            place.list(R"({"id":"base","on":true}, /* keep */ {"id":"top","on":false,"extra":1})");
        const auto page = for_the_menu(place.wish);
        CHECK(save_choice(place.wish, page.all.back(), nullptr).empty());
        CHECK(place.answer() == "top, base");
        if (listed) {
            const auto text = content(place.wish.players / "list.json");
            CHECK(text.find("/* keep */") != std::string::npos && text.find(R"("extra":1)") != std::string::npos);
        }
    }
}

void menu_without_mods()
{
    Place place;
    place.mod("one");
    for (const bool all : {true, false}) {
        place.on({"one"});
        place.wish.on = !all;
        place.wish.without = all ? std::vector<std::string>{} : std::vector<std::string>{"one"};
        const List running = read_list(place.wish);
        CHECK(running.on.empty());
        const auto page = for_the_menu(place.wish, &running);
        CHECK(page.all.size() == 1 && page.all.front().on && !page.all.front().misfit);
        CHECK(save_choice(place.wish, page.all.front(), nullptr).empty());
        place.wish.on = true;
        place.wish.without.clear();
        CHECK(place.answer().empty());
    }
}

void another_mode()
{
    Place place;
    place.mod("story", three_settings + R"(, "changes": "mode")");
    place.mod("skip", R"(, "changes": "progress")");
    place.list(R"({ "id": "removed", "on": true }, { "id": "story", "on": true, "settings": { "z": 1.25 } })");
    const List list = read_list(place.wish);
    CHECK(ids_of(list) == "story" && changes_the_game(list) && !saves_apart(list) && list.left_out.empty() && list.remarks.empty());
    const std::string recorded = for_the_recording(list);
    CHECK(recorded.starts_with(R"([{"id":"story","version":"1.0.0",)") && recorded.ends_with(R"("z":1.25}}])"));
    place.on({"story", "skip"});
    CHECK(saves_apart(read_list(place.wish)));
    std::string why;
    CHECK(for_the_recording(read_list_again(place.wish, recorded, why)) == recorded && why.empty());
    CHECK(read_list_again(place.wish, "", why).on.empty() && why.empty()); // switched on after the recording
    fs::remove_all(place.wish.players / "story");
    CHECK(place.answer() == "skip");
    CHECK(read_list_again(place.wish, recorded, why).on.empty() && why.ends_with(" without story."));
}

void goes_on() // read_list_again()
{
    Place place;
    place.mod("one", three_settings);
    place.mod("two");
    place.mod("three");
    place.mod("pack");
    place.folder.write("mods/pack/textures/a.png", "abc");
    const std::string all_on = R"({ "id": "pack", "on": true }, { "id": "one", "on": true, "settings": { "z": 1.25 } }, { "id": "two", "on": true })";
    place.list(all_on);
    const std::string then = for_the_recording(read_list(place.wish));
    CHECK(then.starts_with(R"([{"id":"one",)") && then.find(R"("z":1.25}},{"id":"two",)") != then.npos);
    const auto again = [&](const std::string &recorded) { // what runs, or why it is not possible
        std::string why_not = "something";
        const List list = read_list_again(place.wish, recorded, why_not);
        if (why_not.empty())
            CHECK(for_the_recording(list) == recorded && list.problem.empty());
        return why_not.empty() ? ids_of(list) : why_not;
    };
    same("the same", again(then), "pack, one, two");
    // Today's choices count from the next start: other settings, another order, one switched off, one more
    place.list(
        R"({ "id": "three", "on": true }, { "id": "two", "on": true }, { "id": "one", "on": false, "settings": { "z": 3 } }, { "id": "pack", "on": true })");
    same("other choices", again(then), "one, two, pack");
    place.list("");
    same("none", again(then), "one, two");
    fs::remove(place.folder.path / "mods/list.json");
    same("no list", again(then), "one, two");
    place.folder.write("mods/list.json", "{");
    same("a broken list", again(then), "one, two");
    place.list(all_on);
    same("only pictures", again(""), "pack");

    const std::string cannot = "You cannot go on from that place";
    place.wish.without = {"two"}; // because the game stopped in it
    same("without one", again(then), cannot + " without The two.");
    place.wish.without = {"pack"};
    same("without a pack", again(then), "one, two");
    place.wish.without.clear();
    place.wish.on = false;
    same("without all", again(then), cannot + " without The one.");
    same("without all, and there was none", again(""), "");
    place.wish.on = true;
    place.folder.write("mods/two/files/a", "something new");
    same("changed", again(then), cannot + ", because The two is not the same any more.");
    fs::remove_all(place.folder.path / "mods/two");
    same("gone", again(then), cannot + " without two.");
    place.list("");
    same("gone, also in the list", again(then), cannot + " without two.");
    place.mod("two");
    fs::rename(place.folder.path / "mods/two", place.folder.path / "mods/other"); // Windows says so because of its name
    same("in a folder with another name", again(then), cannot + ", because The two is not the same any more.");
    fs::rename(place.folder.path / "mods/other", place.folder.path / "mods/two");
    CHECK(again(then) == "one, two");
    for (const char *text : {"one", "one 1.0.0", "one 1.0.0 ", "; ", " ", "one 1.0.0 ; ", "One 1.0.0 9a", "one\r 1.0.0 9a"})
        same(text, again(text), cannot + ", because nobody can read which mods it had.");
    std::string other = then;
    same("a setting that nobody allows", again(other.replace(other.find("1.25"), 4, "9")),
         cannot + ", because nobody can read the settings that The one had.");

    // Code that the player has not allowed any more, and a mod of today that does not go together with one of that time
    place.folder.write("mods/two/code/a.o", "abc");
    const std::string allowed = "ddc0122df9fd074bcfbbea1221bdb751b9a936020c49a6cac19a60552409c3f9";
    place.wish.allowed_code["two"] = allowed;
    place.on({"two"});
    const std::string with_code = for_the_recording(read_list(place.wish));
    CHECK(!with_code.empty() && again(with_code) == "two");
    place.wish.allowed_code.clear();
    same("not allowed any more", again(with_code), cannot + " without The two.");
    place.wish.allowed_code["two"] = allowed;
    place.on({});
    place.wish.without = {"two"};
    same("off, and left out as well", again(with_code), cannot + " without The two.");
    place.wish.without.clear();
    place.mod("pack", ", \"not_with\": [\"two\"]");
    place.on({"pack"});
    same("a pack that does not go together with it", again(with_code), "two");
    // One of that time needs a mod that was only a picture, and that is off today
    place.mod("one", ", \"needs\": [{ \"id\": \"pack\" }]");
    place.on({"one", "pack"});
    const std::string with_pack = for_the_recording(read_list(place.wish));
    CHECK(again(with_pack) == "one, pack");
    place.on({"one"});
    same("it needs one that is off", again(with_pack), cannot + " without The one. It needs The pack, which is switched off.");
}

// Mods that take files from the player's Japanese disc
void japanese_disc()
{
    Place place;
    int asked = 0;
    SecondDisc disc;
    place.wish.second_disc = [&](const FromDisc &) { return asked++, disc; };
    const std::string some = "\"disc\": \"jp\", \"files\": [\"stage/asia_c\", \"etc/one.pck.sz\"], \"what\": \"More of it\"";
    const auto one = [&](const std::string &its, const std::string &more = "") { place.mod("one", ", \"from_disc\": { " + its + " }" + more); };
    place.mod("two");
    place.on({"two"});
    one(some);
    CHECK(place.answer() == "two" && asked == 0); // nobody who runs wants anything
    place.on({"one", "two"});
    for (const char *release : {"SCUS_975.01", "SCES_536.42", ""}) {
        place.wish.release = release;
        CHECK(place.answer() == "one, two" && asked == 1);
        asked = 0;
    }
    place.wish.release = "SCPS_150.96";
    CHECK(place.answer() == "one, two" && asked == 0 && read_list(place.wish).on[0].from_disc->disc.state == DiscState::own);
    place.wish.release = "SCUS_975.01";

    // Nobody looks for the disc of a mod that does not run for another reason
    one(some, ", \"discs\": [\"eu\"]");
    CHECK(place.answer().starts_with("two; one: disc: ") && asked == 0);
    one(some, ", \"needs\": [{ \"id\": \"golden-net\" }]");
    CHECK(place.answer().starts_with("two; one: needs: ") && asked == 0);
    one(some);
    place.folder.write("mods/one/code/one.o", "not allowed");
    CHECK(place.answer().starts_with("two; one: asks: ") && asked == 0);
    std::filesystem::remove_all(place.folder.path / "mods" / "one" / "code");

    // What it says
    one(some + ", \"without\": [\"stage/asia_c/text.bin\"], \"needed\": false");
    const Mod mod = read_list(place.wish).on.at(0);
    CHECK(mod.from_disc && (mod.from_disc->files == std::vector<std::string>{"stage/asia_c", "etc/one.pck.sz"}) &&
          mod.from_disc->without == std::vector<std::string>{"stage/asia_c/text.bin"} && mod.from_disc->what == "More of it" && !mod.from_disc->needed);
    CHECK(mod.changes == Changes::play && !read_list(place.wish).on.at(1).from_disc);
    one(some, ", \"changes\": \"look\"");
    CHECK(read_list(place.wish).on.at(0).changes == Changes::play); // it is more than a picture
    one("\"disc\": \"jp\", \"files\": [\"a\"], \"what\": \"More.\", \"wat\": 1");
    const List with_remarks = read_list(place.wish);
    CHECK(with_remarks.on.at(0).from_disc->what == "More" && with_remarks.remarks.size() == 2);
    const auto broken = [&](const std::string &its, const std::string &why) {
        one(its);
        const std::string answer = place.answer();
        if (!answer.starts_with("two; one: broken: mod.json, line 1, column ") || !answer.ends_with(": " + why + "."))
            std::fprintf(stderr, "%s: %s\n", its.c_str(), answer.c_str());
        CHECK(answer.starts_with("two; one: broken: mod.json, line 1, column ") && answer.ends_with(": " + why + "."));
    };
    const std::string path = "this has to be a path as stage/asia_c, with / between its parts, without .. and *, and with at most 200 characters";
    for (const std::string wrong : {"", "/", "/a", "a/", "a//b", "..", "a/..", "../a", "a/../b", ".", "./a", "a\\\\b", "C:/a", "C:a", "a*", "a?", "a|b", "a\\nb", "con", "a/NUL.txt", "a/com1",
                                    "a.", "a /b", "a/b "})
        broken("\"disc\": \"jp\", \"what\": \"x\", \"files\": [\"" + wrong + "\"]", path);
    broken(some + ", \"without\": [\"../a\"]", path);
    broken("\"disc\": \"jp\", \"what\": \"x\", \"files\": [\"" + std::string(201, 'a') + "\"]", path);
    one("\"disc\": \"jp\", \"what\": \"x\", \"files\": [\"" + std::string(200, 'a') + "\"]");
    CHECK(place.answer() == "one, two");
    const auto many = [](int count) {
        std::string result = "\"a\"";
        for (int i = 1; i < count; i++)
            result += ", \"a\"";
        return "[" + result + "]";
    };
    for (const auto &[files, without] : {std::pair(100, 1000), {101, 1}, {1, 1001}}) {
        const std::string its = "\"disc\": \"jp\", \"what\": \"x\", \"files\": " + many(files) + ", \"without\": " + many(without);
        if (files > 100 || without > 1000) {
            broken(its, files > 100 ? "1 to 100 files or folders have to stand here" : "at most 1,000 files can stand here");
        } else {
            one(its);
            CHECK(place.answer() == "one, two");
        }
    }
    broken("\"files\": [\"a\"], \"what\": \"x\"", "\"disc\" is missing");
    broken("\"disc\": \"jp\", \"what\": \"x\"", "\"files\" is missing");
    broken("\"disc\": \"jp\", \"files\": [\"a\"]", "\"what\" is missing");
    broken("\"disc\": \"jp\", \"files\": [\"a\"], \"what\": \"a\\nb\"", "this has to be one line");
    for (const char *other : {"us", "eu", "JP", "kr", ""}) {
        one("\"disc\": \"" + std::string(other) + "\", \"files\": 5"); // nobody here knows how to read the rest
        same("another disc", place.answer(), "two; one: newer: It needs a newer version of the port.");
    }

    // With `needed` it does not run without them, and whoever needs it does not either
    one(some + ", \"needed\": true");
    place.mod("two", ", \"needs\": [{ \"id\": \"one\" }]");
    const std::string need = "; two: needs: It needs The one, which is left out.";
    same("none", place.answer(), "; one: other_disc: It needs the Japanese disc as well, and no image of it is chosen." + need);
    disc = {DiscState::gone};
    same("gone", place.answer(), "; one: other_disc: It needs the Japanese disc as well, and its image cannot be found." + need);
    disc = {DiscState::gone, "its drive does not answer"};
    same("no answer", place.answer(), "; one: other_disc: It needs the Japanese disc as well, and its image cannot be read, because its drive does not answer." + need);
    disc = {DiscState::wrong, "This is another game."};
    same("wrong", place.answer(), "; one: other_disc: It needs the Japanese disc as well, and the chosen image cannot be used. This is another game." + need);
    place.wish.second_disc = nullptr;
    CHECK(place.answer().starts_with("; one: other_disc: "));
    place.wish.second_disc = [&](const FromDisc &) { return disc; };
    disc = {DiscState::here};
    same("here", place.answer(), "one, two");
    disc = {.state = DiscState::here, .damaged = {1}, .remarks = {"nothing of etc/one.pck.sz comes"}};
    same("damaged", place.answer(), "; one: other_disc: It needs the Japanese disc as well, and a part of the chosen image is damaged. Make the image again from your disc." + need);
    CHECK(read_list(place.wish).remarks == std::vector<std::string>{"Mod one: nothing of etc/one.pck.sz comes"}); // the log says which part
    disc = {DiscState::here};

    // What a player reads about a mod that runs without them
    FromDisc from{.files = {"a"}, .without = {}, .what = "Eight more places"};
    const auto says = [&](const SecondDisc &now, const std::string &wanted) {
        from.disc = now;
        same("what is missing", what_is_missing(from), wanted);
    };
    says({DiscState::here}, ""), says({DiscState::own}, "");
    says({DiscState::none}, "No image of the Japanese disc is chosen, so this is missing: Eight more places.");
    says({DiscState::gone}, "The image of the Japanese disc cannot be found, so this is missing: Eight more places.");
    says({DiscState::gone, "its drive does not answer"},
         "The image of the Japanese disc cannot be read, because its drive does not answer, so this is missing: Eight more places.");
    says({DiscState::wrong, "This is a ZIP archive. Unpack it first and choose the .iso file."},
         "The chosen image of the Japanese disc cannot be used, so this is missing: Eight more places. This is a ZIP archive. Unpack it first and choose the .iso file.");
    says({.state = DiscState::here, .damaged = {0}},
         "A part of the image of the Japanese disc is damaged, so a part of this is missing: Eight more places. Make the image again from your disc.");

    // Recorded buttons say whether they had them. The same for a start that is gone through again.
    const std::string with = for_the_recording(read_list(place.wish));
    CHECK(with.find(R"("jp":[]},{"id":"two",)") != with.npos);
    for (const bool needed : {false, true}) {
        one(some + (needed ? ", \"needed\": true" : ""), ", \"settings\": [{ \"key\": \"a\", \"kind\": \"tick\", \"name\": \"A\", \"usual\": true }]");
        disc = {DiscState::here};
        const std::string there = for_the_recording(read_list(place.wish));
        std::string without = there, why_not;
        without.erase(without.find(R"(,"jp":[])"), 8);
        CHECK(there.find(R"("jp":[],"settings":{"a":true}})") != there.npos && compare_recorded(there, without) == SameMods::but_for_the_disc);
        CHECK(compare_recorded(there, there) == SameMods::yes && compare_recorded(there, "") == SameMods::no && compare_recorded("?", without) == SameMods::no);
        const List of_old = read_list_again(place.wish, without, why_not);
        CHECK(why_not.empty() && for_the_recording(of_old) == without && why_the_disc_differs(read_list(place.wish), without).find("without the files that a mod takes") != without.npos);
        // Damaged at that time, and whole now: the same files come as then. The other way round nobody can go on.
        std::string half = there;
        half.replace(half.find("[]"), 2, "[2]");
        if (!needed) {
            disc = {.state = DiscState::here, .damaged = {1}};
            CHECK(for_the_recording(read_list(place.wish)) == half && compare_recorded(half, there) == SameMods::but_for_the_disc);
            const List now_half = read_list_again(place.wish, there, why_not);
            CHECK(why_not.empty() && for_the_recording(now_half) == half && why_not_there(now_half.on.at(0).from_disc->disc).starts_with("A part of the image"));
            CHECK(why_the_disc_differs(now_half, there).ends_with("with another image of the Japanese disc: a part of one of the two is damaged."));
            CHECK(for_the_recording(read_list_again(place.wish, half, why_not)) == half);
            disc = {.state = DiscState::here, .damaged = {0}};
            CHECK(for_the_recording(read_list_again(place.wish, half, why_not)) != half);
        }
        disc = {DiscState::here};
        const List as_then = read_list_again(place.wish, half, why_not);
        CHECK(for_the_recording(as_then) == half && as_then.on.at(0).from_disc->disc.damaged == std::vector<std::size_t>{1});
        CHECK(why_the_disc_differs(read_list(place.wish), half).ends_with("is damaged."));
        for (const char *nonsense : {"[0]", "[-1]", "[2,2]", "[2,1]", "[99999999999999999999999]", "true", "[1.1]"}) {
            std::string other = there;
            other.replace(other.find("[]"), 2, nonsense);
            CHECK(read_list_again(place.wish, other, why_not).on.empty() && !why_not.empty());
        }
        CHECK(for_the_recording(read_list_again(place.wish, there, why_not)) == there && why_not.empty());
        const List then = read_list_again(place.wish, without, why_not); // it did not have them, so this start does not take them either
        CHECK(why_not.empty() && for_the_recording(then) == without && then.on.at(0).from_disc->disc.state == DiscState::not_this_time);
        for (const DiscState now : {DiscState::none, DiscState::gone, DiscState::wrong}) {
            disc = {now};
            const List list = read_list_again(place.wish, there, why_not); // whoever goes on compares, and says why it is not possible
            CHECK(why_not.empty() && compare_recorded(for_the_recording(list), there) == SameMods::but_for_the_disc && !why_not_there(list.on.at(0).from_disc->disc).empty());
            CHECK(for_the_recording(read_list_again(place.wish, without, why_not)) == without && why_not.empty());
        }
    }
    place.wish.release = "SCPS_150.96"; // there they are always
    CHECK(for_the_recording(read_list(place.wish)).find("\"jp\":") == std::string::npos);
}

// ---- start.txt

const std::vector<std::string> ways_to_end{
    "begins", "loads", "loads the second", "loaded", "runs", "ended", "stopped while loading", "stopped in it", "stopped somewhere", "ended early"};
[[noreturn]] void goes_as_far_as(const std::string &way, const fs::path &file) // and then somebody kills the process
{
    List list;
    list.on.resize(2);
    list.on[0].id = "one", list.on[0].version = "1.0.0", list.on[1].id = "two", list.on[1].version = "0.1.3-beta.1";
    const auto at = static_cast<std::size_t>(std::find(ways_to_end.begin(), ways_to_end.end(), way) - ways_to_end.begin());
    StartFile start(file, read_last_start(file), list, "0.1.4");
    const auto die = [] { TerminateProcess(GetCurrentProcess(), 9); };
    if (at >= 1)
        start.loads("one");
    if (way == "stopped while loading")
        start.stopped(""), die();
    if (at >= 2)
        start.loads("two");
    if (at >= 3)
        start.loaded();
    if (way == "ended early")
        start.ended(), die();
    if (at >= 4)
        start.runs(), start.runs();
    if (at == 5)
        start.ended(), start.stopped("one"); // the first one counts
    if (way == "stopped in it")
        start.stopped("two"), start.ended();
    if (way == "stopped somewhere")
        start.stopped("");
    die();
    std::abort();
}
void run_until(const std::string &way, const fs::path &file, DWORD kill_after = INFINITE)
{
    std::string command = std::string(GetCommandLineA()) + " \"dies=" + way + "\" \"file=" + file.string() + "\"";
    STARTUPINFOA start{};
    start.cb = sizeof start;
    PROCESS_INFORMATION process{};
    CHECK(CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &start, &process));
    if (kill_after != INFINITE) {
        Sleep(kill_after);
        TerminateProcess(process.hProcess, 9);
    }
    DWORD code = 0;
    CHECK(WaitForSingleObject(process.hProcess, 20'000) == WAIT_OBJECT_0 && GetExitCodeProcess(process.hProcess, &code) && code == 9);
}

void killed() // in every state, each time by the end of the process and nothing else
{
    const Place place;
    place.mod("one");
    place.mod("two");
    place.on({"one", "two"});
    const fs::path file = place.folder.path / "mods/start.txt";
    using State = LastStart::State;
    const auto after = [&](const std::string &way) {
        run_until(way, file);
        return read_last_start(file);
    };
    const std::string not_going = "The last start with mods did not get going. ", question = "Start without mods this time?";
    const auto sentence = [&](const LastStart &last) { return advice_after(last, place.wish).sentence; };
    LastStart last = after("begins");
    CHECK(last.state == State::begins && last.bad_starts == 1 && last.mod.empty() && sentence(last) == not_going + question);
    const std::string text = content(file);
    CHECK(text.starts_with("bad starts 0\nport 0.1.4, 20") && text.ends_with("\nmods one 1.0.0, two 0.1.3-beta.1\nbegins\n") &&
          !fs::exists(file.string() + ".new"));
    last = after("loads");
    CHECK(last.state == State::loads && last.bad_starts == 2 && last.mod == "one" &&
          sentence(last) == "The last starts with mods did not get going, so this one goes without them.");
    last = after("loaded");
    CHECK(last.state == State::loaded && last.bad_starts == 3 && last.was_loaded && !last.ran);
    last = after("runs");
    CHECK(last.state == State::runs && last.bad_starts == 0 && last.ran && sentence(last).empty() &&
          content(file).ends_with("begins\nloads one\nloads two\nloaded\nruns\n"));
    last = after("loads the second");
    CHECK(last.state == State::loads && last.bad_starts == 1 && last.mod == "two" && sentence(last) == not_going + "(The two was being loaded.) " + question);
    last = after("ended");
    CHECK(last.state == State::ended && last.bad_starts == 0 && sentence(last).empty() && content(file).ends_with("runs\nended\n"));
    last = after("stopped while loading");
    CHECK(last.state == State::stopped && last.bad_starts == 1 && last.mod == "one" && !last.was_loaded &&
          sentence(last) == not_going + "(The one was being loaded.) " + question);
    last = after("ended early");
    CHECK(last.state == State::ended && last.bad_starts == 0 && content(file).ends_with("loaded\nended\n"));
    last = after("stopped in it");
    CHECK(last.state == State::stopped && last.bad_starts == 0 && last.mod == "two" &&
          sentence(last) == "The game stopped in the mod The two. Start without it this time?");
    last = after("stopped somewhere");
    CHECK(last.state == State::stopped && last.bad_starts == 0 && last.mod.empty() && sentence(last).empty() && content(file).ends_with("runs\nstopped -\n"));

    // At any moment, also in the middle of a line or of taking the place of the old file: it can always be read, and one bad start after the other is counted
    after("ended");
    int bad = 0;
    for (DWORD time = 0; time < 40; time++) {
        run_until("runs", file, time);
        last = read_last_start(file);
        CHECK(last.state == State::ended || last.state == State::runs || last.state == State::begins || last.state == State::loads ||
              last.state == State::loaded);
        CHECK(last.bad_starts == 0 || last.bad_starts == bad || last.bad_starts == bad + 1);
        bad = last.bad_starts;
    }
}

void start_file() // what else happens to it
{
    const Place place;
    const fs::path file = place.folder.path / "mods/start.txt";
    StartFile().loads("one"); // nobody plays: nothing is written
    List list;
    StartFile(file, {}, list, "0.1.4").loaded();
    CHECK(!fs::exists(place.folder.path / "mods")); // without a mod nobody makes the folder
    fs::create_directories(place.folder.path / "mods");
    list.on.resize(1);
    list.on[0].id = "one", list.on[0].version = "1.0.0";
    const auto state = [&] { return read_last_start(file).state; };
    StartFile start(file, {}, list, "0.1.4");
    start.loaded();
    CHECK(state() == LastStart::State::loaded);
    LastStart sixth;
    sixth.bad_starts = 6;
    start = StartFile(file, sixth, list, "0.1.4"); // once more in the same start, because it goes on with the mods of another one
    CHECK(state() == LastStart::State::begins && read_last_start(file).bad_starts == 7);

    // Every name for a new one is taken, by starts that were killed while they wrote. What somebody else has put there stays
    for (unsigned i = 0; i < pending_names; i++)
        place.folder.write(pending_name("mods/start.txt", i), i == 3 ? "somebody else's" : i % 2 ? "bad starts 0\nport 0.1.4, 20" : "");
    sixth.bad_starts = 7;
    start = StartFile(file, sixth, list, "0.1.4");
    CHECK(state() == LastStart::State::begins && read_last_start(file).bad_starts == 8 && content(pending_name(file, 3)) == "somebody else's");
    for (unsigned i = 0; i < pending_names; i++)
        CHECK(fs::exists(pending_name(file, i)) == (i == 3));
    fs::remove(pending_name(file, 3));

    // Somebody else reads it at this moment, as the launcher does, and it is read-only, as on a disc
    std::thread reader([&, handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)] {
        Sleep(300);
        CloseHandle(handle);
    });
    start.loaded();
    reader.join();
    CHECK(state() == LastStart::State::loaded);
    CHECK(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_READONLY));
    start = StartFile(file, {}, list, "0.1.4");
    CHECK(state() == LastStart::State::begins);

    const fs::path earlier = place.folder.path / "mods/earlier.txt";
    fs::rename(file, earlier);
    place.folder.write("mods/start.txt", "a different start");
    start.loaded();
    CHECK(content(file) == "a different start");
    place.folder.write("mods/start.txt.new", "keep me");
    start = StartFile(file, {}, list, "0.1.4");
    CHECK(state() == LastStart::State::begins && content(place.folder.path / "mods/start.txt.new") == "keep me");
    fs::remove(place.folder.path / "mods/start.txt.new");

    // The file is gone, or cannot be written: the log says so once, and the game goes on
    const fs::path log = place.folder.path / "log.txt";
    open_log(log);
    fs::remove(file);
    start.loads("one"), start.loaded(), start.runs(), start.ended();
    CHECK(!fs::exists(file));
    const std::string told = content(log);
    CHECK(told.find("start.txt cannot be written (") != told.npos && told.find("). So the next start will not know how this one went.") != told.npos &&
          std::count(told.begin(), told.end(), '\n') == 1);

    // Nobody can write a new one, as on a full disk: then the old one goes as well. Otherwise each start would ask about the same mod once more.
    const std::string stopped = "bad starts 0\nport 0.1.4, 2026-12-27 21:30:00\nmods one 1.0.0\nbegins\nloaded\nruns\nstopped one\n";
    place.folder.write("mods/start.txt", stopped);
    place.folder.write("mods/start.txt.new/in the way", "");
    start = StartFile(file, read_last_start(file), list, "0.1.4");
    start.loaded();
    CHECK(!fs::exists(file));
    fs::remove_all(place.folder.path / "mods/start.txt.new");

    // No mod is on in this start: the file goes, so that nobody takes what is in it for what happens now
    place.folder.write("mods/start.txt", stopped);
    place.folder.write("mods/start.txt.new", "bad starts 0\nport"); // and somebody has ended the program while it wrote this one
    StartFile(file, read_last_start(file), {}, "0.1.4").stopped("one");
    CHECK(!fs::exists(file) && !fs::exists(place.folder.path / "mods/start.txt.new"));
    place.folder.write("mods/start.txt", std::string(2 << 20, '\n')); // somebody else's
    CHECK(state() == LastStart::State::none);
}

} // namespace

int main(int count, char **words_)
{
    for (int i = 1; i + 1 < count; i++)
        if (std::string(words_[i]).starts_with("dies=")) // one of the processes that killed() makes
            goes_as_far_as(words_[i] + 5, words_[i + 1] + 5);
    return run_cases(count, words_,
                     {{"nothing_there", nothing_there},
                      {"words", words},
                      {"settings", settings},
                      {"leaves_out", leaves_out},
                      {"not_together", not_together},
                      {"lists", lists},
                      {"versions", versions},
                      {"last_starts", last_starts},
                      {"names_and_sizes", names_and_sizes},
                      {"strange_names", strange_names},
                      {"list_is_replaced", list_is_replaced},
                      {"links", links},
                      {"capitals", capitals},
                      {"many_files", many_files},
                      {"two_with_one_id", two_with_one_id},
                      {"single", single},
                      {"first_list", first_list},
                      {"whose", whose},
                      {"contents", contents},
                      {"allowed", allowed},
                      {"needs", needs},
                      {"sums", sums},
                      {"sums_on_the_way", sums_on_the_way},
                      {"log_lines", log_lines},
                      {"writing_choices", writing_choices},
                      {"priority_on_the_page", priority_on_the_page},
                      {"menu_without_mods", menu_without_mods},
                      {"another_mode", another_mode},
                      {"goes_on", goes_on},
                      {"japanese_disc", japanese_disc},
                      {"killed", killed},
                      {"start_file", start_file}});
}
