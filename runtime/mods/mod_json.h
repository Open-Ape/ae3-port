#pragma once
// mod.json: what a mod says about itself (docs/mods/FORMATS.md, section 3). Only for the files of this folder, on the thread that starts the game.
#include "mods/list.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ae3::mods {

struct ModJson {
    // What could be read, also if something is wrong with the rest: id, name, version, needs, not_with, and the settings with their usual values.
    // `changes` is what it says. Without an id or a name both are the name of the folder.
    Mod mod;
    std::string sum;                 // of the exact bytes read here
    bool is_there = false;            // otherwise this folder is no mod
    bool says_changes = false;
    bool by_open_ape = false;         // only for copies left from an older release. Never gives permission to run code
    std::vector<Disc> discs;          // for which versions of the game
    std::optional<Misfit> misfit;     // `broken`, or `newer`. The first thing that is wrong counts
    std::vector<std::string> remarks; // entries that nobody knows, and others that do nothing, each with its place
};
ModJson read_mod_json(const std::filesystem::path &folder); // never throws

bool is_id(std::string_view text);                           // of the form that mod.json wants, and no name that Windows keeps for itself
bool is_older(std::string_view version, std::string_view than); // two versions of the form that mod.json wants
std::string text_of(double number);                          // with as few digits as give the same number again, never as 1e-05
bool allows(const Setting &setting, const std::variant<bool, double, std::string> &value);
std::string sentence_about(const std::string &file, const std::string &what); // what JsonText complains about, with the name of the file and a full stop

// "the European and the Japanese disc", "American"
std::string names_of(const std::vector<Disc> &discs);
const char *name_of(Disc disc);

} // namespace ae3::mods
