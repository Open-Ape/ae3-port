// The reader for the files of mods (mods/json_text.h), and whether docs/mods/examples has what its page says. The tests of the launcher read the same page.
#include "mods/json_text.h"
#include "mods/sums.h"
#include "mods_tests.h"

#include <atomic>
#include <set>
#include <thread>

using namespace ae3::mods;
namespace fs = std::filesystem;

namespace {

bool same(const JsonText &a, const JsonText &b)
{
    if (a.kind() != b.kind())
        return false;
    switch (a.kind()) {
    case JsonText::Kind::nothing: return true;
    case JsonText::Kind::yes_or_no: return a.yes_or_no() == b.yes_or_no();
    case JsonText::Kind::number: return a.number() == b.number();
    case JsonText::Kind::text: return a.text() == b.text();
    case JsonText::Kind::list: return std::equal(a.items().begin(), a.items().end(), b.items().begin(), b.items().end(), same);
    case JsonText::Kind::object: break;
    }
    for (const auto &[one, other] : {std::pair(&a, &b), std::pair(&b, &a)})
        for (const auto &[name, value] : one->members())
            if (!other->find(name) || !same(*one->find(name), *other->find(name)))
                return false;
    return true;
}

void files()
{
    for (const auto &row : examples("json")) {
        CHECK(row.size() == 3);
        const std::string &name = row[0];
        const std::string problem = refused([&] {
            const JsonText all = JsonText::read_file(argument("examples") / name);
            if (name != "json/good-one-value.json" && name != "json/good-depth-32.json")
                for (const JsonText &pair : all.items())
                    if (pair.items().size() != 2 || !same(pair.items()[0], pair.items()[1]))
                        pair.fail("these two are not the same");
        });
        if (problem != row[2])
            std::fprintf(stderr, "%s: \"%s\" and not \"%s\"\n", name.c_str(), problem.c_str(), row[2].c_str());
        CHECK(problem == row[2] && problem.empty() == (row[1] == "good"));
    }
}

void sizes()
{
    const Folder folder;
    std::string text = "[1]" + std::string(JsonText::largest - 3, ' ');
    folder.write("a.json", text);
    CHECK(JsonText::read_file(folder.path / "a.json").items().at(0).number() == 1);
    folder.write("a.json", text + ' ');
    CHECK(refused([&] { JsonText::read_file(folder.path / "a.json"); }) == "it is larger than 1 MB");
    CHECK(refused([&] { JsonText::read_file(folder.path / "b.json"); }) == "it cannot be read");
    CHECK(refused([&] { JsonText::read_file(folder.path); }) == "it cannot be read");
    CHECK(JsonText::read_file(folder.path / "a.json", 2 * JsonText::largest).items().size() == 1); // the list of files of a release can be larger
    folder.write("a.json", std::string(2 * JsonText::largest + 1, ' '));
    CHECK(refused([&] { JsonText::read_file(folder.path / "a.json", 2 * JsonText::largest); }) == "it is larger than 2 MB");
    CHECK(refused([&] { JsonText::read_file(L"NUL"); }) == "it cannot be read"); // a device
    std::string deep(500'000, '['); // no stack is used up by it
    CHECK(refused([&] { JsonText::read(deep); }) == "line 1, column 33: more than 32 lists and objects are inside of each other");
}

// A launcher puts a new list.json in the place of the old one while the port reads it, and for a moment there is none then. A virus scanner keeps it to
// itself for a while
void while_it_changes()
{
    const Folder folder;
    const fs::path file = folder.path / "list.json", fresh = folder.path / "list.json.new";
    const std::string small = "[1]", large = "[2" + std::string(20'000, ' ') + "]";
    folder.write("list.json", small);
    std::atomic<int> replaced = 0;
    {
        const std::jthread launcher([&](const std::stop_token &enough) {
            for (int i = 0; !enough.stop_requested(); i++) {
                folder.write("list.json.new", i % 2 ? small : large);
                replaced += MoveFileExW(fresh.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
            }
        });
        for (int i = 0; i < 5'000 || replaced < 50; i++) {
            const std::string text = read_whole(file, JsonText::largest);
            CHECK(text == small || text == large);
        }
    }

    const HANDLE scanner = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(scanner != INVALID_HANDLE_VALUE);
    const std::jthread lets_go([&] {
        Sleep(200);
        CloseHandle(scanner);
    });
    CHECK(JsonText::read_file(file).items().size() == 1);
}

void kinds()
{
    const JsonText all = JsonText::read("{\n  \"a\": 1.5,\n  \"b\": \"two\",\n  \"a\": 9007199254740992,\n  \"c\": 1e16, \"d\": [true, null]\n}");
    CHECK(all.members().size() == 5 && all.find("a")->whole_number() == 9007199254740992 && all.find("d")->items()[0].yes_or_no() && !all.find("e"));
    CHECK(all.find("d")->items()[1].kind() == JsonText::Kind::nothing);
    CHECK(refused([&] { all.members()[0].second.whole_number(); }) == "line 2, column 8: a whole number has to stand here");
    CHECK(refused([&] { all.find("c")->whole_number(); }) == "line 5, column 8: a whole number has to stand here");
    CHECK(refused([&] { all.find("b")->number(); }) == "line 3, column 8: a number has to stand here");
    CHECK(refused([&] { all.find("a")->text(); }) == "line 4, column 8: a text in quotes has to stand here");
    CHECK(refused([&] { all.find("b")->yes_or_no(); }) == "line 3, column 8: true or false has to stand here");
    CHECK(refused([&] { all.items(); }) == "line 1, column 1: a list in [ ] has to stand here");
    CHECK(refused([&] { all.find("d")->find("a"); }) == "line 5, column 19: an object in { } has to stand here");
    CHECK(all.place() == "line 1, column 1" && all.find("d")->items()[1].place() == "line 5, column 26");
    CHECK(refused([&] { all.find("b")->fail("so it is not"); }) == "line 3, column 8: so it is not");
}

// What the port says about texts and names of strangers
void texts()
{
    for (const auto *mark : {"\xFF\xFE", "\xFE\xFF"})
        CHECK(refused([&] { JsonText::read(mark); }) == "line 1, column 1: this is not UTF-8. The file has to be saved as UTF-8");
    CHECK(in_quotes("a \"b\" \\ c\n\x1F \xC3\xB6") == "\"a \\\"b\\\" \\\\ c\\u000a\\u001f \xC3\xB6\"");
    for (const std::string text : {"", "a \"b\" \\ \t\r\n\x01\x1F\x7F", "\xC3\xB6 \xE2\x80\xAE \xF0\x9F\x90\x92"})
        CHECK(JsonText::read(in_quotes(text)).text() == text);
    CHECK(utf8(L"mods/\u00F6\\\xD83D\xDC12.png") == "mods/\xC3\xB6\\\xF0\x9F\x90\x92.png");
    CHECK(utf8(L"half \xD83D.png") == "half \xEF\xBF\xBD.png" && utf8(fs::path()).empty());

    CHECK(shown("code/moon.o") == "\"code/moon.o\"" && shown("") == "\"\"");
    CHECK(shown("two\nlines\t\x7F \xC2\x85 \xE2\x80\xA8 \xE2\x80\xAEpmuj \xE2\x81\xA7") == "\"two?lines?? ? ? ?pmuj ?\"");
    CHECK(shown("cut off \xC3") == "\"cut off ?\"" && shown("\xFF\xFE") == "\"??\""); // and never something that is no UTF-8
    std::string sixty;
    for (int i = 0; i < 60; i++)
        sixty += "\xC3\xB6";
    CHECK(shown(sixty) == '"' + sixty + '"' && shown(sixty + "x") == '"' + sixty + "...\"");

    CHECK(is_one_line("Moon jump \xC3\xB6 \xC2\xA0 \xE2\x80\xA7 \xE2\x80\xAF \xE2\x81\xA5 \xE2\x81\xAA") && is_one_line(""));
    for (const char *text : {"a\nb", "a\rb", "a\tb", "\x7F", "\xC2\x9F", "\xE2\x80\xA8", "\xE2\x80\xAE", "\xE2\x81\xA6", "\xE2\x81\xA9", "\xC3"})
        CHECK(!is_one_line(text));
}

// Each example is in the table, and each line of the table has an example.
void page()
{
    const std::set<std::string> beside{"mods/list.json", "mods/.half-unpacked", "values/memory.txt",
                                       "values/README.md", "needs/game.json", "needs/README.md"};
    std::set<std::string> named, there;
    for (const std::string folder : {"json", "mods", "lists", "values", "needs", "start", "check"}) {
        for (const auto &row : examples(folder))
            CHECK(named.insert(row[0]).second);
        for (const auto &entry : fs::directory_iterator(argument("examples") / folder))
            there.insert(folder + "/" + entry.path().filename().string());
    }
    for (const std::string &name : beside)
        CHECK(there.erase(name) == 1);
    for (const std::string &name : named)
        if (!there.contains(name))
            std::fprintf(stderr, "%s is not there\n", name.c_str());
    for (const std::string &name : there)
        if (!named.contains(name))
            std::fprintf(stderr, "%s has no line on the page\n", name.c_str());
    CHECK(named == there);
}

// The kinds of files that may not be given to others: the page for people and the one for the tests of the kit and of the launcher say the same.
void kinds_of_files()
{
    const auto table_in = [](const fs::path &page) {
        std::ifstream in(page);
        std::vector<std::string> rows;
        for (std::string line; std::getline(in, line);)
            if (line.starts_with("| `."))
                rows.push_back(line);
        return rows;
    };
    const auto rows = table_in(argument("examples") / "README.md");
    CHECK(rows.size() == 2 && rows == table_in(argument("examples") / ".." / "FORMATS.md"));
    std::set<std::string> kinds;
    const Folder folder;
    for (const std::string &row : rows)
        for (std::size_t from = row.find('`'); from != row.npos && row[from + 1] == '.'; from = row.find('`', row.find('`', from + 1) + 1)) {
            const auto kind = row.substr(from + 1, row.find('`', from + 1) - from - 1);
            CHECK(kinds.insert(kind).second);
            for (const std::string top : {"data/", "Source/inside/"}) {
                const auto file = top + "one" + kind;
                folder.write(file, "");
                const auto problem = refused([&] { files_in(folder.path); });
                CHECK(problem.empty() == (top == "Source/inside/" && row.ends_with("only in `source\\` |")));
                CHECK(fs::remove(folder.path / file));
            }
        }
    folder.write("source/one.Js.txt", "");
    folder.write("other/source/one.Js", "");
    CHECK(refused([&] { files_in(folder.path); }) == "This mod contains a program (one.Js). Mods for this port never need one.");
    CHECK(kinds.size() == 30 && kinds.contains(".exe") && kinds.contains(".bat"));
}

} // namespace

int main(int count, char **words)
{
    return run_cases(count, words,
                     {{"files", files},
                      {"sizes", sizes},
                      {"while_it_changes", while_it_changes},
                      {"kinds", kinds},
                      {"texts", texts},
                      {"page", page},
                      {"kinds_of_files", kinds_of_files}});
}
