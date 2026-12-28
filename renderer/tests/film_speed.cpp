// Plays a film as fast as it can, in the form of the port, and says where the processor's time goes in each field.
//   film_speed <film folder> [card=nvidia|amd|intel|warp|any|none] [scale=4] [fields=<n>] [skip=<n>] [csv=<file>]
//              [slanted=<n>] [sums=<file>] [same=<file>] [profile=<file>] [textures=<folder>] [textures_out=<folder>] [pace=<n>]
//
// `skip`: fields that are played but not counted, 30 without it: they fill what is kept. `card=none` runs the lists without a backend.
// `slanted`: with a second set of targets for slanted surfaces, as the setting has it.
// `sums` writes a sum of every shown picture and of the memory at the end; `same` compares with such a file of another build.
// Both read every picture back, so the times of such a run say nothing. `profile` asks a second thread for the place of the first
// one a thousand times a second and writes which functions the time was spent in. The film is in main memory before the clock starts.
// `textures`: with the pictures of a mod, which another thread reads meanwhile. `textures_out` writes each texture of the film into a file, as the port does.
// `pace`: not faster than so many fields in a second, so that other threads have as much time between them as in the game.
#include "device.h"
#include "film.h"

#include "bytes.h"
#include "d3d11.h"
#include "replacements.h"

#include <windows.h>
#include <dbghelp.h>
#include <timeapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <streambuf>
#include <string>
#include <thread>

using namespace renderer;
namespace fs = std::filesystem;

namespace {

std::int64_t now() {
    LARGE_INTEGER count;
    QueryPerformanceCounter(&count);
    return count.QuadPart;
}
double milliseconds(std::int64_t ticks) {
    static const double each = [] {
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency(&frequency);
        return 1000.0 / static_cast<double>(frequency.QuadPart);
    }();
    return static_cast<double>(ticks) * each;
}

struct Numbers { // of one field
    enum Time { lists, draws, uploads, palettes, others, showing, waiting, time_count };
    enum Count { list, draw, primitive, vertex, upload, uploaded, palette, card_draws, card_uploads, card_bytes, count_count };
    std::array<std::int64_t, time_count> time{};
    std::array<std::uint64_t, count_count> count{};
};

class Nothing final : public Backend {
public:
    void draw(const Draw&) override {}
    void upload(const Upload&) override {}
    void copy(const Copy&) override {}
    std::vector<std::uint8_t> download(const Area& a) override {
        return std::vector<std::uint8_t>(std::size_t{a.width} * a.height * bits_in_transfer(a.format) / 8);
    }
    void load_palette(const PaletteLoad&) override {}
    void flush_textures() override {}
};

class Measured final : public Backend {
public:
    Measured(Backend& to, Numbers& numbers) : to_(to), n_(numbers) {}
    void draw(const Draw& d) override {
        ++n_.count[Numbers::draw], n_.count[Numbers::primitive] += d.indices.size() / corners(d.kind), n_.count[Numbers::vertex] += d.vertices.size();
        measure(Numbers::draws, [&] { to_.draw(d); });
    }
    void upload(const Upload& u) override {
        ++n_.count[Numbers::upload], n_.count[Numbers::uploaded] += u.data.size();
        measure(Numbers::uploads, [&] { to_.upload(u); });
    }
    void copy(const Copy& c) override { measure(Numbers::others, [&] { to_.copy(c); }); }
    std::vector<std::uint8_t> download(const Area& a) override { return to_.download(a); }
    void start_download(const Area& a) override { measure(Numbers::others, [&] { to_.start_download(a); }); }
    std::vector<std::uint8_t> finish_download() override { return to_.finish_download(); }
    void load_palette(const PaletteLoad& p) override {
        ++n_.count[Numbers::palette];
        measure(Numbers::palettes, [&] { to_.load_palette(p); });
    }
    void flush_textures() override { to_.flush_textures(); }

private:
    template <class Call>
    void measure(Numbers::Time what, const Call& call) {
        const auto began = now();
        call();
        n_.time[what] += now() - began;
    }
    Backend& to_;
    Numbers& n_;
};

// Reads from main memory and not from the disk.
class Bytes final : public std::streambuf {
public:
    explicit Bytes(std::vector<char> data) : data_(std::move(data)) { setg(data_.data(), data_.data(), data_.data() + data_.size()); }

private:
    pos_type seekoff(off_type by, std::ios::seekdir from, std::ios::openmode) override {
        const auto base = from == std::ios::beg ? eback() : from == std::ios::cur ? gptr() : egptr();
        setg(eback(), base + by, egptr());
        return gptr() - eback();
    }
    pos_type seekpos(pos_type to, std::ios::openmode which) override { return seekoff(to, std::ios::beg, which); }
    std::vector<char> data_;
};

// ---- Where the first thread is, a thousand times a second

class Profile {
public:
    Profile() : thread_(OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, GetCurrentThreadId())) {
        places_.reserve(1 << 22), ends_.reserve(1 << 18);
        timeBeginPeriod(1);
        watcher_ = std::jthread([this](const std::stop_token& stop) {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
            while (!stop.stop_requested()) {
                Sleep(1);
                if (active) sample();
            }
        });
    }
    ~Profile() {
        watcher_ = {};
        CloseHandle(thread_), timeEndPeriod(1);
    }
    Profile(const Profile&) = delete;
    Profile& operator=(const Profile&) = delete;
    std::atomic<bool> active = false;

