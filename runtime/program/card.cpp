#include "card.h"
#include "screen_parts.h"

#include "log.h"
#include "oddities.h"
#include "replacements.h"

#include <algorithm>
#include <utility>

namespace ae3 {
namespace {

constexpr std::uint32_t columns = 512; // of the game's picture
constexpr std::uint32_t lines(const Screen::Options &options) { return options.pal ? 512 : 448; }

} // namespace

void Screen::Card::paint(const renderer::Overlay &overlay, ID3D11RenderTargetView *to)
{
    if (overlay.empty() || !p.both.paints) return;
    try {
        if (!ink) ink.emplace(presenter->device());
        ink->draw(overlay, to);
    } catch (const renderer::DeviceLost &) {
        throw;
    } catch (const std::exception &problem) {
        presenter->check_device(); // perhaps it is only gone
        tell("Nothing can be drawn over the picture, so the menu does not open: %s", problem.what());
        p.both.paints = false;
        ink.reset();
    }
}

void Screen::Card::leave_card() // and everything on it. As long as anybody has hold of a lost one, the window gets no other
{
    p.drawing.to = nullptr;
    load.forget();
    p.extra.test_load.reset();
    ink.reset();
    backend.reset();
    if (p.options.replacements)
        p.options.replacements->let_go();
    const std::lock_guard hold(p.both.lock);
    presenter.reset();
}

// Also after a loss of the device. While a driver is replaced there is no card for some seconds.
void Screen::Card::make_device(bool again)
{
    if (backend)
        palettes = backend->palettes(), download = backend->finish_download();
    leave_card();
    for (int attempt = 0;; attempt++) {
        try {
            const auto device = renderer::make_best_device(again && attempt < 20, p.options.card);
            auto made = std::make_shared<Output>(p.window.window(), device);
            {
                const std::lock_guard hold(p.both.lock);
                presenter = std::move(made);
            }
            name = renderer::name_of(device.Get());
            card_number = renderer::card_of(device.Get());
            had_card |= card_number != 0;
            looks_for_better = again && had_card;
            fineness.new_card(again || !card_number || renderer::is_integrated(device.Get())); // a card that was lost may have had too much to do
            card_now = 1;
            looked = renderer::Presenter::now();
            scale = 0;
            fit_scale();
            p.both.new_device = p.both.paints = true;
            p.extra.extra_failed = p.extra.no_room;
            p.extra.failures = 0;
            tell("The graphics card: %s, %u times the game's resolution", name.c_str(), scale);
            const auto there = renderer::names_of_cards();
            if (!again) p.game.menu.cards = there; // before field() may run
            for (const std::string &other : there)
                if (there.size() > 1 || other != name)
                    tell("  There is: %s", other.c_str());
            if (!there.empty() && p.options.card != renderer::processor && !renderer::is_card(there[renderer::choose_card(there, p.options.card)], p.options.card))
                tell("No card has \"%s\" in its name, so the fastest one draws", p.options.card.c_str());
            return;
        } catch (const std::exception &) {
            leave_card();
            if (!again || attempt == 24)
                throw;
            Sleep(500);
        }
    }
}

// At least one point for each pixel of the window. Finer than that would only cost time.
void Screen::Card::fit_scale()
{
    unsigned wanted = requested;
    if (!wanted) {
        const auto place = renderer::television(p.window.window().width(), p.window.window().height(), drawn_form);
        const std::uint32_t down = lines(p.options);
        wanted = std::clamp(std::max((place.height + down - 1) / down, (place.width + columns - 1) / columns), 1u, renderer::Direct3D11::highest_scale);
        this->wanted = wanted;
        wanted = std::min(wanted, fineness.most());
    }
    if (looks_for_better && !card_number) // the processor draws for a moment, and that is slow enough
        wanted = 1;
    wanted = std::min(wanted, most_scale);
    if (wanted == scale)
        return;
    const bool resizing = backend != nullptr;
    if (resizing) {
        if (wanted < scale) p.extra.extra_failed = p.extra.no_room = false;
        backend->write_back();
        palettes = backend->palettes();
        download = backend->finish_download();
        p.drawing.to = nullptr; // if the next line fails, there is none
        backend.reset();
        scale = 0;
    }
    backend = std::make_unique<renderer::Direct3D11>(presenter->device(), memory, wanted, false, p.options.replacements);
    backend->set_palettes(palettes);
    backend->set_slanted(slanted ? finest_ground : 0, farther);
    if (!download.empty())
        backend->set_download(std::exchange(download, {}));
    p.drawing.to = backend.get();
    scale = wanted;
    if (resizing)
        tell("The picture is drawn with %u times the game's resolution now", wanted);
}

void Screen::Card::check()
{
    // While a driver was replaced, another card or the processor may have taken over. The game goes back to the best one as soon as that is there.
    if (constexpr double between = 5; looks_for_better && renderer::Presenter::now() - looked > between) {
        looked = renderer::Presenter::now();
        const std::uint64_t best = renderer::best_card(p.options.card);
        if (best && best != card_number && returns++ < 10)
            throw renderer::DeviceLost("a better one is there again");
        looks_for_better = !best;
    }
    if (p.both.loses.exchange(false))
        throw renderer::DeviceLost("as the test wants it");
    if (p.both.full.exchange(false))
        throw renderer::NoRoom("as the test wants it");
}

void Screen::Card::begin_again()
{
    p.both.looks_for_card = true;
    make_device(true);
    p.both.looks_for_card = false;
}

void Screen::Card::recover(const std::exception &problem)
{
    // Direct3D refuses something, although the card is there. A device made anew forgets what was wrong with the old one, and where there is no room a smaller
    // picture needs less. If neither helps for a quarter of a minute, the game ends with what Direct3D has said.
    constexpr unsigned tries = 30, at_once = 8;
    const double now = renderer::Presenter::now();
    if (now - std::exchange(trouble, now) > 10)
        troubles = 0;
    if (oddities.strict() || ++troubles > tries)
        throw;
    if (dynamic_cast<const renderer::NoRoom *>(&problem)) { // the pictures in between go first, then pictures of mods: without some of them it is still the game, and as sharp as before
        const bool copies = backend && backend->replay();
        p.extra.no_room |= copies;
        const bool less = copies || (p.options.replacements && p.options.replacements->give_way());
        if (!less && scale > 1)
            most_scale = scale - 1;
    }
    tell("The picture could not be drawn: %s. Once more from the beginning", problem.what());
    if (troubles > at_once) {
        p.both.looks_for_card = true; // no time that counts
        Sleep(500);
    }
    begin_again();
}

} // namespace ae3
