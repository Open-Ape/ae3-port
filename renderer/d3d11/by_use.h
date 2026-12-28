// Things that are kept under a key, in the order in which they have been used.
#pragma once

#include <cstddef>
#include <iterator>
#include <list>
#include <map>
#include <utility>

namespace renderer::d3d11 {

// A thing stays where it is until it is dropped. Finding one counts as using it.
template <class Key, class Thing>
class ByUse {
public:
    [[nodiscard]] Thing* find(const Key& key) {
        const auto place = places_.find(key);
        if (place == places_.end()) return nullptr;
        things_.splice(things_.begin(), things_, place->second);
        return &place->second->second;
    }
    [[nodiscard]] Thing& operator[](const Key& key) { // a new one if there is none
        if (auto* const known = find(key)) return *known;
        things_.emplace_front(key, Thing{});
        places_.emplace(key, things_.begin());
        return things_.front().second;
    }
    [[nodiscard]] std::size_t size() const { return places_.size(); }
    template<class F> void each(F f) {
        for (auto& item : things_) f(item.second);
    }
    // The one that nobody has used for the longest time. There has to be one.
    [[nodiscard]] Thing& oldest() { return things_.back().second; }
    void drop_oldest() { places_.erase(things_.back().first), things_.pop_back(); }
    void use_oldest() { things_.splice(things_.begin(), things_, std::prev(things_.end())); }

private:
    std::list<std::pair<Key, Thing>> things_; // the one used last comes first
    std::map<Key, typename std::list<std::pair<Key, Thing>>::iterator> places_;
};

} // namespace renderer::d3d11
