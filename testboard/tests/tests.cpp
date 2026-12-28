// Tests of the test board with the tiny game of the runtime (runtime/tests/game.c) and recordings that are made up here:
// tests answer|run <tiny.elf> <testboard.exe>. A board that never says "different" would be worthless, so most cases have a mistake in them.
#include "check.h"
#include "json.h"
#include "jumps.h"
#include "page.h"
#include "replay.h"

#include <windows.h>

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <fstream>
#include <functional>

using board::Outcome;

namespace {

constexpr std::uint32_t frame = 0x01FFF000; // sp at the start of each call

struct Side { // the registers that a recording needs here, by their numbers
    std::map<int, std::uint64_t> general;
    std::map<int, float> real;
    std::map<int, float> vector{}; // x of registers of the vector unit
};
struct Made {
    std::uint32_t target;
    Side before, after;
    std::string changes = "[]";
    std::uint32_t source = 0x00100000;
};

std::string context(Side side)
{
    side.general.try_emplace(29, frame - 0x20);
    std::string zero(32, '0'), text = "{\"pc\":0,\"gpr\":[";
    char digits[40];
    for (int i = 0; i < 32; i++) {
        std::snprintf(digits, sizeof digits, "\"%032llx\"", static_cast<unsigned long long>(side.general[i]));
        text += (i ? "," : "") + std::string(digits);
    }
    text += "],\"hi\":\"0\",\"lo\":\"0\",\"hi1\":\"0\",\"lo1\":\"0\",\"sa\":0,\"facc\":0,\"fpr\":[";
    for (int i = 0; i < 32; i++)
        text += (i ? "," : "") + std::to_string(std::bit_cast<std::uint32_t>(side.real[i]));
    text += "],\"vf\":[";
    for (int i = 0; i < 32; i++) {
        std::snprintf(digits, sizeof digits, "\"%032x\"", std::bit_cast<std::uint32_t>(side.vector[i]));
        text += (i ? "," : "") + std::string(digits);
    }
    text += "],\"acc\":\"" + zero + "\",\"r\":\"" + zero + "\",\"q\":0,\"clip\":0,\"vi\":[0";
    for (int i = 1; i < 16; i++)
        text += ",0";
    return text + "]}";
}

std::string number(std::uint32_t value) { return std::to_string(value); }
class Folder { // a store with one page of code, everything else zero
public:
    explicit Folder(const std::string &test) : path("board-test-" + test + ".tmp") // of its own, because the tests can run at the same time
    {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path / "captures");
        std::vector<std::uint8_t> blocks(5 * 4096); // 0 zeros, 1 code, 2 list of zero pages, 3 list that starts with the code and the text, 4 text
        std::memcpy(blocks.data() + 4 * 4096, "%d %ld", 6);
        const std::uint32_t jump = 2u << 26 | 0x00100000 >> 2; // j 00100000, at the end of 001000B0
        std::memcpy(blocks.data() + 4096 + 0xB0, &jump, 4);
        for (int i = 0; i < 512; i++) {
            const auto name = board::page_hash(blocks.data() + (i == 256 ? 4096 : i == 257 ? 4 * 4096 : 0));
            const std::uint64_t digits[2] = {_byteswap_uint64(name[0]), _byteswap_uint64(name[1])};
            std::memcpy(blocks.data() + 2 * 4096 + i * 16, digits, 16);
        }
        for (int i = 0; i < 5; i++) {
            const auto name = board::page_hash(blocks.data() + i * 4096);
            char digits[40];
            std::snprintf(digits, sizeof digits, "%016llx%016llx", static_cast<unsigned long long>(name[0]), static_cast<unsigned long long>(name[1]));
            hashes[i] = digits;
        }
        std::ofstream(path / "pages.bin", std::ios::binary).write(reinterpret_cast<const char *>(blocks.data()), static_cast<std::streamsize>(blocks.size()));
        std::ofstream index(path / "pages.idx", std::ios::binary);
        for (int i = 0; i < 5; i++)
            index << hashes[i] << ' ' << std::hex << i * 4096 << '\n';
    }
    // Writes the recording of one call and returns its name.
    std::string add(std::uint32_t function, Side before, const std::vector<Made> &calls, Side after, const std::string &changes = "[]")
    {
        before.general[29] = frame;
        std::string text = "{\"format\":2,\"fn\":" + number(function) + ",\"end\":" + number(function + 8) + ",\"sp0\":" + number(frame) + ",\"pagelist\":[";
        for (int i = 0; i < 32; i++)
            text += (i ? ",\"" : "\"") + hashes[i == 1 ? 3 : 2] + "\"";
        text += "],\"spr\":[";
        for (int i = 0; i < 4; i++)
            text += (i ? ",\"" : "\"") + hashes[0] + "\"";
        text += "],\"entry\":" + context(before) + ",\"events\":[";
        for (std::size_t i = 0; i < calls.size(); i++)
            text += std::string(i ? "," : "") + "{\"source\":" + number(calls[i].source) + ",\"target\":" + number(calls[i].target) + ",\"at\":" +
                    context(calls[i].before) + ",\"ret\":" + context(calls[i].after) + ",\"delta\":" + calls[i].changes + "}";
        text += "],\"final\":" + context(after) + ",\"final_delta\":" + changes + "}";
        char name[40];
        std::snprintf(name, sizeof name, "%08X_test_%d.json", function, count++);
        std::ofstream(path / "captures" / name, std::ios::binary) << text;
        return name;
    }
    const std::filesystem::path path;

private:
    std::string hashes[5];
    int count = 0;
};

