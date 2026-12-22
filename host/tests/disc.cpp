#include "check.hpp"
#include "openape/disc.hpp"

#include <iostream>
#include <limits>

int main() try {
    using namespace openape;
    DiscFile disc("sectors.test");
    CHECK(disc.poll().status == Status::idle);
    CHECK(disc.read_sectors(1, 1) == Status::pending);
    CHECK(disc.read(0, 1) == Status::busy);
    auto result = disc.poll();
    if (result.status == Status::pending) result = disc.wait();
    CHECK(result.status == Status::ok);
    CHECK(result.data == std::vector<std::uint8_t>(2048, 'y'));
    CHECK(disc.wait().status == Status::idle);

    CHECK(disc.read(2047, 2) == Status::pending);
    auto file = disc.wait();
    CHECK(file.status == Status::ok);
    CHECK(file.data.size() == 2 && file.data[0] == 'x' && file.data[1] == 'y');
    CHECK(disc.read(4095, 2) == Status::pending);
    auto short_read = disc.wait();
    CHECK(short_read.status == Status::short_read && short_read.data.empty());
    CHECK(disc.read_sectors(0, 0xffffffff) == Status::invalid);
    CHECK(disc.read(std::numeric_limits<std::uint64_t>::max(), 2) == Status::invalid);
    CHECK(disc.read_sectors(0xffffffff, 1) == Status::pending);
    CHECK(disc.wait().status == Status::short_read);
    DiscFile missing("missing.test");
    CHECK(missing.read(0, 1) == Status::pending);
    CHECK(missing.wait().status == Status::io_error);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
