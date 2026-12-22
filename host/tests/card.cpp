#include "check.hpp"
#include "openape/card.hpp"

#include <array>
#include <iostream>

int main() try {
    using namespace openape;
    MemoryCard card(5), other(5);
    constexpr std::array<std::uint8_t, 4> data{1, 2, 3, 4};
    CHECK(card.write("slot/a", data) == Status::ok);
    CHECK(card.available() == 1);
    CHECK(card.matches("slot/a", data));
    CHECK(!card.matches("slot/a", std::span{data}.first(3)));
    CHECK(!card.matches("slot/missing", {}));
    CHECK(other.write("slot/icon", {}) == Status::ok);
    CHECK(other.matches("slot/icon", {}));
    CHECK(other.write("slot/icon", data) == Status::ok);
    auto changed = data;
    changed.back() ^= 1;
    CHECK(!other.matches("slot/icon", changed));
    CHECK(other.available() == 1);
    CHECK(other.read("slot/a").status == Status::not_found);
    CHECK(card.write("slot/b", data) == Status::no_space);
    CHECK(card.write("slot/b", std::span{data}.first(1)) == Status::ok);
    CHECK(card.write("slot/b", data) == Status::no_space);
    auto result = card.read("slot/b");
    CHECK(result.status == Status::ok && result.data == std::vector<std::uint8_t>{1});
    CHECK(card.write("slot/a", std::span{data}.first(2)) == Status::ok);
    CHECK(card.available() == 2);
    CHECK(card.erase("slot/a") == Status::ok);
    CHECK(card.erase("slot/a") == Status::not_found);
    CHECK(card.available() == 4);
    for (auto path : {"", ".", "..", "/a", "a/", "a/../b", "a/./b", "a//b", "C:/a", "a\\b", "a:b"}) {
        CHECK(card.write(path, data) == Status::invalid);
        CHECK(card.read(path).status == Status::invalid);
        CHECK(card.erase(path) == Status::invalid);
    }
    CHECK(card.write(std::string_view{"a\0b", 3}, data) == Status::invalid);
    CHECK(card.available() == 4);
    // A directory save publishes all companion files or leaves the old card intact.
    const std::array files{MemoryCard::File{"slot/a", data},MemoryCard::File{"slot/b", data}};
    CHECK(card.write_files(files)==Status::no_space);
    CHECK(card.read("slot/a").status==Status::not_found && card.available()==4);
    const std::array invalid{files[0],MemoryCard::File{"../bad", {}}};
    CHECK(card.write_files(invalid)==Status::invalid);
    CHECK(card.read("slot/a").status==Status::not_found);
    const std::array fit{files[0],MemoryCard::File{"slot/b", std::span{data}.first(1)}};
    CHECK(card.write_files(fit)==Status::ok && card.available()==0);
    const std::array resize{files[1],MemoryCard::File{"slot/a", std::span{data}.first(1)}};
    CHECK(card.write_files(resize)==Status::ok && card.available()==0);
    CHECK(card.read("slot/b").data.size()==4);
    const std::array duplicate{files[0],files[0]};
    CHECK(card.write_files(duplicate)==Status::invalid && card.available()==0);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
