#include "again.h"

#include "which_disc.h"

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

using Files = std::map<std::u8string, std::string>;

std::optional<Files> all_files(const fs::path &folder)
{
    Files result;
    std::error_code problem;
    if (!fs::exists(folder, problem) && !problem) return result;
    for (fs::recursive_directory_iterator at(folder, problem), end; at != end; at.increment(problem)) {
        if (problem) return {};
        const bool file = at->is_regular_file(problem);
        if (problem) return {};
        if (!file) continue;
        std::ifstream in(at->path(), std::ios::binary);
        if (!in) return {}; // a locked file is not an empty file
        std::string bytes{std::istreambuf_iterator<char>(in), {}};
        if (bytes.size() != at->file_size(problem) || problem) return {};
        result.emplace(at->path().lexically_relative(folder).generic_u8string(), std::move(bytes));
    }
    if (problem) return {};
    return result;
}

} // namespace

std::optional<EarlierStart> read_start(const fs::path &folder)
{
    EarlierStart start;
    start.folder = folder;
    std::vector<std::string> lines; // of the log, without their time
    std::istringstream log(contents(folder / "ae3-port.log"));
    for (std::string line; std::getline(log, line);) {
        line.erase(0, line.find_first_not_of(" .0123456789"));
        lines.push_back(line.substr(0, line.find('\r')));
    }
    // The rest of the first line that begins so. What mods write into the log counts for nothing: the port puts the name of the mod in front of it.
    const auto behind = [&](std::string_view words) -> std::optional<std::string> {
        for (const std::string &line : lines)
            if (line.starts_with(words))
                return line.substr(words.size());
        return {};
    };
    const auto says = [&](std::string_view words) { return behind(words).has_value(); };
    constexpr std::size_t date_size = 19;
    const auto clock = behind(clock_notice);
    if (!clock || clock->size() < date_size)
        return {};
    start.date = clock->substr(0, date_size);
    start.quick_station = says(station_notice);
    start.quick_transitions = says(transition_notice);
    start.steady_intro = says(intro_notice);
    start.apart = says(apart_notice);
    if (const auto disc = behind(disc_notice))
        start.release = disc->substr(0, disc->find(','));
    start.regional = behind(regional_notice).value_or("");
    // A log without a last line: the program or the PC has died.
    const bool ended = says(program_ended) && !says(game_stopped); // a game that ends itself has both lines
    start.stopped = !says(window_closed) && !ended && !says(nobody_goes_on);
    if (const auto way = behind(goes_through); way && !says(player_takes_over)) {
        start.on_the_way_to = way->substr(0, way->find(once_more));
        if (says(game_stopped) || says(nobody_goes_on)) // it does not get there: the next start does not ask again
            start.stopped = false, start.on_the_way_to.clear();
    }
    const std::string buttons = contents(folder / "buttons.txt");
    constexpr std::string_view mods = mods_in_buttons;
    std::size_t second = buttons.find('\n') + 1;
    if (second && buttons.compare(second, mods.size(), mods) == 0) {
        start.mods = buttons.substr(second + mods.size(), buttons.find_first_of("\r\n", second) - second - mods.size());
        second = buttons.find('\n', second) + 1;
    }
    if (second && buttons.compare(second, fps_in_buttons.size(), fps_in_buttons) == 0)
        start.fps = buttons.substr(second + fps_in_buttons.size(), buttons.find_first_of("\r\n", second) - second - fps_in_buttons.size());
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

std::uint64_t EarlierStart::fields_in_a_minute() const
{
    return release == european && fps == "original" ? 3000 : 3600;
}

std::uint64_t EarlierStart::hands_over_at() const
{
    const std::uint64_t second = fields_in_a_minute() / 60, usual = fields > 5 * second ? fields - 5 * second : 0;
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
    const auto files = all_files(folder);
    if (!files) return {};
    for (const auto &[name, bytes] : *files) {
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

bool same_files(const fs::path &one, const fs::path &other)
{
    const auto first = all_files(one);
    return first && first == all_files(other);
}

} // namespace ae3
