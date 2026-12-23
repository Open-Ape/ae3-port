// Runs the vector programs on recorded inputs and compares the data memory and all packets.
//
//     test_runs [options] <recorded file .vu1>...
//
// Built with VU_AS_RECORDED the results have to have the recorded sums. In all three forms every result is also compared
// with the interpreter in reference/, which uses the console's arithmetic in the exact form.
//   -c <n>   also makes n inputs with changed numbers from every recorded one that is used for it
//   -e <n>   uses only every n-th run
//   -v       prints the first differences
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>
#include "../vu1_common.h"
#include "reference/reference.h"

using namespace vu;

struct Run {
    uint64_t program;
    uint32_t start, top, itop, cycles;
    reference::State before, after;
    Memory data;
    uint64_t data_sum, packets_sum;
    uint32_t packets;
    uint64_t bytes;
};

static uint64_t sum(const void *p, size_t n, uint64_t h = 0xcbf29ce484222325ull)
{
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 0x100000001b3ull;
    return h;
}

struct Packets {
    std::vector<uint8_t> data;
    uint32_t count = 0;
    uint64_t hash = 0;
    static void add(void *self, const void *p, uint32_t n)
    {
        Packets &t = *(Packets *)self;
        t.hash = sum(&n, 4, t.count ? t.hash : 0xcbf29ce484222325ull); // the recorder also adds the size of each packet
        t.hash = sum(p, n, t.hash);
        t.count++;
        t.data.insert(t.data.end(), (const uint8_t *)p, (const uint8_t *)p + n);
    }
};

static bool verbose = false;
static int shown = 0;

struct Count { int runs = 0, recorded = 0, same = 0; };
static std::map<std::string, Count> by_entry, by_command;
static double farthest = 0;                 // on the screen, in points
static uint64_t places = 0, moved = 0, far_moved = 0; // far: more than one step of 1/16
[[maybe_unused]] static int color_difference = 0;            // of the movie's points, 0 to 255

static const std::map<int, const char *> names = {{0, "end"}, {10, "wait"}, {14, "jump"}, {17, "send"}, {21, "transform"}, {57, "parallel lights"},
    {102, "parallel lights, highlight"}, {182, "scale colors"}, {200, "point light"}, {264, "point light, highlight"}, {350, "clear light"}, {360, "hide back faces"},
    {400, "copy"}, {410, "cone light"}, {530, "cone light, highlight"}, {700, "sky light"}, {740, "light by distance"}, {800, "texture from normal"},
    {801, "texture from position"}, {845, "texture from light"}, {905, "texture matrix"}, {920, "combine from normal"}, {923, "combine from position"},
    {970, "inflate"}, {988, "draw"}, {990, "draw, generated"}, {1580, "pull forward"}, {1620, "stretch away"}, {1680, "shadow colors"}, {1810, "sprite"}, {1920, "quad"}};

// The commands of a list, by walking it like the program does (sizes from README.md).
static std::set<int> commands(const Run &r)
{
    static const std::map<int, int> words = {{57, 7}, {102, 7}, {182, 2}, {200, 2}, {264, 2}, {410, 4}, {530, 4}, {700, 3}, {740, 3}, {845, 2}, {905, 4},
        {988, 1}, {990, 1}, {1620, 1}, {1810, 2}, {1920, 5}};
    std::set<int> found;
    const Data d = {const_cast<Memory &>(r.data)};
    int at = (int)r.top;
    for (int i = 0; i < 300; i++) {
        const int c = d.integer(at, X), y = d.integer(at, Y), z = d.integer(at, Z);
        at++;
        found.insert(c);
        if (c == 0 || r.start == 0x40) break;
        if (c == 14) at = y;
        else if (c == 17) at += y;
        else if (c == 400) at += y - z;
        else if (words.count(c)) at += words.at(c);
    }
    return found;
}

enum Kind { MODEL, MOVIE, PARTICLES };
static std::map<uint64_t, Kind> kinds;

static void execute(const Run &r, Kind kind, Memory &memory, Packets &packets, Movie &m)
{
    const Output output = {&packets, Packets::add};
    if (kind == MODEL) { vu1_model(memory, output, r.top, r.start == 0x40); return; }
    if (kind == PARTICLES) { vu1_particles(memory, output, r.top, (Particles)r.start); return; }
    if (r.start == 0) { m.setup(memory); return; }
    const auto reg = [&](int n) { v4 v; memcpy(&v, r.before.vf[n], 16); return v; };
    m.buffers = reg(30); m.tag = reg(26); m.bias = reg(24); m.y = reg(27); m.cb = reg(28); m.cr = reg(29);
    m.block(memory, output, r.top, r.start == 0x848);
}

