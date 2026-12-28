// Checks ee.h and ee_builtins.cpp, first against results recorded on real consoles, then against plain code
// written here a second time (integer loops, ps2float lane by lane) with edge and random values.
//
//     test_ee <folder "tests" of ps2autotests> [-v]
//
// Exit code 0: no failure. Every line of the table is one instruction:
// cases from the console, other cases, failures of both kinds.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "../ee_state.h"
#ifndef EE_SOFT
#include "../ps2float/ps2float.h" // here only for the expectations
#endif
#include "ee_shim.h"
extern "C" __ee_b16 __builtin_mips5900_paddb(__ee_b16, __ee_b16); // used by the sources, missing in ee_shim.h

using std::string;
using std::vector;

[[maybe_unused]] static void unused_shim() { (void)__ee_mn; (void)__ee_mx; }
struct Count { int console = 0, other = 0, console_bad = 0, other_bad = 0; };
static std::map<string, Count> counts;
static std::map<string, int> shown, skipped;
static bool verbose = false;

typedef uint32_t W4[4];
struct Q { uint32_t w[4]; };
static Q q(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return {{a, b, c, d}}; }
static ee_v4 vec(const Q &x) { ee_v4 v; memcpy(&v, x.w, 16); return v; }
static Q bits(ee_v4 v) { Q x; memcpy(x.w, &v, 16); return x; }
template <class T> static Q bits_of(T v) { Q x; memcpy(x.w, &v, 16); return x; }
static bool same(const Q &a, const Q &b) { return !memcmp(a.w, b.w, 16); }
static uint64_t low(const Q &x) { return x.w[0] | (uint64_t)x.w[1] << 32; }
static string hex(const Q &x) { char s[40]; snprintf(s, sizeof s, "%08x %08x %08x %08x", x.w[3], x.w[2], x.w[1], x.w[0]); return s; }
static string hex(uint64_t x) { char s[20]; snprintf(s, sizeof s, "%llx", (unsigned long long)x); return s; }

static void result(const string &name, bool console, bool good, const string &what)
{
    Count &c = counts[name];
    (console ? c.console : c.other)++;
    if (good) return;
    (console ? c.console_bad : c.other_bad)++;
    if (verbose || shown[name]++ < 4) printf("  FAILED %s: %s\n", name.c_str(), what.c_str());
}

// The fast form may be wrong in the last bits. It must have the right sign, be zero where the console has zero,
// and be large where the console is large. An operand with exponent 255 is limited to 7F7FFFFF: then up to a factor of 4.
static bool close_enough(uint32_t want, uint32_t got, bool huge_input)
{
#ifdef EE_EXACT
    (void)huge_input;
    return want == got;
#else
    if (want == got) return true;
    if ((want ^ got) >> 31) return false;
    const int64_t a = want & 0x7FFFFFFF, b = got & 0x7FFFFFFF, d = a > b ? a - b : b - a;
    if ((a >> 23) == 0 || (b >> 23) == 0) return (a >> 23) <= 1 && (b >> 23) <= 1;
    return huge_input || a >= 0x7F7FFFFF ? d <= 2 << 23 : d <= 4; // 7F7FFFFF itself becomes 7FFFFFFF
#endif
}
static bool huge(uint32_t u) { return (u & 0x7F800000) == 0x7F800000; }

// ---------------------------------------------------------------- recordings

static const std::map<string, Q> quads = {
    {"C_ZERO", {{0, 0, 0, 0}}}, {"C_S16_MAX", {{0x7FFF, 0, 0, 0}}}, {"C_S16_MIN", {{0xFFFF8000, ~0u, ~0u, ~0u}}},
    {"C_S32_MAX", {{0x7FFFFFFF, 0, 0, 0}}}, {"C_S32_MIN", {{0x80000000, ~0u, ~0u, ~0u}}}, {"C_S64_MAX", {{~0u, 0x7FFFFFFF, 0, 0}}},
    {"C_S64_MIN", {{0, 0x80000000, ~0u, ~0u}}}, {"C_NEGONE", {{~0u, ~0u, ~0u, ~0u}}}, {"C_ONE", {{1, 0, 0, 0}}},
    {"C_GARBAGE1", {{0x1337, 0x1338, 0x1339, 0x133A}}}, {"C_GARBAGE2", {{0xDEADBEEF, 0xDEADBEEE, 0xDEADBEED, 0xDEADBEEC}}},
    {"C_P_S8_A", {{0x80808080, 0xFFFFFFFF, 0x12345678, 0x7F7F7F7F}}}, {"C_P_S8_B", {{0x80FF127F, 0xFF807F34, 0x567F80FF, 0x7F78FF80}}},
    {"C_P_S16_A", {{0x80008000, 0xFFFFFFFF, 0x12345678, 0x7FFF7FFF}}}, {"C_P_S16_B", {{0x8000FFFF, 0x12347FFF, 0xFFFF8000, 0x7FFF5678}}},
    {"C_P_S32_A", {{0x80000000, 0xFFFFFFFF, 0x12345678, 0x7FFFFFFF}}}, {"C_P_S32_B", {{0xFFFFFFFF, 0x80000000, 0x7FFFFFFF, 0x12345678}}},
    {"C_P_S32_C", {{0x80000000, 0xFFFFFFFF, 0x12345678, 0x7FFFFFFF}}}, {"C_P_S32_D", {{0x7FFFFFFF, 0x12345678, 0xFFFFFFFF, 0x80000000}}},
    {"C_P_S32_E", {{0x00000000, 0x7FFFFFFF, 0xFFFFFFFF, 0x80000000}}}, {"C_P_S32_F", {{0xFFFFFFFF, 0x80000000, 0x00000000, 0x7FFFFFFF}}},
    {"C_TWOTWOTWOTWO", {{2, 2, 2, 2}}}, {"C_ONEONEONEONE", {{1, 1, 1, 1}}}};
static const std::map<string, uint32_t> floats = {
    {"CF_ZERO", 0}, {"CF_NEGZERO", 0x80000000}, {"CF_MAX", 0x7FFFFFFF}, {"CF_MIN", 0xFFFFFFFF}, {"CF_MAX_MANTISSA", 0x3FFFFFFF},
    {"CF_MAX_EXP", 0x7F800001}, {"CF_MIN_EXP", 1}, {"CF_NEGONE", 0xBF800000}, {"CF_ONE", 0x3F800000}, {"CF_GARBAGE1", 0x1337}, {"CF_GARBAGE2", 0xDEADBEEF}};

struct Row { string op, args, result; bool to_zero; };
static string root;

static vector<string> read_lines(const string &file)
{
    std::ifstream in(root + "/" + file);
    vector<string> lines;
    for (string s; std::getline(in, s);) {
        if (!s.empty() && s.back() == '\r') s.pop_back();
        lines.push_back(s);
    }
    if (lines.empty()) { printf("cannot read %s/%s\n", root.c_str(), file.c_str()); exit(2); }
    return lines;
}
static vector<Row> read_rows(const string &file) // "  op args: result"
{
    vector<Row> rows;
    for (const string &s : read_lines(file)) {
        const size_t colon = s.find(": ");
        if (s.compare(0, 2, "  ") || colon == string::npos) continue;
        const size_t space = s.find(' ', 2);
        if (space == string::npos || space > colon) continue;
        const string args = s.substr(space + 1, colon - space - 1);
        rows.push_back({s.substr(2, space - 2), args, s.substr(colon + 2), args.compare(0, 2, "->") == 0});
    }
    return rows;
}
static Q parse_quad(const string &s)
{
    Q x = {};
    if (sscanf(s.c_str(), "%x %x %x %x", &x.w[3], &x.w[2], &x.w[1], &x.w[0]) != 4) printf("cannot read \"%s\"\n", s.c_str());
    return x;
}
static vector<string> split(const string &s)
{
    vector<string> v;
    std::stringstream in(s);
    for (string t; std::getline(in, t, ',');) v.push_back(t.substr(t.find_first_not_of(' ')));
    return v;
}
// A number of the integer tests: 32 bits, sign-extended to 64; the vector tests copy it to the upper half.
static Q parse_operand(const string &s, bool twice)
{
    const auto it = quads.find(s);
    if (it != quads.end()) return it->second;
    const uint32_t lo = (uint32_t)std::stoll(s), hi = (int32_t)lo < 0 ? ~0u : 0;
    return twice ? q(lo, hi, lo, hi) : q(lo, hi, 0, 0);
}
static uint32_t parse_float(string s)
{
    const auto it = floats.find(s);
    return it != floats.end() ? it->second : (uint32_t)std::stoul(s, nullptr, 16);
}

typedef ee_v4 (*V2)(ee_v4, ee_v4);
#define MMI_LIST(X) X(ppacw) X(ppach) X(ppacb) X(pextlw) X(pextuw) X(pextlh) X(pextuh) X(pextlb) X(pextub) X(pcpyld) X(pcpyud) X(pinteh) \
    X(pand) X(por) X(pxor) X(pnor) X(paddw) X(paddh) X(paddb) X(psubw) X(psubb) X(pceqw) X(pceqb) X(pmaxw) X(pminw) X(pmaxh) X(pminh)
