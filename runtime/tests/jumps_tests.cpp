// What stands at the PS2 addresses of the functions (jumps.h), with the tiny game and with functions of mods that are put together here byte by byte.
#include "call.h"
#include "jumps.h"
#include "kernel_calls.h"
#include "mods_tests.h"
#include "program/coverage.h"

#include <array>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <random>
#include <thread>
#include <utility>

using namespace ae3;

namespace {

GameMap map;
GameStack *stack;
std::optional<Jumps> jumps;
constexpr Address minus = 0x00100000, minus_and_twice = 0x00100030; // a - b, and (a - 1) * 2, which calls the first one
constexpr Range code{mods_range.start, mods_range.start + 0x1000}, variables{code.end, code.end + 0x1000};
Address free_code = code.start;

void start()
{
    map = load_tiny_game();
    add_entry([](GameCall &) {}); // the first one opens the way out of the game
    clear_code(map);
    stack = &make_stack(0x10000);
    commit(code, Access::read_write);
    commit(variables, Access::read_write);
}

void write_jumps() // the last step before the game runs
{
    protect(code, Access::execute);
    jumps->write_all();
}

Address put(std::initializer_list<std::uint8_t> before, std::uint32_t number, std::initializer_list<std::uint8_t> between, std::uint32_t second,
            std::initializer_list<std::uint8_t> after)
{
    std::uint8_t *to = at(free_code);
    to = std::copy(before.begin(), before.end(), to);
    std::memcpy(to, &number, 4);
    to = std::copy(between.begin(), between.end(), to + 4);
    if (between.size())
        std::memcpy(std::exchange(to, to + 4), &second, 4);
    std::copy(after.begin(), after.end(), to);
    return std::exchange(free_code, free_code + 32);
}
Address number_only(std::uint32_t number) { return put({0xB8}, number, {}, 0, {0xC3}); } // mov eax, number; ret
Address twice_and(Address next, std::uint32_t number) // sub rsp, 8; mov eax, [next]; call rax; lea eax, [rax * 2 + number]; add rsp, 8; ret
{
    return put({0x48, 0x83, 0xEC, 0x08, 0x8B, 0x04, 0x25}, next, {0xFF, 0xD0, 0x8D, 0x04, 0x45}, number, {0x48, 0x83, 0xC4, 0x08, 0xC3});
}
Jumps::Link around(std::uint32_t number, int order) // gives twice of what comes behind it, and this number more
{
    static Address next = variables.start;
    const Address place = std::exchange(next, next + 4);
    return {.own = twice_and(place, number), .next = at<Address>(place), .replaces = false, .order = order};
}
Jumps::Link in_place(std::uint32_t number, int order) { return {.own = number_only(number), .next = nullptr, .replaces = true, .order = order}; }

int call(Address function, std::uint32_t a = 50, std::uint32_t b = 8) // through its PS2 address, as the game does it
{
    Registers r;
    r.integers[0] = a, r.integers[1] = b;
    CHECK(call_game(function, r, *stack));
    return static_cast<int>(r.rax);
}

void without_mods() // the same bytes as ever
{
    start();
    jumps.emplace(map);
    write_jumps();
    CHECK(map.functions.size() == 43);
    for (const Function &f : map.functions) {
        const std::uint32_t distance = f.at - (f.address + 5);
        CHECK(*at(f.address) == 0xE9 && std::memcmp(at(f.address + 1), &distance, 4) == 0);
        CHECK(jumps->go_on(f.address) == f.at && jumps->is_free(f.address));
    }
    CHECK(call(minus) == 42 && call(minus_and_twice) == 98);
}

void row() // from outside to inside: those around it, the highest first, then the highest one that takes its place
{
    start();
    jumps.emplace(map);
    const Jumps::Link high = around(1, 0), low = around(3, 2), first = around(5, 2), moments = around(7, -1);
    const Jumps::Link replaces_low = in_place(20, 3), replaces = in_place(10, 1), replaces_lowest = in_place(30, 4);
    CHECK(jumps->add(minus, low) == Jumps::Answer::yes);
    write_jumps();
    CHECK(call(minus) == 42 * 2 + 3 && call(minus_and_twice) == (49 * 2 + 3) * 2);
    CHECK(*low.next == map.find(minus)->at && jumps->go_on(minus) == low.own);
    const auto add = [&](const Jumps::Link &link) {
        CHECK(jumps->add(minus, link) == Jumps::Answer::yes);
        jumps->renew({&minus, 1});
        return call(minus);
    };
    CHECK(add(high) == (42 * 2 + 3) * 2 + 1);
    CHECK(add(first) == ((42 * 2 + 5) * 2 + 3) * 2 + 1); // the same place in the list: the first one lies outside
    CHECK(add(moments) == (((42 * 2 + 5) * 2 + 3) * 2 + 1) * 2 + 7);
    CHECK(*moments.next == high.own && *high.next == low.own && *low.next == first.own);
    CHECK(add(replaces_low) == (((20 * 2 + 5) * 2 + 3) * 2 + 1) * 2 + 7);
    CHECK(add(replaces) == (((10 * 2 + 5) * 2 + 3) * 2 + 1) * 2 + 7); // the higher one, and it lies inside of all that go around it
    CHECK(add(replaces_lowest) == (((10 * 2 + 5) * 2 + 3) * 2 + 1) * 2 + 7);
    CHECK(call(minus_and_twice, 11) == ((((10 * 2 + 5) * 2 + 3) * 2 + 1) * 2 + 7) * 2); // the game itself comes here as well
}

void closed()
{
    start();
    jumps.emplace(map, std::array{minus_and_twice, Address{0x00900000}}); // the second one is not in this game
    jumps->answer(minus, [](GameCall &call) { call.rax = 5; });
    for (const Address function : {minus, minus_and_twice})
        for (const Jumps::Link &link : {around(1, 0), in_place(1, 0)})
            CHECK(jumps->add(function, link) == Jumps::Answer::closed);
    CHECK(jumps->add(minus + 4, around(1, 0)) == Jumps::Answer::not_here && jumps->add(0, around(1, 0)) == Jumps::Answer::not_here);
    CHECK(refused([] { jumps->answer(0x00100004, nullptr); }) == "There is no function at 00100004.");
    CHECK(refused([] { jumps->watch(0x00900000, nullptr); }) == "There is no function at 00900000.");
    write_jumps();
    CHECK(call(minus) == 5 && call(minus_and_twice) == 10 && !jumps->is_free(minus) && jumps->is_free(minus_and_twice));
}

// Many functions of mods around and in place of one, added in any order. A simple calculation says what has to come out.
void any_order()
{
    start();
    std::mt19937 random(1);
    struct One {
        Jumps::Link link;
        std::uint32_t number;
    };
    std::vector<One> waiting, all; // all: as they have to lie in the row
    for (std::uint32_t i = 0; i < 100; i++) {
        const std::uint32_t number = 1000 + i * 7;
        const int order = static_cast<int>(random() % 9) - 1;
        waiting.push_back({random() % 4 ? around(number, order) : in_place(number, order), number});
    }
    jumps.emplace(map);
    write_jumps();
    for (int step = 0; step < 500; step++) {
        const unsigned what = random() % 3;
        if (what == 0 && !waiting.empty()) {
            CHECK(jumps->add(minus, waiting.back().link) == Jumps::Answer::yes);
            jumps->renew({&minus, 1});
            all.push_back(waiting.back());
            waiting.pop_back();
            std::stable_sort(all.begin(), all.end(), [](const One &a, const One &b) { return a.link.order < b.link.order; });
        } else if (what == 1) {
            jumps->watch(minus, [](GameCall &call) { call.next = jumps->go_on(call.address()); });
            jumps->renew({&minus, 1});
        } else {
            jumps->stop_watching(minus);
        }
        Address inside = map.find(minus)->at;
        std::uint32_t result = 42;
        const auto place = std::find_if(all.begin(), all.end(), [](const One &one) { return one.link.replaces; });
        if (place != all.end())
            inside = place->link.own, result = place->number;
        for (auto one = all.rbegin(); one != all.rend(); ++one) {
            if (one->link.replaces)
                continue;
            CHECK(*one->link.next == inside);
            inside = one->link.own, result = result * 2 + one->number;
        }
        CHECK(static_cast<std::uint32_t>(call(minus)) == result && jumps->go_on(minus) == inside);
    }
    CHECK(waiting.empty());
}

Jumps::Link asks_before(Address entry, int order) // calls this entry point, and gives what comes behind it then
{
    static Address next = variables.start + 0x800;
    const Address place = std::exchange(next, next + 4);
    return {.own = put({0x48, 0x83, 0xEC, 0x08, 0xB8}, entry, {0xFF, 0xD0, 0x8B, 0x04, 0x25}, place, {0xFF, 0xD0, 0x48, 0x83, 0xC4, 0x08, 0xC3}),
            .next = at<Address>(place), .order = order};
}

void on_the_stack() // a function is added behind one that is already running
{
    start();
    static const auto extra = around(3, 1);
    const Address entry = add_entry([](GameCall &) {
        CHECK(jumps->add(minus, extra) == Jumps::Answer::yes);
        jumps->renew({&minus, 1});
    });
    jumps.emplace(map);
    for (const Jumps::Link &link : {asks_before(entry, 0), around(5, 2), in_place(10, 3)})
        CHECK(jumps->add(minus, link) == Jumps::Answer::yes);
    write_jumps();
    CHECK(call(minus) == (10 * 2 + 5) * 2 + 3);
}

void other_threads() // cannot change anything
{
    start();
    jumps.emplace(map);
    jumps->watch(minus_and_twice, [](GameCall &call) { call.rax = 7; });
    CHECK(jumps->add(minus, around(1, 0)) == Jumps::Answer::yes);
    write_jumps();
    int refusals = 0;
    std::thread([&] {
        const std::function<void()> changes[] = {[] { jumps->renew({&minus, 1}); }, [] { jumps->stop_watching(minus_and_twice); }};
        for (const auto &change : changes)
            refusals += refused(change) == "Only the thread of the game may change what stands at the addresses of its functions.";
    }).join();
    CHECK(refusals == 2 && call(minus) == 85 && call(minus_and_twice) == 7);
}

int seen;
void see(GameCall &call)
{
    if (++seen == 3)
        jumps->stop_watching(call.address());
    call.next = jumps->go_on(call.address());
}

void watch() // it stands in front of the mods, and can go at any time
{
    start();
    jumps.emplace(map);
    jumps->watch(minus, see);
    CHECK(jumps->add(minus, around(1, 0)) == Jumps::Answer::yes && !jumps->is_free(minus));
    write_jumps();
    CHECK(call(minus) == 85 && call(minus_and_twice) == 99 * 2 && seen == 2);
    CHECK(call(minus) == 85 && seen == 3); // in this call it goes
    CHECK(call(minus) == 85 && seen == 3 && jumps->is_free(minus) && *at(minus) == 0xE9);
}

void watch_all() // of every function, as --watch all does it: the calls that mods make count as well
{
    start();
    jumps.emplace(map);
    static std::map<Address, int> calls;
    for (const Function &f : map.functions)
        jumps->watch(f.address, [](GameCall &call) {
            calls[call.address()]++;
            call.next = jumps->go_on(call.address());
        });
    CHECK(jumps->add(minus_and_twice, around(1, 0)) == Jumps::Answer::yes && jumps->add(minus, around(3, 1)) == Jumps::Answer::yes);
    write_jumps();
    CHECK(call(minus_and_twice) == (49 * 2 + 3) * 2 * 2 + 1 && calls.size() == 2 && calls[minus] == 1 && calls[minus_and_twice] == 1);
}

void first_calls() // --coverage: the first call of each function gives a line and reaches the mods like all others
{
    start();
    const Folder folder;
    jumps.emplace(map);
    jumps->answer(0x00100040, [](GameCall &call) { call.rax = 5; });
    CHECK(jumps->add(minus, around(1, 0)) == Jumps::Answer::yes);
    watch_first_calls(map, *jumps, folder.path / "calls.txt");
    write_jumps();
    CHECK(call(minus) == 85 && *at(minus) == 0xE9 && *at(minus_and_twice) == 0xE8);
    CHECK(call(minus) == 85 && call(minus_and_twice) == 198 && call(minus_and_twice) == 198 && call(0x00100040) == 5);
    CHECK(content(folder.path / "calls.txt") == "# ae3 coverage 1\nanswered 00100040\n0 00100000\n0 00100030\n");
}

void same_as()
{
    start();
    jumps.emplace(map);
    jumps->same_as(minus_and_twice, minus);
    write_jumps();
    CHECK(call(minus_and_twice) == 42);
}

// Without mods the first 1,024 are enough. Each thing that the port does for a mod takes one more.
void many_entries()
{
    start();
    std::vector<Address> all;
    const std::string full = refused([&] {
        for (;;)
            all.push_back(add_entry([](GameCall &call) { call.rax = call.address() ^ call.integers[0]; }));
    });
    CHECK(full == "There are no entry points left." && all.size() == 7935); // start() has made one more
    CHECK(all[0] == entry_range.start + 0x10 && all[1022] == entry_range.start + 0x3FF0);
    CHECK(all[1023] == entry_range.start + 0x5000 && all.back() == entry_range.start + 0x1FFF0);
    for (const Address entry : {all[0], all[1022], all[1023], all.back()})
        CHECK(static_cast<Address>(call(entry, 0x1234)) == (entry ^ 0x1234));
}

void closed_for_makers() // the list in the kit is the one of this program
{
    std::vector<Address> all;
    std::ifstream in(argument("closed"));
    for (std::string line; std::getline(in, line);)
        if (!line.starts_with('#'))
            all.push_back(static_cast<Address>(std::stoul(line.substr(0, 8), nullptr, 16)));
    const std::vector<Address> closed = closed_for_mods();
    for (const Address address : closed)
        if (std::count(all.begin(), all.end(), address) != 1)
            std::fprintf(stderr, "%08X is not there once\n", address);
    CHECK(all == closed);
}

} // namespace

int main(int count, char **words)
{
    return run_cases(count, words, {{"without_mods", without_mods}, {"row", row}, {"any_order", any_order}, {"on_the_stack", on_the_stack},
                                    {"other_threads", other_threads}, {"closed", closed}, {"watch", watch}, {"watch_all", watch_all},
                                    {"first_calls", first_calls}, {"same_as", same_as}, {"many_entries", many_entries},
                                    {"closed_for_makers", closed_for_makers}});
}