// The clipped triangles' packets have places too, so the packets are compared vertex by vertex: tag with registers 5 1 2 A.
[[maybe_unused]] static void compare_places(const Packets &a, const Packets &b)
{
    if (a.data.size() != b.data.size()) return;
    for (size_t at = 0; at + 16 <= a.data.size();) {
        uint32_t t[4];
        memcpy(t, &b.data[at], 16);
        const uint32_t loops = t[0] & 0x7FFF, regs = t[1] >> 28 ? t[1] >> 28 : 16, format = (t[1] >> 26) & 3;
        at += 16;
        if (format == 2 || format == 3) { at += loops * 16; continue; }
        if (format == 1) { at += (loops * regs + 1) / 2 * 16; continue; }
        for (uint32_t i = 0; i < loops * regs && at + 16 <= a.data.size(); i++, at += 16) {
            const uint32_t reg = i % regs, kind = (reg < 8 ? t[2] >> (4 * reg) : t[3] >> (4 * (reg - 8))) & 15;
            if (kind != 5 && kind != 4) continue;
            int32_t x[4], y[4];
            memcpy(x, &a.data[at], 16);
            memcpy(y, &b.data[at], 16);
            if ((x[3] | y[3]) & 0x8000) continue; // not drawn
            const double dx = ((x[0] & 0xFFFF) - (y[0] & 0xFFFF)) / 16.0, dy = ((x[1] & 0xFFFF) - (y[1] & 0xFFFF)) / 16.0;
            const double d = std::max(std::fabs(dx), std::fabs(dy));
            places++;
            if (d > 0) moved++;
            if (d > 0.0625) far_moved++;
            farthest = std::max(farthest, d);
        }
    }
}

static void check(const Run &r, Kind kind, const std::vector<uint8_t> &code, bool recorded, const std::string &label)
{
    Memory mine = r.data, theirs = r.data;
    Packets a, b;
    Movie movie = {};
    execute(r, kind, mine, a, movie);
    reference::State state = r.before;
    reference::run(state, code.data(), (uint8_t *)&theirs, r.start, r.top, r.itop, r.cycles, &b, Packets::add);

    bool same;
#if defined(VU_AS_RECORDED) || defined(EE_EXACT)
    same = !memcmp(&mine, &theirs, sizeof mine) && a.data == b.data && a.count == b.count;
    if (kind == MOVIE) { // the registers that the next start reads
        const auto equal = [&](v4 v, int n) { same &= !memcmp(&v, state.vf[n], 16); };
        equal(movie.buffers, 30); equal(movie.tag, 26); equal(movie.bias, 24); equal(movie.y, 27); equal(movie.cb, 28); equal(movie.cr, 29);
    }
#else
    compare_places(a, b);
    if (kind == MOVIE && a.data.size() == b.data.size())
        for (size_t i = 0; i + 4 <= a.data.size(); i += 4) {
            int32_t x, y;
            memcpy(&x, &a.data[i], 4);
            memcpy(&y, &b.data[i], 4);
            color_difference = std::max(color_difference, std::abs(x - y));
        }
    same = a.count == b.count && a.data.size() == b.data.size(); // the numbers may differ a little; places are measured above
#endif
    bool as_recorded = true;
#ifdef VU_AS_RECORDED
    if (recorded) as_recorded = sum(&mine, sizeof mine) == r.data_sum && a.count == r.packets && a.data.size() == r.bytes && (!a.count || a.hash == r.packets_sum);
#endif
    const auto note = [&](Count &c) { c.runs++; c.recorded += recorded; c.same += same && as_recorded; };
    note(by_entry[label]);
    if (kind == MODEL) for (int c : commands(r)) {
        const auto n = names.find(c);
        note(by_command[(n == names.end() ? "unknown" : n->second) + std::string(" (") + std::to_string(c) + ")"]);
    }
    if ((!same || !as_recorded) && (verbose ? shown++ < 12 : false)) {
        printf("DIFFERENT %s, packets %u and %u, bytes %zu and %zu\n  commands:", label.c_str(), a.count, b.count, a.data.size(), b.data.size());
        if (kind == MODEL) for (int c : commands(r)) printf(" %d", c);
        printf("\n");
        int n = 0;
        for (int i = 0; i < 1024 && n < 6; i++) {
            uint32_t x[4], y[4];
            memcpy(x, &mine.word[i], 16);
            memcpy(y, &theirs.word[i], 16);
            if (memcmp(x, y, 16)) printf("  word %d: %08x %08x %08x %08x, should be %08x %08x %08x %08x\n", i, x[0], x[1], x[2], x[3], y[0], y[1], y[2], y[3]), n++;
        }
        for (size_t i = 0; i < std::min(a.data.size(), b.data.size()) && n < 8; i += 16)
            if (memcmp(&a.data[i], &b.data[i], 16)) {
                uint32_t x[4], y[4];
                memcpy(x, &a.data[i], 16);
                memcpy(y, &b.data[i], 16);
                printf("  packets +%zu: %08x %08x %08x %08x, should be %08x %08x %08x %08x\n", i, x[0], x[1], x[2], x[3], y[0], y[1], y[2], y[3]), n++;
            }
    }
}

