// The same settings in the file, the menu and the launcher.
#include "check.h"
#include "settings.h"
#include "setting_words.h"
#include "sound_stream.h"

#include <set>

using platform::Settings;

int main() {
    const auto usual = Settings{}.text();
    CHECK(usual.find("cross = cross") != usual.npos);
    CHECK(usual.find("stick = original") != usual.npos);
    CHECK(usual.find("television = none") != usual.npos);
    CHECK(usual.find("fps = 60\n") != usual.npos);
    for (const std::string fps : {"original", "60", "90", "120", "144", "165", "180", "240", "screen"}) {
        const auto s = Settings::read("[picture]\nfps = " + fps);
        CHECK(s.complaints.empty() && s.fps == fps && Settings::read(s.text()).fps == fps);
    }
    const auto bad_rate = Settings::read("[picture]\nfps = 50");
    CHECK(bad_rate.complaints.size() == 1 && bad_rate.fps == "60");
    CHECK(platform::settings_json().find(R"("choice_labels":["As on the PS2","60","90","120","144","165","180","240","As fast as the screen"])") != std::string::npos);
    CHECK(platform::settings_json().find(R"json("choices":["no","yes"],"choice_labels":["Original (PS2)","Full detail"])json") != std::string::npos);
    CHECK(usual.find("key = F1") != usual.npos);
    CHECK(usual.find("key = Tab") != usual.npos);
    CHECK(Settings::read("[picture]\nscale = 03\n").scale == 3); // also accepted by earlier versions
    const auto changed = Settings::read("[controller switch2]\nl2 = l2 GL\n[controller]\nr2 = r2, gr\n"
                                        "[controllers]\nplayer1 = Pad:42\nplayer2 = none\nstick = Direct\ntrigger = 1\nrumble = 0\n"
                                        "[picture]\nslanted = yes\nbrightness = 0\ncontrast = 200\ncolour = 90\ntelevision = lines\n"
                                        "[menu]\nkey = f8\nbutton = mute\nhint = no\n[speed]\nkey = backquote\nfast = unlimited\nsound = no\n");
    CHECK(changed.complaints.empty());
    const auto text = changed.text();
    CHECK(text.find("player1 = Pad:42") != text.npos);
    CHECK(text.find("television = lines") != text.npos);
    CHECK(text.find("l2 = l2 gl") != text.npos);
    CHECK(text.find("fast = unlimited") != text.npos);
    CHECK(Settings::read(text).text() == text);
    using platform::Action;
    using namespace platform::button;
    CHECK(changed.layout_for("Switch2")[Action::l2] == (l2 | gl));
    CHECK(changed.layout_for("switch2")[Action::r2] == (r2 | gr));
    CHECK(changed.layout_for("other")[Action::l2] == l2);
    CHECK(changed.speed_key == "Backquote" && changed.menu_key == "F8" && !changed.speed_sound);
    CHECK(changed.stick == "direct" && changed.trigger == 1 && changed.rumble == 0);
    CHECK(changed.slanted && changed.brightness == 0 && changed.contrast == 200 && changed.colour == 90);
    CHECK(!changed.menu_hint && !Settings::read(text).menu_hint && Settings::read(usual).menu_hint);
    const auto broken = Settings::read("[controller]\ncross =\ncircle = bogus\nsquare =\n[controller switch2]\nstart =\nup =\n"
                                       "[picture]\nslanted = 3\ncolour = 201\ntelevision = bad\n[controllers]\ntrigger = 0\nrumble = 101\n"
                                       "[speed]\nkey = unknown\nfast = 200\n[menu]\ntext_size = 99\nbutton = typo\n");
    SAME(broken.complaints.size(), 13);
    const auto layout = broken.layout_for("switch2");
    CHECK(layout[Action::cross] == cross && layout[Action::circle] == circle && layout[Action::start] == start && layout[Action::up] == up);
    CHECK(!layout[Action::square] && !broken.slanted && broken.television == "none" && broken.colour == 100);
    CHECK(broken.trigger == 30 && broken.rumble == 100 && broken.fast == "2" && broken.speed_key == "Tab");
    CHECK(broken.text_size == 100 && broken.menu_button == "automatic");

    std::set<std::string> seen;
    for (const auto& setting : platform::setting_words()) {
        CHECK(!setting.label.empty() && !setting.sentence.empty());
        CHECK(seen.insert(std::string(setting.section) + "/" + std::string(setting.name)).second);
        CHECK(setting.when == "at once" || setting.when == "next picture" || setting.when == "next start");
        CHECK(setting.sentence.size() < 130 && setting.sentence.ends_with('.'));
        if (const auto* action = std::get_if<Action>(&setting.member)) {
            // Its first sentence has to fit beside the name of the button. And what the game's menus need is the same with a keyboard.
            CHECK(setting.sentence.find('.') < 30);
            const auto& words = platform::setting_words();
            const auto same = std::ranges::count_if(words, [&](const auto& other) {
                const auto* its = std::get_if<Action>(&other.member);
                return its && *its == *action && other.required == setting.required && other.label == setting.label && other.sentence == setting.sentence;
            });
            SAME(same, platform::button_of(*action) ? 2 : 1);
        }
        const auto line = "[" + std::string(setting.section) + "]\n" + std::string(setting.name) + " = ";
        for (const auto choice : setting.choices) {
            const auto s = Settings::read(line + std::string(choice));
            CHECK(s.complaints.empty() && setting.value(s) == choice);
        }
    }
    // A keyboard player looks for the way to walk first.
    CHECK(usual.find("left_stick_up = W") < usual.find("cross = K"));
    // An empty line of the file takes a key away, as it always has. The menu and the launcher ask for one where the game's menus need it.
    const auto without = Settings::read("[keys]\ncross =\n");
    CHECK(without.complaints.empty() && without.keys[Action::cross].empty() && Settings::read(without.text()).keys[Action::cross].empty());
    const auto json = platform::settings_json();
    CHECK(json.find("\"default\":\"F1\"") != std::string::npos);
    CHECK(json.find(R"("kind":"keys","when":"at once","default":"K","required":true})") != std::string::npos);
    CHECK(json.find(R"("kind":"keys","when":"at once","default":"J","required":false})") != std::string::npos);
    const platform::Physical report{cross | touchpad, {0, 255}, {128, 124}, 0, 37};
    const Settings defaults;
    const platform::Controls expected{cross | r2, {0, 255}, {128, 124}, 0, 37};
    CHECK(platform::shape(report, defaults.controller, defaults) == expected);
    platform::SoundStream stream(48000);
    stream.set_speed(100);
    CHECK(stream.waiting() == 0 && !stream.playing());
    return result("comfort");
}
