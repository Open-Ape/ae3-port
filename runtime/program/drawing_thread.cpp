#include "drawing_thread.h"

#include <windows.h>

#include <algorithm>
#include <utility>

namespace ae3 {
namespace {

std::int64_t ticks()
{
    LARGE_INTEGER count;
    QueryPerformanceCounter(&count);
    return count.QuadPart;
}

} // namespace

void DrawingThread::Batch::clear()
{
    items.clear(), states.clear(), vertices.clear(), indices.clear(), bytes.clear(), uploads.clear(), copies.clear(), areas.clear(), palettes.clear(), works.clear();
}

DrawingThread::DrawingThread() : thread_([this] { go(); }) {}

DrawingThread::~DrawingThread()
{
    hand_over();
    {
        const std::lock_guard hold(lock_);
        ends_ = true;
    }
    news_.notify_one();
    thread_.join();
}

DrawingThread::Item &DrawingThread::add(Item::What what, std::size_t index)
{
    return now_->items.emplace_back(Item{what, {}, {}, static_cast<std::uint32_t>(index), 0, 0, 0, 0});
}

void DrawingThread::hand_over()
{
    if (now_->items.empty())
        return;
    {
        const std::lock_guard hold(lock_);
        waiting_.push_back(std::move(now_));
        if (free_.empty()) {
            now_ = std::make_unique<Batch>();
        } else {
            now_ = std::move(free_.front());
            free_.pop_front();
        }
    }
    news_.notify_one();
}

// Waking a thread costs some millionths of a second, and a full batch waits for nothing.
void DrawingThread::hand_over_if_worth_it()
{
    constexpr std::size_t enough = 64, full = 1024; // draws
    if (now_->items.size() >= full || (now_->items.size() >= enough && idle_.load(std::memory_order_relaxed)))
        hand_over();
    look_for_failure();
}

void DrawingThread::look_for_failure()
{
    if (!failed_.load(std::memory_order_acquire))
        return;
    std::exception_ptr failure;
    {
        const std::lock_guard hold(lock_);
        failure = std::exchange(failure_, nullptr);
        failed_ = false;
    }
    if (!failure)
        return;
    try {
        std::rethrow_exception(failure);
    } catch (const std::exception &problem) { // this comes out of some call that has nothing to do with it
        throw renderer::CannotDraw(problem.what());
    }
}

std::size_t DrawingThread::later(std::function<void()> work)
{
    now_->works.push_back(std::move(work));
    add(Item::What::work, now_->works.size() - 1);
    hand_over();
    return ++works_asked_;
}

void DrawingThread::wait_for(std::size_t work)
{
    {
        std::unique_lock hold(lock_);
        done_.wait(hold, [&] { return works_done_ >= work; });
    }
    look_for_failure();
}

void DrawingThread::run(std::function<void()> work)
{
    wait_for(later(std::move(work)));
}

void DrawingThread::draw(const renderer::Draw &d)
{
    Batch &b = *now_;
    if (b.states.empty() || !(b.states.back() == d.state))
        b.states.push_back(d.state);
    Item &i = add(Item::What::draw, b.states.size() - 1);
    i.kind = d.kind;
    i.path = d.path;
    i.first = static_cast<std::uint32_t>(b.vertices.size());
    i.count = static_cast<std::uint32_t>(d.vertices.size());
    i.first_index = static_cast<std::uint32_t>(b.indices.size());
    i.index_count = static_cast<std::uint32_t>(d.indices.size());
    b.vertices.insert(b.vertices.end(), d.vertices.begin(), d.vertices.end());
    b.indices.insert(b.indices.end(), d.indices.begin(), d.indices.end());
    hand_over_if_worth_it();
}

void DrawingThread::upload(const renderer::Upload &u)
{
    Batch &b = *now_;
    b.uploads.push_back({u.to, u.first, u.count});
    Item &i = add(Item::What::upload, b.uploads.size() - 1);
    i.first = static_cast<std::uint32_t>(b.bytes.size());
    i.count = static_cast<std::uint32_t>(u.data.size());
    b.bytes.insert(b.bytes.end(), u.data.begin(), u.data.end());
    hand_over_if_worth_it();
}

void DrawingThread::copy(const renderer::Copy &c)
{
    now_->copies.push_back(c);
    add(Item::What::copy, now_->copies.size() - 1);
    hand_over_if_worth_it();
}

std::vector<std::uint8_t> DrawingThread::download(const renderer::Area &a)
{
    std::vector<std::uint8_t> result;
    run([&] {
        if (to)
            result = to->download(a);
    });
    return result;
}

void DrawingThread::start_download(const renderer::Area &a)
{
    now_->areas.push_back(a);
    add(Item::What::start_download, now_->areas.size() - 1);
    hand_over_if_worth_it();
}

std::vector<std::uint8_t> DrawingThread::finish_download()
{
    std::vector<std::uint8_t> result;
    run([&] {
        if (to)
            result = to->finish_download();
    });
    return result;
}

void DrawingThread::load_palette(const renderer::PaletteLoad &p)
{
    now_->palettes.push_back(p);
    add(Item::What::load_palette, now_->palettes.size() - 1);
    hand_over_if_worth_it();
}

void DrawingThread::flush_textures() { add(Item::What::flush_textures, 0); }
void DrawingThread::woven_film()
{
    if (now_->items.empty() || now_->items.back().what != Item::What::woven_film) // it comes with each block of the picture
        add(Item::What::woven_film, 0);
}

void DrawingThread::carry_out(Batch &b)
{
    using What = Item::What;
    for (const Item &i : b.items) {
        if (!to && i.what != What::work)
            continue;
        try {
            switch (i.what) {
            case What::draw:
                to->draw({i.kind, i.path, b.states[i.index], std::span(b.vertices).subspan(i.first, i.count), std::span(b.indices).subspan(i.first_index, i.index_count)});
                break;
            case What::upload: {
                const Upload &u = b.uploads[i.index];
                to->upload({u.to, u.first, u.count, std::span(b.bytes).subspan(i.first, i.count)});
                break;
            }
            case What::copy: to->copy(b.copies[i.index]); break;
            case What::start_download: to->start_download(b.areas[i.index]); break;
            case What::load_palette: to->load_palette(b.palettes[i.index]); break;
            case What::flush_textures: to->flush_textures(); break;
            case What::woven_film: to->woven_film(); break;
            case What::work: b.works[i.index](); break;
            }
        } catch (...) {
            const std::lock_guard hold(lock_);
            if (!failure_)
                failure_ = std::current_exception();
            failed_ = true;
        }
        if (i.what == What::work) {
            {
                const std::lock_guard hold(lock_);
                works_done_++;
            }
            done_.notify_all();
        }
    }
}

void DrawingThread::go()
{
    bool drew = false; // since the last time that nothing was left to do
    std::unique_lock hold(lock_);
    while (true) {
        idle_ = waiting_.empty();
        news_.wait(hold, [this] { return ends_ || !waiting_.empty(); });
        if (waiting_.empty())
            return;
        idle_ = false;
        std::unique_ptr<Batch> batch = std::move(waiting_.front());
        waiting_.pop_front();
        hold.unlock();
        const std::int64_t began = ticks();
        if (around)
            around(true);
        carry_out(*batch);
        if (around)
            around(false);
        drew = drew || std::any_of(batch->items.begin(), batch->items.end(), [](const Item &i) { return i.what != Item::What::work; });
        batch->clear();
        hold.lock();
        free_.push_back(std::move(batch));
        if (drew && waiting_.empty() && rests) {
            hold.unlock();
            rests();
            drew = false;
            hold.lock();
        }
        time_ += ticks() - began;
    }
}

} // namespace ae3
