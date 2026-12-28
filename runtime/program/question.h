#pragma once
// The questions and messages before the game and after a stop. Tests can supply the answers.
#include <functional>
#include <string>

namespace platform { class Pads; }

namespace ae3 {

struct Questions {
    std::function<bool(const std::string &, bool choice)> show;
    bool ask(const std::string &text) const { return show(text, true); }
    void tell(const std::string &text) const { show(text, false); }
};

extern const Questions questions;
bool question_box(const std::string &text, bool choice, platform::Pads *pads);

} // namespace ae3
