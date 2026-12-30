#pragma once
// The port's own menu: what it says, and what a press does. While it is open the game stands still between two fields. All of it belongs to the game's thread.
#include "face_press.h"
#include "mods/list.h"
#include "platform/pads.h"
#include "platform/setting_words.h"
#include "window/overlay.h"

#include <map>
#include <optional>
#include <utility>

namespace ae3 {

class Menu {
public:
    struct Input {
        std::vector<platform::Device> devices{}; // as they are, before the player's layout
        std::string_view key{};       // a press, with its name from keyboard.h
        bool repeated = false;        // Windows sends it once more, because the key is held
        platform::KeyDown key_down{}; // whether a key is down now. Empty, for a script: none is
        bool fast = false;            // the key for fast forward is held
        bool click = false, back = false, moved = false; // the mouse: its left button, its right one, another place
        int x = 0, y = 0, wheel = 0;  // in pixels of the window, and 120 for a notch
        double now = 0;               // seconds, also while the game stands still
        bool focused = true;          // background controllers can still report while the menu has lost focus
    };
    explicit Menu(const platform::Settings& initial = {}) : values(initial) {}

    void take(const Input& input); // in every field, and more often while the menu is open
    bool opened() const { return opened_; }
    void close() { opened_ = false; listening_ = nullptr; }
    bool closing() const { return closing_; }
    bool start_again() const { return start_again_; }
    void stay() { start_again_ = closing_ = false; } // the player hears why, and can ask once more
    // Something that was pressed in the menu is still held. The game goes on when it is let go, or the same press would make the player jump.
    bool holds() const { return !closing_ && !opened_ && (used_buttons_ || !used_keys_.empty()); }
    bool changed() { return std::exchange(changed_, false); } // something in `values`, since the last question
    unsigned pace() const; // the speed that the player wants now, in per cent. 0: as fast as possible
    void say(std::string sentence, double seconds = 5); // over the running game
    std::string way_in() const; // how this player opens the menu. Empty if there is no key and no button for it
    renderer::Overlay draw(unsigned width = 960, unsigned height = 720);

    platform::Settings values;
    std::vector<std::string> cards;
    std::string version;
    const mods::List* mods = nullptr; // fixed for this start, lives longer than the menu
    const mods::Wish* mod_folders = nullptr;
    mods::Candidates available; // on the Mods page. Only these choices change while the game runs.
    bool replaying = false; // only the question about closing the game is available
    bool wide = false;       // the game's picture is 16:9
    unsigned highest = 1080; // window that fits on the screen, in the units of the settings

private:
    enum class Page { home, picture, sound, controls, speed, mods, mod_settings, restart, quit, about, buttons, keys };
    enum class Task { none, heading, go_on, visit, setting, practice, model, preset, common, usual_keys, usual_picture, mod_switch, mod_value, cancel, restart, quit };
    struct Row {
        std::string label, sentence, value{};
        Task task = Task::none;
        Page to = Page::home;
        const platform::SettingWord* word = nullptr;
        std::string_view does{}; // in the game: beside the name of a button

        const mods::Setting* setting = nullptr; // of a mod
        std::string disc_note{}; // below the description in the list of mods
        bool adjustable() const
        {
            return task == Task::setting || task == Task::practice || task == Task::model || task == Task::preset || task == Task::mod_switch || task == Task::mod_value;
        }
        bool waits_for_press() const { return word && (word->kind == "key" || word->kind == "keys" || word->kind == "buttons"); }
        bool toggle() const
        {
            return (word && word->kind == "tick") || task == Task::mod_switch || (setting && setting->kind == mods::Setting::Kind::tick);
        }
        // Whether a click on its words does something. With all others it only chooses the line, and the arrows change it: a click too many must not.
        bool clickable() const
        {
            return !adjustable() || waits_for_press() || toggle() || (word && word->name == "button");
        }
        // The player wants to see what it does to the picture, and a page would lie over it.
        bool needs_picture() const { return word && (word->name == "brightness" || word->name == "contrast" || word->name == "colour" || word->name == "television"); }
    };
    struct Hit { // where the mouse finds something
        renderer::Rectangle area;
        std::size_t row; // the one behind the last goes back
        int direction;   // -1 and 1 for the arrows, 0 for the words
    };

