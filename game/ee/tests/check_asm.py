#!/usr/bin/env python3
"""Checks the functions made by asm2cpp.py against the statements themselves.

    check_asm.py signatures.json [-n RUNS] [--cxx g++] [--ids 1,2,3]

Every translated statement is assembled by the GNU assembler for the R5900 (mips-linux-gnu-as), disassembled again,
and run by the small interpreter below, which shares no code with ee.h or asm2cpp.py (only ps2float for the four basic
float operations). The generated function gets the same operands, memory and register state. Results, memory and state
have to be the same bits. Uses the exact form. Runs on Linux.
"""
import argparse
import ctypes
import json
import os
import random
import re
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
EE = os.path.dirname(HERE)
sys.path.insert(0, EE)
sys.dont_write_bytecode = True
import asm2cpp  # noqa: E402  (only to make the functions, and for the list of what was translated)

M32, M64, M128 = (1 << 32) - 1, (1 << 64) - 1, (1 << 128) - 1
ARENA, SIZE = 0x10000000, 0x130000
C = asm2cpp.CTYPES


def sx(v, n=32):
    v &= (1 << n) - 1
    return (v - (1 << n) if v >> (n - 1) else v)


def lanes(v, n=32):
    return [(v >> i) & ((1 << n) - 1) for i in range(0, 128, n)]


def join(parts, n=32):
    return sum((p & ((1 << n) - 1)) << (i * n) for i, p in enumerate(parts))


class Skip(Exception):
    pass


class Machine:
    def __init__(self, fl):
        self.fl = fl
        self.g, self.f = [0] * 32, [0] * 32
        self.g[28] = 0x734070  # $gp never changes in the game
        self.vf, self.acc = [[0] * 4 for _ in range(32)], [0] * 4
        self.q = self.i = self.r = self.status = self.mac = self.clip = self.sa = self.facc = 0
        self.lo, self.hi, self.cond = [0, 0], [0, 0], False
        self.mem, self.written = b'', {}

    # memory
    def read(self, a, n):
        a = a & M32
        if not ARENA <= a <= ARENA + SIZE - n:
            raise Skip('address %#x' % a)
        return int.from_bytes(bytes(self.written.get(a + k, self.mem[a + k - ARENA]) for k in range(n)), 'little')

    def write(self, a, n, v):
        a = a & M32
        if not ARENA <= a <= ARENA + SIZE - n:
            raise Skip('address %#x' % a)
        for k in range(n):
            self.written[a + k] = (v >> (8 * k)) & 255

    def low(self, n):
        return self.g[n] & M64

    def set_low(self, n, v):
        if n:
            self.g[n] = (self.g[n] >> 64 << 64) | (v & M64)

    def set_all(self, n, v):
        if n:
            self.g[n] = v & M128

    # one float operation: result bits, flags
    def fop(self, name, *a):
        r = getattr(self.fl, 'ps2f_' + name)(*a)
        return r & M32, r >> 32


REG = r'\$(\d+)'
GP = {'zero': 0, 'at': 1, 'gp': 28, 'sp': 29, 'ra': 31, 's8': 30}


def reg(t):
    t = t.lstrip('$')
    return GP[t] if t in GP else int(t)


def fpr(t):
    return int(re.fullmatch(r'\$?f(\d+)', t)[1])


def vfr(t):
    m = re.fullmatch(r'\$?vf(\d+)([xyzw]*)', t)
    return int(m[1]), m[2]


def order(u):   # as a signed number, zeros equal, denormals zero
    m = u & 0x7FFFFFFF
    if m < 0x800000:
        m = 0
    return -m if u >> 31 else m


def bigger(a, b):
    ka, kb = [(-(u & 0x7FFFFFFF) - 1) if u >> 31 else u for u in (a, b)]
    return ka > kb


def f2i(u, frac=0):
    e = (u >> 23) & 255
    if e == 0:
        return 0
    m = ((u & 0x7FFFFF) | 0x800000)
    v = m << (e - 150 + frac) if e - 150 + frac >= 0 else m >> -(e - 150 + frac)
    if u >> 31:
        v = -v
    return max(-(1 << 31), min((1 << 31) - 1, v)) & M32


def i2f(u, frac=0):
    v = sx(u)
    if v == 0:
        return 0
    m = abs(v)
    top = m.bit_length() - 1
    m = m >> (top - 23) if top > 23 else m << (23 - top)
    return (0x80000000 if v < 0 else 0) | ((127 + top - frac) << 23) | (m & 0x7FFFFF)


# What the interpreter leaves out, because it needs more than registers and memory.
ELSEWHERE = {'vcallms': 'it runs a program of VU0, see game/vu/', 'vsqi': 'it writes to the memory of VU0', 'vlqi': 'it reads the memory of VU0',
             'bc0f': 'it asks whether a transfer is finished', 'bc0t': 'it asks whether a transfer is finished'}


