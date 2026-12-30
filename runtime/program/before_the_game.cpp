#include "before_the_game.h"
#include "call.h"
#include "clock.h"
#include "ending.h"
#include "first_start.h"
#include "hardware.h"
#include "log.h"
#include "memory.h"
#include "mods/cards.h"
#include "mods/check.h"
#include "options.h"
#include "question.h"
#include "restart.h"
#include "version.h"
#include "watching.h"
#include "which_disc.h"

#include <windows.h>

#include <algorithm>
#include <stdexcept>

namespace ae3 {

void Start::Close::operator()(void *handle) const { CloseHandle(handle); }

// A second start must not use the same saves, even if one start names the folder for mods directly.
// Keep the 0.1.3 names too. Until a folder exists, weakly_canonical leaves the spelling of its missing parts up to the caller.
void Start::protect_cards(const std::filesystem::path &normal)
{
    if (!options.plays()) return;

    constexpr auto uncertain = "Windows cannot tell whether another game is using your memory cards. To keep your saves safe, this one cannot start.";
    decltype(playing) acquired;
    const auto hold = [&](const std::wstring &cards) {
        const std::wstring name = L"ae3-port-" + std::to_wstring(std::hash<std::wstring>()(cards));
        if (playing.contains(name) || acquired.contains(name)) return;
        HANDLE handle = CreateMutexW(nullptr, FALSE, name.c_str());
        const DWORD result = GetLastError();
        if (!handle) throw std::runtime_error(uncertain);
        std::unique_ptr<void, Close> held(handle);
        if (result == ERROR_ALREADY_EXISTS) throw std::runtime_error("The game is running already.");
        acquired.emplace(name, std::move(held));
    };
    const auto protect = [&](const std::filesystem::path &path) {
        std::error_code problem;
        auto folder = std::filesystem::weakly_canonical(path, problem);
        if (problem || folder.empty()) throw std::runtime_error(uncertain);
        if (!folder.has_filename()) folder = folder.parent_path();
        hold(folder.native());
        hold((folder / "").native()); // 0.1.3 can keep the trailing slash on a missing folder

        const int size = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, folder.c_str(), -1, nullptr, 0, nullptr, nullptr, 0);
        if (!size) throw std::runtime_error(uncertain);
        std::wstring upper(static_cast<std::size_t>(size), L'\0');
        if (LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, folder.c_str(), -1, upper.data(), size, nullptr, nullptr, 0) != size)
            throw std::runtime_error(uncertain);
        upper.pop_back(); // the terminating zero was counted
        hold(upper);
        return std::pair(std::move(folder), std::move(upper));
    };

    if (normal.empty()) {
        hold(L""); // no card, as in 0.1.3
    } else {
        const auto [folder, upper] = protect(normal);
        protect(mods::cards_with_mods(normal));
        constexpr std::wstring_view apart = L" WITH MODS";
        if (upper.ends_with(apart) && folder.filename().native().size() > apart.size())
            protect(folder.native().substr(0, folder.native().size() - apart.size()));
    }
    playing.merge(acquired);
}

// The folder for the memory cards can lie on a drive that is not there, or where this user may not write. The console starts without a card as well, and the game then says that it cannot
// save. False: the player does not want that.
bool Start::have_place_for_cards()
{
    std::error_code problem;
    if (!options.plays() || options.cards.empty() || std::filesystem::create_directories(options.cards, problem) || !problem)
        return true;
    if (!questions.ask("The folder for the memory cards cannot be made:\n" + text_of(options.cards) + "\n(" + problem.message() +
             ")\n\nWithout it the game cannot load and not save. Do you want to play without a memory card?"))
        return false;
    options.cards.clear();
    return true;
}

// A junction can lead into the cards, or out of them on the way to the log.
// Either way the copy would include itself. Check both paths without scanning the card files.
static bool recording_among_cards(const std::filesystem::path &session, const std::filesystem::path &cards, std::error_code &problem)
{
    const auto inside = [&](std::filesystem::path folder) {
        while (!problem && !folder.empty()) {
            if (std::filesystem::equivalent(folder, cards, problem)) return true;
            if (!folder.has_relative_path()) break;
            folder = folder.parent_path();
        }
        return false;
    };
    const auto resolved = std::filesystem::canonical(session, problem);
    return inside(resolved) || (resolved != session && inside(session));
}

