// Plays a whole film: with Software, whose memory must have the recorded sum at every field, and with the graphics card.
//   film_check <film folder> [card: warp, nvidia, amd, intel, any] [every=30] [kept=<folder>] [scale=1] [pictures=<folder>] [fresh] [times=<n>] [debug]
//
// Without a card only Software plays. Both play at the same time and are compared every so many fields; every=0 compares
// only at the end. That is not the same test: comparing brings all pictures of the card into the memory, and the card
// goes on from there. `kept` is a folder for the memories of Software: a second run on the same film reads them from there
// instead of drawing again. They are the memory of the GS: with a film of the game they are data of the game.
//
// `fresh` plays once more with the card, which now forgets everything after each field. Every shown picture and the memory at
// the end must be the same: a difference is a mistake in what is kept, whatever the card does differently from Software.
// `times` plays the film so often with one object, which keeps its textures: the end must always be the same, and the memory
// in use must stop growing. `pictures` gets each compared field as PNG, of the card and, at scale 1, of Software.
#include "device.h"
#include "film.h"

#include "bytes.h"
#include "d3d11.h"
#include "mirror.h"
#include "png.h"
#include "software.h"

#include <dxgi1_4.h>
#include <psapi.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

using namespace renderer;
namespace fs = std::filesystem;

namespace {

using Bytes = std::vector<std::uint8_t>;
using Clock = std::chrono::steady_clock;

double milliseconds(Clock::duration time) { return std::chrono::duration<double, std::milli>(time).count(); }

// The memories of Software on their way to the comparison.
class Meeting {
public:
    void put(std::size_t shown, const Memory& memory) {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return memories_.size() < 16 || alone_; }); // the card may be the slower one
        if (alone_) return;
        memories_[shown] = Bytes(memory.bytes().begin(), memory.bytes().end());
        changed_.notify_all();
    }
    void end() { // of Software
        const std::lock_guard lock(mutex_);
        ended_ = true;
        changed_.notify_all();
    }
    void leave() { // nobody will take any more
        const std::lock_guard lock(mutex_);
        alone_ = true;
        changed_.notify_all();
    }
    std::optional<Bytes> take(std::size_t shown) { // waits for it; nothing if Software has stopped before
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return memories_.contains(shown) || ended_; });
        const auto found = memories_.find(shown);
        if (found == memories_.end()) return {};
        auto memory = std::move(found->second);
        memories_.erase(found);
        changed_.notify_all();
        return memory;
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::map<std::size_t, Bytes> memories_;
    bool ended_ = false, alone_ = false;
};

struct Options {
    fs::path film, kept, pictures;
    std::string card;
    std::size_t every = 30, times = 1;
    unsigned scale = 1;
    bool fresh = false, debug = false;
};

// Which film the kept memories belong to.
std::string mark_of(const fs::path& film) {
    const auto file = film / "film.bin";
    return std::to_string(fs::file_size(file)) + ' ' + std::to_string(fs::last_write_time(file).time_since_epoch().count());
}
bool is_kept(const Options& o) {
    std::ifstream input(o.kept / "film.txt");
    std::string mark;
    std::size_t every = 0; // the memories that are there
    return !o.kept.empty() && std::getline(input, mark) && mark == mark_of(o.film) && input >> every &&
           (!o.every || (every && o.every % every == 0));
}
fs::path kept_file(const Options& o, std::size_t shown) { return o.kept / ("field_" + std::to_string(shown) + ".bin"); }

// ---- Software

