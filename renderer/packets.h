// Takes the packets for the GS apart: tags, registers, vertices. Hands joined draws and transfers to a Backend.
#pragma once

#include "buffer.h"
#include "state.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace renderer {

// The GS's registers by number. Index 0x00 to 0x62 is used.
using Registers = std::array<std::uint64_t, 0x63>;

// Only successful figure substitutions carry across lists of one picture.
// Each independent replay starts empty, even when it borrows GS registers.
struct FigureMask {
    std::uint64_t frame = 0, drawn = 0;
};

class Packets {
public:
    explicit Packets(Backend& backend) : backend_(backend) {}
    // A partial tag or transfer cannot start a private replay. A scenery
    // draw can borrow the state before the pending batch has been sent.
    [[nodiscard]] bool can_fork() const {
        return !tags_[0].left && !tags_[1].left && picture_data_.empty() && !points_.count;
    }
    [[nodiscard]] bool complete() const { return can_fork() && vertices_.empty(); }
    [[nodiscard]] bool same_frame(const Frame& frame) const { return state_.frame == frame; }
    void draw_scenery(Draw d) {
        if (state_.frame != d.state.frame) return;
        // Private colours need no GS transfer. Only flush a waiting
        // palette when borrowing the live draw's indexed texture.
        if (!d.scenery && d.state.texture.on) {
            if (indices_.empty() || state_.texture != d.state.texture) return;
            send_waiting();
        }
        d.scenery_only = true;
        backend_.draw(d);
    }
    // Per-run state, never shared by two interpolated pictures. Only a
    // successfully decoded figure can exclude its own coarse strips.
    void begin_figure() { end_draw(); }
    // An actor's layers may be sorted into separate lists. Keep the result
    // through finish(), but never reuse the same slot in another frame.
    void resume_figures(FigureMask mask) { figures_ = mask; }
    [[nodiscard]] FigureMask figures() const { return figures_; }
    void figure_ready(std::uint64_t frame, std::uint64_t bit, bool drawn) {
        if (frame != figures_.frame) figures_ = {frame, 0};
        if (drawn) figures_.drawn |= bit;
        else figures_.drawn &= ~bit;
    }
    [[nodiscard]] bool figure_drawn(std::uint64_t frame, std::uint64_t bit) const {
        return frame == figures_.frame && (figures_.drawn & bit) != 0;
    }
    void original_strip(std::uint64_t frame, std::uint64_t bit) {
        const bool original = figure_drawn(frame, bit);
        if (original != original_only_) {
            end_draw();
            original_only_ = original;
        }
    }
    Packets(Backend& backend, const Packets& source);

    // Sets the registers without any of the effects that writing them in a packet has.
    void restore(const Registers& registers);
    [[nodiscard]] const Registers& registers() const { return registers_; }

    // Whole quadwords of one of the two paths, in the order in which they were sent. A tag may continue in the path's
    // next call.
    void feed(Path path, std::span<const std::uint8_t> data);
    void finish(); // hands over what is still being joined
    // Forgets what is still being joined, received or waited for, tags that are not at their end included. The registers
    // stay. For the time after an exception; List does it by itself.
    void drop() noexcept;

    // What the last request of the list to read the GS's memory brought. A graphics card may still be busy with it: whoever
    // asks as late as possible waits the least.
    [[nodiscard]] std::vector<std::uint8_t> take_download() { return backend_.finish_download(); }
    void woven_film() { backend_.woven_film(); } // the program for films says so

    struct Counts {
        std::uint64_t primitives = 0;
        std::uint64_t runs = 0; // draws if every packet, tag with a new kind and register change began a new one
    };
    [[nodiscard]] const Counts& counts() const { return counts_; }

private:
    struct Tag {
        std::uint32_t left = 0; // registers, or quadwords of a picture
        std::uint64_t names = 0;
        std::uint8_t format = 0, name_count = 0, next = 0;
    };
    struct Corner {
        Vertex vertex;
        std::uint64_t draw = 0; // the draw that already has this vertex ...
        std::uint32_t index = 0; // ... and its place there
    };

    void open(Tag&, const std::uint8_t* at);
    void write_packed(unsigned name, std::uint64_t low, std::uint64_t high);
    void write(unsigned number, std::uint64_t value);
    void write_texture(unsigned context, std::uint64_t value);
    void place_smaller(unsigned context);
    void load_palette(std::uint64_t tex0);
    void add_vertex(std::uint32_t x, std::uint32_t y, std::uint32_t z, unsigned fog, bool draws, bool packed);
    void add_primitive(Kind kind);
    void begin_primitive(Kind kind);
    std::size_t add_points(const std::uint8_t* at, std::size_t pairs);
    void send_points();
    const std::uint8_t* add_vertices(Tag& tag, const std::uint8_t* at, const std::uint8_t* end);
    void end_draw();
    void send_waiting();
    void begin_transfer();
    void add_picture(const std::uint8_t* data, std::size_t size);
    void send_picture();
    [[nodiscard]] unsigned drawing_bits() const;
    [[nodiscard]] State decode_state() const;

    Backend& backend_;
    Registers registers_{};
    Tag tags_[2];
    Path path_ = Path::list;

    // The next vertex
    std::uint8_t r_ = 0x80, g_ = 0x80, b_ = 0x80, a_ = 0x80, fog_ = 0;
    float s_ = 0, t_ = 0, q_ = 1;
    std::uint16_t u_ = 0, v_ = 0;
    Corner corners_[3];
    unsigned corner_count_ = 0;

    // The draw that is being joined. Longer ones are split, so that no backend needs a buffer of any size.
    static constexpr std::size_t most_vertices = 65536;
    std::uint64_t draw_ = 1;
    Kind kind_ = Kind::points;
    Path draw_path_ = Path::list;
    State state_;
    bool state_changed_ = true, run_ended_ = true;
    Buffer<Vertex> vertices_;
    Buffer<std::uint32_t> indices_;

    // Movies draw every pixel of a picture as a point, 200,000 of them. Where the state changes nothing about their colours, they are
    // collected as a picture and go to the memory in one transfer, which has the same result.
    struct Points {
        std::uint32_t width = 0, height = 0; // of the scissor's part of the frame
        std::vector<std::uint32_t> colours;
        std::vector<std::uint8_t> there, data;
        std::size_t count = 0;               // different pixels
        std::uint32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0; // what they cover, the ends not included
    } points_;

    // The picture that is being received
    Area picture_;
    std::uint32_t picture_total_ = 0, picture_done_ = 0; // pixels
    std::vector<std::uint8_t> picture_data_;

    // What has to happen before the next draw or transfer, in this order
    struct Waiting {
        bool flush_before = false, load = false, flush_after = false;
        PaletteLoad palette{};
    } waiting_;
    static constexpr std::uint32_t no_block = ~0u;
    std::uint32_t palette_blocks_[2]{}; // CBP0 and CBP1: what a conditional palette load compares with
    Counts counts_;
    FigureMask figures_;
    bool original_only_ = false;
};

} // namespace renderer