#define PAIR(n) {#n, ee_##n},
static const std::map<string, V2> mmi = {MMI_LIST(PAIR)};
static const std::map<string, std::function<uint64_t(uint64_t, uint64_t)>> alu = {
    {"addu", ee_addu}, {"subu", ee_subu}, {"daddu", ee_daddu}, {"and", ee_and}, {"or", ee_or}, {"xor", ee_xor}, {"nor", ee_nor},
    {"sltu", ee_sltu}, {"dsllv", ee_dsllv}};
static const std::map<string, std::function<uint64_t(uint64_t, int)>> alui = {
    {"addiu", [](uint64_t a, int i) { return ee_addiu(a, (int16_t)i); }}, {"daddiu", [](uint64_t a, int i) { return ee_daddiu(a, (int16_t)i); }},
    {"andi", [](uint64_t a, int i) { return ee_andi(a, (uint32_t)i); }}, {"ori", [](uint64_t a, int i) { return ee_ori(a, (uint32_t)i); }},
    {"xori", [](uint64_t a, int i) { return ee_xori(a, (uint32_t)i); }}, {"sltiu", [](uint64_t a, int i) { return ee_sltiu(a, (int16_t)i); }},
    {"sll", ee_sll}, {"srl", ee_srl}, {"dsll32", ee_dsll32}, {"dsrl32", ee_dsrl32}};

static void console_mmi()
{
    for (const char *file : {"arithmetic", "compare", "logic", "muldiv", "shuffle"})
        for (const Row &r : read_rows(string("cpu/ee_simd/") + file + ".expected")) {
            if (r.to_zero) continue;
            const vector<string> a = split(r.args);
            const Q want = r.op == "phmadh" || mmi.count(r.op) || r.op == "pcpyh" || r.op == "prot3w" || r.op == "psllw" || r.op == "psraw" || r.op == "plzcw"
                ? parse_quad(r.result) : Q{};
            Q got;
            if (mmi.count(r.op)) got = bits(mmi.at(r.op)(vec(parse_operand(a[0], true)), vec(parse_operand(a[1], true))));
            else if (r.op == "pcpyh") got = bits(ee_pcpyh(vec(parse_operand(a[0], true))));
            else if (r.op == "prot3w") got = bits(ee_prot3w(vec(parse_operand(a[0], true))));
            else if (r.op == "psllw") got = bits(ee_psllw(vec(parse_operand(a[0], true)), std::stoi(a[1])));
            else if (r.op == "psraw") got = bits(ee_psraw(vec(parse_operand(a[0], true)), std::stoi(a[1])));
            else if (r.op == "plzcw") {
                const Q old = quads.count(a[0]) ? quads.at("C_GARBAGE1") : parse_operand(std::to_string(0x1337), true);
                got = bits(ee_vec(ee_setlo(ee_gpr(vec(old)), ee_plzcw(low(parse_operand(a[0], true))))));
            } else if (r.op == "phmadh") {
                ee_v4 lo, hi;
                got = bits(ee_phmadh(vec(parse_operand(a[0], true)), vec(parse_operand(a[1], true)), lo, hi));
                unsigned long long h0, h1, l0, l1;
                const string tail = r.result.substr(r.result.find("H:"));
                sscanf(tail.c_str(), "H: %llx %llx L: %llx %llx", &h0, &h1, &l0, &l1);
                result("phmadh", true, same(bits(lo), q((uint32_t)l0, (uint32_t)(l0 >> 32), (uint32_t)l1, (uint32_t)(l1 >> 32)))
                    && same(bits(hi), q((uint32_t)h0, (uint32_t)(h0 >> 32), (uint32_t)h1, (uint32_t)(h1 >> 32))), r.args + " HI/LO " + hex(bits(hi)) + " / " + hex(bits(lo)));
            } else { skipped[r.op]++; continue; }
            result(r.op, true, same(got, want), r.args + ": " + hex(got) + ", console " + hex(want));
        }
    // Shift amount.
    const Q p1 = q(0x12345678, 0x9ABCDEF0, 0x11223344, 0xDEADBEEF), p2 = q(0xAABBCCDD, 0x12121212, 0xFFFFFFFF, 0x1337C0DE);
    for (const Row &r : read_rows("cpu/ee_simd/funnel.expected")) {
        uint32_t got;
        const size_t paren = r.result.find('(');
        const Q want = parse_quad(paren == string::npos ? r.result : r.result.substr(paren + 1));
        const char *n = r.args.c_str();
        if (r.op == "qdsrv") {
            const Q v = bits(ee_qfsrv(vec(p1), vec(p2), ee_mtsab(0, std::stoi(r.args))));
            result("qfsrv", true, same(v, want), r.args + ": " + hex(v));
            continue;
        }
        if (r.op == "mtsa") {
            const Q v = bits(ee_qfsrv(vec(p1), vec(p1), ee_mtsa(1)));
            result("mtsa", true, same(v, want), r.args + ": " + hex(v));
            continue;
        }
        int x = 0, imm = 0;
        if (r.op == "mfsa") got = ee_mtsa(quads.count(r.args) ? low(quads.at(r.args)) : (uint64_t)std::stol(r.args, nullptr, 0));
        else {
            if (sscanf(n, "%d ^ %d", &x, &imm) != 2) { x = 0; if (sscanf(n, "%d", &imm) != 1) imm = 1; }
            got = r.op == "mtsab" ? ee_mtsab((uint64_t)x, imm) : ee_mtsah((uint64_t)x, imm);
        }
        const Q v = bits(ee_vec(ee_setlo(ee_gpr(vec(q(0, 0, 0x1234ABCD, 0))), ee_mfsa(got))));
        result(r.op, true, same(v, want), r.args + ": " + hex(v) + ", console " + hex(want));
    }
}