// The memory cards as they are at the start belong to the pressed buttons: only with both a run can be repeated. `cards`: where they are taken from.
void Start::keep_cards(const std::filesystem::path &cards, const std::filesystem::path &copy)
{
    if (options.session.empty() || cards.empty())
        return;
    std::error_code problem;
    std::filesystem::create_directories(cards, problem); // those of an earlier start may be missing
    if (!problem && recording_among_cards(options.session, cards, problem)) {
        constexpr auto why = "The recording would include itself. In your settings under [log], choose a folder outside the memory card folder.";
        if (!copy.empty()) throw std::runtime_error(why);
        tell("This start has no copy of the memory cards. %s", why);
        return;
    }
    const auto saved = options.session / "cards";
    if (!problem) std::filesystem::copy(cards, saved, std::filesystem::copy_options::recursive, problem);
    if (!copy.empty()) {
        if (!problem) std::filesystem::copy(saved, copy, std::filesystem::copy_options::recursive, problem);
        if (problem)
            throw std::runtime_error("To go on, the game needs a copy of the memory cards. It could not make it in " + text_of(options.session) +
                                     " (" + problem.message() + "). Check that there is enough room and that no other program has the saves open.");
    } else if (problem)
        tell("The memory cards could not be copied beside the log: %s", problem.message().c_str());
}

// The settings that change what the game does, or when. The start that is gone through once more had its own.
struct Start::Choices {
    std::string regional;
    bool quick_station = false, quick_transitions = false, steady_intro = false;
    std::string mods; // for_the_recording()
    bool original = false; // all other choices share the same game clock
    bool apart = false;    // the folder of the saves
    bool operator==(const Choices &) const = default;
};
Start::Choices Start::choices_now(const mods::List &list) const
{
    const auto &s = options.settings;
    return {options.program == american ? s.regional_selection() : std::string(), s.quick_station, s.quick_transitions, s.steady_intro,
            mods::for_the_recording(list), s.fps == "original", mods::saves_apart(list)};
}
Start::Choices Start::choices_of(const EarlierStart &start)
{
    return {start.regional, start.quick_station, start.quick_transitions, start.steady_intro, start.mods, start.fps == "original", start.apart};
}

// From here on start.txt says how far this start got with these mods.
void Start::begin_with(const mods::List &list, const mods::LastStart &last_time)
{
    if (ending.has_start_file)
        ending.start_file = mods::StartFile(options.mods.players / "start.txt", last_time, list, version);
}

// Leaves out the mods of a list that do not fit the game. Now somebody looks into their files.
void Start::check_mods_of(mods::List &list, const mods::LastStart &last_time)
{
    begin_with(list, last_time);
    mods::check_against_game(list, map, [this](std::string_view mod) { ending.start_file.loads(mod); });
}

// Why the mods get nothing from the Japanese disc, for the player. Empty: they do, or none of them wants anything
static std::string why_no_disc(const mods::List &list)
{
    for (const mods::Mod &mod : list.on)
        if (mod.from_disc)
            if (std::string why = mods::why_not_there(mod.from_disc->disc); !why.empty())
                return why;
    return {};
}

// The mods of an earlier start belong to it as its buttons do. If they are not to be had any more, `why_not` gets a sentence for the player.
// `lost_disc` gets one if only the Japanese disc is missing, from which they had files.
mods::List Start::mods_of(const EarlierStart &start, const mods::LastStart &last_time, std::string &why_not, std::string &lost_disc)
{
    mods::List list = mods::read_list_again(options.mods, start.mods, why_not);
    if (!why_not.empty())
        return list;
    list.recorded_apart = start.apart;
    check_mods_of(list, last_time);
    if (const auto same = mods::compare_recorded(mods::for_the_recording(list), start.mods); same == mods::SameMods::but_for_the_disc)
        lost_disc = why_no_disc(list);
    else if (same == mods::SameMods::no)
        why_not = "You cannot go on from that place, because the mods of that time do not fit any more.";
    return list;
}

