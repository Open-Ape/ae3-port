"""Gives a copy of the interpreter the console's arithmetic (ps2float). Used by build.sh.

What it changes is also the list of the known differences between the interpreter and the console; see README.md."""
import os
import re
import sys

folder = sys.argv[1]


def edit(name, pairs):
    path = os.path.join(folder, name)
    with open(path, encoding='utf-8') as f:
        text = f.read()
    for old, new in pairs:
        if text.count(old) != 1:
            raise SystemExit('%s: expected once, found %d times: %s' % (name, text.count(old), old[:80]))
        text = text.replace(old, new)
    with open(path, 'w', encoding='utf-8') as f:
        f.write(text)


# Add, subtract, multiply, multiply-add: value and flags, from operands that are not limited or flushed before.
edit('ps2_vu1_core.cpp', [('#include <ps2_log.h>', '#include <ps2_log.h>\n#include "ps2float.h"'), ('''    if (plan.form != FmacExactForm::None)
    {
#if PS2X_VU_FMAC_SSE2''', '''    if (plan.form != FmacExactForm::None)
    {
        {
            const auto b = [](float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; };
            const float *vr = m_state.vf[FS(upper)], *tr = m_state.vf[FT(upper)];
            static constexpr uint8_t left[4] = {1u, 2u, 0u, 3u}, right[4] = {2u, 0u, 1u, 3u};
            for (uint32_t c = 0; c < 4u; ++c)
            {
                laneFlags[c] = 0u;
                if ((dest & laneForComponent(c)) == 0u) continue;
                const uint32_t x = b(plan.right == FmacExactRight::VtBc ? tr[plan.bc] : plan.right == FmacExactRight::Q ? m_state.q
                    : plan.right == FmacExactRight::I ? m_state.i : tr[c]);
                const uint32_t v = b(vr[c]), acc = b(m_state.acc[c]);
                uint64_t r = 0;
                switch (plan.form) {
                case FmacExactForm::Add: r = ps2f_add(v, x); break;
                case FmacExactForm::Sub: r = ps2f_sub(v, x); break;
                case FmacExactForm::Mul: r = ps2f_mul(v, x); break;
                case FmacExactForm::MAdd: r = ps2f_madd(acc, v, x, 0); break;
                case FmacExactForm::MSub: r = ps2f_msub(acc, v, x, 0); break;
                case FmacExactForm::OuterMul: r = c == 3u ? 0 : ps2f_mul(b(vr[left[c]]), b(tr[right[c]])); break;
                default: r = c == 3u ? 0 : ps2f_msub(acc, b(vr[left[c]]), b(tr[right[c]]), 0); break;
                }
                const uint32_t o = (uint32_t)r;
                std::memcpy(&result[c], &o, 4);
                laneFlags[c] = (uint8_t)(((o << 1) == 0) | (o >> 31) << 1 | ((r & PS2F_UF) != 0) << 2 | ((r & PS2F_OF) != 0) << 3);
            }
            return;
        }
#if PS2X_VU_FMAC_SSE2''')])

# The largest number of the console is 7FFFFFFF; quotients and results of the function block keep all bits.
path = os.path.join(folder, 'ps2_vu1_core.cpp')
with open(path, encoding='utf-8') as f:
    text = f.read()
for name in ('queueQ(float value, uint32_t latency, uint32_t statusDi)', 'queueP(float value, uint32_t latency)'):
    old = 'void VU1Interpreter::' + name + '\n{\n    uint32_t ignoredFlags = 0u;\n    value = normalizeResult(value, ignoredFlags);\n'
    if text.count(old) != 1:
        raise SystemExit('ps2_vu1_core.cpp: not found: ' + name)
    text = text.replace(old, 'void VU1Interpreter::' + name + '\n{\n')
with open(path, 'w', encoding='utf-8') as f:
    f.write(text)

# Division, roots, 1 / length.
bits = '[](float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }'
to_float = '[](uint64_t r) { const uint32_t u = (uint32_t)r; float f; std::memcpy(&f, &u, 4); return f; }'
edit('ps2_vu1_lower.cpp', [
    ('#include <cmath>', '#include <cmath>\n#include "ps2float.h"\n#include <cstring>\nstatic const auto toBits = %s;\nstatic const auto toFloat = %s;' % (bits, to_float)),
    ('                queueQ(result, 7u, statusDi);', '                result = toFloat(ps2f_div(toBits(m_state.vf[vfS][fsf]), toBits(m_state.vf[vfT][ftf])));\n                queueQ(result, 7u, statusDi);'),
    ('queueQ(std::sqrt(std::fabs(val)), 7u,', 'queueQ(toFloat(ps2f_sqrt(toBits(m_state.vf[vfT][ftf]) & 0x7FFFFFFFu)), 7u,'),
    ('                queueQ(result, 13u, statusDi);', '                result = toFloat(ps2f_rsqrt(toBits(m_state.vf[vfS][fsf]), toBits(m_state.vf[vfT][ftf])));\n                queueQ(result, 13u, statusDi);'),
    ('queueP(len != 0.0f ? 1.0f / len : len, 24u);', '''(void)len;
                uint32_t s[3];
                for (int c = 0; c < 3; ++c) { const uint32_t u = toBits(m_state.vf[vfS][c]); s[c] = (uint32_t)ps2f_mul(u, u); }
                queueP(toFloat(ps2f_rsqrt(PS2F_ONE, (uint32_t)ps2f_add((uint32_t)ps2f_add(s[0], s[1]), s[2]))), 24u);'''),
])

# Minimum, maximum, absolute value: all bits of the operands count and stay.
path = os.path.join(folder, 'ps2_vu1_upper.cpp')
with open(path, encoding='utf-8') as f:
    text = f.read()
text = text.replace('#include <limits>', '''#include <limits>
static inline float vuPick(float a, float b, bool larger)
{
    int32_t x, y;
    std::memcpy(&x, &a, 4);
    std::memcpy(&y, &b, 4);
    const int32_t i = x < 0 ? (int32_t)(0x80000000u - (uint32_t)x) - 1 : x, j = y < 0 ? (int32_t)(0x80000000u - (uint32_t)y) - 1 : y;
    return (i > j) == larger ? a : b;
}''', 1)
text, n = re.subn(r'\(vs\[c\] ([<>]) (bc|i|vt\[c\])\) \? vs\[c\] : (?:bc|i|vt\[c\])', lambda k: 'vuPick(vs[c], %s, %s)' % (k[2], 'true' if k[1] == '>' else 'false'), text)
if n != 6:
    raise SystemExit('ps2_vu1_upper.cpp: %d places with minimum or maximum, expected 6' % n)
text = text.replace('    vuNormalizeOperands4(m_state.vf[fs], normalizedVs);\n    vuNormalizeOperands4(m_state.vf[ft], normalizedVt);',
                    '    std::memcpy(normalizedVs, m_state.vf[fs], 16);\n    std::memcpy(normalizedVt, m_state.vf[ft], 16);')
text = text.replace('const double scaled = static_cast<double>(value)', 'const double scaled = static_cast<double>(vuNormalizeOperand(value))')
with open(path, 'w', encoding='utf-8') as f:
    f.write(text)