static void console_integer()
{
    const Q old = quads.at("C_GARBAGE1");
    for (const Row &r : read_rows("cpu/ee/alu.expected")) {
        if (r.to_zero) continue;
        const vector<string> a = split(r.args);
        const Q want = parse_quad(r.result);
        uint64_t got;
        // "old" is what the destination held: 1337 or the four words of C_GARBAGE1; its upper half stays in every case.
        // Only in the first rows of the file (addu with numbers) nothing had been there yet: 0.
        const bool first = r.op == "addu" && !quads.count(a[0]);
        const Q dest = quads.count(a[0]) ? old : q(0x1337, 0, first ? 0 : old.w[2], first ? 0 : old.w[3]);
        if (alu.count(r.op)) got = alu.at(r.op)(low(parse_operand(a[0], false)), low(parse_operand(a[1], false)));
        else if (alui.count(r.op)) got = alui.at(r.op)(low(parse_operand(a[0], false)), std::stoi(a[1]));
        else if (r.op == "lui") got = ee_lui((uint32_t)std::stoi(a[0]));
        else if (r.op == "movn" || r.op == "movz") {
            const bool move = (low(parse_operand(a[1], false)) != 0) == (r.op == "movn");
            got = move ? low(parse_operand(a[0], false)) : low(dest);
        } else { skipped[r.op]++; continue; }
        const Q v = bits(ee_vec(ee_setlo(ee_gpr(vec(dest)), got)));
        result(r.op, true, same(v, want), r.args + ": " + hex(v) + ", console " + hex(want));
    }
    for (const Row &r : read_rows("cpu/ee/muldiv.expected")) {
        if (r.to_zero) continue;
        const auto calculates = r.op == "mult" ? ee_mult : r.op == "div" ? ee_div : nullptr;
        if (!calculates) { skipped[r.op]++; continue; }
        const vector<string> a = split(r.args);
        uint64_t lo = 0, hi = 0;
        calculates(low(parse_operand(a[0], false)), low(parse_operand(a[1], false)), lo, hi);
        unsigned long long h0, h1, l0, l1;
        sscanf(r.result.substr(r.result.find("H:")).c_str(), "H: %llx %llx L: %llx %llx", &h0, &h1, &l0, &l1);
        const bool arrived = r.op == "div" || low(parse_quad(r.result)) == lo; // mult has a destination as well
        result(r.op, true, lo == l0 && hi == h0 && arrived, r.args + ": " + hex(hi) + " " + hex(lo));
    }
    // Memory.
    alignas(16) const uint32_t pattern[3][4] = {{0x45678123, 0x9ABCDEF0, 0xDEADBEEF, 0xC0DE1337}, {0x23456789, 0xABCDEF01, 0xBEEFDEAD, 0xC0DEC0DE}, {0x8899AABB, 0xCCDDEEFF, 0x00112233, 0x44556677}};
    alignas(16) uint32_t buffer[3][4];
    std::map<string, int> seen;
    const std::map<string, std::function<uint64_t(uint64_t, uint64_t)>> loads = {
        {"lb", [](uint64_t a, uint64_t) { return ee_lb(a); }}, {"lbu", [](uint64_t a, uint64_t) { return ee_lbu(a); }}, {"lh", [](uint64_t a, uint64_t) { return ee_lh(a); }},
        {"lhu", [](uint64_t a, uint64_t) { return ee_lhu(a); }}, {"lw", [](uint64_t a, uint64_t) { return ee_lw(a); }}, {"lwu", [](uint64_t a, uint64_t) { return ee_lwu(a); }},
        {"ld", [](uint64_t a, uint64_t) { return ee_ld(a); }}, {"lwl", ee_lwl}, {"lwr", ee_lwr}};
    const std::map<string, std::function<void(uint64_t, uint64_t)>> stores = {{"sb", ee_sb}, {"sh", ee_sh}, {"sw", ee_sw}, {"sd", ee_sd}, {"swl", ee_swl}, {"swr", ee_swr}};
    for (const Row &r : read_rows("cpu/ee/lsu.expected")) {
        if (r.to_zero) continue;
        const Q want = parse_quad(r.result);
        const bool pair = r.args.find('/') != string::npos;
        const string shown_name = r.op + r.args.substr(0, 0);
        int offset = 0, second = 0;
        char other[8] = "";
        if (pair) sscanf(r.args.c_str(), "%d/%7s %d", &offset, other, &second);
        else offset = std::stoi(r.args[1] == '-' ? r.args.substr(1) : r.args);
        // Rows with the constant ABCD4321 come first, those with C_GARBAGE1 second, in every group of the file.
        const bool wide = r.op == "lq" || r.op == "sq", unaligned = r.op == "lwl" || r.op == "swl" || r.op == "lwr" || r.op == "swr";
        const int half = wide ? 4 : pair ? 1 : unaligned ? 2 : 3;
        const bool garbage = seen[r.op + (pair ? "/" : "")]++ >= half;
        const Q rt = garbage ? old : q(0xABCD4321, ~0u, old.w[2], old.w[3]);
        if (loads.count(r.op) || r.op == "lq") {
            const uint64_t base = (uint64_t)(uintptr_t)pattern[1];
            if (r.op == "lq") {
                const Q v = bits(ee_lq(base + (uint64_t)(int64_t)offset));
                result("lq", true, same(v, want), r.args + ": " + hex(v));
                continue;
            }
            uint64_t v = loads.at(r.op)(base + (uint64_t)(int64_t)offset, low(rt));
            if (pair) v = loads.at(other)(base + (uint64_t)(int64_t)second, v);
            result(r.op, true, v == low(want), r.args + ": " + hex(v) + ", console " + hex(low(want)));
            if (pair) result(other, true, v == low(want), "after " + r.op);
        } else if (stores.count(r.op) || r.op == "sq") {
            memcpy(buffer, pattern, sizeof buffer);
            const uint64_t base = (uint64_t)(uintptr_t)buffer[1];
            if (r.op == "sq") ee_sq(base + (uint64_t)(int64_t)offset, vec(rt));
            else stores.at(r.op)(base + (uint64_t)(int64_t)offset, low(rt));
            if (pair) stores.at(other)(base + (uint64_t)(int64_t)second, low(rt));
            Q v;
            memcpy(v.w, buffer[1 + offset / 16], 16);
            result(r.op, true, same(v, want), r.args + ": " + hex(v) + ", console " + hex(want));
            if (pair) result(other, true, same(v, want), "after " + r.op);
        } else skipped[r.op]++;
    }
}

static const std::map<string, float (*)(float, float)> fpu2 = {{"add", ee_add_s}, {"sub", ee_sub_s}, {"mul", ee_mul_s}, {"div", ee_div_s}, {"adda", ee_adda_s},
    {"suba", ee_suba_s}, {"mula", ee_mula_s}, {"max", ee_max_s}, {"min", ee_min_s}, {"rsqrt", ee_rsqrt_s}};
static const std::map<string, float (*)(float)> fpu1 = {{"abs", ee_abs_s}, {"neg", ee_neg_s}, {"mov", ee_mov_s}, {"sqrt", ee_sqrt_s}};
static const std::map<string, float (*)(float, float, float)> fpu3 = {{"madd", ee_madd_s}, {"msub", ee_msub_s}, {"madda", ee_madda_s}, {"msuba", ee_msuba_s}};

static void console_fpu()
{
    for (const char *file : {"arithmetic", "muldiv", "sqrt"})
        for (const Row &r : read_rows(string("cpu/ee_fpu/") + file + ".expected")) {
            string args = r.args;
            uint32_t acc = 0;
            if (args[0] == '(') { acc = parse_float(args.substr(1, args.find_first_of("/)") - 1)); args = args.substr(args.find(')') + 2); }
            vector<uint32_t> a;
            for (const string &s : split(args)) a.push_back(parse_float(s.substr(0, s.find('/'))));
            const uint32_t want = (uint32_t)std::stoul(r.result.substr(0, 8), nullptr, 16);
            float got;
            bool any = huge(acc);
            for (uint32_t u : a) any |= huge(u);
            if (fpu2.count(r.op)) got = fpu2.at(r.op)(ee_float(a[0]), ee_float(a[1]));
            else if (fpu1.count(r.op)) got = fpu1.at(r.op)(ee_float(a[0]));
            else if (fpu3.count(r.op)) got = fpu3.at(r.op)(ee_float(acc), ee_float(a[0]), ee_float(a[1]));
            else { skipped[r.op]++; continue; }
            const bool exact = r.op == "max" || r.op == "min" || r.op == "abs" || r.op == "neg" || r.op == "mov";
            result(r.op + ".s", true, exact ? ee_bits(got) == want : close_enough(want, ee_bits(got), any),
                r.args + ": " + hex(ee_bits(got)) + ", console " + hex(want));
        }
    for (const Row &r : read_rows("cpu/ee_fpu/compare.expected")) {
        const vector<string> s = split(r.args);
        const float a = ee_float(parse_float(s[0].substr(0, s[0].find('/')))), b = ee_float(parse_float(s[1].substr(0, s[1].find('/'))));
        bool got;
        if (r.op == "eq") got = ee_eq_s(a, b);
        else if (r.op == "lt") got = ee_lt_s(a, b);
        else if (r.op == "le") got = ee_le_s(a, b);
        else { skipped["c." + r.op + ".s"]++; continue; }
        result("c." + r.op + ".s", true, got == (r.result == "true"), r.args);
    }
    for (const Row &r : read_rows("cpu/ee_fpu/convert.expected")) {
        const uint32_t a = parse_float(r.args.substr(0, r.args.find('/'))), want = (uint32_t)std::stoul(r.result.substr(0, 8), nullptr, 16);
        const uint32_t got = r.op == "cvt.w.s" ? (uint32_t)ee_cvt_w_s(ee_float(a)) : ee_bits(ee_cvt_s_w((int32_t)a));
        result(r.op, true, got == want, r.args + ": " + hex(got) + ", console " + hex(want));
    }
}

