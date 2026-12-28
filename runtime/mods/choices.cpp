#include "mods/list.h"

#include "mods/json_text.h"
#include "mods/mod_json.h"
#include "mods/patience.h"

#include <algorithm>
#include <memory>
#include <stdexcept>

namespace ae3::mods {
namespace {

namespace fs = std::filesystem;

// Put a new member or item just behind the last value. Anything after that, even a comment or a final comma, still fits.
void put(std::string &text, const JsonText &object, const std::string &key, const std::string &value)
{
    if (const auto *old = object.find(key))
        text.replace(old->begins(), old->ends() - old->begins(), value);
    else {
        const auto &members = object.members();
        text.insert(members.empty() ? object.begins() + 1 : members.back().second.ends(), (members.empty() ? "" : ", ") + in_quotes(key) + ": " + value);
    }
}

std::string changed(std::string text, const Candidate &one, const Setting *setting)
{
    const JsonText all = JsonText::read(text);
    const JsonText *mods = all.find("mods");
    if (!mods)
        all.fail("the list of mods is missing");
    const std::string key = setting ? "settings" : "on";
    const std::string value = setting ? setting->json() : one.on ? "false" : "true";
    const std::string member = setting ? "{" + in_quotes(setting->key) + ": " + value + "}" : value;
    for (const JsonText &entry : mods->items()) {
        const auto *id = entry.find("id");
        if (!id || id->text() != one.mod.id)
            continue;
        if (const auto *saved = entry.find("settings"); setting && saved && saved->kind() == JsonText::Kind::object)
            put(text, *saved, setting->key, value);
        else
            put(text, entry, key, member);
        return text; // the first entry with this id counts
    }
    const auto &entries = mods->items();
    text.insert(entries.empty() ? mods->begins() + 1 : entries.back().ends(),
                std::string(entries.empty() ? "" : ",") + "\n    {\"id\": " + in_quotes(one.mod.id) + ", " + in_quotes(key) + ": " + member + "}");
    return text;
}

// On switching a mod on, put its whole entry just above the first one it needs. Keep even unknown fields and comments.
void put_above_needed(std::string &text, const Mod &mod)
{
    const JsonText all = JsonText::read(text);
    const auto &entries = all.find("mods")->items();
    auto first = entries.end();
    for (auto it = entries.begin(); it != entries.end(); ++it) {
        const auto *id = it->find("id");
        if (!id)
            continue;
        if (id->text() == mod.id) {
            if (first != entries.end()) {
                const auto before = (it - 1)->ends();
                text.replace(first->begins(), it->ends() - first->begins(), text.substr(it->begins(), it->ends() - it->begins()) +
                             text.substr(before, it->begins() - before) + text.substr(first->begins(), before - first->begins()));
            }
            return;
        }
        if (first == entries.end() && std::any_of(mod.needs.begin(), mod.needs.end(), [&](const Need &need) { return id->text() == need.id; }))
            first = it;
    }
}

std::string choices_in(const fs::path &file)
{
    return fs::exists(file) ? read_whole(file, JsonText::largest) : "{\n  \"format\": 1,\n  \"mods\": [\n  ]\n}\n";
}

bool replace(const fs::path &file, const std::string &old, const std::string &text)
{
    fs::path fresh = file;
    fresh += ".new";
    const HANDLE out = CreateFileW(fresh.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_FLAG_WRITE_THROUGH, nullptr);
    if (out == INVALID_HANDLE_VALUE)
        return false;
    DWORD written = 0;
    const bool whole = WriteFile(out, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) && written == text.size();
    CloseHandle(out);
    const bool saved = whole && choices_in(file) == old &&
                       !with_patience([&] { return MoveFileExW(fresh.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH); });
    if (!saved)
        DeleteFileW(fresh.c_str());
    return saved;
}

} // namespace

std::string save_choice(const Wish &wish, const Candidate &one, const Setting *setting)
{
    constexpr auto cannot = "Your choice could not be saved. Check that you can write to the mods folder.";
    if (wish.players.empty() || one.is_single)
        return "This start has its own choice of mods.";
    try {
        fs::create_directories(wish.players);
        const fs::path file = wish.players / "list.json", fresh = wish.players / "list.json.new", lock = wish.players / "list.json.saving";
        // The same turn as ModList.Change in Open-Ape, from before the read to after the rename.
        std::unique_ptr<void, decltype(&CloseHandle)> turn(nullptr, CloseHandle);
        if (with_patience([&] {
                const HANDLE handle = CreateFileW(lock.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
                if (handle != INVALID_HANDLE_VALUE)
                    turn.reset(handle);
                return handle != INVALID_HANDLE_VALUE;
            }))
            return cannot;
        if (!DeleteFileW(fresh.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
            return cannot; // a leftover from an interrupted write
        const std::string before = choices_in(file);
        // The launcher could have changed either the list or the mod while the player was looking at its page.
        const auto now = find_candidates(wish.choices(), [&](const Candidate &candidate) { return candidate.mod.id == one.mod.id; });
        if (!now.problem.empty())
            return "The list of mods cannot be read. Your choice was not saved.";
        const auto found = std::find_if(now.all.begin(), now.all.end(), [&](const Candidate &candidate) { return candidate.mod.id == one.mod.id; });
        if (found == now.all.end() || found->mod.folder != one.mod.folder || choices_in(file) != before)
            return "The list of mods has changed. Open Mods again.";
        if (!setting && !one.on) {
            if (found->misfit)
                return found->misfit->sentence;
            if (!found->is_allowed())
                return ask_in_launcher;
        }
        if (setting) {
            const auto *current = found->mod.setting(setting->key);
            if (!current || !allows(*current, setting->value))
                return "This mod has changed. Open Mods again.";
        }
        std::string after = changed(before, one, setting);
        if (!setting && !one.on && !found->mod.needs.empty())
            put_above_needed(after, found->mod);
        if (after.size() > JsonText::largest || !replace(file, before, after))
            return cannot;
        return {};
    } catch (const std::exception &) {
        return cannot;
    }
}

} // namespace ae3::mods