// Tells after each call whether a byte has another value.
class Watched final : public Backend {
public:
    Watched(Backend& to, const std::uint8_t& byte, std::function<void(const std::string&)> changed)
        : to_(to), byte_(byte), before_(byte), changed_(std::move(changed)) {}
    void draw(const Draw& d) override {
        to_.draw(d);
        if (byte_ == before_) return ++calls_, void();
        const auto& s = d.state;
        char text[200];
        std::snprintf(text, sizeof text, "a draw of %zu primitives, kind %d, frame page %u format 0x%02x, %s block %u format 0x%02x", d.indices.size() / corners(d.kind),
                      int(d.kind), s.frame.page, unsigned(s.frame.format), s.texture.on ? "texture" : "no texture", s.texture.block, unsigned(s.texture.format));
        told(text);
    }
    void upload(const Upload& u) override { to_.upload(u), told("an upload to block " + std::to_string(u.to.block)); }
    void copy(const Copy& c) override { to_.copy(c), told("a copy to block " + std::to_string(c.to.block)); }
    std::vector<std::uint8_t> download(const Area& a) override { return to_.download(a); }
    void start_download(const Area& a) override { to_.start_download(a); }
    std::vector<std::uint8_t> finish_download() override { return to_.finish_download(); }
    void load_palette(const PaletteLoad& p) override { to_.load_palette(p); }
    void flush_textures() override { to_.flush_textures(); }

private:
    void told(const std::string& what) {
        if (byte_ != before_) changed_("call " + std::to_string(calls_) + ", " + what);
        before_ = byte_, ++calls_;
    }
    Backend& to_;
    const std::uint8_t& byte_;
    std::uint8_t before_;
    std::function<void(const std::string&)> changed_;
    std::size_t calls_ = 0;
};

// Plays once more to find the last call that changed a byte.
void who_changed(const fs::path& folder, std::size_t byte) {
    Memory memory;
    std::ranges::copy(read_file(folder / "start" / "vram.bin", Memory::size), memory.bytes().begin());
    Software software(memory);
    std::string call, last = "nothing";
    Watched watched(software, memory.bytes()[byte], [&](const std::string& what) { call = what; });
    Film film(folder, watched);
    FilmRecord record;
    std::size_t lists = 0;
    while (film.next(record)) {
        if (record.kind == FilmRecord::Kind::shown) continue;
        ++lists;
        if (!call.empty()) last = "field " + std::to_string(record.field) + ", list " + std::to_string(lists) + " of the film: " + std::exchange(call, {});
    }
    std::printf("Software: that byte was last changed by %s\n", last.c_str());
}

bool compare_end(const fs::path& folder, const Memory& memory) {
    const auto expected = read_file(folder / "end" / "vram.bin", Memory::size);
    std::map<std::size_t, std::size_t> pages;
    std::size_t different = 0, first = 0;
    for (std::size_t i = 0; i < Memory::size; ++i)
        if (expected[i] != memory.bytes()[i]) {
            if (!different++) first = i;
            ++pages[i / Memory::page_size];
        }
    std::printf("Software: %zu bytes of the memory at the end differ\n", different);
    if (!different) return true;
    for (const auto& [page, number] : pages) std::printf("  page 0x%03zx: %zu\n", page, number);
    for (std::uint32_t i = 0; i < 64 * 32; ++i)
        if (locate(Format::C32, 0, 1, i % 64, i / 64).byte == first % Memory::page_size / 4 * 4)
            std::printf("  first: page 0x%03zx, pixel %u, %u (as C32), byte %zu: %02x instead of %02x\n", first / Memory::page_size, i % 64, i / 64, first % 4,
                        unsigned{memory.bytes()[first]}, unsigned{expected[first]});
    who_changed(folder, first);
    return false;
}

