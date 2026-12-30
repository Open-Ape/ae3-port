#include "drawing_thread.h"

#include <windows.h>

#include <algorithm>
#include <iterator>
#include <system_error>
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

// Only the copied lists go to this worker. Their vector programs and packet
// reader write ordinary drawing commands. The device and all the card's state
// stay on the drawing thread, including for texture uploads and copies.
struct DrawingThread::Pass final : renderer::Backend {
    std::vector<ReplayList> lists;
    float share;
    std::unique_ptr<Batch> commands;
    std::exception_ptr error;
    bool ready = false;
    bool used = false; // drawing thread only

    Pass(const std::vector<ReplayList> &from, float at) : lists(from), share(at) {}

    void draw(const renderer::Draw &d) override { commands->draw(d); }
    void upload(const renderer::Upload &u) override { commands->upload(u); }
    void copy(const renderer::Copy &c) override
    {
        commands->copies.push_back(c);
        commands->add(Item::What::copy, commands->copies.size() - 1);
    }
    void load_palette(const renderer::PaletteLoad &p) override
    {
        commands->palettes.push_back(p);
        commands->add(Item::What::load_palette, commands->palettes.size() - 1);
    }
    void flush_textures() override { commands->add(Item::What::flush_textures, 0); }
    void woven_film() override { commands->add(Item::What::woven_film, 0); }
    std::vector<std::uint8_t> download(const renderer::Area &) override
    {
        throw renderer::CannotDraw("A private list asked for a readback");
    }
};

struct DrawingThread::Preparation {
    std::mutex lock;
    std::condition_variable news, done;
    std::deque<std::weak_ptr<Pass>> waiting;
    std::vector<std::unique_ptr<Batch>> free;
    bool ends = false;
    std::thread worker;

    Preparation()
    {
        try {
            worker = std::thread([this] { go(); });
        } catch (const std::system_error &) {
            // The drawing thread can still run the lists itself.
        }
    }

    ~Preparation()
    {
        if (!worker.joinable()) return;
        {
            const std::lock_guard hold(lock);
            ends = true;
        }
        news.notify_one();
        worker.join();
    }

    std::shared_ptr<Pass> ask(const std::vector<ReplayList> &lists, float share)
    {
        auto pass = std::make_shared<Pass>(lists, share);
        {
            const std::lock_guard hold(lock);
            waiting.push_back(pass);
        }
        news.notify_one();
        return pass;
    }

    void wait(Pass &pass)
    {
        std::unique_lock hold(lock);
        renderer::DrawingStep timing(renderer::DrawingCost::prepare);
        done.wait(hold, [&] { return pass.ready; });
        if (pass.error) std::rethrow_exception(pass.error);
    }

    void recycle(std::unique_ptr<Batch> batch)
    {
        batch->clear();
        const std::lock_guard hold(lock);
        if (free.size() < 5) free.push_back(std::move(batch));
    }

    void go()
    {
        std::unique_lock hold(lock);
        for (;;) {
            news.wait(hold, [&] { return ends || !waiting.empty(); });
            if (ends) return;
            auto pass = waiting.front().lock();
            waiting.pop_front();
            if (!pass) continue; // its true picture has already gone by
            if (!free.empty()) {
                pass->commands = std::move(free.back());
                free.pop_back();
            }
            hold.unlock();
            try {
                if (!pass->commands) pass->commands = std::make_unique<Batch>();
                auto &b = *pass->commands;
                renderer::FigureMask figures;
                for (const auto &list : pass->lists) {
                    const auto first = b.items.size();
                    list(*pass, pass->share, figures);
                    b.ranges.push_back({first, b.items.size(), {}});
                }
            } catch (...) {
                pass->error = std::current_exception();
            }
            hold.lock();
            pass->ready = true;
            done.notify_one();
        }
    }
};