static void console_vu()
{
    // Clip: the basic tests give their operands in words; the two chains use the same six judgements in a row.
    const std::map<string, Q> v = {{"FULL POS", q(0x40000000, 0x40000000, 0x40000000, 0x40000000)}, {"FULL NEG", q(0xC0000000, 0xC0000000, 0xC0000000, 0xC0000000)},
        {"HALF POS", q(0x40000000, 0xC0000000, 0x40000000, 0xC0000000)}, {"HALF NEG", q(0xC0000000, 0x40000000, 0xC0000000, 0x40000000)}, {"0", q(0, 0, 0, 0)},
        {"-0", q(0x80000000, 0x80000000, 0x80000000, 0x80000000)}, {"-1", q(0xBF800000, 0xBF800000, 0xBF800000, 0xBF800000)}, {"MAX", q(0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF)},
        {"MIN", q(~0u, ~0u, ~0u, ~0u)}, {"VF00", q(0, 0, 0, 0x3F800000)}};
    const vector<string> lines = read_lines("vu/upper/clip.expected");
    for (size_t i = 0; i < lines.size(); i++) {
        const string &s = lines[i];
        if (s.compare(0, 12, "Basic test: ") == 0) {
            const size_t x = s.find(" x "), arrow = s.find(" -> ");
            const auto trim = [](string t) { t = t.substr(t.find_first_not_of(' ')); return t.substr(0, t.find_last_not_of(' ') + 1); };
            const uint32_t got = ee_vclip(0, vec(v.at(trim(s.substr(12, x - 12)))), vec(v.at(trim(s.substr(x + 3, arrow - x - 3)))));
            result("vclip", true, got == std::stoul(s.substr(arrow + 4), nullptr, 16), s + ", here " + hex(got));
        }
        const auto chain = [&](vector<std::pair<string, string>> steps, vector<std::pair<int, int>> checks) { // (after how many steps, line)
            uint32_t flags = 0;
            for (size_t n = 0; n < steps.size(); n++) {
                flags = ee_vclip(flags, vec(v.at(steps[n].first)), vec(v.at(steps[n].second)));
                for (const auto &c : checks)
                    if (c.first == (int)n + 1) // the recording keeps the low 16 bits; the fourth judgement back is lost there
                        result("vclip", true, (flags & 0xFFF) == std::stoul(lines[i + (size_t)c.second], nullptr, 16), "chain line " + std::to_string(c.second) + ": " + hex(flags));
            }
        };
        if (s == "Multi test:") chain({{"FULL POS", "VF00"}, {"FULL NEG", "VF00"}, {"HALF POS", "VF00"}, {"HALF NEG", "VF00"}}, {{1, 5}, {2, 6}, {3, 7}, {4, 8}});
        if (s == "Multi test 2:") chain({{"FULL POS", "VF00"}, {"FULL POS", "-1"}, {"FULL NEG", "VF00"}, {"FULL NEG", "-1"}, {"HALF POS", "VF00"}, {"HALF POS", "-1"}, {"HALF NEG", "VF00"}, {"HALF NEG", "-1"}},
            {{2, 1}, {4, 2}, {6, 3}, {8, 4}});
    }
    // R.
    const Q garbage = q(0x01234567, 0x89ABCDEF, 0xFEDCBA98, 0x76543210), zeroone = q(0x3F800000, 0x3FFFFFFF, 0, 0xFFFFFFFF);
    const auto parse4 = [](const string &s) { Q x = {}; float f; sscanf(s.c_str(), " %*[^ 0-9a-f]%x", &x.w[0]); sscanf(s.c_str(), " %x/%f %x/%f %x/%f %x/%f", &x.w[0], &f, &x.w[1], &f, &x.w[2], &f, &x.w[3], &f); return x; };
    const vector<string> rnd = read_lines("vu/lower/random.expected");
    for (size_t i = 0; i < rnd.size(); i++) {
        if (rnd[i].compare(0, 6, "RINIT:") == 0)
            for (int k = 0; k < 4; k++) {
                const Q got = bits(ee_vrget(15, ee_vrinit(ee_float(garbage.w[k])), ee_v4{})), want = parse4(rnd[i + 1 + (size_t)k]);
                result("vrinit", true, same(got, want), hex(got) + ", console " + hex(want));
                result("vrget", true, same(got, want), hex(got) + ", console " + hex(want));
            }
        if (rnd[i].compare(0, 5, "RXOR:") == 0) {
            uint32_t r = ee_vrinit(0.0f);
            for (int k = 0; k < 4; k++) {
                r = ee_vrxor(r, ee_float(garbage.w[k]));
                result("vrxor", true, same(bits(ee_vrget(15, r, ee_v4{})), parse4(rnd[i + 1 + (size_t)k])), "field " + std::to_string(k));
            }
        }
        const size_t at = rnd[i].find("[VU::FIELD_");
        if (at != string::npos) {
            const int k = (int)string("XYZW").find(rnd[i][at + 11]);
            uint32_t r = ee_vrinit(ee_float((rnd[i].find("GARBAGE") != string::npos ? garbage : zeroone).w[k]));
            for (size_t n = 1; n <= 4; n++) {
                const Q got = bits(ee_vrnext(15, r, ee_v4{})), want = parse4(rnd[i + n].substr(7));
                result("vrnext", true, same(got, want), rnd[i] + " " + hex(got) + ", console " + hex(want));
            }
        }
    }
    // Multiply and add with I, from a game.
    const vector<string> ace = read_lines("vu/games/triace.expected");
    const Q in = parse4(ace[1]), product = parse4(ace[2]), sum = parse4(ace[3]);
    const uint32_t imm_mul[4] = {0x42FECCCD, 0x43D80D3E, 0x43A0DA10, 0x43546E14}, imm_add[4] = {0x42546666, 0xC7F079B3, 0x43A02666, 0x42F23333};
    for (int k = 0; k < 4; k++) {
        const uint32_t m = bits(ee_vmulf(1 << k, vec(in), ee_float(imm_mul[k]), ee_v4{})).w[k], s = bits(ee_vaddf(1 << k, vec(product), ee_float(imm_add[k]), ee_v4{})).w[k];
        result("vmuli", true, close_enough(product.w[k], m, false), "lane " + std::to_string(k) + ": " + hex(m) + ", console " + hex(product.w[k]));
        result("vaddi", true, close_enough(sum.w[k], s, false), "lane " + std::to_string(k) + ": " + hex(s) + ", console " + hex(sum.w[k]));
    }
    // Q: values of the division unit with 4.0, and VU1's reciprocal and root, which are the same circuits.
    const vector<string> fdiv = read_lines("vu/lower/fdivdelay.expected");
    for (size_t i = 0; i < fdiv.size(); i++) {
        const size_t at = fdiv[i].find(" multiple waitq:");
        if (at == string::npos) continue;
        const string op = fdiv[i].substr(0, at);
        const ee_v4 four = {0, 0, 0, 4.0f}, sixteen = {0, 0, 0, 16.0f};
        for (int second = 0; second < 2; second++) {
            const ee_v4 x = second ? sixteen : four;
            const float g = op == "DIV" ? ee_vdiv(ee_vf0(), 8, x, 8) : op == "SQRT" ? ee_vsqrt(x, 8) : ee_vrsqrt(ee_vf0(), 8, x, 8);
            const uint32_t want = parse4(fdiv[i + (second ? 5 : 2)].substr(8)).w[3];
            result(op == "DIV" ? "vdiv" : op == "SQRT" ? "vsqrt" : "vrsqrt", true, close_enough(want, ee_bits(g), false), hex(ee_bits(g)) + ", console " + hex(want));
        }
    }
    const std::map<string, uint32_t> third = {{"CVF_INCREASING", 0x40400000}, {"CVF_DECREASING", 0x40000000}, {"CVF_PI_OVER2", 0x3FC90FDB}, {"CVF_PI", 0x40490FDB}, {"CVF_3PI_OVER2", 0x4096CBE4}};
    for (const Row &r : read_rows("vu/lower/efu.expected")) {
        if (r.op != "ERCPR" && r.op != "ESQRT" && r.op != "ERSQRT") continue;
        const uint32_t a = third.count(r.args) ? third.at(r.args) : parse_float("CF_" + r.args.substr(4)), want = (uint32_t)std::stoul(r.result.substr(0, 8), nullptr, 16);
        const ee_v4 z = {0, 0, ee_float(a), 0};
        const float g = r.op == "ERCPR" ? ee_vdiv(ee_vf0(), 8, z, 4) : r.op == "ESQRT" ? ee_vsqrt(z, 4) : ee_vrsqrt(ee_vf0(), 8, z, 4);
        result(r.op == "ERCPR" ? "vdiv" : r.op == "ESQRT" ? "vsqrt" : "vrsqrt", true, close_enough(want, ee_bits(g), huge(a)), r.op + " " + r.args + ": " + hex(ee_bits(g)) + ", console " + hex(want));
    }
    // Transfers.
    alignas(16) const uint32_t cf[3][4] = {{0x45678123, 0x9ABCDEF0, 0xDEADBEEF, 0xC0DE1337}, {0x23456789, 0xABCDEF01, 0xBEEFDEAD, 0xC0DEC0DE}, {0x8899AABB, 0xCCDDEEFF, 0x00112233, 0x44556677}};
    for (const Row &r : read_rows("cpu/vu0_macro/transfer.expected")) {
        if (r.to_zero) continue;
        const int offset = std::stoi(r.args);
        const Q want = parse_quad(r.result);
        if (r.op == "lqc2") result("lqc2", true, same(bits(ee_lqc2((uint64_t)(uintptr_t)cf[1] + (uint64_t)(int64_t)offset)), want), r.args);
        if (r.op == "sqc2") {
            alignas(16) uint32_t buffer[3][4] = {};
            ee_sqc2((uint64_t)(uintptr_t)buffer[1] + (uint64_t)(int64_t)offset, vec(want));
            result("sqc2", true, !memcmp(buffer[1 + offset / 16], want.w, 16), r.args);
        }
    }
    for (const string &s : read_lines("cpu/vu0_macro/transfer.expected"))
        if (s.compare(0, 14, "ctc2 -> vi16: ") == 0)
            result("ctc2 vi16", true, ee_ctc2_status(0, ~0u) == std::stoul(s.substr(14), nullptr, 16), s);
}

// ---------------------------------------------------------------- second opinion