    void write(const std::string& file) {
        watcher_ = {};
        const auto process = GetCurrentProcess();
        SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        SymInitialize(process, nullptr, TRUE);
        std::map<DWORD64, std::pair<std::string, std::string>> known; // function, line
        const auto name = [&](DWORD64 at) -> const std::pair<std::string, std::string>& {
            auto& n = known[at];
            if (!n.first.empty()) return n;
            alignas(SYMBOL_INFO) char space[sizeof(SYMBOL_INFO) + 512]{};
            auto& symbol = *reinterpret_cast<SYMBOL_INFO*>(space);
            symbol.SizeOfStruct = sizeof(SYMBOL_INFO), symbol.MaxNameLen = 500;
            IMAGEHLP_MODULE64 module{};
            module.SizeOfStruct = sizeof module;
            const std::string dll = SymGetModuleInfo64(process, at, &module) ? module.ModuleName : "?";
            IMAGEHLP_LINE64 line{};
            line.SizeOfStruct = sizeof line;
            DWORD64 beside = 0;
            DWORD column = 0;
            const bool own = SymGetLineFromAddr64(process, at, &column, &line);
            n.first = own && SymFromAddr(process, at, &beside, &symbol) ? symbol.Name : "[" + dll + "]";
            if (own) n.second = fs::path(line.FileName).filename().string() + ":" + std::to_string(line.LineNumber);
            return n;
        };
        std::map<std::string, std::size_t> inside, below, lines;
        std::size_t first = 0;
        for (const auto end : ends_) {
            std::set<std::string> seen;
            for (auto i = first; i < end; ++i) {
                const auto& [function, line] = name(places_[i]);
                if (i == first) ++inside[function], ++lines[line.empty() ? function : line];
                if (seen.insert(function).second) ++below[function];
            }
            first = end;
        }
        std::ofstream to(file);
        const auto table = [&](const char* title, const std::map<std::string, std::size_t>& counts, std::size_t most) {
            std::vector<std::pair<std::size_t, std::string>> sorted;
            for (const auto& [what, count] : counts) sorted.emplace_back(count, what);
            std::ranges::sort(sorted, std::greater{});
            to << title << " (" << ends_.size() << " samples)\n";
            for (std::size_t i = 0; i < std::min(most, sorted.size()); ++i) {
                char part[16];
                std::snprintf(part, sizeof part, "%6.2f%% ", 100.0 * static_cast<double>(sorted[i].first) / static_cast<double>(ends_.size()));
                to << part << sorted[i].second.substr(0, 180) << '\n';
            }
            to << '\n';
        };
        table("with everything they call", below, 70), table("in the function itself", inside, 50), table("lines", lines, 80);
        SymCleanup(process);
    }

private:
    void sample() {
        CONTEXT context{};
        context.ContextFlags = CONTEXT_FULL;
        if (SuspendThread(thread_) == static_cast<DWORD>(-1)) return;
        if (GetThreadContext(thread_, &context)) {
            // No memory may be asked for here: the other thread may hold the lock of the heap.
            for (int depth = 0; depth < 48 && context.Rip && places_.size() < places_.capacity(); ++depth) {
                places_.push_back(context.Rip);
                DWORD64 base = 0;
                const auto* function = RtlLookupFunctionEntry(context.Rip, &base, nullptr);
                if (!function) {
                    context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp), context.Rsp += 8;
                    continue;
                }
                void* data = nullptr;
                DWORD64 frame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, context.Rip, const_cast<PRUNTIME_FUNCTION>(function), &context, &data, &frame, nullptr);
            }
            if (ends_.size() < ends_.capacity()) ends_.push_back(places_.size());
        }
        ResumeThread(thread_);
    }
    HANDLE thread_;
    std::vector<DWORD64> places_;
    std::vector<std::size_t> ends_;
    std::jthread watcher_;
};

struct Options {
    fs::path film, textures, textures_out;
    std::string card = "nvidia", csv, sums, same, profile;
    unsigned scale = 4, slanted = 0, pace = 0;
    std::size_t fields = ~std::size_t{0}, skip = 30;
};

