#include "menu.h"

#include <algorithm>
#include <cmath>

namespace ae3 {
namespace {

constexpr const char* next_start = "Your changes take effect the next time you start the game.";
using mods::ask_in_launcher;
constexpr const char* lost = "Everything since your last save is lost.";

bool has_disc(const mods::FromDisc& from)
{
    return from.disc.state == mods::DiscState::own || from.disc.state == mods::DiscState::here;
}

std::string without_disc(const mods::FromDisc& from)
{
    return "Not included without the Japanese disc: " + from.what + ". Everything else works with the disc you have.";
}

std::string about_disc(const mods::FromDisc& from)
{
    if (!has_disc(from)) return without_disc(from);
    return from.disc.damaged.empty() ? "With your Japanese disc: " + from.what + "." : mods::what_is_missing(from);
}

std::string about_mod(const mods::Candidate& one)
{
    if (one.misfit) return one.misfit->sentence;
    if (!one.is_allowed()) return ask_in_launcher;
    return one.mod.about.empty() ? next_start : one.mod.about;
}

} // namespace

std::vector<Menu::Row> Menu::mod_rows() const
{
    std::vector<Row> list;
    const Row restart{"Start again now", next_start, "", Task::visit, Page::restart};
    if (page_ == Page::mods) {
        for (const auto& one : available.all) {
            const auto& mod = one.mod;
            std::string state = !one.on ? "Off" : one.misfit || !one.is_allowed() ? "Left out" : "On";
            if (!mod.is_ours && !mod.version.empty()) state += "  " + mod.version;
            list.push_back({mod.name, about_mod(one), state, Task::visit, Page::mod_settings});
            if (const auto& from = mod.from_disc; from && !from->needed) list.back().disc_note = about_disc(*from);
        }
        if (mod_folders && !mod_folders->on && mod_folders->single.empty())
            list.push_back({"Playing without mods", values.mods ? "The switches show your choices for the next start." :
                                                                 "Mods are off in the settings file. Your choices apply when you turn them back on."});
        if (!available.problem.empty()) list.push_back({"Mod list", available.problem});
        if (list.empty()) list.push_back({"No mods here", "Put mods in the mods folder or add them with Open-Ape."});
        if (mods_changed_) list.push_back(restart);
        return list;
    }
    if (page_ == Page::mod_settings) {
        const auto& one = available.all[mod_row_];
        const auto& mod = one.mod;
        list.push_back({"Play with it", about_mod(one), one.on ? "On" : "Off", Task::mod_switch});
        if (!one.is_allowed() && !mod.code_sum.empty()) list.push_back({"Code sum", mod.id + " = " + mod.code_sum});
        std::string disc_note;
        if (const auto& from = mod.from_disc; from && !from->needed) {
            disc_note = about_disc(*from);
            list.push_back({"Japanese disc", disc_note, !has_disc(*from) ? "Missing" : from->disc.damaged.empty() ? "In use" : "Part missing"});
        }
        std::string_view group;
        for (const auto& setting : mod.settings) {
            if (group != setting.group && !setting.group.empty()) list.push_back({setting.group, "", "", Task::heading});
            group = setting.group;
            std::string value;
            switch (setting.kind) {
            case mods::Setting::Kind::tick: value = setting.number() ? "On" : "Off"; break;
            case mods::Setting::Kind::number: value = setting.text(); break;
            case mods::Setting::Kind::choice: value = setting.choice_names.at(static_cast<std::size_t>(setting.number())); break;
            }
            const auto help = setting.from_disc && !disc_note.empty() ? disc_note : setting.about.empty() ? next_start : setting.about;
            list.push_back({setting.name, help, value, Task::mod_value});
            list.back().setting = &setting;
        }
        if (mods_changed_) list.push_back(restart);
        return list;
    }
    return {{"Go back", lost, "", Task::cancel}, {"Start again now", lost, "", Task::restart}};
}

void Menu::change_mod(const mods::Setting* setting, int direction)
{
    if (!mod_folders) return;
    auto& one = available.all[mod_row_];
    if (!setting && !one.on && !one.misfit && !one.is_allowed()) {
        answer_ = ask_in_launcher;
        return;
    }
    std::optional<mods::Setting> next;
    if (setting) {
        next = *setting;
        switch (setting->kind) {
        case mods::Setting::Kind::tick: next->value = setting->number() == 0; break;
        case mods::Setting::Kind::number: {
            if (!direction) return;
            // mod.json allows six places behind the point. Keep them when adding a step such as 0.1.
            const double number = std::round((setting->number() + direction * setting->step) * 1e6) / 1e6;
            next->value = std::clamp(number, setting->from, setting->to);
            break;
        }
        case mods::Setting::Kind::choice: {
            const auto count = static_cast<int>(setting->choices.size());
            const int at = static_cast<int>(setting->number());
            next->value = setting->choices[static_cast<std::size_t>((at + count + (direction < 0 ? -1 : 1)) % count)];
            break;
        }
        }
        if (next->value == setting->value) return;
    }
    answer_ = mods::save_choice(*mod_folders, one, next ? &*next : nullptr);
    if (!answer_.empty()) return;
    if (setting) {
        for (auto& saved : one.mod.settings)
            if (&saved == setting) saved.value = std::move(next->value);
    } else {
        one.on = !one.on;
        mods::update_menu(available, *mod_folders, mods);
    }
    mods_changed_ = true;
    answer_ = next_start;
}

} // namespace ae3