// True if every sum was right.
bool play_software(const Options& o, Meeting& meeting) {
    Memory memory;
    std::ranges::copy(read_file(o.film / "start" / "vram.bin", Memory::size), memory.bytes().begin());
    Software software(memory);
    Film film(o.film, software);
    struct Ran {
        std::uint32_t field, channel, start;
        std::uint64_t sum; // after it
    };
    std::vector<Ran> lists; // of this field
    std::size_t shown = 0, all_lists = 0, wrong = 0;
    bool whole = true;
    if (!o.kept.empty()) {
        fs::create_directories(o.kept), fs::remove(o.kept / "film.txt");
        std::vector<fs::path> old; // of another film, or for another `every`
        for (const auto& entry : fs::directory_iterator(o.kept)) {
            const auto name = entry.path().filename().string();
            if (name.starts_with("field_") && name.ends_with(".bin")) old.push_back(entry.path());
        }
        for (const auto& file : old) fs::remove(file);
    }
    const auto keep = [&] {
        meeting.put(shown, memory);
        if (o.kept.empty()) return;
        std::ofstream output(kept_file(o, shown), std::ios::binary);
        output.write(reinterpret_cast<const char*>(memory.bytes().data()), Memory::size);
        if (!output) throw std::runtime_error("cannot write to " + o.kept.string());
    };
    const auto began = Clock::now();
    FilmRecord r;
    bool kept_last = false;
    try {
        while (film.next(r)) {
            if (r.kind == FilmRecord::Kind::list) {
                lists.push_back({r.field, r.channel, r.channel == 2 || r.kick.qwc ? r.kick.madr : r.kick.tadr, sum_of(memory)}), ++all_lists;
                continue;
            }
            ++shown;
            const auto sum = lists.empty() ? sum_of(memory) : lists.back().sum;
            if (sum != r.sum && !wrong++) {
                std::printf("Software: the first wrong sum is at field %u (number %zu of the film): %016llx instead of %016llx\n", r.field, shown,
                            static_cast<unsigned long long>(sum), static_cast<unsigned long long>(r.sum));
                for (const auto& l : lists)
                    std::printf("  list of field %u, channel %u, at 0x%08x: %016llx after it%s\n", l.field, l.channel, l.start, static_cast<unsigned long long>(l.sum),
                                l.sum == r.sum ? ", which is the recorded sum: the field was shown before the lists behind it" : "");
            }
            lists.clear();
            kept_last = o.every && shown % o.every == 0;
            if (kept_last) keep();
        }
    } catch (const std::runtime_error& error) {
        std::printf("Software: stops after %zu fields: %s\n", shown, error.what());
        whole = false;
    }
    const auto seconds = milliseconds(Clock::now() - began) / 1000;
    if (!kept_last) keep();
    meeting.end();
    std::printf("Software: %zu fields, %zu lists in %.1f s, %.2f fields a second; %zu sums wrong\n", shown, all_lists, seconds, static_cast<double>(shown) / seconds, wrong);
    if (!whole) return false;
    const bool same = compare_end(o.film, memory);
    if (!wrong && same && !o.kept.empty()) std::ofstream(o.kept / "film.txt") << mark_of(o.film) << '\n' << o.every << '\n';
    return !wrong && same;
}

// ---- The graphics card

// Who has drawn what: for each page the last target, and for each block whether anything in it comes from a draw.
// Everything else has to be equal to the last bit.
class Marks {
public:
    struct Owner {
        std::uint16_t page = 0;
        std::uint8_t width64 = 0;
        Format format = Format::C32;
        bool depth = false;
        auto operator<=>(const Owner&) const = default;
    };
    void draw(const Draw& d) {
        const auto& s = d.state;
        int x0 = 0xFFFF, y0 = 0xFFFF, x1 = 0, y1 = 0;
        for (const auto i : d.indices) {
            const auto& v = d.vertices[i];
            x0 = std::min<int>(x0, v.x), x1 = std::max<int>(x1, v.x), y0 = std::min<int>(y0, v.y), y1 = std::max<int>(y1, v.y);
        }
        x0 = std::max<int>((x0 - s.offset_x) >> 4, s.scissor.x0), y0 = std::max<int>((y0 - s.offset_y) >> 4, s.scissor.y0);
        x1 = std::min({((x1 - s.offset_x) >> 4) + 1, int{s.scissor.x1}, s.frame.width64 * 64 - 1}), y1 = std::min<int>(((y1 - s.offset_y) >> 4) + 1, s.scissor.y1);
        const auto mark = [&](const Owner& owner) {
            const int high = is_16bit(owner.format) ? 64 : 32;
            for (int row = y0 / high; row * high <= y1; ++row)
                for (int column = x0 / 64; column * 64 <= x1; ++column) {
                    const auto page = static_cast<unsigned>(owner.page + row * owner.width64 + column) % owners.size();
                    owners[page] = owner;
                    std::fill_n(drawn.begin() + page * 32, 32, true);
                }
        };
        if (x0 > x1 || y0 > y1) return;
        if (s.frame.keep != ~0u) mark({s.frame.page, s.frame.width64, s.frame.format, false});
        if (s.depth.write) mark({s.depth.page, s.frame.width64, s.depth.format, true});
    }
    void upload(const Area& to) {
        for (const auto b : d3d11::blocks_of(to)) if (b.whole) drawn[b.number] = false;
    }
    void copy(const Copy& c) {
        bool from = false;
        for (const auto b : d3d11::blocks_of(c.from)) from |= drawn[b.number];
        if (!from) return upload(c.to);
        for (const auto b : d3d11::blocks_of(c.to)) {
            auto& owner = owners[b.number / 32];
            if (!drawn[b.number]) owner = {static_cast<std::uint16_t>(b.number / 32), 1, c.to.format, false};
            drawn[b.number] = true;
        }
    }
    std::array<Owner, Memory::size / Memory::page_size> owners{};
    std::vector<bool> drawn = std::vector<bool>(Memory::size / 256);
};