    std::vector<Row> rows() const;
    std::vector<Row> mod_rows() const;
    std::string_view title() const;
    std::string shown(const platform::SettingWord& word) const;
    std::string about(const platform::SettingWord& word) const;
    std::string name_of(const platform::Device& device) const;
    static std::string printed(std::uint32_t buttons, std::string_view model); // the names that stand on it
    std::string on_controller(std::uint32_t buttons) const { return printed(buttons, page_ == Page::buttons && !model_.empty() ? model_ : live_model_); }
    std::uint32_t chosen_button() const;
    std::uint32_t menu_button_for(const std::string& model) const;

    std::uint32_t look_at(const Input& input); // the buttons that have just gone down
    void look_for_player(); // whether the controller of player 1 is still there
    bool shortcut(const Input& input);
    void listen(const Input& input, std::uint32_t pressed);
    void navigate(const Input& input, std::uint32_t pressed, std::uint32_t tilted);
    void open();
    void enter(Page page);
    void back();
    void choose(const Row& row, int direction); // 0: Enter, or a click on the words
    void next(const platform::SettingWord& word, int step);
    void change_mod(const mods::Setting* setting, int direction);
    void clear(const platform::SettingWord& word, const std::string& said);
    bool sure(std::string question, const std::string& said); // said: what stood below the lines at this press
    void bind_key(const platform::SettingWord& word, std::uint8_t key);
    void bind_button(const platform::SettingWord& word, std::uint32_t button);
    void set_layout(const platform::Layout& layout);
    // As the game has it: a kind of controller on which the layout for all of them leaves out a button for the game's menus has the usual one.
    platform::Layout layout_of(const std::string& model) const { return platform::usable(values.layout_for(model), model); }

    bool opened_ = false, changed_ = false;
    Page page_ = Page::home;
    std::size_t selected_ = 0, first_ = 0;        // first: the one at the top of the plate
    std::size_t home_row_ = 0, controls_row_ = 0; // where the player comes back to
    std::size_t mod_row_ = 0; // the place of this mod in available
    bool mods_changed_ = false, start_again_ = false, closing_ = false;
    Page before_restart_ = Page::mods;
    std::vector<Hit> hits_; // of the last picture
    std::string answer_;    // to the last press, in place of the sentence of its line
    double now_ = 0, clicks_from_ = 0; // a click before that is the second half of a double one, and not for what has just come
    // Only the chosen line is to be seen, if it needs the picture: at the lower edge, or at this height, so that an arrow stays under the mouse.
    bool alone_ = false;
    std::optional<unsigned> alone_at_;
    renderer::Rectangle plate_{}; // of the last picture

    std::vector<platform::Device> devices_;
    FacePress face_;
    bool focused_ = true;
    std::uint32_t buttons_ = 0;      // all controllers can navigate
    platform::Physical pad_;         // the sticks and buttons shown belong to the last one used
    std::optional<platform::Device::Travel> travel_; // same report, after the driver's dead zone
    std::string live_, live_model_;  // that one
    bool tilted_ = false;            // a stick of any of them
    std::uint32_t stick_ = 0;        // the direction of its left stick, as the button for it
    std::uint32_t used_buttons_ = 0; // in the menu, and not let go since
    std::vector<std::uint8_t> used_keys_;
    std::uint32_t repeating_ = 0; // directions that have been pressed in the menu and are still held
    double repeat_at_ = 0;
    std::optional<double> both_sticks_since_;
    bool shortcut_held_ = false;
    bool with_controller_ = false; // what the hints name
    int mouse_x_ = -1, mouse_y_ = -1, wheel_ = 0;

    const platform::SettingWord* listening_ = nullptr; // the next press is for this line
    double listens_until_ = 0;
    bool add_ = false; // beside what is there

    std::string model_; // whose buttons the page shows. Empty: those for all controllers
    std::map<std::string, platform::Layout> own_; // by model: what the player had before trying a preset
    unsigned practice_ = 100;
    bool fast_ = false;

    std::string notice_;
    double notice_until_ = 0;
    std::optional<double> missing_since_; // a controller that the player has chosen
    bool told_missing_ = false;
    std::string player_; // the ID of the controller that is player 1, or was the last one
    std::optional<double> player_used_; // when it was used last
    bool player_gone_ = false;
};

} // namespace ae3