// What reading a recording says when the store is broken: afterwards, the file is as before
std::string complaint(const Folder &folder, const std::string &recording, const char *file, const std::function<void(std::string &)> &damage)
{
    const std::string whole = ae3::read_file(folder.path / file);
    std::string broken = whole, result;
    damage(broken);
    std::ofstream(folder.path / file, std::ios::binary) << broken;
    try {
        board::Store(folder.path).read(recording);
    } catch (const std::runtime_error &problem) {
        result = problem.what();
    }
    std::ofstream(folder.path / file, std::ios::binary) << whole;
    return result;
}

} // namespace

int main(int count, char **words)
{
    CHECK(count == 4);
    const bool run = std::string(words[1]) == "run";
    ae3::claim_address_space();
    ae3::GameMap map;
    ae3::load_image(words[2], map);
    const std::map<std::string, const char *> types = {
        {"00100000", "i32 (i32, i32)"}, {"00100030", "i32 (i32)"}, {"00100068", "void (ptr)"}, {"00100060", "i32 (ptr)"}, {"001000A0", "i32 ()"},
        {"001000A8", "i32 (ptr)"}, {"001000B0", "i32 (i32)"}, {"001000B8", "float (float)"}, {"00100088", "i32 ()"}, {"001000C0", "void (ptr, i32)"},
        {"00100090", "i32 ()"}, {"00100010", "i64 ({ i32, i32 })"}, {"00100058", "void (ptr, ptr, i64)"}, {"00100100", "void (ptr)"},
        {"00100108", "void ()"}, {"00100110", "i32 ()"}, {"00100118", "i32 (ptr)"}, {"00100120", "i32 (i32)"}, {"00100128", "i32 (ptr, ...)"},
        {"00100130", "i32 (i32)"}, {"00100138", "i32 (i32, i32)"}, {"00100168", "i32 (i32)"},
        {"00100170", "i32 (i32, i32, i32, i32, i32, i32, i64, i64, i64)"}};
    const std::map<std::string, std::vector<std::string>> places = { // these are described by places, the others by type
        {"00100000", {"a0", "a1"}}, {"001000B8", {"f12"}}, {"001000A8", {"a0"}}, {"00100128", {"a0", "..."}}, {"00100138", {"a0", "a1:unused"}},
        {"00100168", {"a0"}}, {"00100170", {"a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "stack+0"}}};
    for (const auto &symbol : map.symbols)
        if (symbol.name.starts_with("f_")) {
            const std::string address = symbol.name.substr(2);
            const auto type = types.find(address);
            ae3::Function f;
            f.address = static_cast<ae3::Address>(ae3::parse_hex(address));
            f.at = symbol.start;
            f.size = symbol.size;
            f.name = address == "00100058" ? "memcpy" : "func_" + address;
            f.source = "tests/game.c";
            f.type = type == types.end() ? "" : type->second;
            if (const auto place = places.find(address); place != places.end()) {
                f.has_places = true;
                f.in = place->second;
                f.out = f.in[0] == "f12" ? "f0" : "v0";
            }
            map.functions.push_back(f);
        }
    map.sort();
    ae3::clear_code(map);
    ae3::Jumps jumps(map);
    for (const auto &f : map.functions)
        jumps.watch(f.address, board::Board::called_by_game);
    jumps.write_all();
    ae3::add_entry([](ae3::GameCall &call) { ae3::stop_game(call, ae3::Fault::Kind::missing_piece, "needs a piece"); });
    ae3::watch_faults(map);
    ae3::allow_null_pointers(); // as in main.cpp
    static HANDLE watcher;
    watcher = board::watch_time(500);

    Folder folder(words[1]);
    std::vector<std::string> names;
    std::vector<std::pair<Outcome::Kind, const char *>> expected;
    std::map<std::string, std::function<bool(const Outcome &)>> marks; // what else has to be said about a recording
    const auto expect = [&](Outcome::Kind kind, const char *cause, const std::string &name) {
        expected.emplace_back(kind, cause);
        names.push_back(name);
    };
    constexpr auto same = Outcome::Kind::same, different = Outcome::Kind::different, not_run = Outcome::Kind::not_run;
    const auto a = [](std::uint64_t a0, std::uint64_t a1 = 0) { return Side{{{4, a0}, {5, a1}}, {}}; };
    const auto v = [](std::uint64_t v0) { return Side{{{2, v0}}, {}}; };

    // The result
    expect(same, "", folder.add(0x00100000, a(7, 5), {}, v(2)));
    expect(same, "", folder.add(0x00100000, a(5, 7), {}, v(0xFFFFFFFFFFFFFFFE)));
    expect(different, "loses the upper half of a register", folder.add(0x00100000, a(5, 7), {}, v(0xFFFFFFFE))); // not extended with its sign
    expect(different, "returns another value", folder.add(0x00100000, a(7, 5), {}, v(3)));
    expect(same, "", folder.add(0x001000B8, {{}, {{12, 2.0f}}}, {}, {{}, {{0, std::bit_cast<float>(0x400CCCCDu)}}}));
    expect(different, "a float differs in the last bits", folder.add(0x001000B8, {{}, {{12, 2.0f}}}, {}, {{}, {{0, std::bit_cast<float>(0x400CCCCFu)}}}));

    // Calls: the recorded answer is another one than the compiled function gives, so it shows which of them was used. When the
    // compiled callees run, each has to give what the recording says.
    const auto call = [&](std::uint64_t a0, std::uint64_t a1) { return std::vector<Made>{{0x00100000, a(a0, a1), v(run ? 8 : 50)}}; };
    if (run)
        expect(different, "a compiled callee gives another result", folder.add(0x00100030, a(9), {{0x00100000, a(9, 1), v(50)}}, v(16)));
    expect(same, "", folder.add(0x00100030, a(9), call(9, 1), v(run ? 16 : 100)));
    expect(different, "passes another argument", folder.add(0x00100030, a(9), call(9, 2), v(100)));
    expect(different, "does not make a recorded call", folder.add(0x00100030, a(9), {{0x001000A8, a(9, 1), v(50)}}, v(100)));
    expect(different, "does not make a recorded call",
           folder.add(0x00100030, a(9), {{0x00100000, a(9, 1), v(run ? 8 : 50)}, {0x00100000, a(9, 1), v(50)}}, v(run ? 16 : 100)));

    // Memory
    expect(same, "", folder.add(0x00100068, a(0x00200000), {}, {}, "[[2097152,\"01000000\"]]"));
    expect(different, "leaves other values in memory", folder.add(0x00100068, a(0x00200000), {}, {}));
    expect(different, "leaves other values in memory", folder.add(0x00100068, a(0x00200000), {}, {}, "[[2097152,\"01000000\"],[31457280,\"05\"]]"));
    expect(same, "", folder.add(0x00100060, a(0x00200000), {}, v(1))); // nothing is left from the replays before
    expect(same, "", folder.add(0x00100068, a(0x70000010), {}, {}, "[[1879048208,\"01000000\"],[33550300,\"77\"]]")); // the second one is its frame
    expect(same, "", folder.add(0x001000C0, a(0x00200000, 3), {{0x00100000, a(3, 1), v(2)}}, {}, "[[2097160,\"03000000\"]]"));

    // A variable on its stack, filled by the callee: the address differs, the variable is the same
    const Side own = a(frame - 0x10);
    const std::string fills = "[[" + number(frame - 0x10) + ",\"04000000\"]]";
    expect(same, "", folder.add(0x001000A0, {}, {{0x001000A8, own, v(2), fills}}, v(42)));
    if (!run) {
        expect(different, "returns another value", folder.add(0x001000A0, {}, {{0x001000A8, own, v(3), fills}}, v(42)));
        // Half of the number lay there before, so the recording has only the other half as a change of the callee
        const std::string half = "[[" + number(frame - 0x10) + ",\"0400\"]]", whole = "[[" + number(frame - 0x10) + ",\"04000100\"]]";
        expect(same, "what its own variables held is not known: with the compiled callees something differs", folder.add(0x001000A0, {}, {{0x001000A8, own, v(2), half}}, v(0x10004 * 10 + 2), whole));
        // The 4 lay there already, so the recording says that the callee changed nothing. The compiled callee shows that it writes it
        expect(same, "", folder.add(0x001000A0, {}, {{0x001000A8, own, v(2)}}, v(42)));
        marks[names.back()] = [](const Outcome &r) { return r.with_callees; };
    }
    // The recording passes a place in the game's memory. That may be the same structure at another place, but then it has to hold the
    // same after the call: the compiled callee writes 4, and the recording has 0 there.
    expect(different, run ? "passes another argument" : "passes a structure at another place",
           folder.add(0x001000A0, {}, {{0x001000A8, a(0x00200000), v(2)}}, v(42)));

    // Variable arguments: the text at 00101000 says that a number of 32 and one of 64 bits follow. And one that the callee never looks at
    const auto prints = [](std::uint64_t number, std::uint64_t large) {
        return std::vector<Made>{{0x00100128, Side{{{4, 0x00101000}, {5, number}, {6, large}}, {}}, Side{{{2, '%'}}, {}}}};
    };
    expect(same, "", folder.add(0x00100120, a(9), prints(9, 9ull << 32), v('%')));
    expect(different, "passes another argument", folder.add(0x00100120, a(9), prints(8, 9ull << 32), v('%')));
    expect(different, "loses the upper half of a register", folder.add(0x00100120, a(9), prints(9, 8ull << 32), v('%')));
    expect(same, "", folder.add(0x00100130, a(9), {{0x00100138, a(9, 4), v(9)}}, v(9)));

    // An argument on the stack is not in the recording either: the compiled callee shows whether it is right, alone as well.
    const auto nine = [&](std::uint64_t result) {
        return std::vector<Made>{{0x00100170, Side{{{4, 1}, {5, 2}, {6, 3}, {7, 4}, {8, 5}, {9, 6}, {10, 7}, {11, 8}}, {}}, v(result)}};
    };
    expect(same, "", folder.add(0x00100168, a(9), nine(18), v(19)));
    marks[names.back()] = [run](const Outcome &r) { return r.with_callees == !run; };
    expect(different, "a compiled callee gives another result", folder.add(0x00100168, a(9), nine(16), v(17)));

    // A counter that an interrupt moves on may be higher in the recording, but not where the function that counts is replayed itself.
    expect(same, "", folder.add(0x00100068, a(0x00200100), {}, {}, "[[2097408,\"02000000\"]]"));
    expect(different, "leaves other values in memory", folder.add(0x00100068, a(0x00200104), {}, {}, "[[2097412,\"02000000\"]]"));

    // What the variable held is not in the recording. The compiled callee uses it: 5 here, but the original must have had 6.
    const std::string stores = "[[2097152,\"0600\"]]", right = "[[2097152,\"0500\"]]";
    expect(same, "", folder.add(0x00100110, {}, {{0x00100118, own, v(5), right}}, v(7), right));
    marks[names.back()] = [](const Outcome &r) { return r.passed_locals && !r.partly; };
    expect(run ? different : same, run ? "leaves other values in memory" : "what its own variables held is not known: with the compiled callees something differs",
           folder.add(0x00100110, {}, {{0x00100118, own, v(6), stores}}, v(7), stores));
    marks[names.back()] = [run](const Outcome &r) { return r.partly == !run; };

    // The vector unit: a register that the source names has to be the same, others are only mentioned. What the function has put
    // there stays when a callee does not change it, even if the recording has something else there.
    const auto unit = [](std::map<int, float> x) { return Side{{}, {}, std::move(x)}; };
    const auto between = [&](float x) {
        return std::vector<Made>{{0x00100000, Side{{{4, 1}, {5, 2}}, {}, {{5, x}}}, Side{{{2, ~0ull}}, {}, {{5, x}}}}};
    };
    const std::string three = "[[2097156,\"00004040\"]]", eight = "[[2097156,\"00000041\"]]";
    expect(same, "", folder.add(0x00100100, a(0x00200000), between(3.0f), unit({{5, 3.0f}}), three));
    expect(run ? same : different, run ? "the original leaves values in the vector unit that are not there here" : "leaves other values in the vector unit",
           folder.add(0x00100100, a(0x00200000), between(3.0f), unit({{5, 100.0f}}), three));
    expect(different, "leaves other values in memory", folder.add(0x00100100, a(0x00200000), between(8.0f), unit({{5, 8.0f}}), eight));
    expect(same, "the original leaves values in the vector unit that are not there here",
           folder.add(0x00100030, a(9), call(9, 1), Side{{{2, run ? 16u : 100u}}, {}, {{1, 3.0f}}}));
    marks[names.back()] = [](const Outcome &r) { return r.partly; };

    // Memory that is not the game's: a variable of the image, and the kernel's memory
    expect(different, "writes to a variable of the image instead of the game's own", folder.add(0x00100108, {}, {}, {}));
    const std::string kernel = "[[524288,\"01\"]]";
    expect(not_run, "changes memory of the PS2's kernel", folder.add(0x00100060, a(0x00200000), {}, v(1), kernel));
    expect(same, "", folder.add(0x00100030, a(9), {{0x00100000, a(9, 1), v(run ? 8 : 50), kernel}}, v(run ? 16 : 100), kernel)); // done by the callee

    // A copy that the old compiler left to memcpy, and a null pointer
    expect(same, "", folder.add(0x00100030, a(9), {{0x00100058, {}, {}}, {0x00100000, a(9, 1), v(run ? 8 : 50)}}, v(run ? 16 : 100)));
    marks[names.back()] = [](const Outcome &r) { return r.helpers == 1; };
    expect(same, "", folder.add(0x00100060, a(0x40), {}, v(1)));
    marks[names.back()] = [](const Outcome &r) { return r.null_pointers; };

    // The original goes on in another function with a jump, which the recorder does not see
    expect(same, "", folder.add(0x001000B0, a(9), {}, v(6)));

    // What cannot be run says so
    expect(not_run, "its type is not understood", folder.add(0x00100010, {}, {}, {}));
    expect(not_run, "needs a missing piece", folder.add(0x00100090, {}, {}, {}));
    expect(not_run, "needs a register of the PS2's hardware", folder.add(0x00100060, a(0x10003000), {}, {}));
    expect(different, "uses a wrong address", folder.add(0x00100060, a(0x60000000), {}, {}));
    expect(not_run, "does not end", folder.add(0x00100088, {}, {}, {}));
    expect(same, "", folder.add(0x00100000, a(7, 5), {}, v(2)));

    // A store that is damaged or cut short
    const auto cut_by = [](std::size_t bytes) { return [bytes](std::string &text) { text.resize(text.size() - bytes); }; };
    const std::string recording = "captures/" + names[0];
    CHECK(complaint(folder, names[0], recording.c_str(), cut_by(100)).starts_with("JSON: "));
    CHECK(complaint(folder, names[0], "pages.bin", cut_by(2 * 4096)) == "the recording names a memory page that is not in the store");
    CHECK(complaint(folder, names[0], "pages.bin", [](std::string &bytes) { bytes[5000] ^= 1; }) == "a memory page in the store is broken");
    CHECK(complaint(folder, names[0], "pages.idx", cut_by(2)) == "a memory page in the store is broken"); // the last number has lost digits
    CHECK(complaint(folder, names[0], "pages.bin", cut_by(0)).empty());

    const board::Store store(folder.path);
    CHECK(store.names().size() == names.size());
    const board::Counter counters[] = {{0x00200100, 0x00100108}, {0x00200104, 0x00100068}};
    const ae3::Address helpers[] = {0x00100058};
    board::Board board(map, store, {run, false, counters, helpers});
    std::vector<Outcome> results;
    for (std::size_t i = 0; i < names.size(); i++) {
        const Outcome r = board.run(store.read(names[i]));
        if (r.kind != expected[i].first || r.cause != expected[i].second) {
            std::fprintf(stderr, "%s is %d \"%s\" (%s) instead of %d \"%s\"\n", names[i].c_str(), static_cast<int>(r.kind), r.cause.c_str(),
                         r.detail.c_str(), static_cast<int>(expected[i].first), expected[i].second);
            return 1;
        }
        if (const auto mark = marks.find(names[i]); mark != marks.end() && !mark->second(r)) {
            std::fprintf(stderr, "%s has not the right marks (%s)\n", names[i].c_str(), r.detail.c_str());
            return 1;
        }
        results.push_back(r);
    }

    // The watch must not miss an endless replay when it is late: here it sleeps until the second replay is running, and must not take
    // the end of the first for the end of that one.
    const auto endless = std::find_if(names.begin(), names.end(), [](const std::string &n) { return n.starts_with("00100088"); });
    SuspendThread(watcher);
    CHECK(board.run(store.read(names[0])).kind == same);
    CloseHandle(CreateThread(nullptr, 0, [](void *) -> DWORD { Sleep(200); return ResumeThread(watcher); }, nullptr, 0, nullptr));
    CHECK(board.run(store.read(*endless)).cause == "does not end");

    // A broken image is reported once, not by every worker again and again.
    std::filesystem::create_directories(folder.path / "image");
    std::ofstream(folder.path / "image/game.elf", std::ios::binary) << ae3::read_file(words[2]).substr(0, 400);
    std::ofstream(folder.path / "image/game.json") << R"({"image_base": "03000000", "runtime_missing": "06000000", "link": "board",)"
                                                      R"("functions": {}, "missing": {}})";
    const std::string path = folder.path.string();
    const std::string command = std::string("\"\"") + words[3] + "\" --image " + path + "/image --program none --recordings " + path + " 2> " + path + "/said\"";
    CHECK(std::system(command.c_str()) == 1);
    const std::string said = ae3::read_file(folder.path / "said");
    CHECK(said.find("ends too early") != std::string::npos && said.find("ends too early") == said.rfind("ends too early"));

    // The table: one line for each function, and a page that holds it
    const board::Table table(map, names, results);
    table.write_json(path + "/table.json");
    table.write_page(path + "/table.html");
    const std::string text = ae3::read_file(path + "/table.json");
    const ae3::Json json = ae3::Json::read(text);
    CHECK(json["functions"].items().size() == map.functions.size());
    for (const ae3::Json &f : json["functions"].items()) {
        if (f["address"].text() == "00100000")
            CHECK(f["state"].text() == "different" && f["same"].number() == 3 && f["different"].number() == 2);
        if (f["address"].text() == "00100110" && !run)
            CHECK(f["state"].text() == "partly" && f["same"].number() == 1 && f["partly"].number() == 1);
        if (f["address"].text() == "001000B0")
            CHECK(f["state"].text() == "same");
        if (f["address"].text() == "00100020")
            CHECK(f["state"].text() == "no recording");
    }
    CHECK(ae3::read_file(path + "/table.html").find("\"address\":\"001000B0\"") != std::string::npos);
    return 0;
}