// Passes the calls on and measures how long they take.
class Measured final : public Backend {
public:
    explicit Measured(Backend& to) : to_(to) {}
    void draw(const Draw& d) override { measure([&] { to_.draw(d); }), marks.draw(d); }
    void upload(const Upload& u) override { measure([&] { to_.upload(u); }), marks.upload(u.to); }
    void copy(const Copy& c) override { measure([&] { to_.copy(c); }), marks.copy(c); }
    std::vector<std::uint8_t> download(const Area& a) override {
        std::vector<std::uint8_t> data;
        measure([&] { data = to_.download(a); });
        return data;
    }
    void start_download(const Area& a) override { measure([&] { to_.start_download(a); }); }
    std::vector<std::uint8_t> finish_download() override { return to_.finish_download(); }
    void load_palette(const PaletteLoad& p) override { measure([&] { to_.load_palette(p); }); }
    void flush_textures() override { to_.flush_textures(); }
    template <class Call>
    void measure(Call call) {
        const auto began = Clock::now();
        call();
        time += Clock::now() - began;
    }
    Marks marks;
    Clock::duration time{};

private:
    Backend& to_;
};

constexpr std::array names{"equal", "1", "2", "3-8", ">8"};
using Levels = std::array<std::size_t, 5>;
std::size_t level(int difference) { return difference > 8 ? 4 : difference > 2 ? 3 : static_cast<std::size_t>(difference); }

struct Compared {
    std::map<Marks::Owner, std::array<Levels, 2>> targets; // colour and alpha; of a depth picture only the first: equal, or
                                                           // [1] the same in the 20 highest bits, [4] further apart
    std::size_t not_drawn = 0;                             // bytes that differ where nobody has drawn
    std::vector<std::size_t> pages;                        // ... and where
};

Compared compare(const Bytes& mine, const Memory& cards, const Marks& marks) {
    Memory memory;
    std::ranges::copy(mine, memory.bytes().begin());
    Compared result;
    for (std::uint32_t page = 0; page < marks.owners.size(); ++page) {
        std::size_t different = 0;
        for (std::uint32_t block = page * 32; block < page * 32 + 32; ++block)
            for (std::size_t i = block * 256; !marks.drawn[block] && i < block * 256 + 256; ++i) different += mine[i] != cards.bytes()[i];
        if (different) result.not_drawn += different, result.pages.push_back(page);
        const auto& owner = marks.owners[page];
        if (!owner.width64) continue;
        auto& [colour, alpha] = result.targets[owner];
        for (std::uint32_t y = 0; y < (is_16bit(owner.format) ? 64u : 32u); ++y)
            for (std::uint32_t x = 0; x < 64; ++x) {
                if (!marks.drawn[locate(owner.format, page * 32, 1, x, y).byte / 256]) continue;
                auto a = memory.read(owner.format, page * 32, 1, x, y), b = cards.read(owner.format, page * 32, 1, x, y);
                if (owner.depth) {
                    const auto p = static_cast<double>(a), q = static_cast<double>(b);
                    ++colour[a == b ? 0 : std::abs(p - q) > 1 + p / (1 << 20) ? 4 : 1];
                    continue;
                }
                if (is_16bit(owner.format)) a = from_5551(a), b = from_5551(b);
                int most = 0;
                for (int i = 0; i < 24; i += 8) most = std::max(most, std::abs(int(a >> i & 255) - int(b >> i & 255)));
                ++colour[level(most)];
                if (owner.format != Format::C24) ++alpha[level(std::abs(int(a >> 24) - int(b >> 24)))];
            }
    }
    return result;
}

