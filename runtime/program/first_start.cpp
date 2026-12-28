#include "first_start.h"

#include "options.h"
#include "player.h"
#include "which_disc.h"

#include "platform/settings.h"

#include <windows.h>
#include <commdlg.h>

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
    return GetOpenFileNameW(&question) ? std::filesystem::path(name.c_str()) : std::filesystem::path();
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
    while (ask(question)) {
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
            show_message("The program could not write your choice into its settings, so it will ask again next time:\n" + text_of(options.settings_file));
        return true;
    }
    return false;
}

} // namespace ae3
