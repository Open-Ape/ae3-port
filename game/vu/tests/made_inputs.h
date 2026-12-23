// Inputs that are made here: recorded ones with changed numbers, one run for every command, and all of VU0 and the particles.
// Part of test_runs.cpp.

static float between(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }
static int whole(int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng); }
static v4 vector(float a, float b) { return v4{between(a, b), between(a, b), between(a, b), between(a, b)}; }
static v4 direction()
{
    const float x = between(-1, 1), y = between(-1, 1), z = between(-1, 1), n = std::sqrt(x * x + y * y + z * z) + 0.001f;
    return v4{x / n, y / n, z / n, between(0, 1)};
}

// One command with everything it needs.
static bool made_command(const Run &from, int command, Run &r)
{
    r = from;
    r.start = 0x40;
    r.cycles = 1000000;
    const Data d = {r.data};
    const int top = (int)r.top;
    const int vertices = whole(3, 60), corners = whole(3, 20);
    d.set(top, zero());
    d.set_integer(top, 0, command);
    // Some runs were recorded before the first material. Without a tag a packet would have 16 words per vertex.
    if (bits_of(d[1012], 1) >> 28 != 4) d.set(1012, (v4)ee_u4{0, 0x402EC000u, 0x512Au, 0});
    d.set_integer(1011, 0, 0);
    d.set_integer(1011, 1, whole(0, 1) ? 0x8000 : 0);
    d.set_integer(1011, 3, vertices);
    d.set_integer(1018, 0, 23);
    d.set_integer(1018, 1, 43);
    d.set_integer(1018, 2, 3);
    d.set_integer(1018, 3, corners);
    for (int i = 0; i <= vertices; i++) {
        d.set(476 + i, blend(EE_W, vector(-50, 50), all(1.0f)));
        d.set(556 + i, direction());
        d.set(716 + i, vector(0, 200));
        d.set(796 + i, vector(-2, 2));
        const float w = between(0.3f, 200.0f), wide = whole(0, 2) ? 0.95f : 1.6f;
        d.set(636 + i, v4{between(-wide, wide) * w, between(-wide, wide) * w, between(-wide, wide) * w, w});
    }
    const bool batch = command == 182 || command == 360 || command == 905 || command == 988 || command == 990 || command == 1680;
    if (batch) for (int i = 0; i < 20; i++) {
        d.set(top + 23 + i, vector(-3, 3));
        d.set(top + 43 + i, vector(0, 255));
        d.set(top + 3 + i, zero());
        d.set_integer(top + 3 + i, 0, whole(0, vertices - 1) | (command == 988 || command == 990 ? (i < 2 || !whole(0, 4)) * 0x8000 : 0));
        d.set_integer(top + 3 + i, 1, whole(0, 1) * 0x8000);
    }
    const auto put = [&](int i, v4 v) { d.set(top + i, v); };
    switch (command) {
    case 10: case 21: case 350: case 1580: break;
    case 57: case 102:
        for (int i = 1; i < 4; i++) put(i, vector(-1, 1));
        for (int i = 4; i < 8; i++) put(i, vector(0, 255));
        break;
    case 182: put(1, vector(0, 2)); put(2, vector(-20, 20)); break;
    case 200: case 264: put(1, vector(-100, 100)); put(2, vector(0, 5000)); break;
    case 360: d.set(top, blend(EE_Y, d[top], all(whole(0, 1) ? 1.0f : -1.0f))); break;
    case 410: case 530:
        put(1, vector(-100, 100)); put(2, vector(0, 5000)); put(3, direction());
        put(4, v4{between(-0.5f, 0.9f), between(1, 10), between(0, 0.8f), between(1, 3)});
        break;
    case 700: put(1, direction()); put(2, vector(0, 128)); put(3, vector(0, 128)); break;
    case 740: put(1, vector(-100, 100)); put(2, vector(0, 255)); put(3, v4{between(-0.001f, 0.001f), between(-0.02f, 0.02f), between(0, 1), 1.0f}); break;
    case 800: case 801: case 920: case 923:
        d.set_integer(top, 1, top + 5);
        for (int i = 5; i < 9; i++) put(i, vector(-1, 1));
        break;
    case 845: put(1, vector(-100, 100)); put(2, direction()); break;
    case 905: for (int i = 1; i < 5; i++) put(i, vector(-2, 2)); break;
    case 970: put(1, vector(-1, 1)); break;
    case 988: case 990: put(1, all(ee_float(0x412C0000u))); break;
    case 1620: put(1, vector(-100, 100)); break;
    case 1680: break;
    case 1810: put(1, vector(0, 255)); put(2, blend(EE_W, vector(-50, 50), all(1.0f))); break;
    case 1920: put(1, vector(0, 255)); for (int i = 2; i < 6; i++) put(i, blend(EE_W, vector(-50, 50), all(1.0f))); break;
    default: return false;
    }
    if (command == 1920) memcpy(&r.before.vf[12][3], (char *)&r.data.word[1012] + 12, 4); // the program takes this word from an old register
    return true;
}

