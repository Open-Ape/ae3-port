#pragma once
// Drawing on a thread of its own. The thread that runs the lists (graphics.h) only writes down what is to be drawn; this thread hands it to the
// graphics card in the same order. So the next list runs while the last one is still being drawn.
//
// All calls but wait_for() and time() come from one thread at a time: from the one that runs the lists, or from the game's while that one has
// nothing to do, which is so after Graphics::wait().
#include "state.h" // renderer/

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
    std::size_t later(std::function<void()> work); // its number, for wait_for()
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

private:
    struct Item {
        enum class What : std::uint8_t { draw, upload, copy, start_download, load_palette, flush_textures, woven_film, work } what;
        renderer::Kind kind;
        renderer::Path path;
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
        std::vector<renderer::Vertex> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<std::uint8_t> bytes;
        std::vector<Upload> uploads;
        std::vector<renderer::Copy> copies;
        std::vector<renderer::Area> areas;
        std::vector<renderer::PaletteLoad> palettes;
        std::vector<std::function<void()>> works;
        void clear();
    };
    Item &add(Item::What what, std::size_t index);
    void hand_over();
    void hand_over_if_worth_it();
    void look_for_failure();
    void go();
    void carry_out(Batch &batch);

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
