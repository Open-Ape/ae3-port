#include "menu.h"

#include <algorithm>
#include <cmath>

namespace ae3 {
namespace {

using renderer::Overlay;
using Align = Overlay::Align;
namespace button = platform::button;
constexpr unsigned paper = 0xfff8eaff, mint = 0x75ebd5ff, gold = 0xffd574ff, muted = 0xb4c6d7ff;
constexpr unsigned night = 0x102035ff, line = 0x32485eff;

unsigned pixels(double n) { return static_cast<unsigned>(std::max(0.0, std::round(n))); }

renderer::Rectangle box(double x, double y, double w, double h) { return {pixels(x), pixels(y), pixels(w), pixels(h)}; }

struct Canvas {
    Overlay image;
    void fill(double x, double y, double w, double h, unsigned colour, double radius = 0, double stroke = 0)
    {
        image.plates.push_back({box(x, y, w, h), colour, static_cast<float>(radius), static_cast<float>(stroke)});
    }
    void say(std::string_view words, double x, double y, double w, double h, double font, unsigned colour, Align align = Align::left, bool wrap = false)
    {
        image.text.push_back({std::string(words), pixels(x), pixels(y), std::max(1u, pixels(font)), colour, pixels(w), pixels(h), align, wrap});
    }
    // Where the stick is (light), what the game gets from it (green), and where nothing happens yet (yellow)
    void stick(double x, double y, double r, platform::Stick raw, platform::Stick mapped, unsigned rest)
    {
        const auto dot = [&](double cx, double cy, double radius, unsigned colour, double stroke = 0) {
            fill(cx - radius, cy - radius, 2 * radius, 2 * radius, colour, radius, stroke);
        };
        dot(x, y, r, 0x091628ff);
        dot(x, y, r, muted, std::max(1., r * 0.045));
        dot(x, y, r * rest / 128, gold, std::max(1., r * 0.05));
        const auto point = [&](platform::Stick s, double size, unsigned colour) {
            const double dx = s.x - 128, dy = s.y - 128;
            const double scale = r / std::max(128., std::hypot(dx, dy));
            dot(x + dx * scale, y + dy * scale, size * r, colour);
        };
        point(mapped, 0.19, mint);
        point(raw, 0.10, paper);
    }
};

std::string sign_for(unsigned pace) { return !pace ? "Max" : pace < 100 ? std::to_string(pace) + "%" : std::to_string(pace / 100) + "x"; }

// About: a letter is half as wide as it is high. The painter makes letters smaller where the room is short, but not below three quarters.
bool fits(std::string_view words, double room, double font) { return static_cast<double>(words.size()) * font * .5 * .75 < room; }

} // namespace

// All sizes are parts of the window's height, or of less in a narrow one.
renderer::Overlay Menu::draw(unsigned width, unsigned height)
{
    Canvas c;
    if (!width || !height) return {};
    const double h = std::min<double>(height, width * .86), scale = values.text_size / 100.;
    if (!opened_) {
        const bool speaks = !notice_.empty() && now_ < notice_until_;
        if (!speaks && pace() == 100) return {};
        const double size = speaks ? scale : std::min(1.5, scale), w = std::min(width * .94, (speaks ? 1.25 : .17) * h * size), letters = .038 * h * size;
        const bool twice = speaks && static_cast<double>(notice_.size()) * letters * .5 > w - .06*h; // two lines
        const double high = (twice ? .115 : .072) * h * size;
        c.fill(width - w - .03*h, .03*h, w, high, 0x0a172bea, .024*h);
        c.say(speaks ? notice_ : sign_for(pace()), width - w, .03*h, w - .06*h, high, letters, gold, Align::middle, speaks);
        return std::move(c.image);
    }
    hits_.clear();
    const auto list = rows();
    // What the player wants to see is the picture: then there is only the chosen line at the lower edge, without a title, and nothing makes the rest darker.
    const bool alone = alone_ && list[selected_].needs_picture();
    const bool sticks = page_ == Page::controls || page_ == Page::buttons, bindings = page_ == Page::buttons || page_ == Page::keys;
    const double w = std::min(width * .94, h * (1.07 + .5*(scale - 1)));
    const double x = (width - w) / 2, inset = .039*h, left = x + inset, inner = w - 2*inset;
    const double title_height = alone ? 0 : .102*h, foot = h * (.072 + .016*(scale - 1));
    const bool long_help = page_ == Page::mods || page_ == Page::mod_settings;
    // Keep the list still under the mouse when the next mod has no note about a disc.
    const bool two = page_ == Page::mods && std::ranges::any_of(list, [](const Row& row) { return !row.disc_note.empty(); });
    const double help = h * (two ? .272 + .10*(scale - 1) : .118 + (long_help ? .09 : .065)*(scale - 1)), pitch = h * .078 * scale;
    const double space = h * std::min(.97, .88 + .06*(scale - 1)) - title_height - foot - help - .033*h;
    const auto visible = alone ? 1 : std::clamp<std::size_t>(static_cast<std::size_t>(space / pitch), 1, list.size());
    if (!alone) {
        // The list moves only as far as it has to, and never under a mouse that lies still. The line below a heading brings it along.
        const auto lowest = selected_ + 1 - std::min(visible, selected_ + 1), heading = selected_ && list[selected_ - 1].task == Task::heading ? selected_ - 1 : selected_;
        first_ = std::min(std::clamp(first_, lowest, std::max(lowest, heading)), list.size() - visible);
    }
    const auto first = alone ? selected_ : first_;
    const double body = pitch * visible;
    const double total = title_height + body + foot + help + .033*h;
    const double top = !alone ? (height - total) / 2 : alone_at_ ? std::min(*alone_at_ - .012*h, height - total) : height - total - .03*h;
    const double start = top + title_height + .012*h, bottom = top + total;
    const double font = h * .039 * scale;
    const double corner = .034*h;
    plate_ = box(x, top, w, total);
    if (!alone) c.fill(0, 0, width, height, 0x07112386);
    c.fill(x, top + .009*h, w, total, 0x040a1480, corner);
    c.fill(x, top, w, total, 0x112139fa, corner);
    c.fill(x, top, w, total, 0x94c6ee43, corner, std::max(1., .0018*h));
    if (!alone) {
        // A pause mark and a quiet header, even on pages that have only one or two choices
        for (int i = 0; i != 2; ++i) c.fill(left + i*.017*h, top + .036*h, .010*h, .035*h, mint, .004*h);
        c.say(title(), left + .052*h, top, inner - .31*h, title_height, .053*h*std::min(1.35, scale), paper);
        if (sticks) {
            auto input = pad_;
            if (travel_) input.left = travel_->left, input.right = travel_->right;
            auto mapped = platform::shape(input, layout_of(live_model_), values);
            if (travel_) mapped = platform::respond(mapped, values);
            else { // Scripted reports have only raw bytes.
                mapped.left = platform::stick_response(mapped.left, values);
                mapped.right = platform::stick_response(mapped.right, values);
            }
            const auto rest = platform::dead_zone(values, live_model_);
            c.stick(left + inner - .153*h, top + .052*h, .035*h, pad_.left, mapped.left, rest);
            c.stick(left + inner - .045*h, top + .052*h, .035*h, pad_.right, mapped.right, rest);
        } else if (list.size() > 1) {
            const auto headings = std::ranges::count(list, Task::heading, &Row::task);
            const auto before = std::ranges::count(list.begin(), list.begin() + selected_, Task::heading, &Row::task);
            c.say(std::to_string(selected_ + 1 - before) + " / " + std::to_string(list.size() - headings), left + inner - .24*h, top, .24*h, title_height,
                  .032*h*std::min(1.5, scale), muted, Align::right);
        }
        c.fill(left, top + title_height, inner, std::max(1., h*.002), line);
        if (visible < list.size()) {
            const double slot = body / list.size();
            c.fill(x + w - .022*h, start, .006*h, body, line, .003*h);
            c.fill(x + w - .022*h, start + first*slot, .006*h, visible*slot, mint, .003*h);
        }
    }
    for (auto i = first; i < first + visible; ++i) {
        const auto& row = list[i];
        const bool on = selected_ == i, adjustable = row.adjustable();
        const double y = start + (i - first)*pitch, pad = .026*h, arrow = .062*h, edge = left + inner;
        if (on) c.fill(left, y + .003*h, inner, pitch - .006*h, gold, .017*h);
        const std::string value = on && listening_ ? (listening_->kind == "key" || listening_->kind == "keys" ? "Press a key..." : "Press a button...") : row.value;
        // With large letters the value stands below its name. All of a page have one middle, and a short name leaves more room beside it, for the name
        // of a controller or a card. Where the name of a button has beside it what it does, a value that is short enough leaves the room to that.
        // Mod names and choices can each need the whole width. Put the value on a second line before either side is cut short.
        const bool mod = page_ == Page::mods || page_ == Page::mod_settings;
        const bool long_row = mod && (!fits(row.label, .38*inner - pad, font) || !fits(value, .42*inner - 2*pad, font * .88));
        const bool below = (scale >= 1.8 || long_row) && !value.empty(), narrow = bindings && !below && fits(value, .36*inner - 2*arrow, font * .88);
        const double line_height = below ? pitch / 2 : pitch, low = below ? y + line_height : y;
        const double half = inner * (below ? .5 : narrow ? .18 : row.label.size() < 14 ? .31 : .21), middle = edge - inner * (below ? .5 : narrow ? .18 : .31);
        if (row.task == Task::heading) {
            const double size = font * (below ? .62 : .72);
            c.say(row.label, left + pad, y, (value.empty() ? inner : inner / 2) - pad, pitch, size, muted);
            if (value.empty()) continue;
            c.say(value, below ? left + inner / 2 : middle - half, y, below ? inner / 2 - pad : 2*half, pitch, size, muted, below ? Align::right : Align::middle);
            continue;
        }
        const double label_ends = below || value.empty() ? edge - arrow : middle - half, letters = font * (below ? .80 : 1);
        const std::string label = row.label + " · " + std::string(row.does);
        const bool tells = !row.does.empty() && fits(label, label_ends - left - pad, letters * .92);
        const bool wrap_label = mod && !fits(row.label, label_ends - left - pad, letters);
        c.say(tells ? label : row.label, left + pad, y, label_ends - left - pad, line_height, letters * (wrap_label ? .82 : tells ? .92 : 1),
              on ? night : paper, Align::left, wrap_label);
        if (row.task == Task::visit) c.say("›", edge - arrow, y, arrow, pitch, font * 1.14, on ? night : mint, Align::middle);
        for (const int side : {-1, 1}) {
            if (!adjustable) break;
            const double at = side < 0 ? middle - half : middle + half - arrow;
            if (on && !listening_) c.say(side < 0 ? "‹" : "›", at, low, arrow, line_height, font, night, Align::middle);
            hits_.push_back({box(at, low, arrow, line_height), i, side});
        }
        const double margin = adjustable ? arrow : pad;
        const double end = adjustable ? middle + half : row.task == Task::visit ? edge - arrow : edge;
        if (!value.empty()) {
            const double room = end - (middle - half) - 2*margin;
            const bool wrap = mod && !fits(value, room, font * .74);
            // The screen rate and card name can need two lines. Keep the arrows still as the value changes.
            const bool wrap_picture = page_ == Page::picture && !fits(value, room, font);
            c.say(value, middle - half + margin, low, room, line_height, font * (wrap ? .65 : below ? .74 : .88), on ? night : mint,
                  adjustable ? Align::middle : Align::right, wrap || wrap_picture);
        }
        hits_.push_back({box(left, y, inner, pitch), i, 0});
    }

    const auto& row = list[selected_];
    const auto key = [this](std::uint32_t button, const char* name) { return with_controller_ ? printed(button, live_model_) : std::string(name); };
    const bool one = row.word && row.word->kind == "key", for_key = row.waits_for_press() && row.word->kind != "buttons";
    std::string sentence = answer_.empty() ? row.sentence : answer_, hint, other = key(button::circle, "Esc") + (page_ == Page::home ? "   Go on" : "   Back");
    if (listening_) {
        sentence = std::string(add_ ? "Press one more " : "Press the ") + (for_key ? "key" : "button") + " for: " + row.label;
        hint = "Waits for " + std::to_string(static_cast<int>(std::ceil(std::max(0., listens_until_ - now_)))) + " s";
        // Whoever holds a controller has no Esc, and any of its buttons would be the answer.
        other = for_key ? key(button::circle, "Esc") + "   Cancel" : with_controller_ ? "Wait: stays as it was" : "Esc   Cancel";
    } else if (row.waits_for_press()) {
        hint = key(button::cross, "Enter") + "   Change" + (row.word->required ? "" : "      ‹   Clear") + (one ? "" : "      ›   Add");
    } else if (row.adjustable()) {
        hint = "‹   Change   ›";
        if (row.word && row.word->name == "button") hint += "      " + key(button::cross, "Enter") + "   Press one";
    } else if (row.task != Task::none) hint = key(button::cross, "Enter") + "   Select";
    const double y = start + body + .012*h, room = row.disc_note.empty() ? help : help / 2;
    double letters = h*.031*(long_help ? std::min(scale, 2.) : scale);
    // In a narrow window, leave room for the restart or resume note on the last line.
    if (page_ == Page::picture) letters = std::min(letters, .076*inner);
    c.say(sentence, left + .012*h, y, inner - .024*h, room - .012*h, letters, answer_.empty() || listening_ ? paper : gold, Align::left, true);
    if (!row.disc_note.empty()) c.say(row.disc_note, left + .012*h, y + room, inner - .024*h, room - .012*h, letters, muted, Align::left, true);
    const double base = bottom - foot, small = h * .028 * std::min(scale, 1.8);
    c.fill(left, base, inner, std::max(1., h*.002), line);
    c.say(hint, left, base, inner*.66, foot, small, mint);
    c.say(other, left + inner*.67, base, inner*.33, foot, small, muted, Align::right);
    hits_.push_back({box(left + inner*.67, base, inner*.33, foot), list.size(), 0});
    return std::move(c.image);
}

} // namespace ae3
