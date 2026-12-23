// How long recorded pictures take: processor time for the calls of the backend, and the card's own time.
//   speed <card: nvidia, amd, intel, warp, any> <pictures/field>...
//   speed <card> groups <factor> <pictures/field>...    where the card's time goes: the calls of a picture by their state
#include "device.h"
#include "recording.h"

#include "d3d11.h"
#include "software.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <string>

using namespace renderer;

namespace {

// Keeps the calls of a list, to repeat them without the vector programs in between.
class Calls final : public Backend {
public:
    void draw(const Draw& d) override {
        struct Kept {
            Kind kind;
            Path path;
            State state;
            std::vector<Vertex> vertices;
            std::vector<std::uint32_t> indices;
        };
        auto k = std::make_shared<Kept>(Kept{d.kind, d.path, d.state, {d.vertices.begin(), d.vertices.end()}, {d.indices.begin(), d.indices.end()}});
        calls_.push_back([k](Backend& to) { to.draw({k->kind, k->path, k->state, k->vertices, k->indices}); });
        names_.push_back(describe(d));
    }
    void upload(const Upload& u) override {
        auto data = std::make_shared<std::vector<std::uint8_t>>(u.data.begin(), u.data.end());
        calls_.push_back([u, data](Backend& to) {
            auto again = u;
            again.data = *data;
            to.upload(again);
        });
        names_.push_back("upload");
    }
    void copy(const Copy& c) override { calls_.push_back([c](Backend& to) { to.copy(c); }), names_.push_back("copy"); }
    std::vector<std::uint8_t> download(const Area& a) override {
        calls_.push_back([a](Backend& to) { (void)to.download(a); }), names_.push_back("download");
        return {};
    }
    // The game takes the bytes some time later. Here the next picture does, before it draws anything.
    void start_download(const Area& a) override {
        calls_.push_back([a](Backend& to) { to.start_download(a); }), names_.push_back("download");
        calls_.insert(calls_.begin(), [](Backend& to) { (void)to.finish_download(); }), names_.insert(names_.begin(), "download");
    }
    void load_palette(const PaletteLoad& p) override { calls_.push_back([p](Backend& to) { to.load_palette(p); }), names_.push_back("palette"); }
    void flush_textures() override { calls_.push_back([](Backend& to) { to.flush_textures(); }), names_.push_back("flush"); }
    void repeat(Backend& to) const { for (const auto& call : calls_) call(to); }
    [[nodiscard]] std::size_t size() const { return calls_.size(); }
    void repeat(Backend& to, std::size_t which) const { calls_[which](to); }
    [[nodiscard]] const std::string& name(std::size_t which) const { return names_[which]; }

private:
    [[nodiscard]] static std::string describe(const Draw& d) {
        const auto& s = d.state;
        const auto& t = s.texture;
        const auto wrap = [](const WrapAxis& a) { return "rcCR"[int(a.mode)]; };
        std::string name = d.kind == Kind::triangles ? "triangles" : d.kind == Kind::sprites ? "sprites" : "lines, points";
        if (t.on) name += std::string(is_indexed(t.format) ? " palette" : " colours") + (t.linear ? " linear " : " nearest ") + wrap(t.u) + wrap(t.v);
        if (s.alpha_test.compare != Compare::always)
            name += " test" + std::to_string(int(s.alpha_test.compare)) + ":" + std::to_string(s.alpha_test.reference) + "/" + std::to_string(int(s.alpha_test.fail));
        if (s.target_alpha_test != TargetAlphaTest::off) name += " target test";
        if (s.blend.on) name += std::string(" blend ") + "st0"[int(s.blend.a)] + "st0"[int(s.blend.b)] + "st0"[int(s.blend.d)] + "atf"[int(s.blend.factor)];
        if (s.frame.keep) name += " mask";
        if (s.depth.test > DepthTest::always) name += " z";
        if (s.depth.write) name += " zw";
        return name;
    }
    std::vector<std::function<void(Backend&)>> calls_;
    std::vector<std::string> names_;
};

double middle(std::vector<double> v, double part = 0.5) {
    std::ranges::sort(v);
    return v.empty() ? 0 : v[static_cast<std::size_t>(static_cast<double>(v.size() - 1) * part)];
}

class Clock { // of the card
public:
    explicit Clock(ID3D11Device* device) {
        const D3D11_QUERY_DESC span{D3D11_QUERY_TIMESTAMP_DISJOINT, 0}, stamp{D3D11_QUERY_TIMESTAMP, 0};
        succeed(device->CreateQuery(&span, &span_), "CreateQuery");
        succeed(device->CreateQuery(&stamp, &first_), "CreateQuery");
        succeed(device->CreateQuery(&stamp, &last_), "CreateQuery");
        device->GetImmediateContext(&context_);
    }
    void start() { context_->Begin(span_.Get()), context_->End(first_.Get()); }
    void stop() { context_->End(last_.Get()), context_->End(span_.Get()), context_->Flush(); }
    double milliseconds() { // waits
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT span{};
        UINT64 first = 0, last = 0;
        while (context_->GetData(span_.Get(), &span, sizeof span, 0) == S_FALSE) Sleep(0);
        while (context_->GetData(first_.Get(), &first, sizeof first, 0) == S_FALSE) Sleep(0);
        while (context_->GetData(last_.Get(), &last, sizeof last, 0) == S_FALSE) Sleep(0);
        return span.Disjoint ? -1 : static_cast<double>(last - first) * 1000 / static_cast<double>(span.Frequency);
    }

private:
    ComPtr<ID3D11Query> span_, first_, last_;
    ComPtr<ID3D11DeviceContext> context_;
};

// Asks for the time and the number of shaded pixels after each call. That disturbs the card, so the sum is more than a
// picture takes; the parts are what counts.
void groups(ID3D11Device* device, const Calls& calls, unsigned scale, const Memory& start, const Display& display) {
    Memory memory = start;
    Direct3D11 direct(device, memory, scale);
    Screen screen(device, 1920, 1080);
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    const auto query = [&](D3D11_QUERY kind) {
        const D3D11_QUERY_DESC desc{kind, 0};
        ComPtr<ID3D11Query> made;
        succeed(device->CreateQuery(&desc, &made), "CreateQuery");
        return made;
    };
    const auto answer = [&](ID3D11Query* from, auto& to) { while (context->GetData(from, &to, sizeof to, 0) == S_FALSE) Sleep(0); };
    const auto span = query(D3D11_QUERY_TIMESTAMP_DISJOINT);
    const auto count = calls.size() + 1; // the last one is show()
    std::vector<ComPtr<ID3D11Query>> stamps, pixels;
    for (std::size_t i = 0; i <= count; ++i) stamps.push_back(query(D3D11_QUERY_TIMESTAMP)), pixels.push_back(query(D3D11_QUERY_PIPELINE_STATISTICS));
    std::vector<std::vector<double>> times(count);
    std::vector<std::uint64_t> shaded(count);
    for (int n = 0; n < 25; ++n) {
        context->Begin(span.Get());
        context->End(stamps[0].Get());
        for (std::size_t i = 0; i < count; ++i) {
            context->Begin(pixels[i].Get());
            if (i + 1 < count) calls.repeat(direct, i);
            else direct.show(display, screen.view.Get(), {240, 0, 1440, 1080});
            context->End(pixels[i].Get());
            context->End(stamps[i + 1].Get());
        }
        context->End(span.Get());
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT rate{};
        answer(span.Get(), rate);
        UINT64 before = 0;
        answer(stamps[0].Get(), before);
        for (std::size_t i = 0; i < count; ++i) {
            UINT64 now = 0;
            D3D11_QUERY_DATA_PIPELINE_STATISTICS statistics{};
            answer(stamps[i + 1].Get(), now), answer(pixels[i].Get(), statistics);
            if (n >= 5 && !rate.Disjoint) times[i].push_back(static_cast<double>(now - before) * 1000 / static_cast<double>(rate.Frequency));
            shaded[i] = statistics.PSInvocations;
            before = now;
        }
    }
    struct Group {
        double time = 0;
        std::uint64_t pixels = 0;
        int calls = 0;
    };
    std::map<std::string, Group> found;
    Group all;
    for (std::size_t i = 0; i < count; ++i) {
        const auto time = middle(times[i]);
        for (auto* g : {&found[i + 1 < count ? calls.name(i) : "show"], &all}) g->time += time, g->pixels += shaded[i], ++g->calls;
    }
    std::vector<std::pair<std::string, Group>> sorted(found.begin(), found.end());
    std::ranges::sort(sorted, [](const auto& a, const auto& b) { return a.second.time > b.second.time; });
    std::printf("      ms  calls  Mpixels  ns/pixel\n");
    const auto print = [](const std::string& name, const Group& g) {
        std::printf("%8.3f  %5d  %7.3f  %8.2f  %s\n", g.time, g.calls, static_cast<double>(g.pixels) / 1e6,
                    g.pixels ? g.time * 1e6 / static_cast<double>(g.pixels) : 0.0, name.c_str());
    };
    for (const auto& [name, g] : sorted) print(name, g);
    print("all", all);
}

} // namespace

