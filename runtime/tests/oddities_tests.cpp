// Tests of common/oddities.h
#include "check.h"
#include "oddities.h"

#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using ae3::odd;
using ae3::oddities;

int main()
{
    // Strict: that is so without a word, and again after be_strict()
    const auto stops = [] {
        try {
            odd("reads something");
        } catch (const std::runtime_error &problem) {
            return std::string(problem.what()) == "reads something";
        }
        return false;
    };
    CHECK(stops() && oddities.strict() && oddities.count() == 0);

    std::vector<std::string> lines;
    ae3::Oddities::Where where;
    oddities.go_on([&](const std::string &line) { lines.push_back(line); }, [&] { return where; });
    odd("reads something");
    odd("reads something");
    CHECK(lines == std::vector<std::string>{"reads something"} && oddities.count() == 2);
    where = {"here", ", called by somebody"}; // another place, whoever leads there
    odd("reads something");
    where.second = ", called by somebody else";
    odd("reads something");
    CHECK(lines.size() == 2 && lines[1] == "reads something, in here, called by somebody");
    const auto counts = oddities.counts();
    CHECK(counts.size() == 2 && counts[0].times == 2 && counts[1].times == 2 && counts[0].what + counts[1].what == "reads somethingreads something, in here");

    // The log does not grow without an end, and nothing is lost between threads
    where = {};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; t++)
        threads.emplace_back([] {
            for (int i = 0; i < 1000; i++)
                odd("number " + std::to_string(i));
        });
    for (std::thread &t : threads)
        t.join();
    CHECK(lines.size() == 200 && oddities.count() == 4004);
    std::uint64_t sum = 0;
    for (const auto &[what, times] : oddities.counts())
        sum += times;
    CHECK(sum == 4004 && oddities.counts().size() == 201);

    oddities.be_strict();
    CHECK(stops());
    oddities.forget();
    CHECK(oddities.count() == 0 && oddities.counts().empty());
}
