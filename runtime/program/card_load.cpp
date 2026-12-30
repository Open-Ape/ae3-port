#include "card_load.h"
#include "drawing_cost.h"

#include "d3d11.h" // renderer/d3d11

#include <d3d11_1.h>
#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace ae3 {

using Microsoft::WRL::ComPtr;

struct CardLoad::Parts {
    struct Field {
        ComPtr<ID3D11Query> whole; // says whether the clock was steady, and is there when everything before it is done
        std::vector<ComPtr<ID3D11Query>> times; // begin and end of each piece
        std::size_t used = 0;
        bool asked = false;
        DrawnField about;
    };
    std::array<Field, most_on_their_way + 1> fields;
    std::size_t now = 0;
    bool open = false; // the question about the present field is asked
    ComPtr<ID3D11DeviceContext> context;
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);

    ~Parts()
    {
        if (timer)
            CloseHandle(timer);
    }
    void rest() // half a millisecond
    {
        LARGE_INTEGER time;
        time.QuadPart = -5000;
        if (timer && SetWaitableTimer(timer, &time, 0, nullptr, nullptr, FALSE))
            WaitForSingleObject(timer, 20);
        else
            Sleep(1);
    }
    void begin(ID3D11Device *device)
    {
        if (open)
            return;
        if (!context)
            device->GetImmediateContext(&context);
        Field &f = fields[now];
        const D3D11_QUERY_DESC form{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        if (!f.whole && FAILED(device->CreateQuery(&form, &f.whole)))
            return;
        f.used = 0;
        context->Begin(f.whole.Get());
        open = true;
    }
    void mark(ID3D11Device *device)
    {
        Field &f = fields[now];
        if (f.used == f.times.size()) {
            const D3D11_QUERY_DESC form{D3D11_QUERY_TIMESTAMP, 0};
            ComPtr<ID3D11Query> time;
            if (FAILED(device->CreateQuery(&form, &time)))
                return;
            f.times.push_back(std::move(time));
        }
        context->End(f.times[f.used++].Get());
    }
    // Until the card has answered
    template <class T> void answer(ID3D11Device *device, ID3D11Query *query, T &to)
    {
        HRESULT result;
        while ((result = context->GetData(query, &to, sizeof to, 0)) == S_FALSE) {
            if (device->GetDeviceRemovedReason() != S_OK)
                break;
            rest();
        }
        if (result != S_OK)
            throw renderer::DeviceLost("it does not finish its work");
    }
};

CardLoad::CardLoad() : parts_(std::make_unique<Parts>()) {}
CardLoad::~CardLoad() = default;

void CardLoad::work_begins(ID3D11Device *device)
{
    parts_->begin(device);
    if (parts_->open)
        parts_->mark(device);
}

void CardLoad::work_ends()
{
    Parts &p = *parts_;
    if (!p.open || !(p.fields[p.now].used & 1)) // a new device in the middle of it
        return;
    ComPtr<ID3D11Device> device;
    p.context->GetDevice(&device);
    p.mark(device.Get());
}

void CardLoad::no_more_work()
{
    if (parts_->open)
        parts_->context->Flush();
}

DrawnField CardLoad::field_ends(ID3D11Device *device, const DrawnField &field)
{
    Parts &p = *parts_;
    if (device->GetDeviceRemovedReason() != S_OK) // the lists do nothing then, and nobody else would notice before the next picture
        throw renderer::DeviceLost("it is not there any more");
    p.begin(device);
    if (!p.open)
        return {};
    work_ends(); // this is said in the middle of a piece
    p.context->End(p.fields[p.now].whole.Get());
    p.context->Flush();
    p.fields[p.now].asked = true;
    p.fields[p.now].about = field;
    p.open = false;
    p.now = (p.now + 1) % p.fields.size();
    Parts::Field &oldest = p.fields[p.now];
    if (!std::exchange(oldest.asked, false))
        return {};
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
    renderer::DrawingStep timing(renderer::DrawingCost::idle);
    p.answer(device, oldest.whole.Get(), clock);
    UINT64 sum = 0;
    for (std::size_t i = 0; i + 1 < oldest.used; i += 2) {
        UINT64 begin = 0, end = 0;
        p.answer(device, oldest.times[i].Get(), begin);
        p.answer(device, oldest.times[i + 1].Get(), end);
        sum += end > begin ? end - begin : 0;
    }
    oldest.about.seconds = clock.Disjoint || !clock.Frequency ? -1 : static_cast<double>(sum) / static_cast<double>(clock.Frequency);
    return oldest.about;
}