static uint64_t seed = 0x5900;
static uint32_t rnd32() { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return (uint32_t)(seed >> 32); }
static const uint32_t edges[] = {0, 0x80000000, 1, 0x80000001, 0x007FFFFF, 0x807FFFFF, 0x00800000, 0x80800000, 0x00800001, 0x3F800000, 0xBF800000, 0x3F7FFFFF,
    0x3FFFFFFF, 0x40000000, 0x4AFFFFFF, 0x4B000000, 0x4EFFFFFF, 0x4F000000, 0xCEFFFFFF, 0xCF000000, 0xCF000001, 0x4CFFFFFF, 0x4D000000, 0xCD000000, 0x7F7FFFFF, 0xFF7FFFFF,
    0x7F800000, 0xFF800000, 0x7F800001, 0xFFC00000, 0x7FFFFFFF, 0xFFFFFFFF, 0x7FFF8000, 0x00007FFF, 0xFFFF8000, 0x00FFFFFF, 0x01000001, 0x01FFFFFF, 0x7FFFFF80, 0x80000081};
static uint32_t value()
{
    const uint32_t r = rnd32();
    if (r % 4 == 0) return edges[rnd32() % (sizeof edges / sizeof *edges)];
    if (r % 4 == 1) return rnd32();
    return (rnd32() & 0x807FFFFF) | (0x70 + rnd32() % 0x20) << 23; // ordinary floats
}
static Q quad() { return q(value(), value(), value(), value()); }

template <int N> static uint64_t lane(const Q &x, int i) // lane i of N bits
{
    uint64_t v = 0;
    memcpy(&v, (const char *)x.w + i * N / 8, N / 8);
    return v;
}
template <int N> static void put(Q &x, int i, uint64_t v) { memcpy((char *)x.w + i * N / 8, &v, N / 8); }
template <int N> static Q each(const Q &a, const Q &b, uint64_t (*f)(int64_t, int64_t))
{
    Q r;
    for (int i = 0; i < 128 / N; i++) put<N>(r, i, f((int64_t)(lane<N>(a, i) << (64 - N)) >> (64 - N), (int64_t)(lane<N>(b, i) << (64 - N)) >> (64 - N)));
    return r;
}
template <int N> static Q pick(const Q &rs, const Q &rt, std::function<std::pair<bool, int>(int)> from) // (from rs, lane)
{
    Q r;
    for (int i = 0; i < 128 / N; i++) { const auto p = from(i); put<N>(r, i, lane<N>(p.first ? rs : rt, p.second)); }
    return r;
}
template <int N> static Q pack(const Q &s, const Q &t) { return pick<N>(s, t, [](int i) { const int h = 64 / N; return std::make_pair(i >= h, i % h * 2); }); }
template <int N> static Q extend(const Q &s, const Q &t, bool upper) { return pick<N>(s, t, [=](int i) { return std::make_pair(i % 2 == 1, i / 2 + (upper ? 64 / N : 0)); }); }
static Q reference_mmi(const string &n, const Q &s, const Q &t)
{
    if (n == "ppacw") return pack<32>(s, t);
    if (n == "ppach") return pack<16>(s, t);
    if (n == "ppacb") return pack<8>(s, t);
    if (n == "pextlw" || n == "pextuw") return extend<32>(s, t, n[4] == 'u');
    if (n == "pextlh" || n == "pextuh") return extend<16>(s, t, n[4] == 'u');
    if (n == "pextlb" || n == "pextub") return extend<8>(s, t, n[4] == 'u');
    if (n == "pcpyld") return q(t.w[0], t.w[1], s.w[0], s.w[1]);
    if (n == "pcpyud") return q(s.w[2], s.w[3], t.w[2], t.w[3]);
    if (n == "pinteh") return pick<16>(s, t, [](int i) { return std::make_pair(i % 2 == 1, i / 2 * 2); });
#define EACH(name, N, expr) if (n == name) return each<N>(s, t, [](int64_t a, int64_t b) { return (uint64_t)(expr); });
    EACH("pand", 64, a & b) EACH("por", 64, a | b) EACH("pxor", 64, a ^ b) EACH("pnor", 64, ~(a | b))
    EACH("paddw", 32, a + b) EACH("paddh", 16, a + b) EACH("paddb", 8, a + b) EACH("psubw", 32, a - b) EACH("psubb", 8, a - b)
    EACH("pceqw", 32, a == b ? -1 : 0) EACH("pceqb", 8, a == b ? -1 : 0) EACH("pmaxw", 32, a > b ? a : b) EACH("pminw", 32, a < b ? a : b)
    EACH("pmaxh", 16, a > b ? a : b) EACH("pminh", 16, a < b ? a : b)
    printf("no reference for %s\n", n.c_str());
    return {};
}
static void other_integer()
{
    for (int k = 0; k < 2000; k++) {
        const Q s = quad(), t = quad();
        for (const auto &m : mmi) {
            const Q got = bits(m.second(vec(s), vec(t))), want = reference_mmi(m.first, s, t);
            result(m.first, false, same(got, want), hex(s) + ", " + hex(t) + ": " + hex(got) + ", expected " + hex(want));
        }
        result("prot3w", false, same(bits(ee_prot3w(vec(t))), q(t.w[1], t.w[2], t.w[0], t.w[3])), hex(t));
        const int sa = (int)(rnd32() & 31);
        Q left, right;
        for (int i = 0; i < 4; i++) { left.w[i] = t.w[i] << sa; right.w[i] = (uint32_t)((int64_t)(int32_t)t.w[i] >> sa); }
        result("psllw", false, same(bits(ee_psllw(vec(t), sa)), left), hex(t));
        result("psraw", false, same(bits(ee_psraw(vec(t), sa)), right), hex(t));
        // qfsrv, byte by byte, with SA set in bytes and in halfwords.
        unsigned char both[32];
        memcpy(both, t.w, 16);
        memcpy(both + 16, s.w, 16);
        for (int mode = 0; mode < 2; mode++) {
            const uint32_t reg = rnd32(), n = mode ? ee_mtsah(reg, sa) : ee_mtsab(reg, sa), expect = mode ? ((reg & 7) ^ ((uint32_t)sa & 7)) * 2 : (reg & 15) ^ ((uint32_t)sa & 15);
            Q want;
            memcpy(want.w, both + expect, 16);
            const Q got = bits(ee_qfsrv(vec(s), vec(t), n));
            result(mode ? "mtsah" : "mtsab", false, n == expect, hex(reg) + ", " + std::to_string(sa));
            result("qfsrv", false, same(got, want), hex(s) + ", " + hex(t) + " by " + std::to_string(expect) + ": " + hex(got));
        }
        const uint64_t a = low(s), b = low(t);
        const int32_t w = (int32_t)a, v = (int32_t)b;
        int count = 0;
        for (int i = 30; i >= 0 && ((a >> i) & 1) == ((a >> 31) & 1); i--) count++;
        result("plzcw", false, (uint32_t)ee_plzcw(a) == (uint32_t)count, hex(a) + ": " + hex(ee_plzcw(a)));
        result("sll", false, ee_sll(a, sa) == (uint64_t)(int64_t)(int32_t)((uint32_t)w << sa), hex(a));
        result("srl", false, ee_srl(a, sa) == (uint64_t)(int64_t)(int32_t)((uint32_t)w >> sa), hex(a));
        result("dsllv", false, ee_dsllv(a, b) == a << (b % 64), hex(a));
        const int16_t i16 = k & 1 ? (int16_t)rnd32() : (int16_t)(-1 - k % 3); // immediates are sign-extended, those of and, or, xor are not
        result("sltiu", false, ee_sltiu(a, i16) == (a < (uint64_t)(int64_t)i16 ? 1u : 0u), hex(a) + ", " + std::to_string(i16));
        result("addiu", false, ee_addiu(a, i16) == (uint64_t)(int64_t)(int32_t)((uint32_t)w + (uint32_t)(int32_t)i16), hex(a) + ", " + std::to_string(i16));
        result("daddiu", false, ee_daddiu(a, i16) == a + (uint64_t)(int64_t)i16, hex(a) + ", " + std::to_string(i16));
        result("andi", false, ee_andi(a, (uint16_t)i16) == (a & (uint16_t)i16), hex(a));
        result("xori", false, ee_xori(a, (uint16_t)i16) == (a ^ (uint16_t)i16), hex(a));
        result("ori", false, ee_ori(a, (uint16_t)i16) == (a | (uint16_t)i16), hex(a));
        result("addu", false, ee_addu(a, b) == (uint64_t)(int64_t)(int32_t)((uint32_t)w + (uint32_t)v), hex(a));
        result("subu", false, ee_subu(a, b) == (uint64_t)(int64_t)(int32_t)((uint32_t)w - (uint32_t)v), hex(a));
        result("nor", false, ee_nor(a, b) == (~a & ~b), hex(a));
        result("dsll32", false, ee_dsll32(a, sa) == a << 32 << sa, hex(a));
        result("dsrl32", false, ee_dsrl32(a, sa) == a >> 32 >> sa, hex(a));
        result("sltu", false, ee_sltu(a, b) == (a < b ? 1u : 0u), hex(a));
        uint64_t lo, hi;
        ee_mult(a, b, lo, hi);
        const int64_t p = (int64_t)w * v;
        result("mult", false, (int64_t)lo == (int32_t)p && (int64_t)hi == (int32_t)(p >> 32), hex(a));
        ee_div(a, b, lo, hi);
        const int64_t quotient = v ? (int64_t)w / v : w < 0 ? 1 : -1;
        result("div", false, (int64_t)lo == (int32_t)quotient && (int64_t)hi == (int32_t)(w - quotient * v), hex(a) + " / " + hex(b));
    }
    // Every byte offset: lq and sq drop the low four bits, the two halves of an unaligned word meet.
    alignas(16) unsigned char mem[64], copy[64];
    for (int i = 0; i < 64; i++) mem[i] = (unsigned char)(i * 37 + 11);
    const uint64_t base = (uint64_t)(uintptr_t)mem;
    for (uint64_t o = 0; o < 32; o++) {
        Q want;
        memcpy(want.w, mem + (o & ~15ull), 16);
        result("lq", false, same(bits(ee_lq(base + o)), want), "offset " + std::to_string(o));
        memcpy(copy, mem, 64);
        const Q x = quad();
        ee_sq((uint64_t)(uintptr_t)copy + o, vec(x));
        unsigned char expect[64];
        memcpy(expect, mem, 64);
        memcpy(expect + (o & ~15ull), x.w, 16);
        result("sq", false, !memcmp(copy, expect, 64), "offset " + std::to_string(o));
        uint32_t word;
        memcpy(&word, mem + o, 4);
        const uint64_t got = ee_lwr(base + o, ee_lwl(base + o + 3, 0x1111111122222222ull));
        result("lwl", false, (uint32_t)got == word, "offset " + std::to_string(o));
        result("lwr", false, got == ee_sx32(word), "offset " + std::to_string(o));
        memcpy(copy, mem, 64);
        memcpy(expect, mem, 64);
        ee_swl((uint64_t)(uintptr_t)copy + o + 3, 0x89ABCDEF);
        ee_swr((uint64_t)(uintptr_t)copy + o, 0x89ABCDEF);
        const uint32_t put_word = 0x89ABCDEF;
        memcpy(expect + o, &put_word, 4);
        result("swl", false, !memcmp(copy, expect, 64), "offset " + std::to_string(o));
        result("swr", false, !memcmp(copy, expect, 64), "offset " + std::to_string(o));
    }
}