std::string text_of(const Levels& levels) {
    std::string text;
    for (std::size_t i = 0; i < levels.size(); ++i) text += (i ? ", " : "") + std::string(names[i]) + ": " + std::to_string(levels[i]);
    return text;
}

struct InUse {
    double card = 0, process = 0; // MB
};
InUse memory_in_use(ID3D11Device* device) {
    InUse in_use;
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIAdapter3> adapter3;
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter.As(&adapter3)))
        for (const auto part : {DXGI_MEMORY_SEGMENT_GROUP_LOCAL, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL}) {
            DXGI_QUERY_VIDEO_MEMORY_INFO info{};
            if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, part, &info))) in_use.card += static_cast<double>(info.CurrentUsage) / (1 << 20);
        }
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof counters;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof counters))
        in_use.process = static_cast<double>(counters.PrivateUsage) / (1 << 20);
    return in_use;
}

struct Field { // what one field has cost
    std::uint32_t field = 0;
    std::size_t number = 0;
    double calls = 0, wait = 0; // ms: the processor's time in the backend, and then until the card is done
    Direct3D11::Counts counts{};
    std::array<std::uint64_t, 4> made{}, dropped{};
    [[nodiscard]] double time() const { return calls + wait; }
};

std::uint64_t sum_of_pixels(std::span<const std::uint8_t> bytes) {
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i + 8 <= bytes.size(); i += 8) sum = (sum ^ load<std::uint64_t>(bytes.data() + i)) * 0x100000001B3u;
    return sum;
}

// The shown picture as it is, one pixel of the card for each of the screen. Nothing if it cannot be shown.
Image shown_picture(Direct3D11& card, ID3D11Device* device, const DisplayRegisters& registers, unsigned scale) {
    Display display;
    try {
        display = decode_display(registers);
    } catch (const std::runtime_error&) {
    }
    const auto width = display.picture.width * scale, height = display.picture.height * scale;
    if (!width || !height) return {};
    const Screen screen(device, width, height);
    card.show(display, screen.view.Get(), {0, 0, width, height});
    return {width, height, screen.pixels(device)};
}

// Plays once more, and the card forgets everything after each field, or nothing. Gives the sums of all shown pictures and, as
// the last one, that of the memory at the end.
std::vector<std::uint64_t> sums_of_fields(const Options& o, ID3D11Device* device, bool forgets) {
    Memory memory;
    std::ranges::copy(read_file(o.film / "start" / "vram.bin", Memory::size), memory.bytes().begin());
    Direct3D11 card(device, memory, o.scale);
    Film film(o.film, card);
    FilmRecord r;
    std::vector<std::uint64_t> sums;
    try {
        while (film.next(r)) {
            if (r.kind != FilmRecord::Kind::shown) continue;
            sums.push_back(sum_of_pixels(shown_picture(card, device, r.display, o.scale).rgba));
            if (forgets && o.scale == 1) card.write_back(), card.forget();
        }
    } catch (const FilmError&) { // the first run has told it
    }
    card.write_back();
    sums.push_back(sum_of(memory));
    return sums;
}

bool check_fresh(const Options& o, ID3D11Device* device) {
    const auto kept = sums_of_fields(o, device, false), fresh = sums_of_fields(o, device, true);
    std::size_t different = 0, first = 0;
    for (std::size_t i = 0; i + 1 < kept.size(); ++i)
        if (kept[i] != fresh[i] && !different++) first = i + 1;
    std::printf("card that forgets after each field: %zu of %zu shown pictures differ", different, kept.size() - 1);
    if (different) std::printf(", the first is number %zu", first);
    std::printf("; memory at the end %016llx, %s\n", static_cast<unsigned long long>(fresh.back()), kept.back() == fresh.back() ? "the same" : "NOT the same");
    return !different && kept.back() == fresh.back();
}