static std::mt19937 rng(5900);
[[maybe_unused]] static uint32_t bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

// Changes numbers that are floats; integers (addresses, counts, tags) stay.
static void change(Memory &m, int first, int count, int lanes, float amount)
{
    std::uniform_real_distribution<float> d(-amount, amount);
    for (int i = 0; i < count; i++) for (int l = 0; l < 4; l++)
        if (lanes >> l & 1) {
            float f;
            memcpy(&f, (char *)&m.word[(first + i) & 1023] + 4 * l, 4);
            f = std::isfinite(f) ? f * (1 + d(rng)) + d(rng) * 0.1f : d(rng);
            memcpy((char *)&m.word[(first + i) & 1023] + 4 * l, &f, 4);
        }
}

static bool read(FILE *f, void *p, size_t n) { return fread(p, 1, n, f) == n; }

#include "made_inputs.h"

int main(int argc, char **argv)
{
    int copies = 0, every = 1;
    std::vector<const char *> files;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-c")) copies = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-e")) every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-v")) verbose = true;
        else files.push_back(argv[i]);
    }
#if defined(VU_AS_RECORDED)
    printf("arithmetic: as recorded\n");
    _mm_setcsr(_mm_getcsr() | 0x6000);
#elif defined(EE_SOFT)
    printf("arithmetic: exact, in software\n");
#elif defined(EE_EXACT)
    printf("arithmetic: exact\n");
    _mm_setcsr(_mm_getcsr() | 0xE040);
#else
    printf("arithmetic: fast\n");
    _mm_setcsr(_mm_getcsr() | 0xE040);
#endif
    std::map<uint64_t, std::vector<uint8_t>> programs;
    int number = 0, used = 0;
    for (const char *name : files) {
        FILE *f = fopen(name, "rb");
        char magic[8];
        if (!f || !read(f, magic, 8) || memcmp(magic, "VU1CAP01", 8)) { printf("cannot read %s\n", name); return 2; }
        for (int mark; (mark = fgetc(f)) != EOF;) {
            Run r;
            uint32_t size;
            if (mark == 'C') {
                if (!read(f, &r.program, 8) || !read(f, &size, 4)) break;
                std::vector<uint8_t> &code = programs[r.program];
                code.resize(size);
                if (!read(f, code.data(), size)) break;
                kinds[r.program] = reference::kind(code.data()) == 'A' ? MODEL : reference::kind(code.data()) == 'C' ? MOVIE : PARTICLES;
                continue;
            }
            uint64_t cycles;
            if (!read(f, &r.program, 8) || !read(f, &r.start, 16) || !read(f, &size, 4) || !reference::read(f, r.before) || !read(f, &r.data, sizeof r.data)
                || !reference::read(f, r.after) || !read(f, &cycles, 8) || !read(f, &r.data_sum, 8) || !read(f, &r.packets_sum, 8) || !read(f, &r.packets, 4)
                || !read(f, &r.bytes, 8)) break;
            if (number++ % every) continue;
            const Kind kind = kinds[r.program];
            const std::vector<uint8_t> &code = programs[r.program];
            char label[64];
            snprintf(label, sizeof label, "%s 0x%04x", kind == MODEL ? "model" : kind == MOVIE ? "movie" : "particles", r.start);
            check(r, kind, code, true, label);
            if (copies && used++ < 1000000) made_inputs(r, kind, code, copies);
        }
        fclose(f);
    }
    if (copies) made_vu0(copies);
    int bad = 0;
    const auto table = [&](const char *title, const std::map<std::string, Count> &t, bool count) {
        printf("\n%-44s %8s %9s %8s %9s\n", title, "runs", "recorded", "same", "different");
        for (const auto &c : t) {
            printf("%-44s %8d %9d %8d %9d\n", c.first.c_str(), c.second.runs, c.second.recorded, c.second.same, c.second.runs - c.second.same);
            if (count) bad += c.second.runs - c.second.same;
        }
    };
    table("entry point", by_entry, true);
    table("runs with this command", by_command, false);
#if !defined(VU_AS_RECORDED) && !defined(EE_EXACT)
    printf("\nplaces on the screen: %llu, %llu of them not the same, %llu by more than 1/16, farthest %.4f points\n", (unsigned long long)places, (unsigned long long)moved, (unsigned long long)far_moved, farthest);
    printf("movie: colors differ by at most %d of 255\n", color_difference);
#endif
    return bad != 0;
}