// The last start, if the game has stopped in it by itself and the player wants to go on from there; or the one that the command line names. Then list_of_mods
// has the mods of that start, and `wanted` says what this one would have had. `disc`: the player's.
std::optional<EarlierStart> Start::start_to_go_on_from(const mods::LastStart &last_time, Choices &wanted, DiscImage &disc, JapaneseDisc &japanese_disc)
{
    const bool is_told = !options.again.empty();
    if (!is_told && (!options.plays() || options.session.empty() || !options.input.empty()))
        return {};
    const auto last = is_told ? read_start(options.again) : last_start(options.session, options.program);
    if (is_told && !last)
        throw std::runtime_error("There is no complete start in " + text_of(options.again) + ".");
    if (!last)
        return {};
    const std::uint64_t minute = last->fields_in_a_minute();
    if (!is_told && (!last->stopped || last->fields < minute))
        return {};
    if (last->release != options.program) {
        if (is_told)
            throw std::runtime_error("That start was made with another disc: the program on it has the name " + last->release + ".");
        return {};
    }
    if (options.regional_off && !last->regional.empty()) {
        not_offered = "This start uses only the main disc (--regional off). The earlier start took content from another disc.";
        if (is_told) throw std::runtime_error(not_offered);
        return {};
    }
    platform::Settings then = options.settings;
    if (!choose_again(then, last->regional)) {
        not_offered = "The last start had content from another disc that this program does not know (" + last->regional + "), so nobody can go on from it";
        if (is_told)
            throw std::runtime_error(not_offered + ".");
        return {};
    }
    mods::List today = list_of_mods;
    check_mods_of(today, last_time); // one that does not fit is no difference: it did not run last time, and would not today
    wanted = choices_now(today);
    std::string why_not, lost_disc;
    mods::List its_mods = mods_of(*last, last_time, why_not, lost_disc);
    ending.start_file.ended(); // a player who ends the program while it asks him something has had no bad start
    if (!why_not.empty()) {
        if (is_told)
            throw std::runtime_error(why_not);
        // Where are his saves? Without the mods of that time this start can have others. And somebody who has saved since could not go on in any case.
        const auto cards = mods::cards_for(today, options.cards);
        if (last->fits(cards))
            why_not += " Your last save is there.";
        else if (last->fits(cards == options.cards ? mods::cards_with_mods(options.cards) : options.cards))
            why_not += cards == options.cards ? " This start has your normal saves, and those with mods stay as they are."
                                              : " This start has the saves with mods, and your normal ones stay as they are.";
        else
            return {};
        questions.tell(why_not);
        not_offered = "Nobody is asked whether to go on from the last start. The player has read: " + why_not;
        return {};
    }
    if (!last->fits(mods::cards_for(its_mods, options.cards)) || !last->hands_over_at()) {
        if (is_told)
            throw std::runtime_error("Somebody has saved since that start, so it is not possible to go on from its end.");
        return {};
    }
    const std::uint64_t minutes = (last->fields + minute / 2) / minute, minutes_to_wait = std::max<std::uint64_t>(1, (last->fields + minute * 5 / 2) / (minute * 5));
    const std::string stopped = "The game stopped last time, after " + std::to_string(minutes) + (minutes == 1 ? " minute. " : " minutes. ");
    try {
        if (options.program == american) // the same choices need the same second disc
            RegionalDisc(disc, then, options.settings_file.parent_path(), &japanese_disc);
        if (!lost_disc.empty())
            throw NoSecondDisc(lost_disc, lost_disc);
    } catch (const NoSecondDisc &lost) {
        if (is_told || !questions.ask(stopped + "To go on from there, it needs the other disc that it was using.\n\n" + lost.why + "\n\nDo you want to start without going on? Then load your last save."))
            throw std::runtime_error(lost.why + "\n\nThe game was using this disc when it stopped. When its image is there again, the game can go on from that place.");
        not_offered = "Nobody can go on from the last start without the other disc that it was using";
        return {};
    }
    const std::string how_long = std::to_string(minutes_to_wait) + (minutes_to_wait == 1 ? " minute" : " minutes");
    const std::string which = std::string(last->mods == wanted.mods ? "" : "the mods, ") + (last->apart == wanted.apart ? "" : "the folder of your saves, ") + "the frame rate, content from another disc or the shorter waiting times. ";
    if (is_told || questions.ask(stopped + "Do you want to go on from there?\n\nChoose Yes to replay your session automatically. This takes about " +
                       how_long + ". The game will pause up to five seconds before it stopped. Press a button to take over."
                       "\n\nChoose No to start normally. You may lose unsaved progress." +
                       (choices_of(*last) == wanted ? "" : "\n\nSome settings have been changed since then: " + which +
                                                           "This game goes on with those from last time. The new ones count from the next start."))) {
        list_of_mods = std::move(its_mods);
        begin_with(list_of_mods, last_time);
        return last;
    }
    return {};
}

