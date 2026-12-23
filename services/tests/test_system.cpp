// Memory, modules, clock and the joined processor, without anything from the disc.
#include "board.h"
#include "check.h"
#include "modules.h"
#include "second_processor.h"

#include <cstdio>
#include <exception>
#include <functional>
#include <iterator>
#include <map>
#include <random>
#include <string>

namespace {

using services::Bytes;
using services::Heap;
using services::word;
using services::words;
using Kind = ae3::SecondProcessor::Event::Kind;

class NoWorld final : public ae3::Outside {
public:
    std::uint32_t disc_sectors() override { return 0; }
    bool read_disc(std::uint32_t, std::uint32_t, std::uint8_t*) override { return false; }
    ae3::Pad pad(unsigned) override { return {}; }
    void rumble(unsigned, bool, std::uint8_t) override {}
    ae3::DateTime now() override { return {2005, 7, 14, 12, 0, 0}; }
    std::string card_folder(unsigned) override { return {}; }
};

template <typename Function>
bool stops(Function function) {
    try {
        function();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

std::uint32_t ask(ae3::SecondProcessor& processor, std::uint32_t server, std::uint32_t function, const Bytes& sent) {
    const std::uint32_t number = processor.call(server, function, sent, 4);
    const auto events = processor.take_events();
    CHECK(events.size() == 1 && events[0].kind == Kind::answer && events[0].number == number && events[0].data.size() == 4);
    return word(events[0].data, 0);
}

void heap_gives_and_takes() {
    Heap heap(0x1000, 0x9000);
    CHECK(heap.all_free() == 0x8000 && heap.largest_free() == 0x8000);
    const auto a = heap.allocate(1), b = heap.allocate(0x101), c = heap.allocate(Heap::Place::highest, 0x100);
    CHECK(a == 0x1000 && b == 0x1100 && c == 0x8F00); // blocks of 256 bytes
    CHECK(heap.allocate(0) == 0 && heap.allocate(0x8000) == 0);
    CHECK(heap.release(a) && !heap.release(a) && !heap.release(b + 0x100));
    CHECK(heap.allocate(0x200) == 0x1300 && heap.allocate(0x100) == 0x1000); // the first hole that is large enough
    CHECK(heap.allocate(Heap::Place::at_address, 0x100, 0x4000) == 0x4000);
    CHECK(heap.allocate(Heap::Place::at_address, 0x100, 0x4000) == 0 && heap.allocate(Heap::Place::at_address, 0x100, 0x4010) == 0);
    CHECK(!heap.release(0) && !heap.release(0x9000)); // the system's own
}

void heap_keeps_its_books() {
    std::mt19937 random(1);
    Heap heap(0x20000, 0x1F0000);
    std::map<std::uint32_t, std::uint32_t> used;
    for (int i = 0; i < 20000; ++i) {
        if (random() % 2 || used.empty()) {
            const std::uint32_t size = random() % 0x8000 + 1;
            const auto place = static_cast<Heap::Place>(random() % 3);
            const auto address = heap.allocate(place, size, (random() % 0x1D00 + 0x200) * 0x100);
            if (!address) continue;
            const std::uint32_t whole = (size + 255) / 256 * 256;
            CHECK(address >= 0x20000 && address + whole <= 0x1F0000);
            const auto next = used.lower_bound(address);
            CHECK(next == used.end() || address + whole <= next->first);
            CHECK(next == used.begin() || std::prev(next)->first + std::prev(next)->second <= address);
            used[address] = whole;
        } else {
            const auto victim = std::next(used.begin(), random() % used.size());
            CHECK(heap.release(victim->first));
            used.erase(victim);
        }
        std::uint32_t sum = 0;
        for (const auto& [address, size] : used) sum += size;
        CHECK(heap.all_free() == 0x1D0000 - sum);
    }
    while (!used.empty()) {
        CHECK(heap.release(used.begin()->first));
        used.erase(used.begin());
    }
    CHECK(heap.largest_free() == 0x1D0000);
}

void heap_service_answers() {
    NoWorld world;
    const auto processor = ae3::make_second_processor(world);
    constexpr std::uint32_t server = 0x80000003;
    const auto free_before = ask(*processor, server, 7, {});
    const auto a = ask(*processor, server, 1, words({0x1234})), b = ask(*processor, server, 4, words({0x100, 1, 0}));
    CHECK(a != 0 && b > a && ask(*processor, server, 5, {}) == 0x200000);
    CHECK(ask(*processor, server, 7, {}) == free_before - 0x1300 - 0x100);
    CHECK(ask(*processor, server, 8, words({a + 0x500})) == a && ask(*processor, server, 9, words({a + 0x500})) == 0x1300);
    CHECK(ask(*processor, server, 8, words({a + 0x1300})) == (0x80000000 | (a + 0x1300))); // free: the top bit is set
    CHECK(ask(*processor, server, 2, words({a})) == 0 && ask(*processor, server, 2, words({a})) == 0xFFFFFFFF);
    CHECK(ask(*processor, server, 7, {}) == free_before - 0x100);
    CHECK(stops([&] { processor->call(server, 99, {}, 4); }));

    // 3: a file by its name. There is no disc in this world, and no device "host".
    for (const std::string name : {"cdrom0:\\DATA.BIN;1", "host0:data.bin"}) {
        Bytes request(4 + name.size() + 1);
        std::copy(name.begin(), name.end(), request.begin() + 4);
        const auto number = processor->call(server, 3, request, 4);
        processor->run_to(processor->next_event());
        const auto events = processor->take_events();
        CHECK(events.size() == 1 && events[0].number == number && word(events[0].data, 0) == 0xFFFFFFFF);
    }
}

// An ELF file with one section that names the module.
Bytes made_up_module(const std::string& name) {
    Bytes image(52 + 2 * 40 + 28 + name.size() + 1);
    services::put(image, 0, std::uint32_t{0x464C457F});
    services::put(image, 32, std::uint32_t{52});
    services::put(image, 46, std::uint16_t{40});
    services::put(image, 48, std::uint16_t{2});
    services::put(image, 52 + 40 + 4, std::uint32_t{0x70000080});
    services::put(image, 52 + 40 + 16, std::uint32_t{132});
    services::put(image, 52 + 40 + 20, static_cast<std::uint32_t>(26 + name.size() + 1));
    std::copy(name.begin(), name.end(), image.begin() + 132 + 26);
    return image;
}

void modules_are_recognised_by_content() {
    const Bytes image = made_up_module("nobody");
    CHECK(services::module_name(image) == "nobody" && services::module_size(image) && *services::module_size(image) == 132 + 26 + 7);
    CHECK(!services::find_module(image) && !services::module_size(Bytes(100)));
    const std::string letter = "a";
    CHECK(services::module_sum(Bytes(letter.begin(), letter.end())) == 0xaf63dc4c8601ec8c); // published value of FNV-1a

    NoWorld world;
    const auto processor = ae3::make_second_processor(world);
    CHECK(ask(*processor, 0x80000006, 0xFF, {}) == 0x30303033);
    Bytes request(0x200);
    services::put(request, 0, std::uint32_t{0x30000});
    processor->call(0x80000006, 6, request, 8); // nothing there
    CHECK(word(processor->take_events().at(0).data, 0) == static_cast<std::uint32_t>(-201));
    std::copy(image.begin(), image.end(), processor->memory().begin() + 0x30000);
    std::string message;
    try {
        processor->call(0x80000006, 6, request, 8);
    } catch (const std::exception& e) {
        message = e.what();
    }
    CHECK(message.find("nobody") != std::string::npos);
    CHECK(stops([&] { processor->call(0x80000006, 7, request, 8); }));
}

void single_values_in_memory() {
    NoWorld world;
    const auto processor = ae3::make_second_processor(world);
    ask(*processor, 0x80000006, 2, words({0x80040000, 2, 0x11223344}));
    ask(*processor, 0x80000006, 2, words({0x40001, 0, 0xFF}));
    CHECK(ask(*processor, 0x80000006, 3, words({0x40000, 2})) == 0x1122FF44);
    CHECK(ask(*processor, 0x80000006, 3, words({0x40002, 1})) == 0x1122);
}

void appointments_come_in_order() {
    NoWorld world;
    services::ClockBoard board(world);
    std::string order;
    board.at(20, [&] { order += 'c'; });
    board.at(10, [&] {
        order += 'a';
        board.at(5, [&] { order += 'b'; }); // in the past means now
        board.after(10, [&] { order += 'd'; });
    });
    CHECK(board.next_event() == 10);
    board.run_to(9);
    CHECK(order.empty() && board.now() == 9);
    board.run_to(100);
    CHECK(order == "abcd" && board.now() == 100 && board.next_event() == ~std::uint64_t{0});
    CHECK(stops([&] { (void)board.memory(0x1FFFFF, 2); }) && board.memory(0xA01FFFFF, 1).size() == 1);
}

void answers_have_the_wanted_size() {
    NoWorld world;
    services::ClockBoard board(world);
    board.expect(7, 8);
    board.answer(7, words({1}));
    board.copy(0x1000, words({2}));
    board.command(0x12, words({3, 4}));
    const auto events = board.take_events();
    CHECK(events.size() == 3 && events[0].data == words({1, 0}) && events[0].number == 7);
    CHECK(events[1].kind == Kind::copy && events[1].address == 0x1000 && events[2].kind == Kind::command && events[2].number == 0x12);
    CHECK(board.take_events().empty());
}

void restart_forgets() {
    NoWorld world;
    const auto processor = ae3::make_second_processor(world);
    CHECK(processor->offers(0x80000003) && processor->offers(0x80000006) && !processor->offers(0x11223344) && !processor->offers(0x80000400));
    const auto before = ask(*processor, 0x80000003, 7, {});
    ask(*processor, 0x80000003, 1, words({0x1000}));
    processor->memory()[0x30000] = 1;
    processor->run_to(768 * 100);
    processor->restart("cdrom0:\\IOPRP300.IMG;1");
    CHECK(processor->memory()[0x30000] == 0 && ask(*processor, 0x80000003, 7, {}) == before);
    CHECK(processor->take_sound().size() == 200 && processor->take_sound().empty()); // silence has a length too
    CHECK(stops([&] { processor->call(0x12345, 0, {}, 0); }) && stops([&] { processor->command(0x77, {}); }));
    processor->command(0x80000001, words({3, 4}));
}

// The console's version, as the main processor's library reads it: the call says "accepted", the result comes with a command.
void files_of_the_system() {
    NoWorld world;
    const auto processor = ae3::make_second_processor(world);
    constexpr std::uint32_t files = 0x80000001, buffer = 0x76CC40, came = 0x80000011;
    std::map<std::uint32_t, Bytes> main; // what was copied, by address
    const auto call = [&](std::uint32_t function, const Bytes& sent) {
        CHECK(ask(*processor, files, function, sent) == 1);
        processor->run_to(processor->next_event());
        const auto events = processor->take_events();
        CHECK(!events.empty() && events.back().kind == Kind::command && events.back().number == came);
        for (const auto& e : events)
            if (e.kind == Kind::copy) main[e.address] = e.data;
        const auto& result = main.at(buffer);
        CHECK(word(result, 0) == 7 && word(result, 4) == function && word(result, 8) == 0x1234 && word(result, 12) == 4);
        return word(result, 16);
    };
    CHECK(ask(*processor, files, 0xFF, words({buffer, buffer + 0x440})) == 0x30303033);
    auto open = words({7, 0x1234, 4, 1, 0});
    for (const char c : std::string("rom0:ROMVER")) open.push_back(static_cast<std::uint8_t>(c));
    open.resize(0x418);
    const auto handle = call(0, open);
    CHECK(handle >= 2 && handle < 32);
    constexpr std::uint32_t target = 0x69A4F8; // 8 bytes in front of a line of the cache
    CHECK(call(2, words({7, 0x1234, 4, handle, target, 14, 0, 0})) == 14);
    const auto& ends = main.at(buffer);
    CHECK(word(ends, 20) == 8 && word(ends, 24) == 6 && word(ends, 28) == target && word(ends, 32) == target + 8);
    CHECK(std::string(ends.begin() + 36, ends.begin() + 44) == "0160AC20" && std::string(ends.begin() + 100, ends.begin() + 106) == "010730");
    CHECK(call(2, words({7, 0x1234, 4, handle, target, 14, 0, 0})) == 1 && call(2, words({7, 0x1234, 4, handle, target, 14, 0, 0})) == 0);
    CHECK(call(1, words({7, 0x1234, 4, handle, 0})) == 0 && call(1, words({7, 0x1234, 4, handle, 0})) == 0xFFFFFFF7);
    open[20] = 'x';
    CHECK(stops([&] { processor->call(files, 0, open, 4); }) && stops([&] { processor->call(files, 3, {}, 4); }));
}

struct Test {
    const char* name;
    void (*run)();
};
constexpr Test tests[] = {
    {"heap_gives_and_takes", heap_gives_and_takes},
    {"heap_keeps_its_books", heap_keeps_its_books},
    {"heap_service_answers", heap_service_answers},
    {"modules_are_recognised_by_content", modules_are_recognised_by_content},
    {"single_values_in_memory", single_values_in_memory},
    {"appointments_come_in_order", appointments_come_in_order},
    {"answers_have_the_wanted_size", answers_have_the_wanted_size},
    {"restart_forgets", restart_forgets},
    {"files_of_the_system", files_of_the_system},
};

} // namespace

int main() {
    int failed = 0;
    for (const Test& test : tests) {
        try {
            test.run();
        } catch (const std::exception& e) {
            std::printf("FAILED %s: %s\n", test.name, e.what());
            ++failed;
        }
    }
    std::printf("%zu tests, %d failed\n", std::size(tests), failed);
    return failed != 0;
}
