// Keeps the calls that a list makes, to repeat them without running the list again.
#pragma once

#include "state.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

class KeptCalls final : public renderer::Backend {
public:
    void draw(const renderer::Draw& d) override {
        struct Kept {
            renderer::Kind kind;
            renderer::Path path;
            renderer::State state;
            std::vector<renderer::Vertex> vertices;
            std::vector<std::uint32_t> indices;
        };
        auto k = std::make_shared<Kept>(Kept{d.kind, d.path, d.state, {d.vertices.begin(), d.vertices.end()}, {d.indices.begin(), d.indices.end()}});
        calls_.push_back([k](Backend& to) { to.draw({k->kind, k->path, k->state, k->vertices, k->indices}); });
    }
    void upload(const renderer::Upload& u) override {
        auto data = std::make_shared<std::vector<std::uint8_t>>(u.data.begin(), u.data.end());
        calls_.push_back([u, data](Backend& to) {
            auto again = u;
            again.data = *data;
            to.upload(again);
        });
    }
    void copy(const renderer::Copy& c) override { calls_.push_back([c](Backend& to) { to.copy(c); }); }
    std::vector<std::uint8_t> download(const renderer::Area& a) override { // the list itself has no use for the bytes
        calls_.push_back([a](Backend& to) { (void)to.download(a); });
        return {};
    }
    // The game takes the bytes some time later. Here the next repetition does, before it draws anything.
    void start_download(const renderer::Area& a) override {
        calls_.push_back([a](Backend& to) { to.start_download(a); });
        calls_.insert(calls_.begin(), [](Backend& to) { (void)to.finish_download(); });
    }
    void load_palette(const renderer::PaletteLoad& p) override { calls_.push_back([p](Backend& to) { to.load_palette(p); }); }
    void flush_textures() override { calls_.push_back([](Backend& to) { to.flush_textures(); }); }

    void repeat(Backend& to) const { for (const auto& call : calls_) call(to); }

private:
    std::vector<std::function<void(Backend&)>> calls_;
};
