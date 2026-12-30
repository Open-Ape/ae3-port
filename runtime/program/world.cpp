#include "world.h"

#include "again.h"
#include "clock.h"
#include "log.h"
#include "memory.h"

#include "platform/pads.h"
#include "platform/settings.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <share.h>
#include <sstream>
#include <stdexcept>

namespace ae3 {
namespace {

std::chrono::sys_seconds seconds_of(const DateTime &d)
{
    using namespace std::chrono;
    return sys_days{year{d.year} / d.month / d.day} + hours{d.hour} + minutes{d.minute} + seconds{d.second};
}

DateTime date_of(std::chrono::sys_seconds time)
{
    using namespace std::chrono;
    const auto day = floor<days>(time);
    const year_month_day date{day};
    const hh_mm_ss clock{time - day};
    return {static_cast<int>(date.year()), static_cast<int>(static_cast<unsigned>(date.month())), static_cast<int>(static_cast<unsigned>(date.day())),
            static_cast<int>(clock.hours().count()), static_cast<int>(clock.minutes().count()), static_cast<int>(clock.seconds().count())};
}

} // namespace

World::~World()
{
    if (!real_cards_.empty()) { // ended on the way: nobody needs the copy any more
        std::error_code ignored;
        std::filesystem::remove_all(cards_, ignored);
    }
    if (record_)
        std::fclose(record_);
}

constexpr const char *first_line = "# reape3 input 1";

static void write_memory(Address address, const std::string &bytes)
{
    if (!ram.contains(address) || address + bytes.size() > ram.end)
        throw std::runtime_error("something is to be written outside of the main memory");
    std::memcpy(at(address), bytes.data(), bytes.size());
}

// Without a player: a pad in the first port that is not touched, or a recorded one
Pad World::pad(unsigned port)
{
    if (port > 1)
        return {};
    const std::uint64_t field = PictureClock::field_at(console_time.now());
    if (field != now_field_) {
        now_field_ = field;
        for (; !texts_.empty() && texts_.begin()->first <= field; texts_.erase(texts_.begin())) {
            const auto &[address, bytes] = texts_.begin()->second;
            write_memory(address, bytes);
        }
        if (hands_over_ && field >= hands_over_) {
            recorded_.clear();
            farther_.clear();
            texts_.clear();
            hands_over_ = 0;
            change_cards();
            tell("%s %llu", player_takes_over, static_cast<unsigned long long>(field));
        }
        if (steering_) {
            const Steering::Answer answer = steering_->ask(field, [&](Address address, const std::string &bytes) {
                write_memory(address, bytes);
                if (record_) {
                    std::fprintf(record_, "%llu bytes %08X ", static_cast<unsigned long long>(field), address);
                    for (const char byte : bytes)
                        std::fprintf(record_, "%02x", static_cast<unsigned>(static_cast<unsigned char>(byte)));
                    std::fprintf(record_, "\n");
                }
            });
            now_ = {{answer.pads[0], answer.pads[1]}, {}};
            if (answer.end)
                end_();
        } else if (!recorded_.empty()) {
            const auto next = recorded_.upper_bound(field);
            now_ = {};
            if (next != recorded_.begin()) {
                Both &last = std::prev(next)->second;
                now_.pads[0] = last.chase ? last.chase->next() : last.pads[0];
                now_.pads[1] = last.pads[1];
            }
        } else if (pads_) {
            // Only live reports go through the layout. The file below keeps the result, including the stick response.
            const auto live = pads_->read_both();
            now_ = {{live[0], live[1]}, {}};
        } else {
            now_.pads[0].connected = true;
        }
        if (record_) {
            const std::string line = bytes_of(now_.pads[0]) + (now_.pads[1].connected ? " " + bytes_of(now_.pads[1]) : "");
            if (line != written_) {
                written_ = line;
                std::fprintf(record_, "%llu %s\n", static_cast<unsigned long long>(field), line.c_str());
                std::fflush(record_); // what was pressed last is what counts when a program ends in an unexpected way
            }
        }
    }
    return now_.pads[port];
}

double World::way_to_player() const
{
    return hands_over_ ? std::min(1.0, static_cast<double>(PictureClock::field_at(console_time.now())) / static_cast<double>(hands_over_)) : 1;
}

void World::rumble(unsigned port, bool small, std::uint8_t large)
{
    if (pads_ && recorded_.empty())
        pads_->rumble(port, small, large);
}

void World::record(const std::filesystem::path &file, const std::string &mods, const std::string &fps)
{
    record_ = _wfsopen(file.c_str(), L"wb", _SH_DENYWR); // others may read it while the game runs
    if (!record_)
        throw std::runtime_error("Cannot write " + file.string() + ".");
    std::fprintf(record_, "%s\n", first_line);
    if (!mods.empty())
        std::fprintf(record_, "%s%s\n", mods_in_buttons, mods.c_str());
    std::fprintf(record_, "%s%s\n", fps_in_buttons.data(), fps.c_str());
}

bool World::farther(std::uint64_t field, bool chosen)
{
    if (hands_over_ && field >= hands_over_) farther_.clear();
    if (!farther_.empty()) {
        const auto next = farther_.upper_bound(field);
        chosen = next != farther_.begin() && std::prev(next)->second;
    }
    return chosen;
}

void World::drew_farther(std::uint64_t field, bool active)
{
    if (!farther_.empty() && active != farther(field, false))
        throw std::runtime_error("This recording needs See farther. It is unavailable with the current options.");
    if (record_ && written_farther_ != active) {
        written_farther_ = active;
        std::fprintf(record_, "%llu farther %d\n", static_cast<unsigned long long>(field), active ? 1 : 0);
        std::fflush(record_);
    }
}

void World::play(const std::filesystem::path &recorded, bool going_on)
{
    std::ifstream in(recorded);
    std::string line;
    if (!std::getline(in, line) || line != first_line)
        throw std::runtime_error(recorded.string() + " has no recorded input that is known here.");
    if (going_on) farther_[0] = false; // older starts used the original range
    bool header = true;
    while (std::getline(in, line)) {
        if (going_on && in.eof())
            break;
        if (line.starts_with(mods_in_buttons)) {
            recorded_mods_ = line.substr(std::string_view(mods_in_buttons).size());
            continue;
        }
        if (line.starts_with(fps_in_buttons)) {
            // All starts written by this port carry a rate. Absence of
            // distance changes means off, including on a PC set to on.
            farther_.try_emplace(0, false);
            recorded_fps_ = line.substr(fps_in_buttons.size());
            if (!header || !std::ranges::count(platform::frame_rates, recorded_fps_))
                throw std::runtime_error("These buttons have an invalid frame rate in their recording.");
            header = false;
            continue;
        }
        header = false;
        std::istringstream words(line);
        std::uint64_t field;
        std::string first, second;
        if (!(words >> field >> first)) {
            if (line.empty() || line.starts_with('#'))
                continue;
            throw std::runtime_error(recorded.string() + " has a line that is not understood: " + line);
        }
        words >> second;
        try {
            const auto address = [](const std::string &text) { return static_cast<Address>(std::stoul(text, nullptr, 16)); };
            if (first == "farther") {
                std::string more;
                if ((second != "0" && second != "1") || words >> more)
                    throw std::runtime_error("unknown drawing distance");
                farther_[field] = second == "1";
                continue;
            }
            if (first == "text") {
                std::string text;
                if (!(words >> text) || !ram.contains(address(second)))
                    throw std::runtime_error("something is missing");
                texts_.emplace(field, std::pair(address(second), text + '\0'));
                continue;
            }
            if (first == "bytes") {
                std::string bytes;
                if (!(words >> bytes) || !ram.contains(address(second)))
                    throw std::runtime_error("something is missing");
                texts_.emplace(field, std::pair(address(second), bytes_from(bytes)));
                continue;
            }
            if (first == "chase") {
                std::string other, button;
                float distance = 0;
                if (!(words >> other >> distance >> button))
                    throw std::runtime_error("something is missing");
                recorded_[field] = {{}, Chase(address(second), address(other), distance, static_cast<std::uint16_t>(address(button)))};
                continue;
            }
            recorded_[field] = {{pad_from(first), second.empty() ? Pad{} : pad_from(second)}, {}};
        } catch (const std::exception &) {
            throw std::runtime_error(recorded.string() + " has a line that is not understood: " + line);
        }
    }
}

void World::steered(std::function<void()> end)
{
    end_ = std::move(end);
    steering_.emplace();
}

bool World::read_main(std::uint32_t address, std::span<std::uint8_t> to)
{
    address &= 0x1FFFFFFF;
    if (address < ram.start || std::uint64_t{address} + to.size() > ram.end)
        return false;
    std::copy_n(at<const std::uint8_t>(address), to.size(), to.begin());
    return true;
}

DateTime World::now()
{
    return date_of(seconds_of(start_) + std::chrono::seconds(console_time.now() / Clock::cycles_per_second));
}

static std::string card_name(unsigned slot) { return "card" + std::to_string(slot + 1); }

// A card is in the first slot, new and not formatted if its folder is not there yet; in the second one only if somebody has made its folder.
std::string World::card_folder(unsigned slot)
{
    if (cards_.empty())
        return {};
    const auto folder = cards_ / card_name(slot);
    std::error_code ignored;
    return slot && !std::filesystem::is_directory(folder, ignored) ? std::string() : folder.string();
}

void World::waits_for_files(bool begins)
{
    if (begins)
        waiting_.emplace("The game waits for the drive with the folder of the memory card.");
    else
        waiting_.reset();
}

void World::note(const std::string &line) { tell("%s", line.c_str()); }

// The way back is over. The copy of the cards has got the same saves as the real ones, so nothing changes for the game.
void World::change_cards()
{
    if (real_cards_.empty())
        return;
    if (!same_files(cards_, real_cards_)) {
        tell("%s the memory cards are not as they were", nobody_goes_on);
        throw std::runtime_error("it cannot go on from there, because the memory cards are not as they were at that time. Start the game again and load your last save.");
    }
    tell("The game goes on with the memory cards in %s", real_cards_.string().c_str());
    copied_cards_ = std::exchange(cards_, std::exchange(real_cards_, {}));
    std::error_code ignored;
    std::filesystem::remove_all(copied_cards_, ignored);
}

bool World::is_same_card(const std::string &before, const std::string &now)
{
    for (const unsigned slot : {0u, 1u})
        if (!copied_cards_.empty() && before == (copied_cards_ / card_name(slot)).string() && now == (cards_ / card_name(slot)).string())
            return true;
    return false;
}

void World::card_written(unsigned)
{
    if (saves_.empty())
        return;
    if (const auto contents = contents_of(cards_); !contents.empty())
        std::ofstream(saves_, std::ios::app | std::ios::binary) << PictureClock::field_at(console_time.now()) << ' ' << contents << '\n';
}

// The console's clock runs in Japanese time, and the game counts from there to the time zone that is set in the console: none here
// (kernel_calls.cpp). So the game shows the time of this PC if its clock is nine hours before that.
DateTime date_of_windows()
{
    SYSTEMTIME now;
    GetLocalTime(&now);
    return date_of(seconds_of({now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond}) + std::chrono::hours{9});
}

DateTime date_from_text(const std::string &text)
{
    DateTime d{};
    if (sscanf_s(text.c_str(), "%d-%d-%d %d:%d:%d", &d.year, &d.month, &d.day, &d.hour, &d.minute, &d.second) != 6)
        throw std::runtime_error("A date looks like this: 2026-12-22 19:30:00");
    return d;
}

} // namespace ae3