int main(int count, char** arguments) try {
    if (count < 3) throw std::runtime_error("usage: speed <card> <pictures/field>...");
    std::string name;
    const auto device = make_device(arguments[1], false, &name);
    const bool by_groups = count > 4 && std::string(arguments[2]) == "groups";
    if (!by_groups) std::printf("%s. Times in ms: middle of 60 pictures (the slowest but five). \"New\": nothing kept from the picture before.\n", name.c_str());
    if (!by_groups) std::printf("picture factor  processor      processor, new  card           draws uploads bytes    target copies, loaded, read back\n");
    for (int i = by_groups ? 4 : 2; i < count; ++i) {
        const std::filesystem::path field = arguments[i];
        // All lists of the last recorded field: what the game draws for one picture.
        const auto lists = list_folders(field);
        auto first = lists.size() - 1;
        while (first && StateFile(lists[first - 1]).field() == StateFile(lists.back()).field()) --first;
        const auto start = read_file(lists[first] / "vram.bin", Memory::size);
        Calls calls;
        for (auto n = first; n < lists.size(); ++n) Recording(lists[n], calls).run();
        const auto display = decode_display(StateFile(field / "shown0").display());
        if (by_groups) {
            Memory memory;
            std::ranges::copy(start, memory.bytes().begin());
            std::printf("%s, picture %s, factor %s\n", name.c_str(), field.filename().string().c_str(), arguments[3]);
            groups(device.Get(), calls, static_cast<unsigned>(std::stoul(arguments[3])), memory, display);
            continue;
        }
        for (const unsigned scale : {1u, 2u, 3u, 4u, 8u}) {
            Memory memory;
            std::ranges::copy(start, memory.bytes().begin());
            Direct3D11 direct(device.Get(), memory, scale);
            Screen screen(device.Get(), 1920, 1080);
            Clock clock(device.Get());
            Direct3D11::Counts counts;
            std::vector<double> times[2], card;
            for (int kind = 0; kind < 2; ++kind) {
                for (int n = 0; n < 70; ++n) {
                    if (kind) direct.write_back(), direct.forget();
                    (void)direct.take_counts();
                    const auto began = std::chrono::steady_clock::now();
                    clock.start();
                    calls.repeat(direct);
                    direct.show(display, screen.view.Get(), {240, 0, 1440, 1080});
                    clock.stop();
                    const std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - began;
                    const auto drawn = clock.milliseconds();
                    if (n < 10) continue; // warming up
                    times[kind].push_back(took.count());
                    if (!kind && drawn >= 0) card.push_back(drawn);
                    if (!kind) counts = direct.take_counts();
                }
            }
            std::printf("%-7s %u       %5.2f (%5.2f)  %5.2f (%5.2f)   %5.2f (%5.2f)  %5u %5u %8llu   %u, %u, %u\n", field.filename().string().c_str(), scale,
                        middle(times[0]), middle(times[0], 0.92), middle(times[1]), middle(times[1], 0.92), middle(card), middle(card, 0.92),
                        counts.draws, counts.uploads, static_cast<unsigned long long>(counts.uploaded_bytes), counts.target_copies,
                        counts.targets_loaded, counts.read_backs);
        }
    }
} catch (const std::exception& error) {
    std::cerr << "speed: " << error.what() << '\n';
    return 2;
}
