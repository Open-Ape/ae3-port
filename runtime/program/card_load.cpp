#include "card_load.h"

#include "d3d11.h" // renderer/d3d11

#include <d3d11_1.h>
#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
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

double CardLoad::field_ends(ID3D11Device *device)
{
    Parts &p = *parts_;
    if (device->GetDeviceRemovedReason() != S_OK) // the lists do nothing then, and nobody else would notice before the next picture
        throw renderer::DeviceLost("it is not there any more");
    p.begin(device);
    if (!p.open)
        return -1;
    work_ends(); // this is said in the middle of a piece
    p.context->End(p.fields[p.now].whole.Get());
    p.context->Flush();
    p.fields[p.now].asked = true;
    p.open = false;
    p.now = (p.now + 1) % p.fields.size();
    Parts::Field &oldest = p.fields[p.now];
    if (!std::exchange(oldest.asked, false))
        return -1;
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
    p.answer(device, oldest.whole.Get(), clock);
    UINT64 sum = 0;
    for (std::size_t i = 0; i + 1 < oldest.used; i += 2) {
        UINT64 begin = 0, end = 0;
        p.answer(device, oldest.times[i].Get(), begin);
        p.answer(device, oldest.times[i + 1].Get(), end);
        sum += end > begin ? end - begin : 0;
    }
    return clock.Disjoint || !clock.Frequency ? -1 : static_cast<double>(sum) / static_cast<double>(clock.Frequency);
}

void CardLoad::forget()
{
    parts_->fields = {};
    parts_->open = false;
    parts_->context.Reset();
}

void Fineness::new_card(bool is_weak)
{
    *this = {};
    weak_ = is_weak;
    if (is_weak)
        most_ = 1;
}

void Fineness::field(const Field &field)
{
    const auto [seconds, scale, wanted, draws, late] = field;
    constexpr double too_long = 0.012, good = 0.009; // seconds
    constexpr unsigned second = 60, patience = 3, proof = 20;
    constexpr unsigned most_late = 4, too_often = 9; // late fields: so many count in one second, and so many are too many, if one in each second is forgiven
    constexpr unsigned draws_of_a_scene = 60; // the stages have a hundred and more, a film has a handful in every second field: only a scene shows what the card can do
    constexpr unsigned still = 5; // empty fields in a row: something is loaded, and the screen is black or stays as it is
    constexpr int after_a_change = 30; // fields in which the pictures of the game go to the card once more
    if (scale > most_) // the coarser picture comes with the next one that is shown. Until then this one is not judged again
        return;
    if (scale != std::exchange(scale_, scale)) {
        begin_second();
        prove_again();
        slow_ = trouble_ = 0;
        skip_ = after_a_change;
    }
    // What the card has to do grows with the number of points at most. So this is too much for a finer picture, and too little for a coarser one.
    const auto with = [scale](unsigned other, double time) { return time * other * other / (static_cast<double>(scale) * scale); };
    const auto finest_with = [&](double time) {
        unsigned finer = std::min(wanted, ceiling_);
        while (finer > scale && with(finer, time) >= good)
            finer--;
        return finer;
    };
    const auto mean_of_scenes = [this] { return scenes_ ? scene_sum_ / scenes_ : 0; };
    empty_ = draws ? 0 : empty_ + 1;
    if (proofs_ >= proof && empty_ >= still && scale == most_ && scene_late_ <= 1) // the second that is not over yet has its say as well
        most_ = std::max(most_, finest_with(std::max(hardest_, mean_of_scenes())));
    if (seconds < 0 || (skip_ > 0 && skip_-- > 0))
        return;
    sum_ += seconds;
    late_ += late;
    if (draws >= draws_of_a_scene)
        scenes_++, scene_sum_ += seconds, scene_late_ += late;
    if (++fields_ < second)
        return;
    const double mean = sum_ / fields_, scene = mean_of_scenes();
    const unsigned late_now = late_, scenes = scenes_, scene_late = scene_late_;
    begin_second();
    trouble_ = std::min(trouble_ + std::min(late_now, most_late), too_often + 1);
    trouble_ -= trouble_ > 0;
    const bool too_much = mean > too_long, too_late = weak_ && trouble_ >= too_often;
    slow_ = too_much ? slow_ + 1 : 0;
    if (too_much || too_late) {
        prove_again();
        const bool too_fine = slow_ >= patience || mean > 2 * too_long; // a card that saves energy needs a moment to wake up
        if (scale > 1 && (too_fine || too_late)) {
            most_ = scale - 1;
            while (most_ > 1 && with(most_, mean) > good)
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
    if (!scenes) // says nothing
        return;
    hardest_ = std::max(hardest_, scene);
    if (scene_late > 1 || scale != most_ || finest_with(hardest_) <= scale)
        return prove_again();
    // A part of a second can show that a finer picture would be too much, but not that it would do. And a screen that is a little slower than the television
    // leaves one picture out every few seconds.
    proofs_ += scenes >= second * 3 / 4 && !scene_late;
}

} // namespace ae3