void CardLoad::forget()
{
    parts_->fields = {};
    parts_->open = false;
    parts_->context.Reset();
}

constexpr double usual_field = 1001.0 / 60000; // seconds

Fineness::Fineness(double field) : too_long_(0.012 * (field / usual_field)), good_(0.009 * (field / usual_field)), second_(static_cast<unsigned>(std::lround(1 / field))) {}

void Fineness::new_card(bool is_weak)
{
    Fineness fresh;
    fresh.too_long_ = too_long_, fresh.good_ = good_, fresh.part_ = part_, fresh.second_ = second_;
    *this = fresh;
    weak_ = is_weak;
    if (is_weak)
        most_ = 1;
}

namespace {
constexpr unsigned proof = 20; // seconds
} // namespace

unsigned Fineness::finest_with(double time) const
{
    unsigned finer = std::min(wanted_, ceiling_);
    while (finer > scale_ && with(finer, time) >= good_ * share(finer))
        finer--;
    return finer;
}

void Fineness::ends(unsigned draws, unsigned wanted, bool seen)
{
    constexpr unsigned still = 5; // empty fields in a row: something is loaded, and the screen is black or stays as it is
    static_assert(still > CardLoad::most_on_their_way); // and the card has finished all that was drawn before them
    wanted_ = wanted;
    empty_ = draws ? 0 : empty_ + 1;
    if (seen && proofs_ >= proof && empty_ >= still && scene_late_ <= 1) // the second that is not over yet has its say as well
        most_ = std::max(most_, finest_with(std::max(hardest_, mean_of_scenes())));
}

void Fineness::done(const DrawnField &field)
{
    const auto [seconds, scale, draws, late, seen] = field;
    constexpr unsigned patience = 3; // seconds
    constexpr unsigned most_late = 4, too_often = 9; // late fields: so many count in one second, and so many are too many, if one in each second is forgiven
    constexpr unsigned draws_of_a_scene = 60; // the stages have a hundred and more, a film has a handful in every second field: only a scene shows what the card can do
    constexpr unsigned after_a_change = 30; // fields in which the pictures of the game go to the card once more
    if (!scale || !seen || scale > most_) // no answer yet, or the coarser picture comes with the next one that is shown. Until then this one is not judged again
        return;
    if (scale != std::exchange(scale_, scale)) {
        begin_second();
        prove_again();
        slow_ = trouble_ = 0;
        skip_ = after_a_change;
    }
    if (skip_ > 0) {
        skip_--;
        return;
    }
    const bool of_a_scene = draws >= draws_of_a_scene;
    late_ += late;
    scene_late_ += of_a_scene && late;
    if (seconds < 0) // the card could not tell the time of this one. The player has missed it all the same
        return;
    sum_ += seconds;
    if (of_a_scene)
        scenes_++, scene_sum_ += seconds;
    if (++fields_ < second_)
        return;
    const double mean = sum_ / fields_, scene = mean_of_scenes();
    const unsigned late_now = late_, scenes = scenes_, scene_late = scene_late_;
    begin_second();
    trouble_ = std::min(trouble_ + std::min(late_now, most_late), too_often + 1);
    trouble_ -= trouble_ > 0;
    const bool too_much = mean > too_long_ * share(scale_), too_late = weak_ && trouble_ >= too_often;
    slow_ = too_much ? slow_ + 1 : 0;
    if (too_much || too_late) {
        prove_again();
        const bool too_fine = slow_ >= patience || mean > 2 * too_long_ * share(scale_); // a card that saves energy needs a moment to wake up
        if (scale > 1 && (too_fine || too_late)) {
            most_ = scale - 1;
            while (most_ > 1 && with(most_, mean) > good_ * share(most_))
                most_--;
            if (too_fine)
                ceiling_ = most_;
            else
                pause_ = std::exchange(next_pause_, 2 * next_pause_);
        }
        return;
    }
    if (pause_ > 0) {
        pause_--;
        return;
    }
    if (!scenes) { // the card says nothing about one, but the player can have missed some of it
        if (scene_late > 1)
            prove_again();
        return;
    }
    hardest_ = std::max(hardest_, scene);
    if (scene_late > 1 || scale != most_ || finest_with(hardest_) <= scale)
        return prove_again();
    // A part of a second can show that a finer picture would be too much, but not that it would do. And a screen that is a little slower than the television
    // leaves one picture out every few seconds.
    proofs_ += scenes >= second_ * 3 / 4 && !scene_late;
}

} // namespace ae3
