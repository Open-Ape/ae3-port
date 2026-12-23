#include "player.h"

#include <windows.h>

#include <cstdio>
#include <iterator>
#include <stdexcept>
#include <utility>

using namespace renderer;
using Microsoft::WRL::ComPtr;

// The card's own time for a picture, without waiting for it: the newest answer is some pictures old.
class Player::CardClock {
public:
    explicit CardClock(ID3D11Device* device) {
        const D3D11_QUERY_DESC span{D3D11_QUERY_TIMESTAMP_DISJOINT, 0}, stamp{D3D11_QUERY_TIMESTAMP, 0};
        for (auto& q : queries_)
            if (FAILED(device->CreateQuery(&span, &q.span)) || FAILED(device->CreateQuery(&stamp, &q.first)) || FAILED(device->CreateQuery(&stamp, &q.last)))
                throw std::runtime_error("no queries for the time of the card");
        device->GetImmediateContext(&context_);
    }
    void start() {
        auto& q = queries_[next_];
        if (q.waiting || running_) return; // no answer yet: this picture is not measured
        context_->Begin(q.span.Get()), context_->End(q.first.Get());
        running_ = true;
    }
    void stop() {
        if (running_) {
            auto& q = queries_[next_];
            context_->End(q.last.Get()), context_->End(q.span.Get());
            q.waiting = true, running_ = false, next_ = (next_ + 1) % queries_.size();
        }
        for (auto& q : queries_) {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT span{};
            UINT64 first = 0, last = 0;
            const auto ready = [&](ID3D11Query* query, void* data, UINT size) {
                return context_->GetData(query, data, size, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK;
            };
            if (!q.waiting || !ready(q.span.Get(), &span, sizeof span) || !ready(q.first.Get(), &first, sizeof first) || !ready(q.last.Get(), &last, sizeof last)) continue;
            q.waiting = false;
            if (!span.Disjoint) milliseconds = static_cast<double>(last - first) * 1000 / static_cast<double>(span.Frequency);
        }
    }
    double milliseconds = 0;

private:
    struct Queries {
        ComPtr<ID3D11Query> span, first, last;
        bool waiting = false;
    };
    std::array<Queries, 4> queries_;
    ComPtr<ID3D11DeviceContext> context_;
    std::size_t next_ = 0;
    bool running_ = false;
};

Player::Player(Source& source, MakeDevice make, const Window::Options& options)
    : source_(source), make_(std::move(make)), window_(options), name_(options.title) {
    source_.start(memory_);
    make_device();
    window_.events.key = [this](unsigned k, bool repeated) { guarded([&] { key(k, repeated); }); };
    window_.events.draw = [this](bool needed) {
        guarded([&] {
            if (!paused_ && presenter_) {
                const auto due = pacer_.due(Presenter::now(), presenter_->refresh());
                play(due);
                needed |= due != 0;
            }
            if (needed) show(true);
        });
    };
    window_.events.screens_changed = [this] { if (presenter_) presenter_->screens_changed(); };
}
Player::~Player() { window_.events = {}; }

void Player::make_device() {
    if (direct_) palettes_ = direct_->palettes();
    clock_.reset(), direct_.reset(), presenter_.reset();
    // While a driver is replaced there is no card for some seconds.
    for (int attempt = 0;; ++attempt) {
        try {
            const auto device = make_();
            presenter_ = std::make_unique<Presenter>(window_, device);
            clock_ = std::make_unique<CardClock>(device.Get());
            card_ = name_of(device.Get());
            make_backend();
            return;
        } catch (const std::exception&) {
            clock_.reset(), direct_.reset(), presenter_.reset();
            if (!pictures_ || attempt == 20) throw; // at the start there is nothing to wait for
            Sleep(500);
        }
    }
}

void Player::make_backend() {
    direct_ = std::make_unique<Direct3D11>(presenter_->device(), memory_, factor_);
    direct_->set_palettes(palettes_);
}

void Player::guarded(const std::function<void()>& work) {
    // Windows can send messages while a call of ours waits.
    if (busy_) {
        redraw_ = true;
        return;
    }
    struct Busy {
        bool& on;
        explicit Busy(bool& b) : on(b) { on = true; }
        ~Busy() { on = false; }
    } busy(busy_);
    try {
        work();
    } catch (const DeviceLost&) {
        make_device(); // the same memory: the next field draws what only the card had, and until then the old picture stays
        redraw_ = repeat_ = paused_;
    }
}

bool Player::turn() {
    if (!window_.pump()) return false;
    if (paused_ && !redraw_) {
        window_.wait(200);
        guarded([this] { presenter_->check_device(); });
        return true;
    }
    guarded([this] {
        if (!paused_) {
            const auto due = pacer_.due(presenter_->wait_for_refresh(), presenter_->refresh());
            play(due);
            if (!due && !redraw_) return;
        }
        if (std::exchange(repeat_, false)) repeat();
        show(false);
    });
    return true;
}

void Player::key(unsigned key, bool repeated) {
    if (key == VK_RIGHT) return step(false);
    if (repeated) return; // a step back plays everything before it, too much for a key that is held
    if (key == VK_LEFT) return step(true);
    if (key == VK_ESCAPE) return window_.close();
    if (key == VK_SPACE) {
        paused_ = !paused_, redraw_ = true;
        if (!paused_ && std::exchange(ended_, false)) start();
        pacer_.restart();
        return;
    }
    const unsigned number = key >= VK_NUMPAD1 && key <= VK_NUMPAD8 ? key - VK_NUMPAD0 : key - '0';
    if (number < 1 || number > Direct3D11::highest_scale || number == factor_) return;
    factor_ = number, redraw_ = true; // first, so that it also holds if the device turns out to be lost
    direct_->write_back();
    palettes_ = direct_->palettes();
    make_backend();
    if (paused_) repeat(); // the memory only has the game's resolution
}

// Draws the present picture once more, if it does not take too long. Otherwise the next step makes it good.
void Player::repeat() {
    const bool ended = ended_;
    if (source_.position() <= 32) go_to(source_.position());
    ended_ = ended;
}

void Player::start() {
    source_.start(memory_);
    direct_->forget();
    direct_->set_palettes({});
}

void Player::play(unsigned fields) {
    if (!fields) return;
    const double began = Presenter::now();
    clock_->start(); // show() stops it
    for (unsigned i = 0; i < fields; ++i) {
        const auto display = source_.next(*direct_);
        if (!display) {
            paused_ = ended_ = redraw_ = true;
            break;
        }
        display_ = display, ++fields_;
    }
    processor_ = (Presenter::now() - began) * 1000;
}

void Player::step(bool back) {
    paused_ = redraw_ = true;
    if (back) {
        if (source_.position() > 1) go_to(source_.position() - 1);
        return;
    }
    if (const auto display = source_.step(*direct_)) display_ = display, ++fields_;
    else ended_ = true;
}

void Player::go_to(std::size_t position) { // there is only a way forward, so from the start
    start();
    ended_ = false;
    while (source_.position() < position) {
        const auto display = source_.step(*direct_);
        if (!display) break;
        display_ = display;
    }
}

void Player::show(bool at_once) {
    redraw_ = false;
    if (!window_.minimized()) {
        const auto surface = presenter_->begin();
        const double began = Presenter::now(); // the waiting is over
        if (display_) direct_->show(*display_, surface.view, surface.picture);
        clock_->stop();
        processor_ += (Presenter::now() - began) * 1000;
        if (finished) finished(surface);
        presenter_->present(at_once);
        ++pictures_;
        if (!std::exchange(shown_, true)) window_.show();
    } else clock_->stop();
    tell();
}

void Player::tell() {
    // Changing the title costs more than a picture, so twice a second, and at once only when nothing follows.
    const double now = Presenter::now();
    if (!paused_ && now - told_ < 0.5) return;
    told_ = now;
    wchar_t text[256];
    std::swprintf(text, std::size(text), L"%ls - factor %u - %hs - processor %.1f ms, card %.1f ms - %ls %zu", name_.c_str(), factor_, card_.c_str(),
                  processor_, clock_->milliseconds, ended_ ? L"end," : paused_ ? L"paused," : L"step", source_.position());
    if (title_ != text) window_.set_title(title_ = text);
}