static uint32_t reference_float(const string &op, uint32_t c, uint32_t a, uint32_t b)
{
    if (op == "add") return ps2f_raw(ps2f_add(a, b));
    if (op == "sub") return ps2f_raw(ps2f_sub(a, b));
    if (op == "mul") return ps2f_raw(ps2f_mul(a, b));
    if (op == "madd") return ps2f_raw(ps2f_madd(c, a, b, 0));
    if (op == "msub") return ps2f_raw(ps2f_msub(c, a, b, 0));
    const int64_t x = (a >> 31) ? -(int64_t)(a & 0x7FFFFFFF) - 1 : (int64_t)a, y = (b >> 31) ? -(int64_t)(b & 0x7FFFFFFF) - 1 : (int64_t)b;
    if (op == "max") return x > y ? a : b;
    return x < y ? a : b; // mini
}
// The fast form loses digits when two nearly equal numbers cancel. Then the error is small against the operands.
static bool close_sum(uint32_t want, uint32_t got, uint32_t c, uint32_t a, uint32_t b, bool product)
{
    const bool big = huge(c) || huge(a) || huge(b);
    if (close_enough(want, got, big)) return true;
#ifndef EE_EXACT
    const auto num = [](uint32_t u) { const int e = (int)((u >> 23) & 255); return e ? std::ldexp((double)((u & 0x7FFFFF) | 0x800000), e - 150) * ((u >> 31) ? -1 : 1) : 0.0; };
    const double size = product ? std::fabs(num(a) * num(b)) + std::fabs(num(c)) : std::fabs(num(a)) + std::fabs(num(b));
    if (big || size >= std::ldexp(1.0, 127)) return !huge(got) || got == ((got & 0x80000000) | 0x7FFFFFFF); // finite or the PS2's largest
    return std::fabs(num(want) - num(got)) <= size * std::ldexp(1.0, -21) + std::ldexp(1.0, -124);
#else
    (void)product;
    return false;
#endif
}
static uint32_t reference_ftoi(uint32_t a, int fraction)
{
    const int e = (int)((a >> 23) & 255) - 150 + fraction;
    if (((a >> 23) & 255) == 0) return 0;
    const uint64_t m = (a & 0x7FFFFF) | 0x800000;
    uint64_t v = e >= 9 ? 1ull << 40 : e >= 0 ? m << e : e > -64 ? m >> -e : 0;
    const uint64_t limit = (a >> 31) ? 0x80000000u : 0x7FFFFFFFu;
    if (v > limit) v = limit;
    return (a >> 31) ? 0u - (uint32_t)v : (uint32_t)v;
}
static uint32_t reference_itof(uint32_t a, int fraction)
{
    if (a == 0) return 0;
    const uint32_t m = (a >> 31) ? 0u - a : a;
    int top = 31;
    while (!(m >> top)) top--;
    const uint32_t f = top > 23 ? m >> (top - 23) : m << (23 - top);
    return (a & 0x80000000) | (uint32_t)(127 + top - fraction) << 23 | (f & 0x7FFFFF);
}