// One object plays the film again and again. An upload brings the memory of the start, so that nothing has to be forgotten.
bool play_often(const Options& o, ID3D11Device* device) {
    const auto start = read_file(o.film / "start" / "vram.bin", Memory::size);
    Memory memory;
    Direct3D11 card(device, memory, o.scale);
    std::vector<std::uint8_t> rows(Memory::size);
    std::ranges::copy(start, memory.bytes().begin());
    const Area all{0, 16, Format::C32, 0, 0, 1024, 1024};
    rows = read_area(memory, all);
    std::uint64_t first = 0;
    double most = 0; // MB of the process after the second time: until then everything finds its size
    bool good = true;
    const Screen screen(device, 640, 480);
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    ComPtr<ID3D11Query> done;
    const D3D11_QUERY_DESC event{D3D11_QUERY_EVENT, 0};
    succeed(device->CreateQuery(&event, &done), "CreateQuery");
    for (std::size_t time = 1; time <= o.times; ++time) {
        card.upload({all, 0, 1024 * 1024, rows}), card.set_palettes({});
        Film film(o.film, card);
        FilmRecord r;
        while (film.next(r)) {
            if (r.kind != FilmRecord::Kind::shown) continue;
            card.show(decode_display(r.display), screen.view.Get(), {0, 0, screen.width, screen.height});
            context->End(done.Get()), context->Flush(); // as presenting does: otherwise the driver keeps hundreds of fields waiting
            while (context->GetData(done.Get(), nullptr, 0, 0) == S_FALSE) std::this_thread::yield();
        }
        card.write_back();
        const auto sum = sum_of(memory);
        const auto k = card.kept();
        const auto in_use = memory_in_use(device);
        std::printf("time %zu: %016llx, %zu textures %.1f MB, %zu uploads %.1f MB, %zu targets; in use: card %.0f MB, process %.0f MB\n", time, static_cast<unsigned long long>(sum),
                    k.textures.number, static_cast<double>(k.textures.bytes) / (1 << 20), k.uploads.number, static_cast<double>(k.uploads.bytes) / (1 << 20), k.targets.number, in_use.card,
                    in_use.process);
        std::fflush(stdout);
        if (time == 1) first = sum;
        if (time == 2) most = in_use.process;
        good &= sum == first && (time < 3 || in_use.process < most + 100);
    }
    if (!good) std::printf("  another end, or it grows\n");
    return good;
}

