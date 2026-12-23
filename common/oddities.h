#pragma once
// Where the game does something that this program does not know, or that the console answers by doing nothing.
//
// A stop is right only where going on could damage the player's game or saves, or where nobody can say what the console does. Everywhere else a player's game goes on:
// the place says in one sentence what has happened and then does what the console does. Where that is not known it does the least that is possible, and says so in a
// comment. The log gets one line for each place, and a count at the end.
//
// Tests are strict, like everything that has not called go_on(): there each such place throws and ends the run with the same sentence, so that nothing hides.
//
// A header alone, because the parts of the program that use it (runtime, services, sound, renderer) know nothing of each other. It may be called from any thread.
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ae3 {

class Oddities {
public:
    struct Count {
        std::string what; // the sentence, and where it was
        std::uint64_t times;
    };
    // The place in the game that is at work, and the way there: only the first makes it another place.
    using Where = std::pair<std::string, std::string>;

    // The way of a player's game. `tell` gets the line for each new place. `where` is asked for it, and has nothing to say on another thread than the game's.
    void go_on(std::function<void(const std::string &)> tell, std::function<Where()> where = {})
    {
        const std::lock_guard hold(lock_);
        tell_ = std::move(tell);
        where_ = std::move(where);
        strict_ = false;
    }
    void be_strict() { strict_ = true; }
    bool strict() const { return strict_; }

    // `what` follows on "The game ...", as in "reads register 10003040, which is not there yet". Returns if the game is to go on.
    void meet(const std::string &what)
    {
        if (strict_)
            throw std::runtime_error(what);
        meet(what, where_ ? where_() : Where());
    }
    // The same where the place is known already. Not for the strict way: then it returns as well, and the caller has to end the run.
    void meet(const std::string &what, const Where &where)
    {
        constexpr std::size_t most = 200; // places with a line and a count of their own: the log must not fill the disk
        const std::string line = where.first.empty() ? what : what + ", in " + where.first;
        {
            const std::lock_guard hold(lock_);
            total_++;
            const auto known = places_.find(line);
            if (known != places_.end()) {
                known->second++;
                return;
            }
            if (places_.size() == most) {
                others_++;
                return;
            }
            places_.emplace(line, 1);
        }
        const std::lock_guard one_at_a_time(telling_);
        if (tell_)
            tell_(line + where.second);
    }

    std::uint64_t count() const
    {
        const std::lock_guard hold(lock_);
        return total_;
    }
    std::vector<Count> counts() const // the most frequent first
    {
        const std::lock_guard hold(lock_);
        std::vector<Count> result;
        for (const auto &[what, times] : places_)
            result.push_back({what, times});
        if (others_)
            result.push_back({"other places", others_});
        std::stable_sort(result.begin(), result.end(), [](const Count &a, const Count &b) { return a.times > b.times; });
        return result;
    }
    void forget() // for tests
    {
        const std::lock_guard hold(lock_);
        places_.clear();
        total_ = others_ = 0;
    }

private:
    mutable std::mutex lock_;
    std::mutex telling_;
    std::atomic<bool> strict_{true};
    std::function<void(const std::string &)> tell_;
    std::function<Where()> where_;
    std::map<std::string, std::uint64_t> places_;
    std::uint64_t total_ = 0, others_ = 0;
};
inline Oddities oddities;

inline void odd(const std::string &what) { oddities.meet(what); }

} // namespace ae3
