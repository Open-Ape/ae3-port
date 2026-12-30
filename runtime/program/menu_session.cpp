#include "menu_session.h"

#include "hardware.h"
#include "log.h"

#include <chrono>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace ae3 {

std::function<Menu::Input()> menu_script(const std::filesystem::path& file)
{
    struct Press {
        std::uint64_t field;
        std::string key;
        std::uint32_t button = 0;
    };
    std::vector<Press> presses;
    bool pad = false;
    std::ifstream input(file);
    if (!input) throw std::runtime_error("The menu test file cannot be read.");
    for (std::string line; std::getline(input, line);) {
        std::istringstream in(line);
        std::uint64_t field;
        if (!(in >> field) || !field || (!presses.empty() && field <= presses.back().field))
            throw std::runtime_error("Give the fields of the menu test in increasing order.");
        for (std::string key; in >> key;) {
            std::uint32_t button = 0;
            if (key.starts_with("pad:")) {
                pad = true;
                for (const auto& physical : platform::physical_buttons())
                    if (key.substr(4) == physical.name) button = physical.bit;
                if (!button) throw std::runtime_error("The menu test names an unknown controller button.");
            } else if (key != "fast" && key != "release" && !platform::key_of(key)) {
                throw std::runtime_error("The menu test names an unknown key.");
            }
            presses.push_back({field, key, button});
            if (button) presses.push_back({field, {}}); // let it go before the next press
        }
    }
    return [presses = std::move(presses), next = std::size_t{}, last = std::uint64_t{}, fast = false, pad]() mutable {
        const auto field = hardware.fields();
        const auto input = [&](std::string_view key = {}, std::uint32_t button = 0) {
            Menu::Input result{.key = button ? std::string_view{} : key, .fast = fast};
            // Connect at rest. A pad first seen with a button down has not pressed it in this menu.
            if (pad) {
                result.devices.push_back({"pad", "Controller", "dualsense", "usb", 1, "", {}});
                result.devices.back().now.buttons = button;
            }
            return result;
        };
        for (; next < presses.size() && presses[next].field == field; ++next) {
            const auto& key = presses[next].key;
            if (key == "fast" || key == "release") fast = key == "fast";
            else {
                const auto button = presses[next++].button;
                last = field;
                return input(key, button);
            }
        }
        if (last == field || (next < presses.size() && presses[next].field < field))
            throw std::runtime_error("The menu test has to open and close the menu in the same field.");
        return input();
    };
}

MenuFile::~MenuFile()
{
    if (!thread_.joinable()) return;
    {
        const std::lock_guard hold(lock_);
        ends_ = true;
    }
    wake_.notify_one();
    thread_.join();
}

void MenuFile::save(const platform::Settings& before, const platform::Settings& now)
{
    if (file_.empty()) return;
    {
        const std::lock_guard hold(lock_);
        changes_.emplace_back(before, now);
        asked_ = true;
    }
    if (!thread_.joinable()) thread_ = std::thread([this] { write(); });
    wake_.notify_one();
}

bool MenuFile::written()
{
    std::unique_lock hold(lock_);
    if (!rests_.wait_for(hold, std::chrono::seconds(1), [this] { return !asked_ && !writes_; }))
        return false;
    return changes_.empty();
}

void MenuFile::write()
{
    std::unique_lock hold(lock_);
    for (;;) {
        wake_.wait(hold, [this] { return ends_ || asked_; });
        if (!std::exchange(asked_, false)) return;
        writes_ = true;
        bool saved = true;
        while (saved && !changes_.empty()) {
            const auto [before, now] = changes_.front();
            hold.unlock();
            try {
                saved = now.save_changes(file_, before);
            } catch (const std::exception&) { // no memory, or a path that Windows does not like
                saved = false;
            }
            hold.lock();
            if (saved) changes_.pop_front();
        }
        if (!saved) tell("The changes from the menu could not be written into the settings file");
        failed_ = !saved;
        writes_ = false;
        rests_.notify_all();
    }
}

} // namespace ae3
