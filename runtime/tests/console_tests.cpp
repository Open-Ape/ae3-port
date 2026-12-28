// Tests of the console around the game: kernel, registers, timers, DMA and the connection to the second processor, with a tiny game
// (console_game.c). console_tests <case> <console.elf> <folder of ps2autotests>. The cases with a file in that folder have to give
// exactly the text that the same test has given on a real PlayStation 2.
#include "program/coverage.h"
#include "call.h"
#include "check.h"
#include "clock.h"
#include "faults.h"
#include "hardware.h"
#include "image.h"
#include "json.h"
#include "kernel.h"
#include "kernel_calls.h"
#include "log.h"
#include "loops.h"
#include "oddities.h" // common/
#include "sif.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>
#include <sstream>
#include <string>

using namespace ae3;

namespace {

GameMap map;
std::string printed;

void print(GameCall &call) // the few forms that the tests use
{
    std::size_t next = 1;
    const auto argument = [&] { const auto i = next++; return i < 6 ? call.integers[i] : call.stack[i - 6]; };
    for (const char *p = at<const char>(call.integers[0]); *p; p++) {
        char number[24];
        if (*p != '%') {
            printed += *p;
        } else if (*++p == 's') {
            printed += at<const char>(argument() & 0xFFFFFFFF);
        } else if (*p == 'd') {
            printed += std::to_string(static_cast<int>(argument()));
        } else {
            const int width = p[1] - '0';
            p += 2; // 0, the width, x
            std::snprintf(number, sizeof number, "%0*x", width, static_cast<unsigned>(argument()));
            printed += number;
        }
    }
}

// A second processor with one service, which adds two numbers after a millisecond
class Adder final : public SecondProcessor {
public:
    Adder() : bytes_(memory_size) { *reinterpret_cast<std::uint32_t *>(&bytes_[0x1000]) = 0x11223344; }
    std::span<std::uint8_t> memory() override { return bytes_; }
    void run_to(std::uint64_t cycle) override { now_ = cycle; }
    std::uint64_t next_event() const override { return waiting_.empty() ? ~0ull : waiting_.front().cycle; }
    bool offers(std::uint32_t server) const override { return server == 0x80000042; }
    std::uint32_t call(std::uint32_t server, std::uint32_t function, std::span<const std::uint8_t> sent, std::uint32_t answer_size) override
    {
        CHECK(server == 0x80000042 && function == 7 && sent.size() == 8 && answer_size == 4);
        std::uint32_t numbers[2];
        std::memcpy(numbers, sent.data(), 8);
        numbers[0] += numbers[1];
        const auto *sum = reinterpret_cast<const std::uint8_t *>(numbers);
        waiting_.push_back({Event::Kind::answer, now_ + cycles_per_second / 1000, ++calls_, 0, {sum, sum + 4}});
        return calls_;
    }
    void command(std::uint32_t, std::span<const std::uint8_t>) override { CHECK(false); }
    std::vector<Event> take_events() override
    {
        std::vector<Event> due;
        while (!waiting_.empty() && waiting_.front().cycle <= now_) {
            due.push_back(waiting_.front());
            waiting_.erase(waiting_.begin());
        }
        return due;
    }
    void restart(const std::string &) override {}
    std::vector<std::int16_t> take_sound() override { return {}; }

private:
    std::vector<std::uint8_t> bytes_;
    std::vector<Event> waiting_;
    std::uint64_t now_ = 0;
    std::uint32_t calls_ = 0;
};

void start(const char *elf, const char *coverage)
{
    claim_address_space();
    load_image(elf, map);
    const auto add = [](Address address, Address place, std::string name, std::uint32_t size = 16) {
        Function f;
        f.address = address;
        f.at = place;
        f.size = size;
        f.name = std::move(name);
        map.functions.push_back(f);
    };
    for (const auto &symbol : map.symbols)
        if (symbol.name.starts_with("f_"))
            add(static_cast<Address>(parse_hex(std::string_view(symbol.name).substr(2))), symbol.start, symbol.name, symbol.size);
    for (const Address a : {0x0042B920, 0x0042B978})
        add(a, map.functions.front().at, "setjmp, longjmp");
    for (Address a = 0x004356C0; a < 0x00435F60; a += 16) // the kernel calls
        add(a, map.functions.front().at, "kernel call");
    map.sort();
    clear_code(map);
    static Jumps jumps(map); // the watch of the coverage asks it later
    CHECK(add_entry([](GameCall &) { CHECK(false); }) == 0x06000000 && add_entry(print) == 0x06000010);
    answer_kernel_calls(map, jumps);
    kernel.install(map);
    hardware.install();
    if (coverage)
        watch_first_calls(map, jumps, coverage);
    jumps.write_all();
    watch_faults(map);
    watch_loops();
}

// The count of the functions that were called (program/coverage.h): a line for each, once, and one for each that the program answers for.
void check_coverage(const char *file, Address called)
{
    std::istringstream lines(read_file(file));
    std::string line, first, second;
    CHECK(std::getline(lines, line) && line == "# ae3 coverage 1");
    std::map<std::string, int> calls, answered;
    while (lines >> first >> second)
        (first == "answered" ? answered : calls)[second]++;
    char name[12];
    std::snprintf(name, sizeof name, "%08X", called);
    CHECK(calls.contains(name) && answered.contains("00435700") && !calls.contains("00435700"));
    for (const auto &[address, count] : calls)
        CHECK(count == 1);
}

struct Case {
    Address test;
    std::uint64_t how; // console_game.c: 1 compares with a recorded result, 2 leaves the picture's interrupt to the test, 8 lets the first thread wait
    int oddities = 0;  // how many different ones there are, if the test goes on after them as a player's game does
};
const std::map<std::string, Case> cases = {
    {"delete", {0x00100100, 1}},    {"exit", {0x00100110, 1}},   {"resume", {0x00100120, 1}},     {"suspend", {0x00100130, 1}},
    {"terminate", {0x00100140, 1}}, {"wakeup", {0x00100150, 1}}, {"sleep", {0x00100160, 1}},      {"stat", {0x00100170, 1}},
    {"dmac_order", {0x00100180, 1}}, {"intc_order", {0x00100190, 3}}, {"order", {0x001001A0, 0}}, {"no_signal", {0x001001C0, 0}},
    {"loops_and_timers", {0x001001D0, 2}}, {"second_processor", {0x001001F0, 0}}, {"late_packet", {0x00100370, 0}},
    {"registers", {0x00100220, 0}},   {"long_jumps", {0x00100240, 0}},
    {"scratchpad", {0x00100250, 1}},  {"scratchpad_chain", {0x00100258, 1}}, {"scratchpad_parts", {0x00100260, 1}}, {"tag_interrupt", {0x00100268, 1}},
    {"signal", {0x00100270, 1}},      {"label", {0x00100278, 1}},    {"list_interrupts", {0x00100280, 0}},
    {"polls", {0x00100360, 0}},      {"storm", {0x001002B0, 0}},       {"loop_place", {0x001002B8, 0}}, {"handler_suspends", {0x00100300, 0}}, {"many_waits", {0x00100320, 0}}, {"text_line", {0x00100330, 0}},
    // These have to stop with a sentence
    {"all_wait", {0x001002C8, 0}},    {"register_waits", {0x001002D0, 0}}, {"loop_waits", {0x001002D8, 0}},
    {"handler_waits", {0x001002E0, 0}}, {"handler_loops", {0x001002F0, 0}},
    {"unknown_strict", {0x00100340, 0}}, {"signal_never", {0x00100350, 8}}, {"register_for_ever", {0x001002D0, 0, 1}}, {"signal_never_for_a_player", {0x00100350, 8, 1}},
    // As a player's game: they go on
    {"unknown", {0x00100340, 0, 19}}, {"register_given_up", {0x00100348, 0, 1}},
    // Not tests: how long a million takes
    {"speed_of_registers", {0x00100230, 2}}, {"speed_of_calls", {0x00100238, 2}},
};

} // namespace