def step(m, op, a):
    """One instruction that is not a jump."""
    def imm(t):
        return int(t, 0)

    def addr(t):
        k = re.fullmatch(r'(-?\w*)\((\$?\w+)\)', t)
        return (int(k[1] or '0', 0) + sx(m.low(reg(k[2])), 64)) & M64

    if op in ('nop', 'sync', 'sync.l', 'sync.p', 'pref', 'vnop', 'vwaitq', 'ssnop'):
        return
    if op.partition('.')[0] in ELSEWHERE:
        raise Skip(ELSEWHERE[op.partition('.')[0]])
    if op.startswith('v') or op in ('lqc2', 'sqc2') or re.match(r'(qmtc2|qmfc2|cfc2|ctc2)', op):
        return vu(m, op, a, addr)
    lo = m.low
    two = {'addu': lambda x, y: sx(x + y), 'add': lambda x, y: sx(x + y), 'subu': lambda x, y: sx(x - y), 'daddu': lambda x, y: x + y,
           'and': lambda x, y: x & y, 'or': lambda x, y: x | y, 'xor': lambda x, y: x ^ y, 'nor': lambda x, y: ~(x | y),
           'sltu': lambda x, y: int(x < y), 'dsllv': lambda x, y: x << (y & 63)}
    if op in ('ei', 'di'):
        m.status0 = m.status0 | 0x10000 if op == 'ei' else m.status0 & ~0x10000
        return
    if op in ('mfc0', 'mtc0') and a[1] == '$12':
        if op == 'mfc0':
            return m.set_low(reg(a[0]), sx(m.status0))
        m.status0 = lo(reg(a[0])) & M32
        return
    if op == 'mfc0' and a[1] == '$28':
        raise Skip('it asks what the cache holds')
    if op in ('cache', 'mtps', 'mtpc'):
        return
    if op == 'break':
        raise Skip('it is there to stop the program')
    if op in two:
        return m.set_low(reg(a[0]), two[op](lo(reg(a[1])), lo(reg(a[2]))))
    one = {'addiu': lambda x, i: sx(x + i), 'addi': lambda x, i: sx(x + i), 'daddiu': lambda x, i: x + i, 'andi': lambda x, i: x & i,
           'ori': lambda x, i: x | i, 'xori': lambda x, i: x ^ i, 'sltiu': lambda x, i: int(x < (i & M64)),
           'sll': lambda x, i: sx(x << i), 'srl': lambda x, i: sx((x & M32) >> i), 'dsll': lambda x, i: x << i,
           'dsll32': lambda x, i: x << (32 + i), 'dsrl32': lambda x, i: x >> (32 + i)}
    if op in one:
        return m.set_low(reg(a[0]), one[op](lo(reg(a[1])), imm(a[2])))
    if op == 'move':
        return m.set_low(reg(a[0]), lo(reg(a[1])))
    if op == 'not':
        return m.set_low(reg(a[0]), ~lo(reg(a[1])))
    if op == 'li':
        return m.set_low(reg(a[0]), imm(a[1]))
    if op == 'lui':
        return m.set_low(reg(a[0]), sx(imm(a[1]) << 16))
    if op in ('movn', 'movz'):
        if (lo(reg(a[2])) != 0) == (op == 'movn'):
            m.set_low(reg(a[0]), lo(reg(a[1])))
        return
    if op == 'mult':
        x, y = a[-2:]
        p = sx(lo(reg(x))) * sx(lo(reg(y)))
        m.lo[0], m.hi[0] = sx(p) & M64, sx(p >> 32) & M64
        return
    if op == 'div':
        x, y = (sx(lo(reg(t))) for t in a[-2:])
        q = (abs(x) // abs(y)) * (1 if (x < 0) == (y < 0) else -1) if y else 1 if x < 0 else -1
        m.lo[0], m.hi[0] = sx(q) & M64, sx(x - q * y) & M64
        return
    if op in ('mflo', 'mfhi'):
        return m.set_low(reg(a[0]), (m.lo if op == 'mflo' else m.hi)[0])
    loads = {'lb': (1, 1), 'lbu': (1, 0), 'lh': (2, 1), 'lhu': (2, 0), 'lw': (4, 1), 'lwu': (4, 0), 'ld': (8, 0)}
    if op in loads:
        n, signed = loads[op]
        v = m.read(addr(a[1]), n)
        return m.set_low(reg(a[0]), sx(v, 8 * n) if signed else v)
    stores = {'sb': 1, 'sh': 2, 'sw': 4, 'sd': 8}
    if op in stores:
        return m.write(addr(a[1]), stores[op], lo(reg(a[0])))
    if op in ('lwl', 'lwr', 'swl', 'swr'):
        at = addr(a[1])
        n = at & 3
        old = lo(reg(a[0]))
        part = [(old >> (8 * k)) & 255 for k in range(4)]
        if op == 'lwl':
            for k in range(n + 1):
                part[3 - k] = m.read(at - k, 1)
            return m.set_low(reg(a[0]), sx(join(part, 8)))
        if op == 'lwr':
            for k in range(4 - n):
                part[k] = m.read(at + k, 1)
            v = join(part, 8)
            return m.set_low(reg(a[0]), sx(v) if n == 0 else (old >> 32 << 32) | v)
        if op == 'swl':
            for k in range(n + 1):
                m.write(at - k, 1, part[3 - k])
        else:
            for k in range(4 - n):
                m.write(at + k, 1, part[k])
        return
    if op == 'lq':
        return m.set_all(reg(a[0]), m.read(addr(a[1]) & ~15, 16))
    if op == 'sq':
        return m.write(addr(a[1]) & ~15, 16, m.g[reg(a[0])])
    # 128-bit integers
    if op in ('ppacw', 'ppach', 'ppacb'):
        n = {'w': 32, 'h': 16, 'b': 8}[op[4]]
        s, t = (lanes(m.g[reg(x)], n) for x in a[1:])
        return m.set_all(reg(a[0]), join(t[::2] + s[::2], n))
    if op.startswith('pext'):
        n = {'w': 32, 'h': 16, 'b': 8}[op[5]]
        s, t = (lanes(m.g[reg(x)], n) for x in a[1:])
        h = 64 // n
        s, t = (s[h:], t[h:]) if op[4] == 'u' else (s[:h], t[:h])
        return m.set_all(reg(a[0]), join([x for p in zip(t, s) for x in p], n))
    if op == 'pcpyld':
        return m.set_all(reg(a[0]), lo(reg(a[1])) << 64 | lo(reg(a[2])))
    if op == 'pcpyud':
        return m.set_all(reg(a[0]), m.g[reg(a[2])] >> 64 << 64 | m.g[reg(a[1])] >> 64)
    if op == 'pcpyh':
        t = lanes(m.g[reg(a[1])], 16)
        return m.set_all(reg(a[0]), join([t[0]] * 4 + [t[4]] * 4, 16))
    if op == 'pinteh':
        s, t = (lanes(m.g[reg(x)], 16) for x in a[1:])
        return m.set_all(reg(a[0]), join([x for k in range(0, 8, 2) for x in (t[k], s[k])], 16))
    if op == 'pexcw':
        w = lanes(m.g[reg(a[1])])
        return m.set_all(reg(a[0]), join([w[0], w[2], w[1], w[3]]))
    if op == 'prot3w':
        t = lanes(m.g[reg(a[1])])
        return m.set_all(reg(a[0]), join([t[1], t[2], t[0], t[3]]))
    bit = {'pand': lambda x, y: x & y, 'por': lambda x, y: x | y, 'pxor': lambda x, y: x ^ y, 'pnor': lambda x, y: ~(x | y)}
    if op in bit:
        return m.set_all(reg(a[0]), bit[op](m.g[reg(a[1])], m.g[reg(a[2])]))
    k = re.fullmatch(r'p(add|sub|ceq|max|min)([bhw])', op)
    if k:
        n = {'w': 32, 'h': 16, 'b': 8}[k[2]]
        fn = {'add': lambda x, y: x + y, 'sub': lambda x, y: x - y, 'ceq': lambda x, y: -(x == y), 'max': max, 'min': min}[k[1]]
        s, t = ([sx(x, n) for x in lanes(m.g[reg(x)], n)] for x in a[1:])
        return m.set_all(reg(a[0]), join([fn(x, y) for x, y in zip(s, t)], n))
    if op in ('psllw', 'psraw'):
        n = imm(a[2])
        return m.set_all(reg(a[0]), join([x << n if op == 'psllw' else sx(x) >> n for x in lanes(m.g[reg(a[1])])]))
    if op == 'phmadh':
        s, t = ([sx(x, 16) for x in lanes(m.g[reg(x)], 16)] for x in a[1:])
        p = [x * y for x, y in zip(s, t)]
        d = [p[k] + p[k + 1] for k in range(0, 8, 2)]
        full = [join([d[k], p[2 * k + 1]]) for k in range(4)]
        m.lo, m.hi = [full[0], full[2]], [full[1], full[3]]
        return m.set_all(reg(a[0]), join(d))
    if op == 'plzcw':
        out = []
        for w in lanes(lo(reg(a[1])))[:2]:
            w = w ^ M32 if w >> 31 else w
            out.append(32 - w.bit_length() - 1)
        return m.set_low(reg(a[0]), out[0] | out[1] << 32)
    if op in ('mtsab', 'mtsah'):
        n = 15 if op == 'mtsab' else 7
        m.sa = ((lo(reg(a[0])) & n) ^ (imm(a[1]) & n)) * (1 if op == 'mtsab' else 2)
        return
    if op == 'qfsrv':
        return m.set_all(reg(a[0]), (m.g[reg(a[1])] << 128 | m.g[reg(a[2])]) >> (8 * m.sa))
    # FPU
    if op == 'mtc1':
        m.f[fpr(a[1])] = lo(reg(a[0])) & M32
        return
    if op == 'mfc1':
        return m.set_low(reg(a[0]), sx(m.f[fpr(a[1])]))
    if op == 'lwc1':
        m.f[fpr(a[0])] = m.read(addr(a[1]), 4)
        return
    if op == 'swc1':
        return m.write(addr(a[1]), 4, m.f[fpr(a[0])])
    k = re.fullmatch(r'(\w+)\.s(?:\.w)?', op)
    if op == 'trunc.w.s':
        m.f[fpr(a[0])] = f2i(m.f[fpr(a[1])])
    elif op == 'cvt.s.w':
        m.f[fpr(a[0])] = i2f(m.f[fpr(a[1])])
    elif op in ('c.lt.s', 'c.le.s', 'c.eq.s'):
        x, y = (order(m.f[fpr(t)]) for t in a)
        m.cond = {'lt': x < y, 'le': x <= y, 'eq': x == y}[op[2:4]]
    elif op in ('add.s', 'sub.s', 'mul.s', 'div.s', 'rsqrt.s'):
        m.f[fpr(a[0])] = m.fop(op[:-2], m.f[fpr(a[1])], m.f[fpr(a[2])])[0]
    elif op == 'sqrt.s':
        m.f[fpr(a[0])] = m.fop('sqrt', m.f[fpr(a[1])] & 0x7FFFFFFF)[0]
    elif op in ('max.s', 'min.s'):
        x, y = m.f[fpr(a[1])], m.f[fpr(a[2])]
        m.f[fpr(a[0])] = x if bigger(x, y) == (op == 'max.s') else y
    elif op == 'abs.s':
        m.f[fpr(a[0])] = m.f[fpr(a[1])] & 0x7FFFFFFF
    elif op == 'neg.s':
        m.f[fpr(a[0])] = m.f[fpr(a[1])] ^ 0x80000000
    elif op == 'mov.s':
        m.f[fpr(a[0])] = m.f[fpr(a[1])]
    elif op in ('adda.s', 'suba.s', 'mula.s'):
        m.facc = m.fop(op[:3], m.f[fpr(a[0])], m.f[fpr(a[1])])[0]
    elif op in ('madd.s', 'msub.s'):
        m.f[fpr(a[0])] = m.fop(op[:4], m.facc, m.f[fpr(a[1])], m.f[fpr(a[2])], 0)[0]
    else:
        raise KeyError('interpreter has no %s %s' % (op, a))


def vu(m, op, a, addr):
    op = re.sub(r'^(qmtc2|qmfc2|cfc2|ctc2)\.n?i$', r'\1', op)

    def put(n, field, v):
        if n:
            m.vf[n][field] = v & M32
    if op == 'lqc2':
        n = vfr(a[0])[0]
        for k, v in enumerate(lanes(m.read(addr(a[1]), 16))):
            put(n, k, v)
        return
    if op == 'sqc2':
        return m.write(addr(a[1]), 16, join(m.vf[vfr(a[0])[0]]))
    if op == 'qmtc2':
        for k, v in enumerate(lanes(m.g[reg(a[0])])):
            put(vfr(a[1])[0], k, v)
        return
    if op == 'qmfc2':
        return m.set_all(reg(a[0]), join(m.vf[vfr(a[1])[0]]))
    if op in ('cfc2', 'ctc2'):
        n = int(re.fullmatch(r'\$?(?:vi)?(\d+)', a[1])[1])
        if n == 29 and op == 'cfc2':
            return m.set_low(reg(a[0]), 0)
        if n == 28:
            raise Skip('it stops VU0 or asks whether it runs')
        names = {16: 'status', 17: 'mac', 18: 'clip', 21: 'i', 22: 'q', 20: 'r'}
        if op == 'cfc2':
            return m.set_low(reg(a[0]), sx(getattr(m, names[n])))
        v = m.low(reg(a[0])) & M32
        if n == 16:
            m.status = (m.status & 0x3F) | (v & 0xFC0)
        elif n != 17:
            setattr(m, names[n], v)
        return
    name, _, fields = op[1:].partition('.')
    use = ['xyzw'.index(c) for c in (fields or 'xyzw')]
    a = [t.strip() for t in a]
    if name in ('div', 'sqrt', 'rsqrt'):
        v = [m.vf[n]['xyzw'.index(f)] for n, f in (vfr(t) for t in a[1:])]
        if name == 'sqrt':
            v[0] &= 0x7FFFFFFF
        m.q = m.fop(name, *v)[0]
        return
    if name == 'rinit':
        n, f = vfr(a[1])
        m.r = m.vf[n]['xyzw'.index(f)] & 0x7FFFFF
        return
    if name in ('rget', 'rnext'):
        if name == 'rnext':
            m.r = ((m.r << 1) | ((m.r >> 4 ^ m.r >> 22) & 1)) & 0x7FFFFF
        for k in use:
            put(vfr(a[0])[0], k, m.r | 0x3F800000)
        return
    if name.startswith('clip'):
        s, w = m.vf[vfr(a[0])[0]], m.vf[vfr(a[1])[0]][3]
        size = abs(order(w))
        bits = 0
        for k in range(3):
            bits |= (order(s[k]) > size) << (2 * k) | (order(s[k]) < -size) << (2 * k + 1)
        m.clip = ((m.clip << 6) | bits) & 0xFFFFFF
        return
    k = re.fullmatch(r'(ftoi|itof)(\d+)', name)
    if k or name in ('move', 'abs', 'mr32'):
        s = list(m.vf[vfr(a[1])[0]])
        n = vfr(a[0])[0]
        for f in use:
            if k:
                put(n, f, (f2i if k[1] == 'ftoi' else i2f)(s[f], int(k[2])))
            else:
                put(n, f, s[f] if name == 'move' else s[f] & 0x7FFFFFFF if name == 'abs' else s[(f + 1) % 4])
        return
    if name in ('opmula', 'opmsub'):
        s, t = m.vf[vfr(a[1])[0]], m.vf[vfr(a[2])[0]]
        pairs = [(s[1], t[2]), (s[2], t[0]), (s[0], t[1])]
        base, to_acc = ('mul', True) if name == 'opmula' else ('msub', False)
        use = [0, 1, 2]
    else:
        k = re.fullmatch(r'(madd|msub|add|sub|mul|max|mini)(a?)([xyzwiq]?)', name)
        base, to_acc = k[1], bool(k[2])
        s = m.vf[vfr(a[1])[0]]
        if k[3] in ('i', 'q') and k[3]:
            t = [m.i if k[3] == 'i' else m.q] * 4
        else:
            n, f = vfr(a[2])
            t = [m.vf[n]['xyzw'.index(k[3])]] * 4 if k[3] else m.vf[n]
        pairs = [(x, y) for x, y in zip(s, t)]
    out, mac = {}, 0
    for f in use:
        x, y = pairs[f]
        if base in ('max', 'mini'):
            out[f] = x if bigger(x, y) == (base == 'max') else y
            continue
        out[f], flags = m.fop(base, m.acc[f], x, y, 0) if base in ('madd', 'msub') else m.fop(base, x, y)
        sh = 3 - f
        mac |= (out[f] & 0x7FFFFFFF == 0) << sh | (out[f] >> 31) << (4 + sh) | (flags >> 1 & 1) << (8 + sh) | (flags & 1) << (12 + sh)
    if base not in ('max', 'mini'):
        m.mac = mac
        now = sum(bool(mac >> (4 * k) & 15) << k for k in range(4))
        m.status = (m.status & 0xFF0) | now | now << 6
    for f, v in out.items():
        if to_acc:
            m.acc[f] = v
        else:
            put(vfr(a[0])[0], f, v)


JUMP = re.compile(r'(b|beq|bne|beqz|bnez|bc1f|bc1t)l?$')


def run(m, program):
    pc, n = 0, 0
    while pc < len(program):
        n += 1
        if n > 2000:
            raise Skip('does not end')
        op, a = program[pc]
        if not JUMP.match(op):
            step(m, op, a)
            pc += 1
            continue
        likely = op.endswith('l')
        kind = op[:-1] if likely else op
        if kind == 'b':
            taken = True
        elif kind in ('beq', 'bne'):
            taken = (m.low(reg(a[0])) == m.low(reg(a[1]))) == (kind == 'beq')
        elif kind in ('beqz', 'bnez'):
            taken = (m.low(reg(a[0])) == 0) == (kind == 'beqz')
        else:
            taken = m.cond == (kind == 'bc1t')
        if taken or not likely:
            if pc + 1 < len(program):
                step(m, *program[pc + 1])
        pc = a[-1] if taken else pc + 2


# ---------------------------------------------------------------- from the statement to a program

class Case:
    """The text of one statement with real registers."""
    def __init__(self, e, rng):
        self.e = e
        text = re.sub(r'\\([0-9A-Fa-f]{2})', lambda k: chr(int(k[1], 16)), e['template'].replace('\\\\', '\\5C'))
        text = text.replace('$$', '\1')
        self.ops, params = [], list(e['operands'])
        taken = {int(n) for n in re.findall('\1(\\d+)', text)} | {0, 1, 26, 27, 28, 29, 31}
        free = [n for n in range(2, 31) if n not in taken]
        ftaken = {int(n) for n in re.findall('\1f(\\d+)', text)}
        ffree = [n for n in range(1, 32) if n not in ftaken]
        vtaken = {int(n) for n in re.findall(r'vf0*(\d+)', text)} | {0}
        vfree = [n for n in range(1, 32) if n not in vtaken]
        self.results = asm2cpp.result_types(e['result'])
        results = iter(self.results)
        at = 0
        for c in asm2cpp.split_top(e['constraints']):
            if c.startswith('~'):
                continue
            n = len(self.ops)
            o = {'c': c, 'out': c.startswith('=') and '*' not in c, 'param': None}
            letter = c.lstrip('=&*')
            if o['out']:
                o['type'] = next(results)
            else:
                o['param'], o['type'] = at, params[at]
                at += 1
            if letter.isdigit():
                o['place'] = self.ops[int(letter)]['place']
            elif '*' in c:
                o['place'] = ('m', free.pop(0))
            elif letter == 'i':
                o['place'] = ('i', None)
            elif letter == 'x':
                vector = re.search(r'(^|\n)\s*(v[a-z]\S*|lqc2|sqc2|qmtc2|qmfc2)[^\n]*\$%d(?!\d)' % n, text) or o['type'] in asm2cpp.WIDE
                o['place'] = ('v', vfree.pop(0)) if vector else ('f', ffree.pop(0))
            elif letter == 'l':
                o['place'] = ('l', 0)
            else:
                o['place'] = ('g', free.pop(0))
            self.ops.append(o)
        # What a register is used for decides which values make sense.
        self.base = {int(n) for n in re.findall(r'\(\$(\d+)\)', text)}
        self.loop = bool(re.search(r'\b1b\b|\b3b\b', text))
        self.shift = 0
        k = re.search(r'%lo\(D_(\w{8})\)\(', text)
        if k:
            self.shift = sx(int(k[1], 16), 16)
        self.text = text
        self.flags = bool(re.search(r'cfc2[^\n]*vi1[67]', text))
        self.consts = {}
        for n, o in enumerate(self.ops):
            if o['place'][0] == 'i':
                self.consts[n] = ARENA + 0x12340 + 16 * n if o['type'] == 'ptr' else 0x30 + n
        self.program = None

    def assembly(self):
        text = self.text

        def operand(k):
            n = int(k[1])
            kind, r = self.ops[n]['place']
            if kind == 'i':
                return '%d' % self.consts[n]
            return {'g': '$%s', 'f': '$f%s', 'v': '$vf%s', 'm': '0($%s)', 'l': '$%s'}[kind] % r
        text = re.sub(r'\$\{(\d+)(?::\w+)?\}', r'$\1', text)
        text = re.sub(r'\$(\d+)', operand, text).replace('\1', '$')

        def part(k):
            v = int(k[2][2:], 16) if k[2].startswith('D_') else int(k[2])
            low = sx(v, 16)
            return str(low if k[1] == 'lo' else ((v - low) >> 16) & 0xFFFF)
        text = re.sub(r'%(hi|lo)\((\w+)\)', part, text)
        text = re.sub(r'(?<![\w$])vf0*(\d+)', r'$vf\1', text)
        # An operand of "la" is an address in a register here.
        text = re.sub(r'\bla (\S+?),\s*0\((\$\d+)\)', r'daddu \1,\2,$0', text)
        # The old assembler took the field of a broadcast from the mnemonic.
        out = []
        for line in text.split('\n'):
            k = re.match(r'(\s*v(?:madd|msub|add|sub|mul|max|mini)a?([xyzw])\.\w+\s+.*\$vf\d+)\s*$', line)
            line = k[1] + k[2] if k else line
            # GNU names: $ACC, $Q, $I, $R; the EE's cvt.w.s, which truncates, is trunc.w.s (the same code word).
            if re.match(r'\s*v[a-z]', line):
                line = re.sub(r'(?<![$\w])(ACC|Q|I|R)\b', r'$\1', line)
            out.append(line.replace('cvt.w.s', 'trunc.w.s'))
        return '\n'.join(out)


def assemble(cases, tools, folder):
    """Assembles all statements in one file; one that fails is taken out and named."""
    bad = {}
    while True:
        src = ['.set noat', '.text']
        owner = {}
        for c in cases:
            if c.e['id'] in bad:
                continue
            src.append('.set push\n.set reorder\n.p2align 3\nS%d:' % cases.index(c))
            for line in c.assembly().split('\n'):
                src.append(line)
                owner[sum(x.count('\n') + 1 for x in src[-1:]) and len('\n'.join(src).split('\n'))] = c.e['id']
            src.append('.set pop\n.set noreorder\nE%d:\n.word 0x0000000d\n.set reorder' % cases.index(c))
        path = os.path.join(folder, 'all.s')
        with open(path, 'w') as f:
            f.write('\n'.join(src) + '\n')
        r = subprocess.run([tools + 'as', '-EL', '-march=r5900', '-mabi=n32', '-mno-micromips', '-O1', '-no-pad-sections', path, '-o', path + '.o'],
                           capture_output=True, text=True)
        errors = re.findall(r'all\.s:(\d+): Error: (.*)', r.stderr)
        if not errors:
            if r.returncode:
                raise SystemExit(r.stderr)
            break
        for line, why in errors:
            who = owner.get(int(line))
            if who is None:
                raise SystemExit('line %s: %s' % (line, why))
            bad.setdefault(who, why)
    text = subprocess.run([tools + 'objdump', '-d', '-z', '-M', 'gpr-names=numeric,cp0-names=numeric', '-m', 'mips:5900', path + '.o'],
                          capture_output=True, text=True, check=True).stdout
    programs, current = {}, None
    for line in text.split('\n'):
        k = re.match(r'([0-9a-f]+) <([SE])(\d+)>:', line)
        if k:
            current = programs.setdefault(cases[int(k[3])].e['id'], []) if k[2] == 'S' else None
            continue
        k = re.match(r'\s*([0-9a-f]+):\s+[0-9a-f]{8}\s+(\S+)\s*(.*)$', line)
        if k and current is not None:
            current.append((int(k[1], 16), k[2], k[3].split('<')[0].strip()))
    for c in cases:
        p = programs.get(c.e['id'])
        if c.e['id'] in bad:
            continue
        p = p or []
        index = {pc: n for n, (pc, _, _) in enumerate(p)}
        c.program = []
        for pc, op, rest in p:
            args = [x.strip() for x in rest.split(',')] if rest else []
            if JUMP.match(op):
                args[-1] = index.get(int(args[-1], 16), len(p))
            c.program.append((op, args))
    return bad


SLOT = '''
#include <string.h>
struct alignas(16) Slot { unsigned char b[16]; };
template <class T> static T get(const Slot &s) { T v; memcpy(&v, s.b, sizeof v); return v; }
template <class T> static void put(Slot &s, T v) { memset(s.b, 0, 16); memcpy(s.b, &v, sizeof v); }
extern "C" void vu0_program(uint32_t) {} // the programs of VU0 have their own tests, game/vu/
class Truncating { // as the game runs: truncate, flush to zero, denormals are zero
    unsigned old = _mm_getcsr();
public:
    Truncating() { _mm_setcsr(old | 0xE040); }
    ~Truncating() { _mm_setcsr(old); }
};
'''


def build(entries, folder, cxx):
    text, report = asm2cpp.translate(entries)
    impossible = {r['id'] for r in report['not_possible']}
    good = [e for e in entries if e['id'] not in impossible]
    text += SLOT
    for e in good:
        types = [re.sub(r'\s+elementtype.*', '', t) for t in e['operands']]
        results = asm2cpp.result_types(e['result'])
        call = 'ee_asm_%s(%s)' % (e['id'], ', '.join('get<%s>(in[%d])' % (C[t], i) for i, t in enumerate(types)))
        if len(results) > 1:
            body = 'const auto r = %s; ' % call + ' '.join('put(out[%d], r.v%d);' % (i, i) for i in range(len(results)))
        elif results:
            body = 'put(out[0], %s);' % call
        else:
            body = call + ';'
        text += 'extern "C" void call_%s([[maybe_unused]] const Slot *in, [[maybe_unused]] Slot *out) { const Truncating mode; %s }\n' % (e['id'], body)
    path = os.path.join(folder, 'gen.cpp')
    with open(path, 'w') as f:
        f.write(text)
    lib = os.path.join(folder, 'gen.so')
    obj = os.path.join(folder, 'ps2float.o')
    subprocess.run([cxx, '-O2', '-fPIC', '-x', 'c++', '-c', os.path.join(EE, 'ps2float', 'ps2float.c'), '-o', obj], check=True)
    subprocess.run([cxx, '-std=c++17', '-O1', '-msse4.1', '-DEE_EXACT', '-fPIC', '-shared', '-I', EE, path, os.path.join(EE, 'ee_builtins.cpp'), obj, '-o', lib], check=True)
    return ctypes.CDLL(lib), good, report


EDGES = [0, 0x80000000, 1, 0x00800000, 0x3F800000, 0xBF800000, 0x3FFFFFFF, 0x4B000000, 0x4F000000, 0xCF000000, 0x7F7FFFFF, 0x7F800000,
         0x7FFFFFFF, 0xFFFFFFFF, 0x0000FFFF, 0x00FF00FF]


def word(rng):
    k = rng.random()
    if k < 0.15:
        return rng.choice(EDGES)
    if k < 0.35:
        return rng.getrandbits(32)
    return rng.getrandbits(1) << 31 | rng.randrange(0x74, 0x8C) << 23 | rng.getrandbits(23)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('signatures')
    ap.add_argument('-n', type=int, default=20)
    ap.add_argument('--cxx', default='g++')
    ap.add_argument('--tools', default='mips-linux-gnu-')
    ap.add_argument('--ids')
    ap.add_argument('--seed', type=int, default=5900)
    args = ap.parse_args()
    with open(args.signatures, encoding='utf-8') as f:
        data = json.load(f)
    entries = data['statements'] if isinstance(data, dict) else data
    if args.ids:
        entries = [e for e in entries if str(e['id']) in args.ids.split(',')]
    # Names with an address, such as D_0069E2F0, are moved into the test's memory.
    for e in entries:
        e['template'] = re.sub(r'D_(00[0-9A-F]{6})', lambda k: 'D_%08X' % (ARENA + 0x20000 + int(k[1], 16) % 0x100000), e['template'])
    rng = random.Random(args.seed)
    libc = ctypes.CDLL(None, use_errno=True)
    libc.mmap.restype = ctypes.c_void_p
    libc.mmap.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_long]
    if libc.mmap(ARENA, SIZE, 3, 0x100022, -1, 0) != ARENA:    # private, anonymous, exactly there
        raise SystemExit('no memory at %#x' % ARENA)
    arena = (ctypes.c_char * SIZE).from_address(ARENA)
    with tempfile.TemporaryDirectory() as folder:
        lib, good, report = build(entries, folder, args.cxx)
        for n, k in dict(add=2, sub=2, mul=2, div=2, rsqrt=2, sqrt=1, madd=4, msub=4).items():
            fn = getattr(lib, 'ps2f_' + n)
            fn.restype, fn.argtypes = ctypes.c_uint64, [ctypes.c_uint32] * k
        cases = [Case(e, rng) for e in good]
        bad = assemble(cases, args.tools, folder)
    state = (ctypes.c_char * 720).in_dll(lib, 'ee_state')
    memory = b''.join(struct.pack('<I', word(rng)) for _ in range(SIZE // 4))
    failed, skipped, checked, runs = {}, {}, 0, 0
    for c in cases:
        ident = c.e['id']
        if ident in bad:
            skipped[ident] = 'the assembler refuses it: ' + bad[ident]
            continue
        done = 0
        for attempt in range(args.n * 3):
            if done >= args.n or ident in failed:
                break
            m = Machine(lib)
            m.mem = memory
            slots, area = b'', 0
            for o in c.ops:     # inputs
                if o['param'] is None:
                    continue
                t = re.sub(r'\s+elementtype.*', '', o['type'])
                n = c.ops.index(o)
                kind, r = o['place']
                tied = o['c'].lstrip('=&*').isdigit() and int(o['c'].lstrip('=&*')) in c.base
                if kind == 'i':
                    v = c.consts[n]
                elif t == 'ptr' or n in c.base or tied:
                    area += 1
                    v = ARENA + 0x100 + area * 0x1000 + 16 * rng.randrange(16)
                    if kind == 'm' and re.search(r'[ls]w[lr]|\b[ls]b|\bl?s?q\b', c.text):
                        v += rng.randrange(16)
                    v -= c.shift
                elif t in ('i1',):
                    v = rng.getrandbits(1)
                elif t in ('i8', 'i16', 'i32', 'i64'):
                    bits = int(t[1:])
                    v = rng.randrange(1, 5) if c.loop else rng.choice([rng.getrandbits(bits), rng.randrange(20), 0, word(rng) if bits > 16 else 1])
                    v = sx(v, bits)
                elif t in ('float',):
                    v = word(rng)
                elif t == 'double':
                    v = rng.getrandbits(64)
                else:
                    v = join([word(rng) for _ in range(4)])
                    if rng.random() < 0.3:
                        v = rng.choice([0, M128, v & M64, v & M32, v >> 64 << 64])
                slots += (v & M128).to_bytes(16, 'little')
                if kind in ('g', 'm'):
                    m.g[r] = sx(v) & M64 if t == 'float' else v & (M128 if t in asm2cpp.WIDE else M64)
                elif kind == 'f':
                    m.f[r] = v & M32
                elif kind == 'v':
                    m.vf[r] = lanes(v & (M128 if t in asm2cpp.WIDE else M32))
            # state
            used = {o['place'][1]: list(m.vf[o['place'][1]]) for o in c.ops if o['place'][0] == 'v'}
            m.vf = [[word(rng) for _ in range(4)] for _ in range(32)]
            m.vf[0] = [0, 0, 0, 0x3F800000]
            m.acc = [word(rng) for _ in range(4)]
            m.q, m.i, m.facc = word(rng), word(rng), word(rng)
            m.r, m.status, m.mac, m.clip, m.sa = rng.getrandbits(23), rng.getrandbits(12), rng.getrandbits(16), rng.getrandbits(24), rng.randrange(16)
            m.status0 = rng.getrandbits(32)
            m.lo, m.hi = [rng.getrandbits(64) for _ in range(2)], [rng.getrandbits(64) for _ in range(2)]

            def image(vf):
                return b''.join(struct.pack('<4I', *v) for v in vf) + struct.pack('<4I', *m.acc) + bytes(64) + \
                    struct.pack('<8I', m.q, m.i, m.r, m.status, m.mac, m.clip, m.sa, m.facc) + struct.pack('<4Q', *m.lo, *m.hi) + struct.pack('<I', m.status0) + bytes(60)
            before = [list(v) for v in m.vf]
            start = image(m.vf)
            flags = (m.status, m.mac)
            for n, v in used.items():
                m.vf[n] = v
            try:
                run(m, c.program)
            except Skip as why:
                skipped[ident] = str(why)
                continue
            skipped.pop(ident, None)
            ctypes.memmove(ARENA, memory, SIZE)
            ctypes.memmove(state, start, 720)
            out = ctypes.create_string_buffer(16 * max(1, len(c.results)) + 16)
            place = ctypes.addressof(out) + 15 & ~15
            inbuf = ctypes.create_string_buffer(len(slots) + 32)
            inplace = ctypes.addressof(inbuf) + 15 & ~15
            ctypes.memmove(inplace, slots, len(slots))
            getattr(lib, 'call_%s' % ident)(ctypes.c_void_p(inplace), ctypes.c_void_p(place))
            got = ctypes.string_at(place, 16 * len(c.results))
            problems = []
            outs = [o for o in c.ops if o['out']]
            for k, o in enumerate(outs):
                kind, r = o['place']
                want = {'g': lambda: m.g[r], 'f': lambda: m.f[r], 'v': lambda: join(m.vf[r]), 'l': lambda: m.lo[0]}[kind]()
                t = o['type']
                bits = 128 if t in asm2cpp.WIDE else 32 if t == 'float' else 64 if t in ('ptr', 'double') else int(t[1:])
                want &= (1 << bits) - 1
                here = int.from_bytes(got[16 * k:16 * k + 16], 'little')
                if t == 'ptr':
                    here, want = here & M32, want & M32
                if here != want:
                    problems.append('result %d is %x, should be %x' % (k, here, want))
            expected = bytearray(memory)
            for at, v in m.written.items():
                expected[at - ARENA] = v
            if arena.raw != bytes(expected):
                now = arena.raw
                where = next(i for i in range(SIZE) if now[i] != expected[i])
                problems.append('memory at +%#x' % where)
            for n in used:
                m.vf[n] = before[n]
            if not c.flags:
                m.status, m.mac = flags
            end = image(m.vf)
            if state.raw != end:
                where = next(i for i in range(720) if state.raw[i] != end[i])
                problems.append('state at offset %d' % (where & ~3))
            runs += 1
            done += 1
            if problems:
                failed[ident] = '; '.join(problems)
        if done:
            checked += 1
            skipped.pop(ident, None)
    uses = {e['id']: e.get('uses', 1) for e in entries}
    ok = [c.e['id'] for c in cases if c.e['id'] not in failed and c.e['id'] not in skipped]
    print('translated:          %5d signatures, %6d uses' % (len(good), sum(uses[e['id']] for e in good)))
    print('same bits:           %5d signatures, %6d uses (%d runs)' % (len(ok), sum(uses[i] for i in ok), runs))
    print('different:           %5d signatures, %6d uses' % (len(failed), sum(uses[i] for i in failed)))
    print('could not be checked:%5d signatures, %6d uses' % (len(skipped), sum(uses[i] for i in skipped)))
    texts = {e['id']: e['template'].replace('\\0A', ' | ').replace('\\09', ' ')[:110] for e in entries}
    for name, group in (('different', failed), ('not checked', skipped)):
        for i, why in group.items():
            print('  %s %s: %s   [%s]' % (name, i, why, texts[i]))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
