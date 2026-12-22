#include "check.hpp"
#include "openape/guest_ram.hpp"

#include <iostream>
#include <vector>

int main() try {
    using namespace openape;
    std::vector<std::uint8_t> bytes(32 * 1024 * 1024);
    std::span ram{bytes};
    auto last = guest_range(ram, 0x01ffffff, 1);
    CHECK(last && last->size() == 1);
    last->front() = 42;
    CHECK(bytes.back() == 42);
    CHECK(guest_range(ram, 0, 16, 16));
    CHECK(guest_range(ram, 0x02000000, 0));
    CHECK(!guest_range(ram, 0x02000000, 1));
    CHECK(!guest_range(ram, 0x01ffffff, 2));
    CHECK(!guest_range(ram, 0xfffffffc, 16));
    CHECK(!guest_range(ram, 8, 0xffffffff));
    CHECK(!guest_range(ram, 8, 16, 16));
    CHECK(!guest_range(ram, 0, 4, 0));
    CHECK(!guest_range(ram, 0, 4, 3));
    CHECK(!guest_range(ram.first(8), 4, 4));
    CHECK(!guest_range(ram, 0x80000004, 4));
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
