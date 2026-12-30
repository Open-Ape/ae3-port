#include "first_start.h"

#include "image.h"
#include "mods/check.h"
#include "options.h"
#include "question.h"
#include "regional_disc.h"
#include "which_disc.h"

#include "platform/settings.h"

#include <windows.h>
#include <commdlg.h>

#include <optional>
#include <stdexcept>
#include <string>

namespace ae3 {
namespace {

std::filesystem::path ask_for_file()
{
    std::wstring name(32768, L'\0');
    OPENFILENAMEW question{};
    question.lStructSize = sizeof question;
    question.lpstrFilter = L"Images of discs (*.iso)\0*.iso\0All files\0*.*\0";
    question.lpstrFile = name.data();
    question.nMaxFile = static_cast<DWORD>(name.size());
    question.lpstrTitle = L"Choose the image of your Ape Escape 3 disc";
    question.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
    if (GetOpenFileNameW(&question))
        return std::filesystem::path(name.c_str());
    if (const DWORD error = CommDlgExtendedError())
        throw std::runtime_error("Windows could not choose a disc image (error " + std::to_string(error) +
                                 "). Try again or set disc under [game] in your settings file to the full path of your .iso file.");
    return {};
}

} // namespace

bool have_disc(Options &options)
{
    std::string wrong;
    if (!options.disc.empty()) {
        wrong = why_not_this_disc(options.disc, &options.program);
        if (wrong.empty())
            return true;
        wrong = text_of(options.disc) + "\n\n" + wrong;
    }
    if (!options.plays() || !options.disc_from_settings)
        throw std::runtime_error(wrong);
    std::error_code problem;
    if (!std::filesystem::exists(options.settings_file, problem))
        throw std::runtime_error("The program may not write in its folder:\n" + text_of(options.settings_file.parent_path()) +
                                 "\n\nIt keeps your settings, saves and logs there. Move the folder with the program to a place that is yours, for example into your documents.");
    std::string question = wrong.empty() ? "ae3-port needs the image of your own disc of Ape Escape 3 (an .iso file): the American, the European or the Japanese version.\n\nDo you want to choose it now?"
                                         : wrong + "\n\nDo you want to choose another file?";
    for (const std::string &complaint : options.settings.complaints) // it may stand in the settings, and they are damaged
        question += "\n\nIn " + text_of(options.settings_file) + ", " + complaint;
    while (questions.ask(question)) {
        const std::filesystem::path file = ask_for_file();
        if (file.empty())
            return false;
        wrong = why_not_this_disc(file, &options.program);
        if (!wrong.empty()) {
            question = text_of(file) + "\n\n" + wrong + "\n\nDo you want to choose another file?";
            continue;
        }
        options.disc = file;
        if (!platform::Settings::remember_disc(options.settings_file, text_of(file)))
            questions.tell("The program could not write your choice into its settings, so it will ask again next time:\n" + text_of(options.settings_file));
        return true;
    }
    return false;
}

// From now on the mods can ask for the Japanese disc. Nothing is opened before one does. `disc`: the one in the game. Null: nobody knows it.
void let_mods_ask(Options &options, JapaneseDisc &japanese_disc, DiscImage *disc)
{
    const auto release = mods::disc_of(options.program).value_or(mods::Disc::us);
    options.mods.second_disc = [&japanese_disc, disc, release, names = std::optional<mods::NamesOnDisc>()](const mods::FromDisc &wanted) mutable {
        if (disc && !names)
            names = names_on(*disc);
        return japanese_disc.look_for(wanted, names ? &*names : nullptr, release);
    };
}

// --check-mods. The disc and the game for it say whether numbers and code fit. Without them, or if they are damaged, the rest is still worth knowing.
int check_mods(Options options)
{
    JapaneseDisc japanese_disc(options.settings.jp_disc, options.settings_file.parent_path());
    std::optional<DiscImage> disc;
    let_mods_ask(options, japanese_disc, nullptr);
    std::optional<GameMap> game;
    try {
        if (!options.disc.empty() && why_not_this_disc(options.disc, &options.program).empty()) {
            options.mods.release = options.program;
            disc.emplace(options.disc);
            let_mods_ask(options, japanese_disc, &*disc);
            if (auto image = find_image(options.image, options.program)) {
                load_image(image->folder / "game.elf", image->map);
                load_program(options.program, disc->read_file(options.program));
                game.emplace(std::move(image->map));
            }
        }
    } catch (const std::exception &) {
    }
    print(mods::check_mods(options.mods, options.check_mods, options.cards, game ? &*game : nullptr));
    return 0;
}

} // namespace ae3
