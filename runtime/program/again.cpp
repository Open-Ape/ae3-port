#include "again.h"

#include "clock.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <vector>

namespace ae3 {

namespace fs = std::filesystem;

namespace {

std::string contents(const fs::path &file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::map<std::u8string, std::string> all_files(const fs::path &folder)
{
    std::map<std::u8string, std::string> result;
    std::error_code problem;
    for (fs::recursive_directory_iterator at(folder, problem), end; !problem && at != end; at.increment(problem))
        if (at->is_regular_file(problem))
            result[at->path().lexically_relative(folder).generic_u8string()] = contents(at->path());
    return result;
}

} // namespace

std::optional<EarlierStart> read_start(const fs::path &folder)
{
    EarlierStart start;
    start.folder = folder;
    const std::string log = contents(folder / "ae3-port.log"), buttons = contents(folder / "buttons.txt");
    constexpr std::string_view clock = "The console's clock starts at ";
    constexpr std::size_t date_size = 19;
    const std::size_t place = log.find(clock);
    if (place == std::string::npos || log.size() < place + clock.size() + date_size)
        return {};
    start.date = log.substr(place + clock.size(), date_size);
    // A log without a last line: the program or the PC has died.
    const auto says = [&](std::string_view line) { return log.find(line, place) != std::string::npos; };
    start.quick_station = says(station_notice);
    start.quick_transitions = says(transition_notice);
    start.steady_intro = says(intro_notice);
    if (const auto found = log.find(disc_notice, place); found != log.npos) {
        const auto name = found + std::string_view(disc_notice).size();
        start.release = log.substr(name, log.find(',', name) - name);
    }
    constexpr std::string_view region = regional_notice;
    if (const auto found = log.find(region, place); found != log.npos) {
        const auto at = found + region.size();
        start.regional = log.substr(at, log.find_first_of("\r\n", at) - at);
    }
    const bool ended = says("The program has ended") && !says("The game has stopped"); // a game that ends itself has both lines
    start.stopped = !says("The player has closed the window") && !ended && !says(nobody_goes_on);
    if (const std::size_t way = log.find(goes_through, place); way != std::string::npos && !says(player_takes_over)) {
        const std::size_t name = way + std::string_view(goes_through).size();
        start.on_the_way_to = log.substr(name, log.find(" once more", name) - name);
        if (says("The game has stopped") || says(nobody_goes_on)) // it does not get there: the next start does not ask again
            start.stopped = false, start.on_the_way_to.clear();
    }
    // The last complete line of the buttons begins with its field.
    const std::size_t end = buttons.rfind('\n');
    if (end == std::string::npos || end == 0)
        return {};
    const std::size_t line = buttons.rfind('\n', end - 1);
    if (line == std::string::npos)
        return {}; // only the first line, which names the format
    for (std::size_t i = line + 1; i < end && buttons[i] >= '0' && buttons[i] <= '9'; i++)
        start.fields = start.fields * 10 + static_cast<std::uint64_t>(buttons[i] - '0');
    std::istringstream saves(contents(folder / "cards.txt"));
    for (std::string words; std::getline(saves, words);) { // a line that was cut off has no number behind its field
        std::istringstream in(words);
        std::uint64_t field;
        std::string now;
        if (in >> field >> now && now.size() == 16)
            start.last_save = field, start.cards_then = now;
    }
    return start.fields ? std::optional(start) : std::nullopt;
}

std::uint64_t EarlierStart::hands_over_at() const
{
    const std::uint64_t second = PictureClock::fields_in_a_minute() / 60, usual = fields > 5 * second ? fields - 5 * second : 0;
    const std::uint64_t at = last_save ? std::max(usual, last_save + second) : usual;
    return at < fields ? at : 0;
}

bool EarlierStart::fits(const fs::path &cards) const { return cards_then.empty() ? same_files(folder / "cards", cards) : contents_of(cards) == cards_then; }

std::string contents_of(const fs::path &folder)
{
    std::uint64_t number = 0xCBF29CE484222325; // FNV-1a
    const auto add = [&](std::string_view bytes) {
        for (const char c : bytes)
            number = (number ^ static_cast<unsigned char>(c)) * 0x100000001B3;
        number = (number ^ 0x100) * 0x100000001B3; // where one piece ends
    };
    for (const auto &[name, bytes] : all_files(folder)) {
        add({reinterpret_cast<const char *>(name.data()), name.size()});
        add(bytes);
    }
    char text[20];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(number));
    return text;
}

std::optional<EarlierStart> last_start(const fs::path &folders, std::string_view release)
{
    std::vector<fs::path> all;
    std::error_code problem;
    for (fs::directory_iterator at(folders, problem), end; !problem && at != end; at.increment(problem))
        if (at->is_directory(problem))
            all.push_back(at->path());
    std::sort(all.begin(), all.end());
    for (; !all.empty(); all.pop_back()) {
        auto start = read_start(all.back());
        if (!start || start->release != release) // it has not come far enough to go on from, or the player had another disc in between
            continue;
        for (int i = 0; i < 9 && start && !start->on_the_way_to.empty(); i++) // it was ended on the way: the place to go to is still that of the one before
            start = read_start(folders / start->on_the_way_to);
        return start;
    }
    return {};
}

bool same_files(const fs::path &one, const fs::path &other) { return all_files(one) == all_files(other); }

} // namespace ae3
