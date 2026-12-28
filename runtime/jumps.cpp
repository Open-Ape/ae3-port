#include "jumps.h"

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>

namespace ae3 {
namespace {

const Function &function_at(const GameMap &map, Address address)
{
    if (const Function *f = map.find(address))
        return *f;
    char number[12];
    std::snprintf(number, sizeof number, "%08X", address);
    throw std::runtime_error("There is no function at " + std::string(number) + ".");
}

} // namespace

Jumps::Jumps(const GameMap &map, std::span<const Address> closed) : map_(&map)
{
    for (const Address american : closed)
        if (const Address here = map.places.here(american); map.find(here)) // a test has fewer functions
            place_of(here).closed = true;
}

Jumps::Place &Jumps::place_of(Address function)
{
    if (const auto found = places_.find(function); found != places_.end())
        return found->second;
    Place place;
    place.own = place.first = function_at(*map_, function).at;
    return places_.emplace(function, std::move(place)).first->second;
}

void Jumps::answer(Address function, Entry entry)
{
    Place &place = place_of(function);
    place.entry = entry;
    place.answered = place.closed = true;
}

void Jumps::watch(Address function, Entry entry) { place_of(function).entry = entry; }

void Jumps::same_as(Address function, Address other)
{
    Place &place = place_of(function);
    place.own = function_at(*map_, other).at;
    join(place);
}

bool Jumps::is_free(Address function) const
{
    const auto found = places_.find(function);
    return found == places_.end() || !found->second.entry;
}

Jumps::Answer Jumps::add(Address function, const Link &link)
{
    if (!map_->find(function))
        return Answer::not_here;
    Place &place = place_of(function);
    if (place.closed)
        return Answer::closed;
    place.row.insert(std::ranges::upper_bound(place.row, link.order, {}, &Link::order), link);
    return Answer::yes;
}

// From inside to outside, each one gets the address of what comes behind it.
void Jumps::join(Place &place)
{
    place.first = place.own;
    const auto replacement = std::find_if(place.row.begin(), place.row.end(), [](const Link &link) { return link.replaces; });
    if (replacement != place.row.end())
        place.first = replacement->own;
    for (auto link = place.row.rbegin(); link != place.row.rend(); ++link) {
        if (link->replaces)
            continue;
        if (link->next)
            *link->next = place.first;
        place.first = link->own;
    }
}

void Jumps::write(Address function, const Place &place)
{
    if (place.entry)
        write_watch(function, place.entry);
    else
        write_jump(function, place.first);
}

void Jumps::write_all()
{
    const Range pages = jump_pages(*map_);
    if (!pages.size())
        return;
    for (auto &[function, place] : places_)
        join(place);
    for (const Function &f : map_->functions)
        if (!places_.contains(f.address))
            write_jump(f.address, f.at);
    // The way out finds the entry that is written first at once, and looks for all others in a table. The answers are what the game needs most often.
    for (const bool answered : {true, false})
        for (const auto &[function, place] : places_)
            if (place.answered == answered)
                write(function, place);
    protect(pages, Access::execute);
    for (const std::uint32_t view : {ram_second.start, ram_third.start})
        protect({view + (pages.start - ram.start), view + (pages.end - ram.start)}, Access::read);
}

Address Jumps::go_on(Address function) const
{
    const auto found = places_.find(function);
    return found == places_.end() ? function_at(*map_, function).at : found->second.first;
}

void Jumps::refuse_other_threads() const
{
    if (std::this_thread::get_id() != thread_)
        throw std::runtime_error("Only the thread of the game may change what stands at the addresses of its functions.");
}

void Jumps::stop_watching(Address function)
{
    refuse_other_threads();
    place_of(function).entry = nullptr;
    renew({&function, 1});
}

void Jumps::renew(std::span<const Address> functions)
{
    refuse_other_threads();
    constexpr std::uint32_t page = 0x1000;
    for (const Address function : functions) {
        Place &place = place_of(function);
        join(place);
        const Range pages{function & ~(page - 1), (function + 5 + page - 1) & ~(page - 1)};
        protect(pages, Access::read_write);
        write(function, place);
        protect(pages, Access::execute);
    }
}

} // namespace ae3