// True if nothing is different where nobody has drawn and nothing grows without end.
bool play_card(const Options& o, Meeting& meeting, bool read_kept) {
    std::string name;
    const auto device = make_device(o.card, o.debug, &name);
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    ComPtr<ID3D11Query> done;
    const D3D11_QUERY_DESC event{D3D11_QUERY_EVENT, 0};
    succeed(device->CreateQuery(&event, &done), "CreateQuery");
    const Screen screen(device.Get(), 640, 480);

    Memory memory;
    std::ranges::copy(read_file(o.film / "start" / "vram.bin", Memory::size), memory.bytes().begin());
    Direct3D11 card(device.Get(), memory, o.scale);
    Measured measured(card);
    Film film(o.film, measured);
    std::printf("card: %s, compared %s\n", name.c_str(), o.every ? ("every " + std::to_string(o.every) + " fields").c_str() : "only at the end");
    std::vector<Field> fields;
    std::size_t compared = 0, wrong = 0, shown_errors = 0;
    bool good = true;
    const auto groups = [](const Direct3D11::Kept& k) { return std::array{k.textures, k.palettes, k.targets, k.uploads}; };
    auto before = groups(card.kept());

    Compared last;
    std::size_t last_number = 0;
    if (!o.pictures.empty()) fs::create_directories(o.pictures);
    const auto compare_now = [&](std::size_t number, std::uint32_t field, const DisplayRegisters& display) {
        std::optional<Bytes> mine;
        if (!read_kept) mine = meeting.take(number);
        else if (fs::exists(kept_file(o, number))) mine = read_file(kept_file(o, number), Memory::size);
        if (!mine) return std::printf("field %u: Software has no memory to compare with\n", field), good = false, void();
        if (!o.pictures.empty()) {
            const auto file = [&](const char* whose) { return (o.pictures / (std::to_string(number) + whose + ".png")).string(); };
            write_png(file("_card"), shown_picture(card, device.Get(), display, o.scale));
            Memory softwares;
            std::ranges::copy(*mine, softwares.bytes().begin());
            if (o.scale == 1) { // the lines of both fields, as show() of the card gives them
                auto d = decode_display(display);
                d.interlaced = false;
                write_png(file("_software"), show(softwares, d, false));
            }
        }
        card.write_back();
        last = compare(*mine, memory, measured.marks), last_number = number;
        const auto& result = last;
        Levels colour{}, alpha{}, depth{};
        for (const auto& [target, levels] : result.targets)
            for (std::size_t i = 0; i < 5; ++i) (target.depth ? depth : colour)[i] += levels[0][i], alpha[i] += target.depth ? 0 : levels[1][i];
        std::printf("field %u (%zu): colour %s | alpha %s | depth equal: %zu, nearly: %zu, other: %zu | not drawn to: %zu bytes differ | sum of the card's memory %016llx\n", field, number, text_of(colour).c_str(),
                    text_of(alpha).c_str(), depth[0], depth[1], depth[4], result.not_drawn,
                    static_cast<unsigned long long>(sum_of(memory)));
        for (const auto page : result.pages) std::printf("  page 0x%03zx, not drawn to, differs\n", page);
        ++compared, wrong += result.not_drawn;
    };
    const auto print_kept = [&] {
        const auto k = groups(card.kept());
        const auto in_use = memory_in_use(device.Get());
        const auto mb = [](const auto& group) { return static_cast<double>(group.bytes) / (1 << 20); };
        std::printf("    kept: %zu textures %.1f MB, %zu palettes, %zu targets %.1f MB, %zu uploads %.1f MB; in use: card %.0f MB, process %.0f MB\n", k[0].number, mb(k[0]),
                    k[1].number, k[2].number, mb(k[2]), k[3].number, mb(k[3]), in_use.card, in_use.process);
        if (mb(k[0]) > 300 || mb(k[3]) > 100 || k[2].number > 64) std::printf("    this grows without end\n"), good = false;
    };

    const auto began = Clock::now();
    FilmRecord r;
    DisplayRegisters display; // of the last shown field
    try {
        while (film.next(r)) {
            if (r.kind == FilmRecord::Kind::list) continue;
            display = r.display;
            Field f{r.field, fields.size() + 1};
            measured.measure([&] {
                try {
                    card.show(decode_display(r.display), screen.view.Get(), {0, 0, screen.width, screen.height});
                } catch (const DeviceLost&) {
                    throw;
                } catch (const std::runtime_error& error) {
                    if (!shown_errors++) std::printf("field %u cannot be shown: %s\n", r.field, error.what());
                }
            });
            f.calls = milliseconds(std::exchange(measured.time, {}));
            const auto waiting = Clock::now();
            context->End(done.Get()), context->Flush();
            while (context->GetData(done.Get(), nullptr, 0, 0) == S_FALSE) std::this_thread::yield();
            f.wait = milliseconds(Clock::now() - waiting);
            f.counts = card.take_counts();
            const auto now = groups(card.kept());
            for (std::size_t i = 0; i < 4; ++i) f.made[i] = now[i].made - before[i].made, f.dropped[i] = now[i].dropped - before[i].dropped;
            before = now;
            fields.push_back(f);
            const bool now_compared = o.every && fields.size() % o.every == 0;
            if (now_compared) compare_now(fields.size(), r.field, r.display), (void)card.take_counts();
            if (now_compared || fields.size() % 30 == 0) print_kept();
            std::fflush(stdout);
        }
    } catch (const FilmError& error) {
        std::printf("card: stops after %zu fields: %s\n", fields.size(), error.what());
        good = false;
    }
    if (fields.empty()) throw std::runtime_error("no field in this film");
    if (last_number != fields.size()) compare_now(fields.size(), fields.back().field, display), print_kept();
    for (const auto& [t, levels] : last.targets) {
        std::printf("  %s page 0x%03x width %u format 0x%02x: %s\n", t.depth ? "depth " : "colour", t.page, t.width64 * 64, unsigned(t.format), text_of(levels[0]).c_str());
        if (!t.depth && t.format != Format::C24) std::printf("    alpha: %s\n", text_of(levels[1]).c_str());
    }
    const auto seconds = milliseconds(Clock::now() - began) / 1000;

    // The first field makes everything, so it is not counted in the averages.
    const auto average = [&](auto value) {
        double sum = 0;
        for (std::size_t i = 1; i < fields.size(); ++i) sum += static_cast<double>(value(fields[i]));
        return sum / static_cast<double>(std::max<std::size_t>(fields.size() - 1, 1));
    };
    std::printf("card: %zu fields in %.1f s, with VU1's programs and waiting for Software; %zu comparisons, %zu bytes wrong where nobody has drawn, %zu fields not shown\n", fields.size(),
                seconds, compared, wrong, shown_errors);
    std::printf("for each field: %.2f ms in the calls, %.2f ms more until the card is done; %.0f draws, %.1f uploads of %.0f KB, %.1f copies of targets, %.1f targets loaded, %.2f read backs\n",
                average([](const Field& f) { return f.calls; }), average([](const Field& f) { return f.wait; }), average([](const Field& f) { return f.counts.draws; }),
                average([](const Field& f) { return f.counts.uploads; }), average([](const Field& f) { return f.counts.uploaded_bytes; }) / 1024,
                average([](const Field& f) { return f.counts.target_copies; }), average([](const Field& f) { return f.counts.targets_loaded; }),
                average([](const Field& f) { return f.counts.read_backs; }));
    constexpr std::array what{"textures", "palettes", "targets", "uploads"};
    for (std::size_t i = 0; i < 4; ++i)
        std::printf("  %-8s made %.2f, thrown away %.2f\n", what[i], average([&](const Field& f) { return f.made[i]; }), average([&](const Field& f) { return f.dropped[i]; }));
    std::ranges::sort(fields, [](const Field& a, const Field& b) { return a.time() > b.time(); });
    std::printf("slowest fields:\n");
    for (std::size_t i = 0; i < std::min<std::size_t>(fields.size(), 8); ++i) {
        const auto& f = fields[i];
        std::printf("  field %u (%zu): %.2f ms and %.2f ms; %u draws, %u uploads of %llu KB, %u targets loaded, %u read backs; textures made %llu, thrown away %llu\n", f.field, f.number, f.calls, f.wait,
                    f.counts.draws, f.counts.uploads, static_cast<unsigned long long>(f.counts.uploaded_bytes / 1024), f.counts.targets_loaded, f.counts.read_backs,
                    static_cast<unsigned long long>(f.made[0]), static_cast<unsigned long long>(f.dropped[0]));
    }
    if (o.debug && messages(device.Get())) good = false;
    if (o.fresh) good &= check_fresh(o, device.Get());
    if (o.times > 1) good &= play_often(o, device.Get());
    return good && !wrong;
}

} // namespace