// How the last start with mods went can be a reason to leave them out this time. That is asked before anybody looks into a mod.
void Start::ask_about_mods(const mods::LastStart &last)
{
    const mods::Advice advice = mods::advice_after(last, options.mods);
    if (advice.kind == mods::Advice::Kind::start)
        return;
    const std::string text = advice.sentence + (advice.other_saves ? "\n\nThe game then has your normal saves, and those with mods stay as they are." : "");
    const bool asks = advice.kind == mods::Advice::Kind::ask, yes = asks && questions.ask(text);
    if (!asks)
        questions.tell(text);
    answer_about_mods = "Mods: the player has read: " + advice.sentence + (!asks ? "" : yes ? " Yes." : " No.");
    if (asks && !yes)
        return;
    if (advice.without.empty())
        options.mods.on = false;
    else
        options.mods.without.push_back(advice.without);
}

// The normal saves are copied before mods come near them, and the first saves of their own can begin with a copy. Without it this start goes without mods.
void Start::copy_saves(const mods::LastStart &last_time)
{
    if (!options.plays())
        return;
    std::string problem;
    if (mods::could_begin_with_a_copy(list_of_mods, options.cards, problem)) { // Open-Ape asks this before it starts the port. The page Mods can lead here as well
        ending.start_file.ended(); // a player who ends the program at this question has had no bad start
        const auto one = std::ranges::find_if(list_of_mods.on, &mods::Mod::saves_apart);
        if (questions.ask(one->name + " keeps its saves apart from your normal ones. Begin with a copy of your normal saves?\n\nWith No you begin without a save."))
            problem = mods::begin_with_a_copy(options.cards);
        begin_with(list_of_mods, last_time);
        ending.start_file.loaded();
    } else if (problem.empty() && mods::changes_the_game(list_of_mods)) {
        const auto last = last_start(options.session, options.program);
        const bool as_last_time = last && !last->apart && last->mods == mods::for_the_recording(list_of_mods) && last->fits(options.cards);
        problem = mods::copy_before_mods(list_of_mods, options.cards, as_last_time);
    }
    if (problem.empty())
        return;
    ending.start_file.ended(); // a player who ends the program while he reads this has had no bad start
    questions.tell(problem);
    while (!list_of_mods.on.empty())
        mods::leave_out(list_of_mods, std::string(list_of_mods.on.front().id), {mods::Why::this_time, problem});
}