static void other_vu()
{
    typedef __ee_f4 F;
    struct Three { const char *name; F (*plain)(int, F, F, F); ee_v4 (*here)(int, ee_v4, ee_v4, ee_v4); ee_v4 (*bc)(int, ee_v4, ee_v4, int, ee_v4); ee_v4 (*acc)(int, ee_v4, ee_v4, ee_v4); };
    const Three three[] = {{"add", __builtin_mips5900_vadd, ee_vadd, ee_vaddbc, ee_vadda}, {"sub", __builtin_mips5900_vsub, ee_vsub, ee_vsubbc, ee_vsuba},
        {"mul", __builtin_mips5900_vmul, ee_vmul, ee_vmulbc, ee_vmula}, {"max", __builtin_mips5900_vmax, ee_vmax, ee_vmaxbc, nullptr}, {"mini", __builtin_mips5900_vmini, ee_vmini, ee_vminibc, nullptr}};
    for (int k = 0; k < 4000; k++) {
        const Q s = quad(), t = quad(), d = quad(), c = quad();
        const int mask = (int)(rnd32() & 15), f = (int)(rnd32() & 3), field = 1 << f;
        for (const Three &op : three) {
            const bool exact = op.name[0] == 'm' && op.name[1] != 'u';
            const auto check = [&](const string &form, const Q &got, bool broadcast) {
                bool good = true;
                for (int i = 0; i < 4; i++) {
                    if (!(mask >> i & 1)) { good &= got.w[i] == d.w[i]; continue; }
                    const uint32_t b = t.w[broadcast ? f : i], want = reference_float(op.name, 0, s.w[i], b);
                    good &= exact ? got.w[i] == want : close_sum(want, got.w[i], 0, s.w[i], b, op.name[0] == 'm');
                }
                result(form, false, good, "mask " + std::to_string(mask) + ", " + hex(s) + ", " + hex(t) + ": " + hex(got));
            };
            const string name = string("v") + op.name;
            check(name, bits(op.here(mask, vec(s), vec(t), vec(d))), false);
            check(name + " (builtin)", bits(op.plain(mask, vec(s), vec(t), vec(d))), false);
            check(name + "x-w", bits(op.bc(mask, vec(s), vec(t), field, vec(d))), true);
            if (op.acc) check(name + "a", bits(op.acc(mask, vec(s), vec(t), vec(d))), false);
        }
        for (int sub = 0; sub < 2; sub++) {
            const string base = sub ? "msub" : "madd";
            const auto check = [&](const string &form, const Q &got, const Q &old, int broadcast) {
                bool good = true;
                for (int i = 0; i < 4; i++) {
                    if (!(mask >> i & 1)) { good &= got.w[i] == old.w[i]; continue; }
                    const uint32_t b = t.w[broadcast ? f : i];
                    good &= close_sum(reference_float(base, c.w[i], s.w[i], b), got.w[i], c.w[i], s.w[i], b, true);
                }
                result(form, false, good, "mask " + std::to_string(mask) + ", acc " + hex(c) + ", " + hex(s) + ", " + hex(t) + ": " + hex(got));
            };
            check("v" + base, bits((sub ? ee_vmsub : ee_vmadd)(mask, vec(c), vec(s), vec(t), vec(d))), d, 0);
            check("v" + base + "a", bits((sub ? ee_vmsuba : ee_vmadda)(mask, vec(c), vec(s), vec(t))), c, 0);
            check("v" + base + "x-w", bits((sub ? ee_vmsubbc : ee_vmaddbc)(mask, vec(c), vec(s), vec(t), field, vec(d))), d, 1);
            check("v" + base + "ax-w", bits((sub ? ee_vmsubabc : ee_vmaddabc)(mask, vec(c), vec(s), vec(t), field)), c, 1);
            check("v" + base + "x-w (builtin)", bits((sub ? __builtin_mips5900_vmsubbc : __builtin_mips5900_vmaddbc)(mask, vec(c), vec(s), vec(t), field, vec(d))), d, 1);
        }
        { // outer product
            const Q a = bits(ee_vopmula(vec(s), vec(t), vec(d))), m = bits(ee_vopmsub(vec(c), vec(s), vec(t), vec(d)));
            const Q ab = bits(__builtin_mips5900_vopmula(vec(s), vec(t))), mb = bits(__builtin_mips5900_vopmsub(vec(c), vec(s), vec(t)));
            bool ga = a.w[3] == d.w[3], gm = m.w[3] == d.w[3], gb = ab.w[3] == 0 && mb.w[3] == 0;
            const int first[3] = {1, 2, 0}, other[3] = {2, 0, 1}; // x = y*z, y = z*x, z = x*y
            for (int i = 0; i < 3; i++) {
                const uint32_t x = s.w[first[i]], y = t.w[other[i]];
                ga &= close_sum(reference_float("mul", 0, x, y), a.w[i], 0, x, y, true);
                gm &= close_sum(reference_float("msub", c.w[i], x, y), m.w[i], c.w[i], x, y, true);
                gb &= ab.w[i] == a.w[i] && mb.w[i] == m.w[i];
            }
            result("vopmula", false, ga, hex(s) + ", " + hex(t) + ": " + hex(a));
            result("vopmsub", false, gm, hex(s) + ", " + hex(t) + ": " + hex(m));
            result("vopmula/vopmsub (builtin)", false, gb, hex(ab) + " " + hex(mb));
        }
        { // one source
            const auto unary = [&](const string &name, const Q &got, std::function<uint32_t(int)> f1) {
                bool good = true;
                for (int i = 0; i < 4; i++) good &= got.w[i] == (mask >> i & 1 ? f1(i) : d.w[i]);
                result(name, false, good, "mask " + std::to_string(mask) + ", " + hex(s) + ": " + hex(got));
            };
            unary("vmove", bits(ee_vmove(mask, vec(s), vec(d))), [&](int i) { return s.w[i]; });
            unary("vmr32", bits(ee_vmr32(mask, vec(s), vec(d))), [&](int i) { return s.w[(i + 1) & 3]; });
            unary("vabs", bits(ee_vabs(mask, vec(s), vec(d))), [&](int i) { return s.w[i] & 0x7FFFFFFF; });
            unary("vftoi0", bits(ee_vftoi0(mask, vec(s), vec(d))), [&](int i) { return reference_ftoi(s.w[i], 0); });
            unary("vftoi4", bits(ee_vftoi4(mask, vec(s), vec(d))), [&](int i) { return reference_ftoi(s.w[i], 4); });
            unary("vftoi12", bits(ee_vftoi12(mask, vec(s), vec(d))), [&](int i) { return reference_ftoi(s.w[i], 12); });
            unary("vftoi15", bits(ee_vftoi15(mask, vec(s), vec(d))), [&](int i) { return reference_ftoi(s.w[i], 15); });
            unary("vitof0", bits(ee_vitof0(mask, vec(s), vec(d))), [&](int i) { return reference_itof(s.w[i], 0); });
            unary("vitof4", bits(ee_vitof4(mask, vec(s), vec(d))), [&](int i) { return reference_itof(s.w[i], 4); });
            unary("vitof12", bits(ee_vitof12(mask, vec(s), vec(d))), [&](int i) { return reference_itof(s.w[i], 12); });
            unary("vitof15", bits(ee_vitof15(mask, vec(s), vec(d))), [&](int i) { return reference_itof(s.w[i], 15); });
            unary("vmove (builtin)", bits(__builtin_mips5900_vmove(mask, vec(s), vec(d))), [&](int i) { return s.w[i]; });
            unary("vmr32 (builtin)", bits(__builtin_mips5900_vmr32(mask, vec(s), vec(d))), [&](int i) { return s.w[(i + 1) & 3]; });
            unary("vabs (builtin)", bits(__builtin_mips5900_vabs(mask, vec(s), vec(d))), [&](int i) { return s.w[i] & 0x7FFFFFFF; });
            unary("vftoi0 (builtin)", bits(__builtin_mips5900_vftoi0(mask, vec(s), vec(d))), [&](int i) { return reference_ftoi(s.w[i], 0); });
            unary("vftoi4 (builtin)", bits(__builtin_mips5900_vftoi4(mask, vec(s), vec(d))), [&](int i) { return reference_ftoi(s.w[i], 4); });
            unary("vitof0 (builtin)", bits(__builtin_mips5900_vitof0(mask, vec(s), vec(d))), [&](int i) { return reference_itof(s.w[i], 0); });
            unary("vitof4 (builtin)", bits(__builtin_mips5900_vitof4(mask, vec(s), vec(d))), [&](int i) { return reference_itof(s.w[i], 4); });
            result("cvt.w.s", false, (uint32_t)ee_cvt_w_s(ee_float(s.w[0])) == reference_ftoi(s.w[0], 0), hex(s.w[0]));
            result("cvt.s.w", false, ee_bits(ee_cvt_s_w((int32_t)s.w[0])) == reference_itof(s.w[0], 0), hex(s.w[0]));
        }
        { // the other builtins
            const int g = 1 << (rnd32() & 3), gi = ee_lane_of(g);
            const uint32_t div = ps2f_raw(ps2f_div(s.w[f], t.w[gi])), rsq = ps2f_raw(ps2f_rsqrt(s.w[f], t.w[gi])), sq = ps2f_raw(ps2f_sqrt(t.w[gi] & 0x7FFFFFFF));
            const bool big = huge(s.w[f]) || huge(t.w[gi]);
            const uint32_t d1 = ee_bits(__builtin_mips5900_vdiv(vec(s), field, vec(t), g)), d2 = ee_bits(__builtin_mips5900_vrsqrt(vec(s), field, vec(t), g));
            result("vdiv (builtin)", false, close_enough(div, d1, big), hex(s.w[f]) + " / " + hex(t.w[gi]) + ": " + hex(d1) + ", expected " + hex(div));
            result("vrsqrt (builtin)", false, close_enough(rsq, d2, big), hex(s.w[f]) + " / " + hex(t.w[gi]) + ": " + hex(d2) + ", expected " + hex(rsq));
            result("vsqrt", false, close_enough(sq, ee_bits(ee_vsqrt(vec(t), g)), big), hex(t.w[gi]));
            const uint32_t get = ee_bits(__builtin_mips5900_vgetf(vec(s), field)), want = f == 0 ? s.w[0] : ps2f_raw(ps2f_add(0, s.w[f]));
            result("vgetf (builtin)", false, close_enough(want, get, big), hex(s) + ": " + hex(get));
            result("vpromotef (builtin)", false, bits(__builtin_mips5900_vpromotef(ee_float(s.w[0]))).w[0] == s.w[0], hex(s.w[0]));
            result("vwaitq (builtin)", false, ee_bits(__builtin_mips5900_vwaitq(ee_float(s.w[0]))) == s.w[0], hex(s.w[0]));
            const uint32_t old = ee_state.r = ee_vrinit(ee_float(s.w[1])), next = ((old << 1) | (((old >> 4) ^ (old >> 22)) & 1)) & 0x7FFFFF;
            const Q r = bits(__builtin_mips5900_vrnext(mask, 0, vec(d)));
            bool good = ee_state.r == next;
            for (int i = 0; i < 4; i++) good &= r.w[i] == (mask >> i & 1 ? next | 0x3F800000 : d.w[i]);
            result("vrnext (builtin)", false, good, hex(r));
            const Q mf = bits(__builtin_mips5900_vmulf(mask, vec(s), ee_float(t.w[0]), vec(d))), af = bits(__builtin_mips5900_vaddf(mask, vec(s), ee_float(t.w[0]), vec(d)));
            const Q mb = bits(__builtin_mips5900_vmulbc(mask, vec(s), vec(t), 1, vec(d))), ab = bits(__builtin_mips5900_vaddbc(mask, vec(s), vec(t), 1, vec(d)));
            const Q mh = bits(ee_vmulbc(mask, vec(s), vec(t), 1, vec(d))), ah = bits(ee_vaddbc(mask, vec(s), vec(t), 1, vec(d)));
            const Q sb = bits(__builtin_mips5900_vsubbc(mask, vec(s), vec(t), field, vec(d))), sh = bits(ee_vsubbc(mask, vec(s), vec(t), field, vec(d)));
            result("vmulf vaddf (builtin)", false, same(mf, mh) && same(af, ah), hex(mf));
            result("vmulbc vaddbc vsubbc (builtin)", false, same(mb, mh) && same(ab, ah) && same(sb, sh), hex(mb));
        }
        { // flags
            const int op = (int)(rnd32() % 5);
            const char *names[] = {"add", "sub", "mul", "madd", "msub"};
            uint32_t want = 0;
            for (int i = 0; i < 4; i++) {
                if (!(mask >> i & 1)) continue;
                const uint64_t r = op == 0 ? ps2f_add(s.w[i], t.w[i]) : op == 1 ? ps2f_sub(s.w[i], t.w[i]) : op == 2 ? ps2f_mul(s.w[i], t.w[i]) : op == 3 ? ps2f_madd(c.w[i], s.w[i], t.w[i], 0) : ps2f_msub(c.w[i], s.w[i], t.w[i], 0);
                want |= (((uint32_t)r << 1) == 0 ? 0x0001u : 0) << (3 - i) | ((uint32_t)r >> 31 ? 0x0010u : 0) << (3 - i) | (r & PS2F_UF ? 0x0100u : 0) << (3 - i) | (r & PS2F_OF ? 0x1000u : 0) << (3 - i);
            }
            uint32_t got = ee_vmac_flags(op, mask, vec(c), vec(s), vec(t));
#ifndef EE_EXACT // only the sign, for results that are not nearly zero
            const Q r = bits(op == 0 ? ee_addv(vec(s), vec(t)) : op == 1 ? ee_subv(vec(s), vec(t)) : op == 2 ? ee_mulv(vec(s), vec(t)) : op == 3 ? ee_maddv(vec(c), vec(s), vec(t)) : ee_msubv(vec(c), vec(s), vec(t)));
            want = 0;
            for (int i = 0; i < 4; i++) if (mask >> i & 1) want |= (r.w[i] >> 31) << (7 - i);
            got &= 0xF0;
#endif
            result("MAC flags", false, got == want, string(names[op]) + ", mask " + std::to_string(mask) + ": " + hex(got) + ", expected " + hex(want));
            const uint32_t status = rnd32() & 0xFFF, st = ee_vstatus(status, want);
            const uint32_t now = ((want & 15) != 0) | ((want & 0xF0) != 0) << 1 | ((want & 0xF00) != 0) << 2 | ((want & 0xF000) != 0) << 3;
            result("status flags", false, (st & 15) == now && (st & 0x30) == (status & 0x30) && (st >> 6) == ((status >> 6) | now), hex(st));
        }
    }
}