int main(int count, char **words)
try {
    CHECK(count == 4 || count == 5); // name of the test, the game, folder of the recordings, file for the count of the functions
    std::string name = words[1];
    const std::string_view european = "european_";
    const auto standard = name.starts_with(european) ? PictureClock::Standard::pal : PictureClock::Standard::ntsc;
    if (standard == PictureClock::Standard::pal) // the same test on a console with 50 fields a second
        name.erase(0, european.size());
    PictureClock::set(standard);
    const Case &wanted = cases.at(name);
    const char *coverage = count == 5 ? words[4] : nullptr;
    start(words[2], coverage);
    static std::vector<std::string> lines;
    if (wanted.oddities)
        oddities.go_on([](const std::string &line) { lines.push_back(line); }, place_in_game);
    Adder adder;
    sif.connect(adder);
    const auto began = std::chrono::steady_clock::now();
    const bool ended = kernel.run({{0x00100210, {wanted.test, wanted.how}, "", false}}, 0x40000);
    if (standard == PictureClock::Standard::pal) // 4,000 waits, each until the next field begins. The first one ends in field 0
        CHECK(hardware.fields() == 3999 && console_time.now() / (Clock::cycles_per_second / 50) == 3999);
    std::string expected;
    if (wanted.how & 1) {
        expected = read_file(std::filesystem::path(words[3]) / (name + ".expected"));
        std::erase(expected, '\r');
    }
    if (!ended || printed != expected) {
        std::fprintf(stderr, "%s. The test has printed:\n%s\nIt should be:\n%s", ended ? "Another text" : "It did not end", printed.c_str(), expected.c_str());
        return 1;
    }
    for (const std::string &line : lines) // each has its own place in the game
        std::printf("%s\n", line.c_str());
    if (lines.size() != static_cast<std::size_t>(wanted.oddities) || std::any_of(lines.begin(), lines.end(), [](const std::string &line) { return line.find(", in 0010") == std::string::npos; })) {
        std::fprintf(stderr, "%zu oddities, and there should be %d\n", lines.size(), wanted.oddities);
        return 1;
    }
    if (coverage)
        check_coverage(coverage, wanted.test);
    // Every run ends at the same cycle, also when it had to be broken into from outside.
    std::printf("%s ends at cycle %llu, after %.3f seconds of this PC\n", name.c_str(), static_cast<unsigned long long>(console_time.now()),
                std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
} catch (const std::exception &problem) {
    std::fprintf(stderr, "%s\n", problem.what());
    return 1;
}
