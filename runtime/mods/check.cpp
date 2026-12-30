#include "mods/check.h"

#include "mods/cards.h"
#include "mods/code.h"
#include "mods/files.h"
#include "mods/json_text.h"
#include "mods/mod_json.h"
#include "mods/values.h"

#include <algorithm>
#include <map>
#include <string_view>
#include <utility>
#include <vector>

namespace ae3::mods {
namespace {

std::optional<Misfit> look_at(const Mod &mod, const GameMap &map)
{
    auto misfit = look_at_values(mod, map);
    return misfit ? misfit : look_at_code(mod, map);
}

// What --check-mods says about one mod
struct Answer {
    const Candidate *one;
    std::optional<Misfit> misfit; // with `asks` everything else is right
    std::vector<std::string> kinds, says;
    std::vector<Win> wins;
};
struct Answers {
    std::optional<Disc> disc;
    bool compared = false;
    std::string port_version, cards;
    std::vector<std::string> says, remarks; // about the whole list. The remarks are for makers
    std::vector<Answer> all;
};

// Two mods made with a tool can have hundreds of numbers in common, and nobody reads more than a few names. So of more than three that a mod has in common
// with one other mod, the first two have a name, and the rest is "11 more numbers", as files.h does it with files and textures.
void add_in_short(std::vector<Win> &to, const std::vector<Win> &wins, const std::string &kind)
{
    std::map<std::pair<std::string_view, std::string_view>, std::size_t> all, so_far; // the higher mod and the lower one
    for (const Win &win : wins)
        all[{win.mod, win.over}]++;
    for (const Win &win : wins) {
        const std::size_t count = all[{win.mod, win.over}], at = ++so_far[{win.mod, win.over}];
        if (at <= 2 || count == 3)
            to.push_back(win);
        else if (at == 3)
            to.push_back({win.mod, win.over, std::to_string(count - 2) + " more " + kind});
    }
}

Answers answers(const Candidates &candidates, const Wish &wish, const std::filesystem::path &cards, const GameMap *map)
{
    std::map<std::filesystem::path, std::optional<Misfit>> known; // the same files are not read again for each other mod
    const CheckMod look = [&](const Mod &mod) {
        const auto [its, is_new] = known.try_emplace(mod.folder);
        if (is_new) // a mistake in the file itself shows without a game too
            its->second = map ? look_at(mod, *map) : look_at_values(mod);
        return its->second;
    };
    const List list = decide(candidates, {.game = look});
    std::vector<Win> wins = wins_of_files(list), in_code;
    add_in_short(wins, wins_of_values(list), "numbers");
    if (map)
        add_in_short(in_code, wins_of_code(list, *map), "functions");

    Answers result;
    result.disc = candidates.disc;
    // Identifying a disc can succeed even if its corresponding game image could not be loaded.
    result.compared = result.disc.has_value() && map;
    result.port_version = wish.port_version;
    result.remarks = candidates.remarks;
    if (!candidates.problem.empty())
        result.says.push_back(candidates.problem);
    Candidates now = candidates; // what a start would have
    for (Candidate &one : now.all)
        one.on = one.on && wish.allows(one.mod);
    const auto folder = cards_for(decide(now, {.game = look}), cards);
    result.cards = utf8((folder.has_filename() ? folder : folder.parent_path()).filename()); // there can be a slash at the end

    for (const Candidate &one : candidates.all) {
        Answer &answer = result.all.emplace_back();
        answer.one = &one;
        answer.misfit = one.misfit;
        if (!one.misfit) {
            std::optional<List> if_it_were_on;
            const List &with_it = one.on && one.is_allowed() ? list : if_it_were_on.emplace(decide(candidates, {.game = look, .also = &one}));
            const auto out = std::find_if(with_it.left_out.begin(), with_it.left_out.end(), [&](const LeftOut &other) { return other.id == one.mod.id; });
            if (out != with_it.left_out.end())
                answer.misfit = out->because;
            else if (!one.is_allowed())
                answer.misfit = not_allowed(one);
        }
        if (answer.misfit)
            answer.says.push_back(answer.misfit->sentence);
        const auto is_it = [&](const std::string &id) {
            return id == one.mod.id && std::any_of(list.on.begin(), list.on.end(), [&](const Mod &mod) { return mod.folder == one.mod.folder; });
        };
        for (const auto *some : {&wins, &in_code})
            for (const Win &win : *some)
                if (is_it(win.mod))
                    answer.wins.push_back(win);
        for (const Win &win : in_code)
            if (is_it(win.over)) {
                const auto higher = std::find_if(list.on.begin(), list.on.end(), [&](const Mod &mod) { return mod.id == win.mod; });
                const std::string &name = higher == list.on.end() ? win.mod : higher->name;
                std::string sentence = name + " takes the place of a part that it needs too, so it may do nothing.";
                if (std::find(answer.says.begin(), answer.says.end(), sentence) == answer.says.end())
                    answer.says.push_back(std::move(sentence));
            }
        if (one.mod.from_disc && (!answer.misfit || answer.misfit->why == Why::asks))
            if (std::string missing = what_is_missing(*one.mod.from_disc); !missing.empty())
                answer.says.push_back(std::move(missing));
        if (one.mod.has_files)
            for (std::string &remark : remarks_about_files(one.mod, result.disc))
                answer.says.push_back(std::move(remark));
        if (one.mod.has_textures)
            for (std::string &remark : remarks_about_pictures(one.mod))
                answer.says.push_back(std::move(remark));
        for (const auto &[has, kind] : {std::pair(one.mod.has_textures, "textures"), std::pair(one.mod.has_files, "files"),
                                        std::pair(one.mod.has_values, "values"), std::pair(!one.mod.code_sum.empty() && !one.mod.has_scripts, "code")})
            if (has)
                answer.kinds.push_back(kind);
    }
    return result;
}

const char *state_of(const Answer &answer) { return !answer.misfit ? "fits" : answer.misfit->why == Why::asks ? "asks" : "left out"; }

std::string in_brackets(const std::vector<std::string> &texts) // as a list of JSON
{
    std::string result = "[";
    for (const std::string &text : texts)
        result += (result.size() == 1 ? "" : ",") + in_quotes(text);
    return result + "]";
}

std::string about_disc(const Mod &mod) // what it takes from the Japanese disc. Empty: nothing
{
    if (!mod.from_disc)
        return {};
    return ",\"from_disc\":{\"disc\":" + in_quotes(word_for(Disc::jp)) + ",\"what\":" + in_quotes(mod.from_disc->what) +
           ",\"needed\":" + (mod.from_disc->needed ? "true" : "false") + ",\"state\":" + in_quotes(word_for(mod.from_disc->disc.state)) + "}";
}

std::string as_json(const Answers &answers)
{
    std::string text = "{\"format\":1,\"port\":" + in_quotes(answers.port_version) + ",\"interface\":" + std::to_string(interface_number) + //
                       ",\"disc\":" + in_quotes(answers.disc ? word_for(*answers.disc) : "") + ",\"compared\":" +
                       (answers.compared ? "true" : "false") + ",\"cards\":" + in_quotes(answers.cards) +
                       ",\"says\":" + in_brackets(answers.says) + "}";
    for (const Answer &answer : answers.all) {
        const Mod &mod = answer.one->mod;
        const std::string state = state_of(answer);
        text += "\n{\"id\":" + in_quotes(mod.id) + ",\"folder\":" + in_quotes(utf8(mod.folder)) + ",\"name\":" + in_quotes(mod.name) +
                ",\"version\":" + in_quotes(mod.version) + ",\"from\":" + (mod.is_ours ? "\"port\"" : "\"player\"") + ",\"state\":" + in_quotes(state) +
                (state == "left out" ? ",\"why\":" + in_quotes(word_for(answer.misfit->why)) : "") + ",\"kinds\":" + in_brackets(answer.kinds) +
                ",\"changes\":" + in_quotes(word_for(mod.changes)) + ",\"source\":" + (mod.has_source ? "true" : "false") + ",\"sum\":" + in_quotes(mod.sum) +
                ",\"code_sum\":" + in_quotes(mod.code_sum) + about_disc(mod) + ",\"wins\":[";
        for (const Win &win : answer.wins)
            text += (&win == &answer.wins.front() ? "" : ",") + ("{\"over\":" + in_quotes(win.over)) + ",\"in\":" + in_quotes(win.in) + "}";
        text += "],\"says\":" + in_brackets(answer.says) + "}";
    }
    return text;
}

std::string for_people(const Answers &answers, const std::filesystem::path &players)
{
    std::string text = "ae3-port " + answers.port_version + ", " + //
                       (answers.disc ? std::string("your disc is ") + name_of(*answers.disc) : "no disc is known") +
                       (answers.cards.empty() ? "" : ", saves in \"" + answers.cards + "\"");
    for (const auto *some : {&answers.says, &answers.remarks})
        for (const std::string &sentence : *some)
            text += "\n" + sentence;
    if (answers.all.empty())
        return text + "\nThere are no mods" + (players.empty() ? "." : " in " + utf8(players) + ".");
    for (const Answer &answer : answers.all) {
        const Mod &mod = answer.one->mod;
        text += "\n\n" + mod.name + (mod.version.empty() ? "" : " " + mod.version) + (answer.one->on ? ", on: " : ", off: ") + state_of(answer);
        for (const std::string &sentence : answer.says)
            text += "\n  " + sentence;
        for (const Win &win : answer.wins)
            text += "\n  Wins over " + win.over + ": " + win.in;
        for (const auto &some : {answer.one->remarks, remarks_about_values(mod)})
            for (const std::string &remark : some)
                text += "\n  For its maker: " + remark;
        if (mod.from_disc)
            text += "\n  From the Japanese disc: " + mod.from_disc->what + (mod.from_disc->needed ? ", and it needs that" : "");
        std::string kinds;
        for (const std::string &kind : answer.kinds)
            kinds += kind + ", ";
        if (!mod.folder.empty())
            text += "\n  " + kinds + word_for(mod.changes) + "\n  " + utf8(mod.folder) + (mod.sum.empty() ? "" : "\n  " + mod.sum);
    }
    return text;
}

} // namespace

void check_against_game(List &list, const GameMap &map, const std::function<void(std::string_view)> &begins)
{
    finish_choice(list, [&](const Mod &mod) {
        begins(mod.id);
        return look_at(mod, map);
    });
}

std::string check_mods(const Wish &wish, std::string_view form, const std::filesystem::path &cards, const GameMap *map)
{
    const Candidates candidates = inspect_all(wish);
    const Answers its = answers(candidates, wish, cards, map);
    return form == "json" ? as_json(its) : for_people(its, wish.players);
}

} // namespace ae3::mods