static std::vector<uint8_t> program(const char *variable, const char *what)
{
    std::vector<uint8_t> code;
    const char *name = getenv(variable);
    FILE *f = name ? fopen(name, "rb") : nullptr;
    if (!f) { printf("%s: not tested, %s does not name its program\n", what, variable); return code; }
    code.resize(0x4000);
    code.resize(fread(code.data(), 1, code.size(), f));
    fclose(f);
    return code;
}

static void made_inputs(const Run &r, Kind kind, const std::vector<uint8_t> &code, int copies)
{
    if (kind == MOVIE) {
        if (r.start == 0) return;
        for (int k = 0; k < copies; k++) {
            Run c = r;
            const Data d = {c.data};
            for (int i = 0; i < 280; i++) d.set((int)c.top + 24 + i, (v4)ee_i4{whole(0, 255), whole(0, 255), whole(0, 255), whole(0, 255)});
            check(c, kind, code, false, "movie, made");
        }
        return;
    }
    if (kind != MODEL) return;
    for (int k = 0; k < copies; k++) {
        Run c = r;
        change(c.data, 476, 160, 7, 0.2f);      // positions and normals
        change(c.data, 636, 80, 15, 0.2f);      // places
        change(c.data, 716, 80, 15, 0.2f);
        change(c.data, 978, 28, 15, 0.02f);     // matrices
        change(c.data, 1013, 3, 15, 0.1f);
        check(c, kind, code, false, "model, recorded with changed numbers");
        // The recorded images were taken after another program had overwritten the end; the last routine is only in the whole program.
        static const std::vector<uint8_t> whole_program = program("MODEL_PROGRAM", "model, one command");
        if (whole_program.empty()) continue;
        for (const auto &n : names) {
            Run one;
            if (made_command(r, n.first, one)) check(one, kind, whole_program, false, "model, one command");
        }
    }
}

// VU0, and the particles as long as nothing else covers them.
static void made_vu0(int copies)
{
    const std::vector<uint8_t> code = program("VU0_PROGRAM", "VU0");
    for (int k = 0; k < copies * 2000 && !code.empty(); k++)
        for (uint32_t start : {0x000u, 0x088u, 0x0F0u, 0x348u, 0x4B0u, 0xCD0u}) {
            reference::State s = {};
            uint8_t data[0x1000] = {};
            for (int i = 1; i < 32; i++) {
                const v4 v = start == 0x348 || start == 0x4B0 ? vector(-3, 3) : vector(-100, 100);
                memcpy(s.vf[i], &v, 16);
            }
            if (start == 0x348 || start == 0x4B0) { // boxes of different size in front of a camera
                const float size = between(0.01f, 2);
                const v4 rows[8] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1.01f, 1}, {0, 0, -0.1f, 0},
                    {size, 0, between(-0.1f, 0.1f), 0}, {0, size, 0, 0}, {0, 0, size, 0}, {between(-6, 6), between(-6, 6), between(-1, 9), 1}};
                memcpy(s.vf[4], rows, sizeof rows);
            }
            s.vf[0][3] = 0x3F800000;
            memcpy(ee_state.vf, s.vf, sizeof s.vf);
            ee_state.vi[2] = 0;
            reference::run_vu0(s, code.data(), data, start);
            vu0_call(start);
            bool same = true;
            [[maybe_unused]] const auto equal = [&](int first, int last) { same &= !memcmp(&ee_state.vf[first], s.vf[first], 16u * (unsigned)(last - first + 1)); };