std::uint64_t sum_of_bytes(std::span<const std::uint8_t> data) {
    std::uint64_t sum = data.size();
    for (std::size_t i = 0; i + 8 <= data.size(); i += 8) sum = (sum ^ load<std::uint64_t>(data.data() + i)) * 0x100000001B3u;
    return sum;
}

int play(const Options& o) {
    Memory memory;
    std::ranges::copy(read_file(o.film / "start" / "vram.bin", Memory::size), memory.bytes().begin());
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    std::unique_ptr<Direct3D11> card;
    std::optional<Screen> screen;
    std::string name = "no backend";
    std::shared_ptr<Replacements> replacements;
    if (!o.textures.empty() || !o.textures_out.empty()) {
        std::vector<fs::path> folders;
        if (!o.textures.empty()) folders.push_back(o.textures);
        replacements = std::make_shared<Replacements>(Replacements::Options{folders, o.textures_out, {}});
    }
    Nothing nothing;
    if (o.card != "none") {
        name.clear();
        device = make_device(o.card, false, &name);
        device->GetImmediateContext(&context);
        card = std::make_unique<Direct3D11>(device.Get(), memory, o.scale, true, replacements);
        card->set_slanted(o.slanted);
        const bool exact = !o.sums.empty() || !o.same.empty();
        screen.emplace(device.Get(), exact ? 640 * o.scale : 1920, exact ? 448 * o.scale : 1440);
    }
    std::vector<char> data(static_cast<std::size_t>(fs::file_size(o.film / "film.bin")));
    std::ifstream(o.film / "film.bin", std::ios::binary).read(data.data(), static_cast<std::streamsize>(data.size()));
    Bytes bytes(std::move(data));
    std::istream input(&bytes);
    FilmReader reader(input, end_of_last_field(input));

    Numbers field;
    Measured measured(card ? static_cast<Backend&>(*card) : nothing, field);
    Recording state(o.film / "start", measured);
    std::vector<Numbers> fields;
    std::vector<std::uint32_t> numbers;
    std::vector<std::uint64_t> sums;
    std::optional<Profile> profile;
    if (!o.profile.empty()) profile.emplace();
    std::deque<ComPtr<ID3D11Query>> ends;

    FilmRecord r;
    const auto first_field = std::chrono::steady_clock::now();
    while (fields.size() < o.fields && reader.next(r, state.memory(), state.scratchpad())) {
        if (profile) profile->active = fields.size() >= o.skip;
        const auto began = now();
        if (r.kind == FilmRecord::Kind::list) {
            if (r.channel == 1) (void)state.run(r.kick);
            else state.run_packets(r.kick);
            field.time[Numbers::lists] += now() - began, ++field.count[Numbers::list];
            if (profile) profile->active = false;
            continue;
        }
        if (profile) profile->active = false;
        if (card) {
            card->show(decode_display(r.display), screen->view.Get(), {0, 0, screen->width, screen->height});
            ComPtr<ID3D11Query> end;
            const D3D11_QUERY_DESC what{D3D11_QUERY_EVENT, 0};
            succeed(device->CreateQuery(&what, &end), "CreateQuery");
            context->End(end.Get());
            context->Flush();
            ends.push_back(end);
            const auto waits = now();
            field.time[Numbers::showing] = waits - began;
            for (; ends.size() > 2; ends.pop_front()) // a swap chain lets nobody go further ahead either
                while (context->GetData(ends.front().Get(), nullptr, 0, 0) == S_FALSE) Sleep(0);
            field.time[Numbers::waiting] = now() - waits;
            const auto counts = card->take_counts();
            field.count[Numbers::card_draws] = counts.draws, field.count[Numbers::card_uploads] = counts.uploads;
            field.count[Numbers::card_bytes] = counts.uploaded_bytes;
            if (!o.sums.empty() || !o.same.empty()) sums.push_back(sum_of_bytes(screen->pixels(device.Get())));
        }
        fields.push_back(std::exchange(field, {})), numbers.push_back(r.field);
        if (o.pace) std::this_thread::sleep_until(first_field + fields.size() * std::chrono::nanoseconds(1'000'000'000 / o.pace));
    }
    if (profile) profile->write(o.profile);

    const auto first = std::min(o.skip, fields.size());
    const std::span<const Numbers> counted = std::span(fields).subspan(first);
    if (counted.empty()) throw std::runtime_error("the film is too short");
    const auto value = [](const Numbers& n, int what) {
        const auto t = [&](Numbers::Time time) { return milliseconds(n.time[time]); };
        const auto backend = t(Numbers::draws) + t(Numbers::uploads) + t(Numbers::palettes) + t(Numbers::others);
        const double all[]{t(Numbers::lists), t(Numbers::lists) - backend, t(Numbers::draws), t(Numbers::uploads), t(Numbers::palettes),
                           t(Numbers::others), t(Numbers::showing), t(Numbers::waiting), t(Numbers::lists) + t(Numbers::showing) + t(Numbers::waiting)};
        constexpr int times = std::size(all);
        return what < times ? all[what] : static_cast<double>(n.count[static_cast<std::size_t>(what - times)]);
    };
    constexpr const char* names[]{"lists, ms",      "  list, programs, packets", "  draws",       "  uploads",      "  palettes",
                                  "  copies, downloads", "show, ms",             "waiting, ms",   "all of the field, ms", "lists", "draws",
                                  "primitives",     "vertices",                  "uploads",       "bytes uploaded", "palette loads",
                                  "draws of the card", "uploads to the card",    "bytes to the card"};
    std::printf("%s, %s at factor %u: %zu fields, %u to %u\n%-28s %10s %10s %10s %10s\n", o.film.filename().string().c_str(), name.c_str(), o.scale,
                counted.size(), numbers[first], numbers.back(), "", "mean", "median", "95 %", "most");
    for (int what = 0; what < static_cast<int>(std::size(names)); ++what) {
        std::vector<double> all;
        double sum = 0;
        for (const auto& n : counted) all.push_back(value(n, what)), sum += all.back();
        std::ranges::sort(all);
        const auto at = [&](double part) { return all[static_cast<std::size_t>(part * static_cast<double>(all.size() - 1))]; };
        const int digits = what < 9 ? 3 : 0;
        std::printf("%-28s %10.*f %10.*f %10.*f %10.*f\n", names[what], digits, sum / static_cast<double>(all.size()), digits, at(0.5), digits, at(0.95), digits, all.back());
    }
    if (replacements) {
        for (const auto& lines : replacements->report())
            for (const auto& line : lines) std::printf("%s\n", line.c_str());
        for (const auto& line : replacements->written()) std::printf("%s\n", line.c_str());
        const auto stock = replacements->stock();
        std::printf("%zu pictures with %.0f MB are on the card\n", stock.pictures, static_cast<double>(stock.bytes) / (1 << 20));
    }
    if (!o.csv.empty()) {
        std::ofstream to(o.csv);
        to << "field";
        for (const auto* n : names) to << ",\"" << n << '"';
        for (std::size_t i = 0; i < fields.size(); ++i) {
            to << '\n' << numbers[i];
            for (int what = 0; what < static_cast<int>(std::size(names)); ++what) to << ',' << value(fields[i], what);
        }
        to << '\n';
    }
    if (o.sums.empty() && o.same.empty()) return 0;
    if (card) card->write_back();
    sums.push_back(sum_of(memory));
    if (!o.sums.empty()) {
        std::ofstream to(o.sums);
        for (const auto sum : sums) to << sum << '\n';
        if (!to) throw std::runtime_error("cannot write to " + o.sums);
    }
    if (o.same.empty()) return 0;
    std::ifstream from(o.same);
    std::size_t different = 0, read = 0;
    for (std::uint64_t sum; from >> sum; ++read)
        if (read >= sums.size() || sum != sums[read]) {
            if (!different++) std::printf("the first difference: %s\n", read + 1 >= sums.size() ? "the memory at the end" : ("field " + std::to_string(numbers[read])).c_str());
        }
    std::printf("%zu of %zu sums differ%s\n", different, sums.size(), read == sums.size() ? "" : ", and the file has another number of them");
    return different || read != sums.size();
}

} // namespace

int main(int count, char** arguments) try {
    Options o;
    for (int i = 1; i < count; ++i) {
        const std::string text = arguments[i];
        const auto split = text.find('=');
        const auto name = text.substr(0, split), value = split == std::string::npos ? "" : text.substr(split + 1);
        if (split == std::string::npos && o.film.empty()) o.film = text;
        else if (name == "card") o.card = value;
        else if (name == "scale") o.scale = static_cast<unsigned>(std::stoul(value));
        else if (name == "slanted") o.slanted = static_cast<unsigned>(std::stoul(value));
        else if (name == "fields") o.fields = std::stoul(value);
        else if (name == "skip") o.skip = std::stoul(value);
        else if (name == "csv") o.csv = value;
        else if (name == "sums") o.sums = value;
        else if (name == "same") o.same = value;
        else if (name == "profile") o.profile = value;
        else if (name == "textures") o.textures = value;
        else if (name == "textures_out") o.textures_out = value;
        else if (name == "pace") o.pace = static_cast<unsigned>(std::stoul(value));
        else throw std::invalid_argument("unknown: " + text);
    }
    if (o.film.empty()) throw std::invalid_argument("film_speed <film folder> [card=nvidia] [scale=4] [fields=<n>] [skip=30] [slanted=0] [csv=<file>] [sums=<file>] [same=<file>] [profile=<file>] [textures=<folder>] [textures_out=<folder>] [pace=<n>]");
    return play(o);
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 2;
}