int main(int count, char** arguments) try {
    if (count < 2) throw std::runtime_error("usage: film_check <film folder> [card] [every=30] [kept=<folder>] [scale=1] [pictures=<folder>] [fresh] [times=<n>] [debug]");
    Options o;
    o.film = arguments[1];
    for (int i = 2; i < count; ++i) {
        const std::string argument = arguments[i];
        if (argument.starts_with("every=")) o.every = std::stoul(argument.substr(6));
        else if (argument.starts_with("kept=")) o.kept = argument.substr(5);
        else if (argument.starts_with("scale=")) o.scale = static_cast<unsigned>(std::stoul(argument.substr(6)));
        else if (argument.starts_with("pictures=")) o.pictures = argument.substr(9);
        else if (argument.starts_with("times=")) o.times = std::stoul(argument.substr(6));
        else if (argument == "fresh") o.fresh = true;
        else if (argument == "debug") o.debug = true;
        else o.card = argument;
    }
    if (!fs::exists(o.film / "film.bin")) throw FilmError("film: no " + (o.film / "film.bin").string());
    Meeting meeting;
    if (o.card.empty()) {
        meeting.leave(); // nobody takes the memories
        return play_software(o, meeting) ? 0 : 1;
    }
    if (is_kept(o)) return play_card(o, meeting, true) ? 0 : 1;
    bool right = false;
    std::jthread software([&] {
        try {
            right = play_software(o, meeting);
        } catch (const std::exception& error) {
            std::printf("Software: %s\n", error.what());
        }
        meeting.end();
    });
    bool good = false;
    try {
        good = play_card(o, meeting, false);
    } catch (const std::exception& error) {
        std::printf("card: %s\n", error.what());
    }
    meeting.leave();
    software.join();
    return good && right ? 0 : 1;
} catch (const std::exception& error) {
    std::cerr << "film_check: " << error.what() << '\n';
    return 2;
}