#if defined(VU_AS_RECORDED) || defined(EE_EXACT)
            if (start == 0x348 || start == 0x4B0) { equal(3, 31); same &= ee_state.vi[2] == (uint32_t)(s.vi[2] & 0xFFFF); }
            else if (start == 0x0F0) { equal(4, 31); same &= bits(ee_state.q) == s.q; }
            else equal(1, 31);
#else // Close: 8 units in the last place of the largest term. Terms are up to 100 * 100, in the skinning up to 100 * 100 * 100.
            const float largest = start == 0x088 || start == 0xCD0 ? 1e6f : 1e4f, tolerance = largest * 8 / 8388608;
            for (int i = 4; i < 32; i++) for (int l = 0; l < 4; l++) {
                float f;
                memcpy(&f, &s.vf[i][l], 4);
                same &= std::fabs(ee_state.vf[i][l] - f) <= tolerance;
            }
            if (start == 0x348 || start == 0x4B0) same &= ee_state.vi[2] == (uint32_t)(s.vi[2] & 0xFFFF);
#endif
            char label[32];
            snprintf(label, sizeof label, "VU0 0x%03x, made", start);
            Count &c = by_entry[label];
            c.runs++;
            c.same += same;
            if (!same && verbose && shown++ < 12) {
                printf("DIFFERENT %s: vi2 %x, should be %x\n", label, ee_state.vi[2], s.vi[2]);
                for (int i = 1; i < 32; i++) if (memcmp(&ee_state.vf[i], s.vf[i], 16)) {
                    const ee_u4 v = (ee_u4)ee_state.vf[i];
                    printf("  vf%d: %08x %08x %08x %08x, should be %08x %08x %08x %08x\n", i, v[0], v[1], v[2], v[3], s.vf[i][0], s.vf[i][1], s.vf[i][2], s.vf[i][3]);
                }
            }
        }

    const std::vector<uint8_t> particles = program("PARTICLES_PROGRAM", "particles");
    for (int k = 0; k < copies * 200 && !particles.empty(); k++)
        for (uint32_t start : {0x0000u, 0x04A8u, 0x0A20u}) {
            Run r = {};
            r.start = start;
            r.top = (uint32_t)whole(0, 1) * 229;
            r.cycles = 1000000;
            const Data d = {r.data};
            const int t = (int)r.top;
            const v4 view[4] = {{1, 0, 0, 0}, {0, 1.2f, 0, 0},
                {between(-0.3f, 0.3f), between(-0.3f, 0.3f), 1.01f, 1}, {between(-1, 1), between(-1, 1), between(-1, 4), between(0, 5)}};
            const v4 screen[4] = {{320, 0, 0, 0}, {0, -224, 0, 0}, {0, 0, -30000, 0}, {2048, 2048, 32000, 1}};
            for (int i = 0; i < 4; i++) { d.set(t + i, view[i]); d.set(t + 4 + i, screen[i]); }
            d.set(t + 8, vector(-10, 0));
            d.set(t + 9, vector(5, 20));
            d.set(t + 10, vector(-3, 3));
            d.set_integer(t + 11, 0, whole(1, 60));
            d.set(t + 12, vector(1, 2));
            d.set(t + 13, v4{0, 0, 1, 0});
            d.set(t + 14, v4{1, 1, 1, 0});
            d.set(t + 15, vector(0.01f, 0.5f));
            const v4 tag = (v4)ee_u4{start == 0x4A8 ? 2u | 0x8000 : 1u | 0x8000, start == 0x4A8 ? 0x20000000u : 0x50000000u, start == 0x4A8 ? 0x52u : 0x52521u, 0};
            d.set(t + 16, start == 0x4A8 ? tag : (v4)ee_i4{whole(0, 255), whole(0, 255), whole(0, 255), whole(0, 128)});
            d.set(t + 17, tag);
            r.before.vf[0][3] = 0x3F800000;
            char label[40];
            snprintf(label, sizeof label, "particles 0x%04x, made", start);
            check(r, PARTICLES, particles, false, label);
        }
}