static void other_fpu()
{
    for (int k = 0; k < 20000; k++) {
        const uint32_t a = value(), b = value(), c = value();
        const float x = ee_float(a), y = ee_float(b), z = ee_float(c);
        const auto sum = [&](const char *name, const char *op, float got, bool product) {
            const uint32_t want = reference_float(op, c, a, b);
            result(name, false, close_sum(want, ee_bits(got), op[1] == 'a' || op[1] == 's' ? c : 0, a, b, product), hex(c) + ", " + hex(a) + ", " + hex(b) + ": " + hex(ee_bits(got)) + ", expected " + hex(want));
        };
        sum("add.s", "add", ee_add_s(x, y), false);
        sum("sub.s", "sub", ee_sub_s(x, y), false);
        sum("mul.s", "mul", ee_mul_s(x, y), true);
        sum("madd.s", "madd", ee_madd_s(z, x, y), true);
        sum("msub.s", "msub", ee_msub_s(z, x, y), true);
        const uint32_t div = ps2f_raw(ps2f_div(a, b)), root = ps2f_raw(ps2f_sqrt(a & 0x7FFFFFFF)), rsq = ps2f_raw(ps2f_rsqrt(a, b));
        result("div.s", false, close_enough(div, ee_bits(ee_div_s(x, y)), huge(a) || huge(b)), hex(a) + " / " + hex(b) + ": " + hex(ee_bits(ee_div_s(x, y))) + ", expected " + hex(div));
        result("sqrt.s", false, close_enough(root, ee_bits(ee_sqrt_s(x)), huge(a)), hex(a) + ": " + hex(ee_bits(ee_sqrt_s(x))) + ", expected " + hex(root));
        result("rsqrt.s", false, close_enough(rsq, ee_bits(ee_rsqrt_s(x, y)), huge(a) || huge(b)), hex(a) + ", " + hex(b) + ": " + hex(ee_bits(ee_rsqrt_s(x, y))) + ", expected " + hex(rsq));
        result("max.s", false, ee_bits(ee_max_s(x, y)) == reference_float("max", 0, a, b), hex(a) + ", " + hex(b));
        result("min.s", false, ee_bits(ee_min_s(x, y)) == reference_float("mini", 0, a, b), hex(a) + ", " + hex(b));
        const auto flush = [](uint32_t u) { return (u & 0x7F800000) ? u : u & 0x80000000; };
        const int order = ps2f_compare(flush(a), flush(b));
        result("c.eq.s", false, ee_eq_s(x, y) == (order == 0), hex(a) + ", " + hex(b));
        result("c.lt.s", false, ee_lt_s(x, y) == (order < 0), hex(a) + ", " + hex(b));
        result("c.le.s", false, ee_le_s(x, y) == (order <= 0), hex(a) + ", " + hex(b));
#ifndef EE_EXACT // no infinity, no NaN other than the PS2's largest numbers
        for (float r : {ee_add_s(x, y), ee_sub_s(x, y), ee_mul_s(x, y), ee_div_s(x, y), ee_sqrt_s(x), ee_rsqrt_s(x, y), ee_madd_s(z, x, y), ee_msub_s(z, x, y)})
            result("no infinity, no NaN", false, !huge(ee_bits(r)) || (ee_bits(r) & 0x7FFFFFFF) == 0x7FFFFFFF, hex(a) + ", " + hex(b) + ": " + hex(ee_bits(r)));
        for (float r : {ee_div_s(x, y), ee_div_s(x, 0.0f), ee_div_s(0.0f, 0.0f), ee_sqrt_s(x), ee_rsqrt_s(x, y), ee_rsqrt_s(x, 0.0f)})
            result("a division gives a number for the PC", false, !huge(ee_bits(r)), hex(a) + ", " + hex(b) + ": " + hex(ee_bits(r)));
#endif
    }
}

static void other_mmi_builtins()
{
#define PAIRS(X) X(ppacw, __ee_i4) X(ppach, __ee_h8) X(pceqw, __ee_i4) X(pceqb, __ee_b16) X(pextlw, __ee_i4) X(pextuw, __ee_i4) X(pextlh, __ee_h8) X(pextuh, __ee_h8) \
    X(pextlb, __ee_b16) X(pextub, __ee_b16) X(paddw, __ee_i4) X(paddh, __ee_h8) X(paddb, __ee_b16) X(pand, __ee_d2) X(por, __ee_d2) X(pnor, __ee_d2) X(pcpyld, __ee_d2) X(pcpyud, __ee_d2)
    for (int k = 0; k < 500; k++) {
        const Q s = quad(), t = quad();
#define CHECK(n, T) result(#n " (builtin)", false, same(bits_of(__builtin_mips5900_##n((T)vec(s), (T)vec(t))), reference_mmi(#n, s, t)), hex(s) + ", " + hex(t));
        PAIRS(CHECK)
        result("prot3w (builtin)", false, same(bits_of(__builtin_mips5900_prot3w((__ee_i4)vec(t))), q(t.w[1], t.w[2], t.w[0], t.w[3])), hex(t));
    }
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("usage: test_ee <folder \"tests\" of ps2autotests> [-v]\n"); return 2; }
    root = argv[1];
    verbose = argc > 2 && !strcmp(argv[2], "-v");
#ifdef EE_SOFT
    printf("exact form, software arithmetic\n");
    if (getenv("EE_TRUNCATE")) _mm_setcsr(_mm_getcsr() | 0xE040);
#else
#ifdef EE_EXACT
    printf("exact form\n");
#else
    printf("fast form\n");
#endif
    _mm_setcsr(_mm_getcsr() | 0xE040); // truncate, flush to zero, denormals are zero
#endif
    console_mmi();
    console_integer();
    console_fpu();
    console_vu();
    other_integer();
    other_fpu();
    other_vu();
    other_mmi_builtins();
    Count all;
    printf("\n%-32s %8s %7s %8s %7s\n", "instruction", "console", "failed", "other", "failed");
    for (const auto &c : counts) {
        printf("%-32s %8d %7d %8d %7d\n", c.first.c_str(), c.second.console, c.second.console_bad, c.second.other, c.second.other_bad);
        all.console += c.second.console;
        all.console_bad += c.second.console_bad;
        all.other += c.second.other;
        all.other_bad += c.second.other_bad;
    }
    printf("%-32s %8d %7d %8d %7d\n", "all", all.console, all.console_bad, all.other, all.other_bad);
    printf("\nrecorded, but not used by the game's sources:");
    for (const auto &s : skipped) printf(" %s", s.first.c_str());
    printf("\n");
    return all.console_bad || all.other_bad;
}
