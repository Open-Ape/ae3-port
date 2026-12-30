#pragma once
// Drawing on a thread of its own. The thread that runs the lists (graphics.h) only writes down what is to be drawn; this thread hands it to the
// graphics card in the same order. So the next list runs while the last one is still being drawn.
//
// All calls but wait_for() and time() come from one thread at a time: from the one that runs the lists, or from the game's while that one has
// nothing to do, which is so after Graphics::wait().
#include "drawing_cost.h"
#include "packets.h" // renderer/
#include "state.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

namespace ae3 {

class DrawingThread final : public renderer::Backend {
public:
    DrawingThread();
    ~DrawingThread() override; // finishes what is written down, unless something has failed

    renderer::Backend *to = nullptr; // who really draws; nothing is drawn without. Only touched in run() and later()
    std::function<void(bool begins)> around; // called around each piece of work that is done in one go, on this thread. Only touched in run() and later()
    std::function<void()> rests; // called when it has drawn something and nothing is left to do yet. The same goes for it

    // Something else in its place in the order, for example showing the picture. run() waits until it is done. What it throws comes out here
    // as renderer::CannotDraw with the same text; for later() and all drawing, at one of the next calls.
    void run(std::function<void()> work);
    std::size_t later(std::function<void()> work, renderer::DrawingCost *cost = nullptr); // its number, for wait_for()
    void wait_for(std::size_t work); // until this one and all before it are finished. From any thread
    std::int64_t time() const { return time_; } // that the thread has worked so far, in ticks of QueryPerformanceCounter

    void draw(const renderer::Draw &d) override;
    void upload(const renderer::Upload &u) override;
    void copy(const renderer::Copy &c) override;
    std::vector<std::uint8_t> download(const renderer::Area &a) override;
    void start_download(const renderer::Area &a) override;
    std::vector<std::uint8_t> finish_download() override;
    void load_palette(const renderer::PaletteLoad &p) override;
    void flush_textures() override;
    void woven_film() override;

    // On the list thread. The true picture is drawn as always, each piece as soon as it is there. From the first marked list on the drawing thread
    // only keeps the pieces until the picture is shown, and then goes through them again for the private passes. What the targets held before that list has to
    // be kept before it is drawn. At that time nobody knows whether there will be time for more pictures, so the field before says whether to do it: `next`.
    // The game never waits for private readbacks.
    using Replay = std::function<void(renderer::Backend &, float)>;
    using ReplayList = std::function<void(renderer::Backend &, float, renderer::FigureMask &)>;
    struct Show {
        std::function<void(const Replay &)> draw; // behind the true picture of this field
        std::function<void()> next;               // before the first marked list of the next one
        std::vector<float> shares;                 // private passes to prepare while the true picture is drawn
    };
    void begin_list(ReplayList replay);
    void end_list();
    void finish_picture(Show show);

private:
    struct Pass;
    struct Preparation;
    struct Item {
        enum class What : std::uint8_t { draw, upload, copy, start_download, load_palette, flush_textures, woven_film, work } what;
        renderer::Kind kind;
        renderer::Path path;
        bool scenery_only;
        std::uint32_t image; // zero or one-based index among the private images
        std::uint32_t index;          // of the state, or of the thing in its list
        std::uint32_t first, count;   // vertices, or bytes
        std::uint32_t first_index, index_count;
    };
    struct Upload {
        renderer::Area to;
        std::uint32_t first, count;
    };
    struct Batch { // vectors that keep their memory
        std::vector<Item> items;
        std::vector<renderer::State> states;
        std::vector<std::shared_ptr<const renderer::SceneryImage>> images;
        std::vector<renderer::Vertex> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<std::uint8_t> bytes;
        std::vector<Upload> uploads;
        std::vector<renderer::Copy> copies;
        std::vector<renderer::Area> areas;
        std::vector<renderer::PaletteLoad> palettes;
        std::vector<std::function<void()>> works;
        struct Range {
            std::size_t first, end;
            ReplayList replay;
        };
        std::vector<Range> ranges; // of marked lists. One that goes on from the batch before has no replay: that has drawn all of it
        std::vector<std::shared_ptr<Pass>> passes; // only in the last batch
        std::function<void()> before;                  // to be done before this batch
        std::function<void(const Replay &)> extra;     // and behind it
        renderer::DrawingCost *cost = nullptr; // belongs to the picture ticket until wait_for returns
        std::size_t display = 0;                       // the draw that copies the finished picture to where it is shown, if it is in here
        bool keeps = false, shows = false, last = false; // keeps: until the last one of the field. shows: `display` counts
        void clear();
        Item &add(Item::What what, std::size_t index);
        void draw(const renderer::Draw &d);
        void upload(const renderer::Upload &u);
    };
    void hand_over();
    void hand_over_if_worth_it();
    void look_for_failure();
    void go();
    void carry_out(Batch &batch);
    static void send(Batch &batch, const Item &item, renderer::Backend *to);
    void replay(Batch &last, renderer::Backend &to, float share);
    // The list thread's: this field has marked lists, one of them is being written down, the copy to the display has been seen, and the passes cannot be made
    bool keeps_ = false, in_list_ = false, found_ = false, interrupted_ = false;
    std::function<void()> before_;
    std::vector<ReplayList> lists_;
    std::unique_ptr<Preparation> preparation_;
    std::vector<std::unique_ptr<Batch>> kept_; // the drawing thread's

    std::unique_ptr<Batch> now_ = std::make_unique<Batch>();
    std::mutex lock_;
    std::condition_variable news_, done_;
    std::deque<std::unique_ptr<Batch>> waiting_, free_;
    std::size_t works_asked_ = 0, works_done_ = 0;
    std::exception_ptr failure_;
    std::atomic<bool> idle_{true}, failed_{false};
    std::atomic<std::int64_t> time_{0};
    bool ends_ = false;
    std::thread thread_;
};

} // namespace ae3