void DrawingThread::Batch::clear()
{
    cost = nullptr;
    passes.clear(), ranges.clear(), before = {}, extra = {}, keeps = shows = last = false;
    items.clear(), images.clear(), states.clear(), vertices.clear(), indices.clear(), bytes.clear(), uploads.clear(), copies.clear(), areas.clear(), palettes.clear(), works.clear();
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

DrawingThread::Item &DrawingThread::Batch::add(Item::What what, std::size_t index)
{
    return items.emplace_back(Item{what, {}, {}, false, 0, static_cast<std::uint32_t>(index), 0, 0, 0, 0});
}

void DrawingThread::hand_over()
{
    if (now_->items.empty())
        return;
    if (in_list_)
        now_->ranges.back().end = now_->items.size();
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
    now_->keeps = keeps_;
    if (in_list_)
        now_->ranges.push_back({0, SIZE_MAX, {}});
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

std::size_t DrawingThread::later(std::function<void()> work, renderer::DrawingCost *cost)
{
    interrupted_ = interrupted_ || keeps_; // somebody needs what is drawn in the middle of a picture
    now_->cost = cost;
    now_->works.push_back(std::move(work));
    now_->add(Item::What::work, now_->works.size() - 1);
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

void DrawingThread::Batch::draw(const renderer::Draw &d)
{
    if (states.empty() || !(states.back() == d.state))
        states.push_back(d.state);
    Item &i = add(Item::What::draw, states.size() - 1);
    i.kind = d.kind;
    i.path = d.path;
    i.scenery_only = d.scenery_only;
    if (d.scenery) {
        if (images.empty() || images.back() != d.scenery) images.push_back(d.scenery);
        i.image = static_cast<std::uint32_t>(images.size());
    }
    i.first = static_cast<std::uint32_t>(vertices.size());
    i.count = static_cast<std::uint32_t>(d.vertices.size());
    i.first_index = static_cast<std::uint32_t>(indices.size());
    i.index_count = static_cast<std::uint32_t>(d.indices.size());
    vertices.insert(vertices.end(), d.vertices.begin(), d.vertices.end());
    indices.insert(indices.end(), d.indices.begin(), d.indices.end());
}

void DrawingThread::Batch::upload(const renderer::Upload &u)
{
    uploads.push_back({u.to, u.first, u.count});
    Item &i = add(Item::What::upload, uploads.size() - 1);
    i.first = static_cast<std::uint32_t>(bytes.size());
    i.count = static_cast<std::uint32_t>(u.data.size());
    bytes.insert(bytes.end(), u.data.begin(), u.data.end());
}

void DrawingThread::draw(const renderer::Draw &d)
{
    Batch &b = *now_;
    b.draw(d);
    // Only a list that also copies the last draw buffer to the display
    // page can predict what will be seen at the next refresh.
    if (keeps_ && !found_ && d.kind == renderer::Kind::sprites && d.state.frame.keep == 0xff000000 && d.state.frame.page && d.state.texture.on &&
        !d.state.texture.block && d.state.texture.width64 == 8)
        found_ = b.shows = true, b.display = b.items.size() - 1;
    hand_over_if_worth_it();
}

void DrawingThread::upload(const renderer::Upload &u)
{
    now_->upload(u);
    hand_over_if_worth_it();
}

void DrawingThread::copy(const renderer::Copy &c)
{
    now_->copies.push_back(c);
    now_->add(Item::What::copy, now_->copies.size() - 1);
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
    interrupted_ = interrupted_ || keeps_;
    now_->areas.push_back(a);
    now_->add(Item::What::start_download, now_->areas.size() - 1);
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
    now_->add(Item::What::load_palette, now_->palettes.size() - 1);
    hand_over_if_worth_it();
}

void DrawingThread::flush_textures() { now_->add(Item::What::flush_textures, 0); }
void DrawingThread::woven_film()
{
    interrupted_ = interrupted_ || keeps_;
    if (now_->items.empty() || now_->items.back().what != Item::What::woven_film) // it comes with each block of the picture
        now_->add(Item::What::woven_film, 0);
}

void DrawingThread::begin_list(ReplayList replay)
{
    if (interrupted_)
        return;
    if (!keeps_) {
        if (!before_) { // no more pictures are expected
            interrupted_ = true;
            return;
        }
        hand_over();
        now_->keeps = keeps_ = true, now_->before = std::exchange(before_, {});
    }
    if (in_list_) { // the one before has not come to its end
        interrupted_ = true;
        return;
    }
    lists_.push_back(replay);
    now_->ranges.push_back({now_->items.size(), SIZE_MAX, std::move(replay)});
    in_list_ = true;
}

void DrawingThread::end_list()
{
    if (std::exchange(in_list_, false))
        now_->ranges.back().end = now_->items.size();
}

void DrawingThread::finish_picture(Show show)
{
    if (keeps_ && found_ && !in_list_ && !interrupted_ && show.draw) {
        now_->extra = std::move(show.draw);
        if (!show.shares.empty()) {
            if (!preparation_) preparation_ = std::make_unique<Preparation>();
            if (preparation_->worker.joinable())
                for (float share : show.shares)
                    now_->passes.push_back(preparation_->ask(lists_, share));
        }
    }
    lists_.clear();
    now_->last = true;
    before_ = std::move(show.next);
    keeps_ = in_list_ = found_ = interrupted_ = false;
    // later() appends the presentation and sends this batch.
}

void DrawingThread::replay(Batch &last, renderer::Backend &target, float share)
{
    // The original batches still supply everything outside the marked lists.
    // The producer has its own copies of the list callbacks, never those batches.
    Pass *prepared = nullptr;
    for (const auto &pass : last.passes) {
        if (pass->share != share || pass->used) continue;
        prepared = pass.get();
        prepared->used = true;
        break;
    }
    if (prepared) preparation_->wait(*prepared);
    else if (!last.passes.empty()) {
        // A changed display plan. A snapshot has one writable copy of the
        // matrix stream, so let its last scheduled use finish first.
        preparation_->wait(*last.passes.back());
    }
    std::size_t list = 0;
    Batch *display = nullptr;
    renderer::FigureMask figures;
    const auto go_through = [&](Batch &b, std::size_t end) {
        std::size_t i = 0;
        for (const auto &range : b.ranges) {
            while (i < range.first) send(b, b.items[i++], &target);
            if (range.replay) {
                if (prepared) {
                    Batch &commands = *prepared->commands;
                    const auto &span = commands.ranges[list++];
                    for (auto j = span.first; j < span.end; ++j) send(commands, commands.items[j], &target);
                } else range.replay(target, share, figures);
            }
            i = range.end;
        }
        while (i < end) send(b, b.items[i++], &target);
        if (b.shows) display = &b;
    };
    for (const auto &b : kept_) go_through(*b, b->items.size());
    go_through(last, last.items.size() - 1); // without the presentation
    // Screen_sendBegin starts the next list with a sprite that copies the
    // completed draw buffer to the display page. Repeat that sprite privately,
    // including its UV offset, filter, aspect and blend.
    if (display) send(*display, display->items[display->display], &target);
    if (prepared) preparation_->recycle(std::move(prepared->commands));
}

void DrawingThread::send(Batch &b, const Item &i, renderer::Backend *to)
{
    using What = Item::What;
    switch (i.what) {
    case What::draw:
        to->draw({i.kind, i.path, b.states[i.index], std::span(b.vertices).subspan(i.first, i.count), std::span(b.indices).subspan(i.first_index, i.index_count),
                  i.scenery_only, i.image ? b.images[i.image - 1] : nullptr});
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
}

void DrawingThread::carry_out(Batch &b)
{
    using What = Item::What;
    const bool extra = b.extra && b.items.back().what == What::work;
    if (b.before && to) b.before();
    for (const Item &i : b.items) {
        if (!to && i.what != What::work)
            continue;
        try {
            send(b, i, to);
            if (extra && &i == &b.items.back() && to && !failed_)
                b.extra([&b, this](renderer::Backend &target, float share) { replay(b, target, share); });
        } catch (...) {
            const std::lock_guard hold(lock_);
            if (!failure_)
                failure_ = std::current_exception();
            failed_ = true;
        }
        if (i.what == What::work) {
            if (b.cost) *b.cost = renderer::DrawingStep::finish();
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
        renderer::DrawingStep timing(renderer::DrawingCost::submit);
        const std::int64_t began = ticks();
        if (around)
            around(true);
        carry_out(*batch);
        if (around)
            around(false);
        drew = drew || std::any_of(batch->items.begin(), batch->items.end(), [](const Item &i) { return i.what != Item::What::work; });
        if (batch->keeps && !batch->last) {
            kept_.push_back(std::move(batch));
            hold.lock();
        } else {
            batch->clear();
            for (const auto &b : kept_) b->clear();
            hold.lock();
            std::ranges::move(kept_, std::back_inserter(free_));
            kept_.clear();
            free_.push_back(std::move(batch));
        }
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