bool Start::prepare()
{
    const Release &release = *release_of(options.program);
    std::error_code ignored;
    const auto normal_cards = options.cards;
    protect_cards(normal_cards);
    if (!have_place_for_cards())
        return false;
    // Once made, the folder can have a different canonical name. Keep both names until the cards are given back.
    if (!options.cards.empty()) protect_cards(normal_cards);
    if (options.session.empty())
        open_log(options.log);
    // All that can be missing is opened before this start gets its folder. A start that cannot be leaves none.
    if (!std::filesystem::exists(options.disc, ignored))
        throw std::runtime_error("There is no file " + text_of(options.disc) + ", where the image of your disc should be." +
                                 (options.disc_from_settings ? " This place stands behind \"disc =\" in " + text_of(options.settings_file) + "." : ""));
    auto &disc = image_of_disc.emplace(options.disc);
    auto image = find_image(options.image, options.program);
    if (!image)
        throw std::runtime_error("Your disc is " + std::string(release.name) + ", and the folder " + text_of(options.image) + " has no game for it. Unpack the program once more, with all its files.");
    map = std::move(image->map);
    watching::find_places(map);
    add_entry([](GameCall &call) { // the first entry point, before those of mods
        stop_game(call, Fault::Kind::missing_piece, "needs " + std::string(at<const char>(call.integers[0])) + ", a piece that is missing in the game image");
    });
    load_image(image->folder / "game.elf", map);
    load_program(options.program, disc.read_file(options.program));

    // Mods. Which of them run decides over almost everything that follows, and to find out whether they fit, the game has to be in the memory.
    ending.has_start_file = options.plays() && options.mods.single.empty() && !options.mods.players.empty();
    const mods::LastStart last_time = ending.has_start_file ? mods::read_last_start(options.mods.players / "start.txt") : mods::LastStart();
    ask_about_mods(last_time);
    options.mods.release = options.program;
    auto &japanese_disc = second_disc.emplace(options.settings.jp_disc, options.settings_file.parent_path());
    let_mods_ask(options, japanese_disc, &disc);
    list_of_mods = mods::read_list(options.mods);
    if (options.plays() && !list_of_mods.problem.empty())
        questions.tell(list_of_mods.problem);
    if (options.regional_off && !started_again()) choose_again(options.settings, {});
    Choices wanted;
    const auto earlier = start_to_go_on_from(last_time, wanted, disc, japanese_disc);
    if (earlier) {
        options.input = earlier->folder / "buttons.txt";
        options.date = earlier->date;
        options.settings.quick_station = earlier->quick_station;
        options.settings.quick_transitions = earlier->quick_transitions;
        options.settings.steady_intro = earlier->steady_intro;
        choose_again(options.settings, earlier->regional);
    } else { // with the mods of that time it has been done
        check_mods_of(list_of_mods, last_time);
    }
    const DateTime start = options.date.empty() ? date_of_windows() : date_from_text(options.date);
    const std::size_t left_out = list_of_mods.left_out.size();
    if (!list_of_mods.on.empty())
        code_of_mods.emplace(list_of_mods, map, keep, start, image->folder / "moments.o", [this](std::string_view mod) { ending.start_file.loads(mod); });
    ending.start_file.loaded();
    ending.because_of_mods = false; // a failure while looking for saves is not a bad start with mods
    if (!earlier) // that start has made its copy itself, and nobody has saved since
        copy_saves(last_time); // only now is it certain which mods run, and with that whose saves they get. None of them has done anything yet
    if (list_of_mods.on.empty()) { // none is left: whatever happens now has nothing to do with them
        code_of_mods.reset();
        begin_with(list_of_mods, last_time);
    }
    if (earlier && list_of_mods.left_out.size() > left_out) { // a file of the port is missing, which nobody knew when the player was asked
        const mods::LeftOut &one = list_of_mods.left_out[left_out];
        throw std::runtime_error("You cannot go on from that place without " + one.name + ". " + one.because.sentence);
    }
    if (const auto cards_now = mods::cards_for(list_of_mods, options.cards); cards_now != options.cards) {
        if (!options.plays() && std::filesystem::exists(options.cards, ignored)) // a test without a card has none with mods either
            std::filesystem::create_directories(cards_now, ignored);
        options.cards = cards_now;
        if (!have_place_for_cards())
            return ending.start_file.ended(), false;
        if (!options.cards.empty()) protect_cards(normal_cards);
    }

    // After Start again now, take the player's own choices if the missing image is back.
    auto &regional = regional_disc.emplace([&] {
        if (options.program != american) return RegionalDisc(disc);
        try {
            return RegionalDisc(disc, options.settings, options.settings_file.parent_path(), &japanese_disc);
        } catch (const NoSecondDisc &) {
            if (!options.regional_off) throw;
            choose_again(options.settings, {});
            return RegionalDisc(disc);
        }
    }());
    make_session(options, earlier ? earlier->folder : std::filesystem::path(), normal_cards);
    if (!options.session.empty())
        open_log(options.log);
    tell("%s", about_this_program().c_str());
    for (const std::string &complaint : options.settings.complaints)
        tell("Settings, %s", complaint.c_str());
    for (const std::string &sentence : {answer_about_mods, not_offered})
        if (!sentence.empty())
            tell("%s", sentence.c_str());
    tell("%s%04d-%02d-%02d %02d:%02d:%02d", clock_notice, start.year, start.month, start.day, start.hour, start.minute, start.second);
    tell("%s", before_frame_rates);
    const bool on_a_copy = earlier && !options.session.empty() && !options.cards.empty(); // of the cards, until the player takes over
    const auto copy = on_a_copy ? options.session / "cards on the way" : std::filesystem::path{};
    keep_cards(earlier ? earlier->folder / "cards" : options.cards, copy);
    tell("%s%s, %s", disc_notice, release.program, release.name);
    regional.tell_choices();
    for (const std::string &line : mods::lines_for_the_log(list_of_mods, options.cards))
        tell("%s", line.c_str());
    if (mods::saves_apart(list_of_mods))
        tell("%s", apart_notice);
    if (!list_of_mods.on.empty())
        ending.with_mods([&] { regional.add_files_of_mods(list_of_mods, &japanese_disc); });
    if (code_of_mods)
        code_of_mods->knows_files([this, &regional](std::string_view path) {
            return mods::can_be_opened(mods::disc_of(options.program).value(), path, [&](const std::string &whole) { return regional.has_file(whole); });
        });
    auto &world = outside.emplace(regional, start, on_a_copy ? copy : options.cards);
    if (code_of_mods) // what they keep lies on the cards, so it has to be noted anew what these hold
        keep.use([&world] { return world.cards(); }, [&world] { world.card_written(0); }, mods::disc_of(options.program));
    if (!options.session.empty())
        world.note_saves_in(options.session / "cards.txt");
    if (options.input == "-")
        world.steered([] { hardware.stop_at_field(hardware.fields() + 1); });
    else if (!options.input.empty()) {
        world.play(options.input, earlier.has_value());
        // An explicit replay uses the recorded rate. On resuming a game the player can change how many pictures are drawn between steps.
        if (options.settings.fps != world.recorded_fps() && (!earlier || options.settings.fps == "original" || world.recorded_fps() == "original")) {
            tell("Using the frame rate of the recording (%s) for this start", world.recorded_fps().c_str());
            options.settings.fps = world.recorded_fps();
        }
    }
    tell("Frames per second: %s", options.settings.fps.c_str());
    PictureClock::set(release.pal ? PictureClock::Standard::pal : PictureClock::Standard::ntsc, options.settings.fps != "original");
    const std::string mods_now = mods::for_the_recording(list_of_mods);
    const std::string &then = world.recorded_mods();
    if (const auto same = mods::compare_recorded(then, mods_now); same == mods::SameMods::but_for_the_disc)
        throw std::runtime_error("These buttons do not fit this start. " + mods::why_the_disc_differs(list_of_mods, then));
    else if (!then.empty() && same == mods::SameMods::no)
        throw std::runtime_error("These buttons were recorded with other mods, or with other settings of them: " + then);
    else if (then.empty() && !mods_now.empty() && !options.input.empty() && options.input != "-") // a maker may want to see just that
        tell("These buttons were recorded without the mods of this start, so the game can go another way");
    if (earlier) {
        world.hand_over_at(earlier->hands_over_at());
        if (on_a_copy)
            world.then_use_cards(options.cards);
        tell("%s%s%s, up to field %llu", goes_through, text_of(earlier->folder.filename()).c_str(), once_more, static_cast<unsigned long long>(earlier->hands_over_at()));
        if (choices_of(*earlier) != wanted)
            tell("The settings have changed since that start. Its settings and mods count until this one ends.");
    }
    if (!options.record.empty() || !options.session.empty())
        world.record(!options.record.empty() ? options.record : options.session / "buttons.txt", mods_now, options.settings.fps);
    going_on = earlier.has_value();
    return true;
}

} // namespace ae3
