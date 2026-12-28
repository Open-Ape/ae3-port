#!/usr/bin/env python3
"""Turns asm statements of the game's sources into C++ functions that call ee.h.

    asm2cpp.py signatures.json -o ee_asm.cpp [-r report.json]

Input: a list of {id, template, constraints, result, operands} in the compiler's intermediate form, or an object
whose "statements" is that list. Output: for every entry  extern "C" RESULT ee_asm_<id>(OPERANDS), and a report
that says for every entry whether it was translated, what about it needs attention, or why it is not possible.
An entry that is not possible gets no function.

How a statement is read:
- Every operand is a variable of its own; a tied input shares the variable of its output. General registers are
  128 bits wide (g0, g1, ...), float and vector registers are four lanes (f0, f1, ...).
- $$vf4, ACC, Q, I, R, SA, HI, LO and the flags are the register state (ee_state.h). They are loaded at the start
  if the statement needs the old value and stored at the end if it changes them.
- A named general or FPU register ($$8, $$f0) lives only inside the statement. If it is read before it is
  written, it is 0 and the report says so. $gp holds the same address all the time.
- vcallms calls the program of VU0 as a C++ function (game/vu/), with the register state as input and output.
- A type of 64 bits or less fills the low half of a general register. If an instruction uses the upper half, it is
  0 and the report lists that under "assumes"; the original had there what the register held before.
"""
import argparse
import json
import re
import sys


class No(Exception):
    """The statement cannot be translated."""


CTYPES = {'void': 'void', 'i1': 'bool', 'i8': 'int8_t', 'i16': 'int16_t', 'i32': 'int32_t', 'i64': 'int64_t',
          'i128': 'ee_u128', 'float': 'float', 'double': 'double', 'ptr': 'void *', '<4 x float>': 'ee_v4', '<4 x i32>': 'ee_i4',
          '<2 x i64>': 'ee_d2', '<8 x i16>': 'ee_h8', '<16 x i8>': 'ee_b16'}
WIDE = {'i128', '<4 x float>', '<4 x i32>', '<2 x i64>', '<8 x i16>', '<16 x i8>'}
FIELD = {'x': 1, 'y': 2, 'z': 4, 'w': 8}
NAMES = {'zero': 0, 'at': 1, 'v0': 2, 'v1': 3, 'a0': 4, 'a1': 5, 'a2': 6, 'a3': 7, 't0': 8, 't1': 9, 't2': 10, 't3': 11,
         't4': 12, 't5': 13, 't6': 14, 't7': 15, 's0': 16, 's1': 17, 's2': 18, 's3': 19, 's4': 20, 's5': 21, 's6': 22,
         's7': 23, 't8': 24, 't9': 25, 'k0': 26, 'k1': 27, 'gp': 28, 'sp': 29, 'fp': 30, 'ra': 31}
NOTHING = {'nop', 'vnop', 'vwaitq', 'sync', 'sync.l', 'sync.p', 'pref'}
GLOBAL_POINTER = 0x00734070  # what the game's start code puts into $gp in the American version; --gp gives that of another one
IMPOSSIBLE = {
    'syscall': 'calls the console\'s kernel; which operand is the service number is lost with the register pins',
    'vcallmsr': 'runs a VU0 microprogram', 'eret': 'returns from an exception', 'jal': 'calls a function through registers',
}
# The condition of bc0t: all channels that D_PCR selects have finished their transfer (their bit in D_STAT is set).
CHANNELS_DONE = '((ee_register(0x1000E010) | ~ee_register(0x1000E020)) & 0x3FF) == 0x3FF'
MMI3 = {'ppacw', 'ppach', 'ppacb', 'pextlw', 'pextuw', 'pextlh', 'pextuh', 'pextlb', 'pextub', 'pcpyld', 'pcpyud', 'pinteh',
        'pand', 'por', 'pxor', 'pnor', 'paddw', 'paddh', 'paddb', 'psubw', 'psubb', 'pceqw', 'pceqb',
        'pmaxw', 'pminw', 'pmaxh', 'pminh'}
MMI2 = {'pcpyh', 'prot3w', 'pexcw'}
LOW_ONLY = {'pextlw', 'pextlh', 'pextlb', 'pcpyld'}     # use only the low halves of their sources
HIGH_ONLY = {'pcpyud', 'pextuw', 'pextuh', 'pextub'}    # only the upper halves
ALU3 = {'addu': 'addu', 'add': 'addu', 'subu': 'subu', 'daddu': 'daddu', 'and': 'and', 'or': 'or', 'xor': 'xor', 'nor': 'nor', 'sltu': 'sltu'}
ALUI = {'addiu': 'addiu', 'addi': 'addiu', 'daddiu': 'daddiu', 'andi': 'andi', 'ori': 'ori', 'xori': 'xori', 'sltiu': 'sltiu',
        'sll': 'sll', 'srl': 'srl', 'dsll32': 'dsll32', 'dsrl32': 'dsrl32'}
LOADS = {'lb', 'lbu', 'lh', 'lhu', 'lw', 'lwu', 'ld'}
STORES = {'sb', 'sh', 'sw', 'sd'}
LOW_BITS = {'sb': 8, 'sh': 16}                          # stores that use only part of a narrow operand
FPU3 = {'add.s', 'sub.s', 'mul.s', 'div.s', 'rsqrt.s', 'min.s', 'max.s'}
FPU2 = {'abs.s', 'neg.s', 'mov.s', 'sqrt.s'}
FPUA = {'adda.s', 'suba.s', 'mula.s'}
FPUMA = {'madd.s', 'msub.s', 'madda.s', 'msuba.s'}


def split_top(text):
    """Splits at commas that are not inside brackets."""
    out, depth, cur = [], 0, ''
    for ch in text:
        depth += ch in '([{<'
        depth -= ch in ')]}>'
        if ch == ',' and depth == 0:
            out.append(cur.strip())
            cur = ''
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def result_types(text):
    text = text.strip()
    if text == 'void':
        return []
    if text.startswith('{'):
        return split_top(text[1:-1])
    return [text]


class Var:
    """A register inside the statement: which parts of it are known."""
    def __init__(self, name, kind):
        self.name, self.kind = name, kind   # kind 'g': low, high half; 'f': four lanes
        self.known = set()                  # 'lo', 'hi' or 1, 2, 4, 8
        self.narrow = None                  # why the rest is unknown: the type of the operand


class Operand:
    def __init__(self, number, constraint):
        self.number, self.constraint = number, constraint
        self.var = self.param = self.type = self.element = None
        self.output = constraint.startswith('=')
        letters = constraint.lstrip('=&')
        self.indirect = letters.startswith('*')
        self.letter = letters.lstrip('*')


class Statement:
    def __init__(self, entry):
        self.entry = entry
        self.attention, self.assumes = [], []
        self.body, self.vars, self.named = [], [], {}
        self.state_read, self.state_written = set(), set()
        self.state_names = {}
        self.q_pending = False
        self.parse_operands()
        self.lines = self.parse_template()
        ops = [l['op'] for l in self.lines if l['op']]
        self.flags = any(re.match(r'cfc2', l['op'] or '') and re.search(r'vi(16|17)$', l['rest']) for l in self.lines)
        self.branches = any(l['label'] for l in self.lines) or any(self.is_branch(o) for o in ops)

    # ------------------------------------------------ operands

    def parse_operands(self):
        e = self.entry
        self.results = result_types(e['result'])
        self.operands, params = [], list(e['operands'])
        results = iter(self.results)
        self.params, self.inputs = [], []
        position = 0
        for c in split_top(e['constraints']):
            if c.startswith('~'):
                continue
            o = Operand(len(self.operands), c)
            self.operands.append(o)
            if o.output and not o.indirect:
                o.type = next(results, None)
                if o.type is None:
                    raise No('more outputs than results')
                if o.letter not in ('r', 'x', 'l'):
                    raise No('constraint "%s"' % c)
                o.var = self.new_var('%s%d' % ('f' if o.letter == 'x' else 'g', o.number), 'f' if o.letter == 'x' else 'g')
                continue
            if position >= len(params):
                raise No('fewer operands than constraints')
            text = params[position]
            o.param = 'p%d' % position
            position += 1
            m = re.fullmatch(r'(\S.*?)\s+elementtype\((.*)\)', text)
            o.type, o.element = (m[1], m[2]) if m else (text, None)
            if o.type not in CTYPES or o.type == 'void':
                raise No('operand of type %s' % o.type)
            self.params.append((o.type, o.param))
            if o.indirect:
                if o.letter != 'm':
                    raise No('constraint "%s"' % c)
            elif o.letter.isdigit():
                o.var = self.operands[int(o.letter)].var
                if o.var is None:
                    raise No('input tied to memory')
                self.inputs.append(o)
            elif o.letter in ('r', 'x'):
                o.var = self.new_var('%s%d' % ('f' if o.letter == 'x' else 'g', o.number), 'f' if o.letter == 'x' else 'g')
                self.inputs.append(o)
            elif o.letter != 'i':
                raise No('constraint "%s"' % c)
        if next(results, None) is not None:
            raise No('more results than outputs')
        if position != len(params):
            raise No('more operands than constraints')
        for o in self.inputs:
            self.take_input(o)

    def new_var(self, name, kind):
        v = Var(name, kind)
        self.vars.append(v)
        return v

    def take_input(self, o):
        v, p, t = o.var, o.param, o.type
        if v.kind == 'g':
            wide = t in WIDE
            v.known = {'lo', 'hi'} if wide else {'lo'}
            v.narrow = None if wide else t
            code = {'i128': p, 'ptr': '(uint64_t)(int64_t)(intptr_t)' + p, 'float': 'ee_sx32(ee_bits(%s))' % p,
                    'double': 'ee_bits_d(%s)' % p, 'i1': '(uint64_t)' + p}.get(t)
            if code is None:
                code = 'ee_gpr((ee_v4)%s)' % p if wide else '(uint64_t)(int64_t)' + p
        else:
            if t == 'float':
                v.known, v.narrow, code = {1}, t, 'ee_v4{%s, 0.0f, 0.0f, 0.0f}' % p
            elif t == 'i32':
                v.known, v.narrow, code = {1}, t, 'ee_v4{ee_float((uint32_t)%s), 0.0f, 0.0f, 0.0f}' % p
            elif t in WIDE:
                v.known, code = {1, 2, 4, 8}, 'ee_vec(%s)' % p if t == 'i128' else '(ee_v4)' + p
            else:
                raise No('%s in a float register' % t)
        self.body.append('%s = %s;' % (v.name, code))

    def give_result(self, o):
        v, t = o.var, o.type
        if not v.known and not self.partly(v):
            self.warn('result $%d is never written: 0' % o.number)
        if v.kind == 'g':
            if t in WIDE and 'hi' not in v.known:
                self.assume('the upper half of result $%d is not written' % o.number)
            low = 'ee_lo(%s)' % v.name
            return {'i128': v.name, 'ptr': '(void *)(intptr_t)' + low, 'float': 'ee_float((uint32_t)%s)' % low,
                    'double': 'ee_double(%s)' % low, 'i1': '(%s & 1) != 0' % low}.get(t) or ('(%s)ee_vec(%s)' % (CTYPES[t], v.name) if t in WIDE else '(%s)%s' % (CTYPES[t], low))
        if t == 'float':
            return 'ee_getx(%s)' % v.name
        if t == 'i32':
            return '(int32_t)ee_bits(ee_getx(%s))' % v.name
        if t in WIDE:
            if v.known and len(v.known) < 4:
                self.assume('lanes of result $%d are not written' % o.number)
            return 'ee_gpr(%s)' % v.name if t == 'i128' else '(%s)%s' % (CTYPES[t], v.name)
        raise No('%s from a float register' % t)

    def partly(self, v):
        return getattr(v, 'touched', False)

    # ------------------------------------------------ text

    def parse_template(self):
        text = re.sub(r'\\([0-9A-Fa-f]{2})', lambda m: chr(int(m[1], 16)), self.entry['template'])
        text = text.replace('$$', '\1')
        text = re.sub(r'\$\{(\d+)(?::\w+)?\}', r'%\1', text)
        text = re.sub(r'\$(\d+)', r'%\1', text)
        text = text.replace('\1', '$')
        if '$(' in text or '${' in text:
            raise No('unknown operand syntax')
        text = self.expand_irp(text)
        lines, noreorder, stack = [], False, []
        for raw in re.split(r'[\n;]', text):
            raw = re.sub(r'\s+', ' ', raw.replace('\t', ' ')).strip()
            while True:
                m = re.match(r'(\d+):\s*(.*)$', raw)
                if not m:
                    break
                lines.append({'label': m[1], 'op': None, 'rest': '', 'noreorder': noreorder, 'text': raw})
                raw = m[2]
            if not raw:
                continue
            op, _, rest = raw.partition(' ')
            if op == '.set':
                if rest == 'push':
                    stack.append(noreorder)
                elif rest == 'pop':
                    noreorder = stack.pop() if stack else False
                elif rest in ('noreorder', 'reorder'):
                    noreorder = rest == 'noreorder'
                elif rest not in ('noat', 'at', 'nomacro', 'macro', 'volatile', 'novolatile'):
                    raise No('.set ' + rest)
                continue
            if op in ('.p2align', '.align'):
                continue
            if op.startswith('.'):
                raise No('directive ' + op)
            lines.append({'label': None, 'op': op.lower(), 'rest': rest.strip(), 'noreorder': noreorder, 'text': raw})
        return lines

    @staticmethod
    def expand_irp(text):
        def one(m):
            return '\n'.join(re.sub(r'\\+' + re.escape(m[1]) + r'\b', v.strip(), m[3]) for v in m[2].split(','))
        return re.sub(r'\.irp (\w+),([^\n]*)\n(.*?)\n\s*\.endr', one, text, flags=re.S)

    # ------------------------------------------------ notes

    def warn(self, text):
        if text not in self.attention:
            self.attention.append(text)

    def assume(self, text):
        if text not in self.assumes:
            self.assumes.append(text)

    # ------------------------------------------------ registers

    @staticmethod
    def check_damage(text):
        if re.match(r'cc', text):
            raise No('damaged text: "cc" stands where a register name was (the text rule for clobbers replaced it)')

    def general(self, text):
        """Variable of a general register; None for $0."""
        self.check_damage(text)
        m = re.fullmatch(r'%(\d+)', text)
        if m:
            o = self.operand(m[1])
            if o.var is None:
                raise No('%s is not a register' % text)
            if o.var.kind != 'g':
                raise No('$%s is a float register in a general instruction' % m[1])
            return o.var
        m = re.fullmatch(r'\$(\w+)', text)
        if not m or not (m[1].isdigit() or m[1] in NAMES):
            raise No('register "%s"' % text)
        n = int(m[1]) if m[1].isdigit() else NAMES[m[1]]
        if n > 31:
            raise No('register "%s"' % text)
        v = self.name_var('r%d' % n, 'g', '$%s' % m[1]) if n else None
        if n == NAMES['gp']:
            v.start = GLOBAL_POINTER
            v.known.add('lo')
        return v

    def name_var(self, name, kind, shown):
        if name not in self.named:
            self.named[name] = self.new_var(name, kind)
            self.named[name].shown = shown
        return self.named[name]

    def operand(self, number):
        if int(number) >= len(self.operands):
            raise No('operand $%s does not exist' % number)
        return self.operands[int(number)]

    def need(self, v, parts):
        """Notes what is read before anything was written there."""
        for part in parts:
            if part in v.known:
                continue
            if v.kind == 'g' and part == 'hi' and 'lo' in v.known:
                self.assume('upper half of %s%s' % (self.show(v), ' (%s)' % v.narrow if v.narrow else ''))
            elif v.narrow:
                self.warn('%s is a %s, but another lane of it is used: 0' % (self.show(v), v.narrow))
            else:
                self.warn('%s is read before it is written: 0' % self.show(v))

    @staticmethod
    def show(v):
        return getattr(v, 'shown', '$' + v.name[1:])

    def lo(self, text):
        v = self.general(text)
        if v is None:
            return '0'
        self.need(v, ['lo'])
        return 'ee_lo(%s)' % v.name

    def quad(self, text, parts=('lo', 'hi')):
        v = self.general(text)
        if v is None:
            return 'ee_v4{}'
        self.need(v, parts)
        return 'ee_vec(%s)' % v.name

    def set_lo(self, text, code):
        v = self.general(text)
        if v is None:
            return
        self.emit('%s = ee_setlo(%s, %s);' % (v.name, v.name, code))
        v.known.add('lo')

    def set_quad(self, text, code):
        v = self.general(text)
        if v is None:
            return
        self.emit('%s = ee_gpr(%s);' % (v.name, code))
        v.known = {'lo', 'hi'}

    def fpu(self, text):
        self.check_damage(text)
        m = re.fullmatch(r'%(\d+)', text)
        if m:
            o = self.operand(m[1])
            if o.var is None or o.var.kind != 'f':
                raise No('$%s is not a float register' % m[1])
            return o.var
        m = re.fullmatch(r'\$f(\d+)', text)
        if not m or int(m[1]) > 31:
            raise No('register "%s"' % text)
        return self.name_var('fp' + m[1], 'f', '$f' + m[1])

    def f(self, text):
        v = self.fpu(text)
        self.need(v, [1])
        return 'ee_getx(%s)' % v.name

    def set_f(self, text, code):
        v = self.fpu(text)
        self.emit('%s = ee_setx(%s, %s);' % (v.name, v.name, code))
        v.known.add(1)

    def state(self, name, field, write=False, partial=False):
        """A register of ee_state, as a local variable."""
        self.state_names[name] = field
        if not write or partial or self.branches:
            if name not in self.state_written:
                self.state_read.add(name)
        if write:
            self.state_written.add(name)
        return name

    def vector(self, text, lanes=15):
        """Value of a VU register for reading; lanes = the lanes that matter."""
        self.check_damage(text)
        m = re.fullmatch(r'%(\d+)', text)
        if m:
            v = self.fpu(text)
            self.need(v, [b for b in (1, 2, 4, 8) if lanes & b])
            return v.name
        n = self.vf_number(text)
        return 'ee_vf0()' if n == 0 else self.state('vf%d' % n, 'vf[%d]' % n)

    @staticmethod
    def vf_number(text):
        m = re.fullmatch(r'\$?vf0*(\d+)', text)
        if not m or int(m[1]) > 31:
            raise No('VU register "%s"' % text)
        return int(m[1])

    def set_vector(self, text, mask, make):
        """make(old destination) gives the code of the new value."""
        self.check_damage(text)
        if re.fullmatch(r'%\d+', text):
            v = self.fpu(text)
            self.emit('%s = %s;' % (v.name, make(v.name)))
            v.known |= {b for b in (1, 2, 4, 8) if mask & b}
            return
        if text == 'ACC':
            self.emit('acc = %s;' % make('acc'))
            self.state('acc', 'acc', True, mask != 15)
            return
        n = self.vf_number(text)
        if n == 0:
            return      # constant: only the flags change
        name = 'vf%d' % n
        code = make(name)
        self.state(name, 'vf[%d]' % n, True, mask != 15)
        self.emit('%s = %s;' % (name, code))

    def with_field(self, text, field=None):
        """Splits "$vf5x" into register and field; the field may be missing if the mnemonic has it."""
        self.check_damage(text)
        m = re.fullmatch(r'(%\d+|\$?vf\d+)([xyzw]?)', text)
        if not m:
            raise No('VU operand "%s"' % text)
        if not m[2] and not field:
            raise No('no field in "%s"' % text)
        if m[2] and field and m[2] != field:
            raise No('field of "%s" contradicts the instruction' % text)
        return m[1], m[2] or field

    # ------------------------------------------------ numbers and addresses

    def number(self, text):
        """An immediate: a Python int, or C++ code for one that comes from an operand."""
        text = text.strip()
        m = re.fullmatch(r'([+-]?)\s*(0[xX][0-9a-fA-F]+|\d+)', text)
        if m:
            return int(m[2], 0) * (-1 if m[1] == '-' else 1)
        if re.fullmatch(r'\d+\+-?\d+', text):
            return sum(int(x) for x in text.split('+'))
        m = re.fullmatch(r'%(hi|lo)\((.*)\)', text)
        if m:
            sym = re.fullmatch(r'D_([0-9A-Fa-f]{8})', m[2])
            if sym:
                address = int(sym[1], 16)
                self.warn('address %s is taken from the name %s' % ('0x%08X' % address, m[2]))
                low = (address & 0xFFFF) - (0x10000 if address & 0x8000 else 0)
                return low if m[1] == 'lo' else ((address - low) >> 16) & 0xFFFF
            op = re.fullmatch(r'%(\d+)', m[2])
            if op:
                o = self.operand(op[1])
                if o.type != 'ptr':
                    raise No('%hi or %lo of something that is not an address')
                address = '(uint32_t)(uintptr_t)' + o.param
                return '(int16_t)(%s)' % address if m[1] == 'lo' else '((%s + 0x8000u) >> 16)' % address
            raise No('address of "%s" is not known' % m[2])
        m = re.fullmatch(r'%(\d+)', text)
        if m:
            o = self.operand(m[1])
            if o.letter == 'i' and o.type in ('i32', 'i64', 'i16', 'i8'):
                return '(int32_t)' + o.param
        raise No('number "%s"' % text)

    def address(self, text):
        m = re.fullmatch(r'%(\d+)', text)
        if m:
            o = self.operand(m[1])
            if not o.indirect:
                raise No('$%s is not memory' % m[1])
            return '(uint64_t)(uintptr_t)' + o.param
        m = re.fullmatch(r'(.*?)\(([^()]+)\)', text)
        if not m:
            raise No('address "%s"' % text)
        offset = self.number(m[1]) if m[1].strip() else 0
        base = self.lo(m[2].strip())
        if offset == 0:
            return base
        return '%s + (uint64_t)(int64_t)(%s)' % (base, offset)

    # ------------------------------------------------ instructions

    def emit(self, code):
        self.body.append(code)

    @staticmethod
    def is_branch(op):
        return op in ('b', 'j') or bool(re.fullmatch(r'(beq|bne|beqz|bnez|bc1f|bc1t|bc0f|bc0t)l?', op))

    def branch(self, line):
        """Condition, target number, likely."""
        op, args = line['op'], split_top(line['rest'])
        m = re.fullmatch(r'(\d+)([bf])', args[-1]) if args else None
        if not m:
            raise No('jump to "%s"' % (args[-1] if args else ''))
        at = self.lines.index(line)
        where = [i for i, l in enumerate(self.lines) if l['label'] == m[1] and (i > at) == (m[2] == 'f')]
        if not where:
            raise No('label %s is missing' % args[-1])
        target = min(where) if m[2] == 'f' else max(where)
        likely = op.endswith('l') and op != 'jal'
        kind = op[:-1] if likely else op
        if kind in ('b', 'j'):
            cond = 'true'
        elif kind in ('beq', 'bne'):
            cond = '%s %s %s' % (self.lo(args[0]), '==' if kind == 'beq' else '!=', self.lo(args[1]))
        elif kind in ('beqz', 'bnez'):
            cond = '%s %s 0' % (self.lo(args[0]), '==' if kind == 'beqz' else '!=')
        elif kind in ('bc0f', 'bc0t'):
            self.warn('asks the DMA controller, through its registers D_STAT and D_PCR')
            cond = CHANNELS_DONE if kind == 'bc0t' else '!(%s)' % CHANNELS_DONE
        else:
            if not getattr(self, 'cond_known', False):
                self.warn('the FPU condition is read before it is written: false')
            cond = 'cond' if kind == 'bc1t' else '!cond'
        return cond, target, likely

    def run(self):
        i = 0
        while i < len(self.lines):
            line = self.lines[i]
            i += 1
            if line['label']:
                self.emit('label%d: ;' % (i - 1))
                continue
            if not self.is_branch(line['op']):
                self.instruction(line)
                continue
            cond, target, likely = self.branch(line)
            if not line['noreorder']:       # the assembler takes care of the delay slot
                self.emit('if (%s) goto label%d;' % (cond, target))
                continue
            if i >= len(self.lines) or self.lines[i]['label']:
                raise No('nothing in the delay slot')
            slot = self.lines[i]
            i += 1
            if self.is_branch(slot['op']):
                raise No('jump in a delay slot')
            if likely:
                self.emit('if (%s) {' % cond)
                known = [(v, set(v.known)) for v in self.vars]
                self.instruction(slot)
                for v, k in known:
                    v.known = k
                self.emit('goto label%d; }' % target)
            else:
                self.emit('taken = %s;' % cond)
                self.uses_taken = True
                self.instruction(slot)
                self.emit('if (taken) goto label%d;' % target)

    def instruction(self, line):
        op, rest = line['op'], line['rest']
        for suffix in ('.ni', '.i'):
            if op.endswith(suffix) and op[:-len(suffix)] in ('qmtc2', 'qmfc2', 'cfc2', 'ctc2'):
                op = op[:-len(suffix)]
        a = split_top(rest)
        if op in NOTHING:
            return
        if len(a) == 2 and (op in ALUI or op in ALU3):  # "addiu $4,8" is "addiu $4,$4,8"
            a.insert(0, a[0])
        if op in IMPOSSIBLE:
            raise No('%s: %s' % (op, IMPOSSIBLE[op]))
        if op == 'vcallms':
            return self.vector_program(self.number(a[0]))
        if op in ('vsqi.xyzw', 'vlqi.xyzw'):
            return self.vector_memory(op, a)
        if op.startswith('v'):
            return self.vu(op, a)
        method = getattr(self, 'do_' + op.replace('.', '_'), None)
        if method:
            return method(a)
        if op in MMI3 and len(a) == 3:
            parts = ('lo',) if op in LOW_ONLY else ('hi',) if op in HIGH_ONLY else ('lo', 'hi')
            return self.set_quad(a[0], 'ee_%s(%s, %s)' % (op, self.quad(a[1], parts), self.quad(a[2], parts)))
        if op in MMI2 and len(a) == 2:
            return self.set_quad(a[0], 'ee_%s(%s)' % (op, self.quad(a[1])))
        if op in ('psllw', 'psraw') and len(a) == 3:
            return self.set_quad(a[0], 'ee_%s(%s, %s)' % (op, self.quad(a[1]), self.number(a[2])))
        if op in ALU3 and len(a) == 3:
            return self.set_lo(a[0], 'ee_%s(%s, %s)' % (ALU3[op], self.wide_lo(a[1], op), self.wide_lo(a[2], op)))
        if op in ALUI and len(a) == 3:
            return self.set_lo(a[0], 'ee_%s(%s, %s)' % (ALUI[op], self.wide_lo(a[1], op), self.number(a[2])))
        if op in LOADS and len(a) == 2:
            return self.set_lo(a[0], 'ee_%s(%s)' % (op, self.address(a[1])))
        if op in STORES and len(a) == 2:
            return self.emit('ee_%s(%s, %s);' % (op, self.address(a[1]), self.narrow_ok(a[0], op)))
        if op in FPU3 and len(a) == 3:
            return self.set_f(a[0], 'ee_%s(%s, %s)' % (op.replace('.', '_'), self.f(a[1]), self.f(a[2])))
        if op in FPU2 and len(a) == 2:
            return self.set_f(a[0], 'ee_%s(%s)' % (op.replace('.', '_'), self.f(a[1])))
        if op in FPUA and len(a) == 2:
            code = 'ee_%s(%s, %s)' % (op.replace('.', '_'), self.f(a[0]), self.f(a[1]))
            return self.emit('%s = %s;' % (self.state('facc', 'facc', True), code))
        if op in FPUMA:
            name = op.replace('.', '_')
            acc = self.state('facc', 'facc')
            if name.endswith('a_s'):
                return self.emit('%s = ee_%s(%s, %s, %s);' % (self.state('facc', 'facc', True), name, acc, self.f(a[0]), self.f(a[1])))
            return self.set_f(a[0], 'ee_%s(%s, %s, %s)' % (name, acc, self.f(a[1]), self.f(a[2])))
        raise No('unknown instruction "%s"' % line['text'])

    def wide_lo(self, text, op):
        """The type i8 or i16 does not say whether the value was signed; that matters if more bits are used."""
        code = self.lo(text)
        m = re.fullmatch(r'%(\d+)', text)
        if m:
            for o in self.inputs:
                if o.var is self.operand(m[1]).var and o.type in ('i8', 'i16') and not getattr(o.var, 'overwritten', False):
                    self.warn('$%s is an %s: taken as signed' % (m[1], o.type))
        return code

    def narrow_ok(self, text, op):
        m = re.fullmatch(r'%(\d+)', text)
        if m:
            for o in self.inputs:
                if o.var is self.operand(m[1]).var and o.type in ('i8', 'i16') and LOW_BITS.get(op, 64) > int(o.type[1:]):
                    self.warn('$%s is an %s: taken as signed' % (m[1], o.type))
        return self.lo(text)

    def do_move(self, a): self.set_lo(a[0], self.lo(a[1]))
    def do_not(self, a): self.set_lo(a[0], 'ee_nor(%s, 0)' % self.lo(a[1]))
    def do_lui(self, a): self.set_lo(a[0], 'ee_lui(%s)' % self.number(a[1]))

    def do_li(self, a):
        self.set_lo(a[0], 'ee_sx32((uint32_t)%s)' % self.constant(a[1]))

    def do_dli(self, a):
        self.set_lo(a[0], '%#xull' % (int(a[1], 0) & 0xFFFFFFFFFFFFFFFF))

    def constant(self, text):
        n = self.number(text)
        return n if not isinstance(n, int) or n >= 0 else '(%d)' % n

    def do_li_s(self, a):
        import struct
        from fractions import Fraction
        # The assembler rounds to the nearest float.
        bits = struct.unpack('<I', struct.pack('<f', float(Fraction(a[1]))))[0]
        self.set_f(a[0], 'ee_float(0x%08Xu)' % bits)

    def do_la(self, a):
        m = re.fullmatch(r'%(\d+)', a[1])
        if not m:
            raise No('la "%s"' % a[1])
        o = self.operand(m[1])
        if not (o.indirect or (o.letter == 'i' and o.type == 'ptr')):
            raise No('la of something that is not an address')
        self.set_lo(a[0], '(uint64_t)(int64_t)(intptr_t)' + o.param)

    def do_dsllv(self, a): self.set_lo(a[0], 'ee_dsllv(%s, %s)' % (self.lo(a[1]), self.lo(a[2])))

    def do_movn(self, a, test='!='):
        old = self.general(a[0])
        if old is None:
            return
        self.need(old, ['lo'])
        self.set_lo(a[0], '%s %s 0 ? %s : ee_lo(%s)' % (self.lo(a[2]), test, self.lo(a[1]), old.name))

    def do_movz(self, a): self.do_movn(a, '==')

    # What is left of the system instructions. Interrupts: only the bit EIE in ee_state.status0.
    def do_ei(self, a): self.interrupts('| 0x10000u')
    def do_di(self, a): self.interrupts('& ~0x10000u')

    def interrupts(self, change):
        old = self.state('status0', 'status0')
        self.emit('%s = %s %s;' % (self.state('status0', 'status0', True), old, change))
        self.warn('interrupts are only a bit in ee_state.status0; nothing is really switched')

    def vector_program(self, address):
        """vcallms: the program works on ee_state, so what this statement has set goes there first, and everything comes back."""
        for name in sorted(self.state_written):
            self.emit('ee_state.%s = %s;' % (self.state_names[name], name))
        self.emit('vu0_program(%#xu);' % address)
        self.body.append(None)  # function() puts the lines here that read everything again: only then is known what is used
        self.q_pending = False

    def vector_memory(self, op, a):
        """The data memory of VU0. The game uses its first word, to keep a register: ($vi0++) stays 0."""
        if a[1].replace(' ', '') != '($vi0++)':
            raise No('%s: another place in VU0 data memory' % op)
        if op == 'vsqi.xyzw':
            value = self.vector(a[0])
            self.emit('%s = %s;' % (self.state('word0', 'vu0_word', True), value))
        else:
            word = self.state('word0', 'vu0_word')
            self.set_vector(a[0], 15, lambda old: word)

    def control_register(self, text):
        m = re.fullmatch(r'\$(\d+)', text)
        if not m or int(m[1]) != 12:
            raise No('system control register %s' % text)
        self.warn('Status is ee_state.status0: only the interrupt bits 0 and 16 are set in it at the start')

    def do_mfc0(self, a):
        if a[1] == '$28':
            self.warn('there is no cache here: its tags say that no line is valid')
            return self.set_lo(a[0], '0')
        self.control_register(a[1])
        self.set_lo(a[0], 'ee_sx32(%s)' % self.state('status0', 'status0'))

    def do_mtc0(self, a):
        self.control_register(a[1])
        value = self.lo(a[0])
        self.emit('%s = (uint32_t)%s;' % (self.state('status0', 'status0', True), value))

    def do_cache(self, a):
        kind = self.number(a[0])
        if kind not in (0x10, 0x14, 0x16):
            raise No('cache %#x: unknown' % kind)
        self.warn('writing back or dropping a cache line does nothing here')

    def do_mtps(self, a): self.warn('performance counters do not exist here; no statement reads them')
    def do_mtpc(self, a): self.do_mtps(a)

    def do_break(self, a):
        self.warn('stops the program with a trap')
        self.emit('__builtin_trap();')

    def do_mult(self, a):
        if len(a) != 2:
            raise No('mult with a destination')
        self.emit('ee_mult(%s, %s, lo.d[0], hi.d[0]);' % (self.lo(a[0]), self.lo(a[1])))
        self.hilo(True)
        for o in self.operands:
            if o.output and o.letter == 'l':
                self.emit('%s = lo.d[0];' % o.var.name)
                o.var.known.add('lo')

    def do_div(self, a):
        if len(a) != 3 or a[0] != '$0':
            raise No('div with a destination')
        self.emit('ee_div(%s, %s, lo.d[0], hi.d[0]);' % (self.lo(a[1]), self.lo(a[2])))
        self.hilo(True)

    def do_mflo(self, a): self.set_lo(a[0], self.state('lo', 'lo') + '.d[0]')
    def do_mfhi(self, a): self.set_lo(a[0], self.state('hi', 'hi') + '.d[0]')

    def hilo(self, partial=False):
        self.state('lo', 'lo', True, partial)
        self.state('hi', 'hi', True, partial)

    def do_phmadh(self, a):
        code = 'ee_phmadh(%s, %s, lo.v, hi.v)' % (self.quad(a[1]), self.quad(a[2]))
        self.hilo()
        if self.general(a[0]) is None:
            self.emit(code + ';')
        self.set_quad(a[0], code)

    def do_plzcw(self, a): self.set_lo(a[0], 'ee_plzcw(%s)' % self.lo(a[1]))

    def do_mtsab(self, a, name='mtsab'):
        code = 'ee_%s(%s, %s)' % (name, self.lo(a[0]), self.number(a[1]))
        self.emit('%s = %s;' % (self.state('sa', 'sa', True), code))

    def do_mtsah(self, a): self.do_mtsab(a, 'mtsah')

    def do_qfsrv(self, a):
        self.set_quad(a[0], 'ee_qfsrv(%s, %s, %s)' % (self.quad(a[1]), self.quad(a[2]), self.state('sa', 'sa')))

    def do_lq(self, a): self.set_quad(a[0], 'ee_lq(%s)' % self.address(a[1]))
    def do_sq(self, a): self.emit('ee_sq(%s, %s);' % (self.address(a[1]), self.quad(a[0])))

    def unaligned_load(self, name, a):
        v = self.general(a[0])
        if name == 'lwr' and 'lo' not in v.known or name == 'lwl' and not v.known:
            v.touched = True
        self.set_lo(a[0], 'ee_%s(%s, ee_lo(%s))' % (name, self.address(a[1]), v.name))

    def do_lwl(self, a): self.unaligned_load('lwl', a)
    def do_lwr(self, a): self.unaligned_load('lwr', a)
    def do_swl(self, a): self.emit('ee_swl(%s, %s);' % (self.address(a[1]), self.lo(a[0])))
    def do_swr(self, a): self.emit('ee_swr(%s, %s);' % (self.address(a[1]), self.lo(a[0])))

    def do_lwc1(self, a): self.set_f(a[0], 'ee_lwc1(%s)' % self.address(a[1]))
    def do_swc1(self, a): self.emit('ee_swc1(%s, %s);' % (self.address(a[1]), self.f(a[0])))
    def do_mtc1(self, a): self.set_f(a[1], 'ee_float((uint32_t)%s)' % self.lo(a[0]))
    def do_mfc1(self, a): self.set_lo(a[0], 'ee_sx32(ee_bits(%s))' % self.f(a[1]))
    def do_cvt_w_s(self, a): self.set_f(a[0], 'ee_float((uint32_t)ee_cvt_w_s(%s))' % self.f(a[1]))
    def do_cvt_s_w(self, a): self.set_f(a[0], 'ee_cvt_s_w((int32_t)ee_bits(%s))' % self.f(a[1]))

    def compare(self, a, name):
        self.emit('cond = ee_%s_s(%s, %s);' % (name, self.f(a[0]), self.f(a[1])))
        self.cond_known = True

    def do_c_lt_s(self, a): self.compare(a, 'lt')
    def do_c_le_s(self, a): self.compare(a, 'le')
    def do_c_eq_s(self, a): self.compare(a, 'eq')

    # ------------------------------------------------ VU0

    def do_lqc2(self, a): code = 'ee_lqc2(%s)' % self.address(a[1]); self.set_vector(a[0], 15, lambda old: code)
    def do_sqc2(self, a): self.emit('ee_sqc2(%s, %s);' % (self.address(a[1]), self.vector(a[0])))

    def do_qmtc2(self, a):
        v = self.general(a[0])
        if v is not None and v.kind == 'g' and 'hi' not in v.known and 'lo' in v.known:
            self.assume('lanes z and w of %s' % a[1].replace('%', '$'))
            code = 'ee_vec(%s)' % v.name
        else:
            code = self.quad(a[0])
        self.set_vector(a[1], 15, lambda old: code)
        if re.fullmatch(r'%\d+', a[1]) and v is not None and 'hi' not in v.known:
            self.fpu(a[1]).known = {1, 2}
            self.fpu(a[1]).narrow = v.narrow

    def do_qmfc2(self, a): self.set_quad(a[0], self.vector(a[1]))

    def vi_number(self, text):
        self.check_damage(text)
        m = re.fullmatch(r'\$?(?:vi)?0*(\d+)', text)
        if not m or int(m[1]) > 31:
            raise No('VU register "%s"' % text)
        return int(m[1])

    def do_cfc2(self, a):
        n = self.vi_number(a[1])
        if n == 0:
            code = '0'
        elif n < 16:
            code = 'ee_sx32(%s)' % self.state('vi%d' % n, 'vi[%d]' % n)
        elif n in (16, 17, 18, 20):
            name = {16: 'status', 17: 'mac', 18: 'clip', 20: 'r'}[n]
            if n == 16 and 'status' not in self.state_written:
                self.warn('reads VU0 status flags that this statement did not produce')
            elif n == 16 and not getattr(self, 'cleared', False):
                self.warn('sticky VU0 status flags (bits 6 to 11) know only the statements that read flags')
            if n == 17 and 'mac' not in self.state_written:
                self.warn('reads VU0 MAC flags that this statement did not produce')
            code = 'ee_sx32(%s)' % self.state(name, name)
        elif n in (21, 22):
            name = {21: 'i', 22: 'q'}[n]
            code = 'ee_sx32(ee_bits(%s))' % self.state(name, name)
        elif n in (28, 29):
            self.warn('FBRST is always 0' if n == 28 else 'VPU_STAT is always 0: both vector units are idle')
            code = '0'
        else:
            raise No('cfc2 $vi%d: reads the state of the VU hardware' % n)
        self.set_lo(a[0], code)

    def do_ctc2(self, a):
        n, value = self.vi_number(a[1]), self.lo(a[0])
        if n == 0 or n == 17:
            return
        if n < 16:
            self.emit('%s = (uint32_t)%s & 0xFFFFu;' % (self.state('vi%d' % n, 'vi[%d]' % n, True), value))
        elif n == 16:
            old = self.state('status', 'status')
            self.emit('%s = ee_ctc2_status(%s, (uint32_t)%s);' % (self.state('status', 'status', True), old, value))
            self.cleared = True
        elif n in (18, 20):
            name, bits = {18: ('clip', '0xFFFFFFu'), 20: ('r', '0x7FFFFFu')}[n]
            self.emit('%s = (uint32_t)%s & %s;' % (self.state(name, name, True), value, bits))
        elif n in (21, 22):
            name = {21: 'i', 22: 'q'}[n]
            self.emit('%s = ee_float((uint32_t)%s);' % (self.state(name, name, True), value))
        elif n == 28:
            self.warn('a reset of the vector units: they have nothing to forget between two programs')
        else:
            raise No('ctc2 $vi%d: controls the VU hardware' % n)

    def fmac(self, name, mask, acc, fs, ft):
        """Flags of an add, sub, mul, madd or msub, for statements that read them. Before the result is written."""
        if not self.flags:
            return
        self.emit('mac = ee_vmac_flags(EE_OP_%s, %d, %s, %s, %s);' % (name.upper(), mask, acc or 'ee_v4{}', fs, ft))
        self.state('mac', 'mac', True)
        self.state('status', 'status', True, True)
        self.emit('status = ee_vstatus(status, mac);')

    def use_q(self):
        if self.q_pending:
            self.warn('Q is used without waiting for the division: the new value is taken')
        return 'ee_splat(%s)' % self.state('q', 'q')

    def vu(self, op, a):
        name, _, fields = op[1:].partition('.')
        if fields and not re.fullmatch(r'x?y?z?w?', fields):
            raise No('mask of "%s"' % op)
        mask = sum(FIELD[c] for c in fields) if fields else 15
        if name in ('div', 'rsqrt', 'sqrt'):
            if a[0] != 'Q':
                raise No('%s without Q' % op)
            if self.flags:
                self.warn('the division\'s D and I flags are not produced')
            parts = [self.with_field(x) for x in a[1:]]
            args = ', '.join('%s, %d' % (self.vector(r, FIELD[f]), FIELD[f]) for r, f in parts)
            self.emit('%s = ee_v%s(%s);' % (self.state('q', 'q', True), name, args))
            rest = self.lines[self.lines.index(self.current_line(op, a)) + 1:]
            self.q_pending = not any(l['op'] == 'vwaitq' for l in rest)
            return
        if name in ('move', 'mr32', 'abs', 'ftoi0', 'ftoi4', 'ftoi12', 'ftoi15', 'itof0', 'itof4', 'itof12', 'itof15'):
            lanes = 15 if name == 'mr32' else mask
            fs = self.vector(a[1], ((mask << 1) | (mask >> 3)) & 15 if name == 'mr32' else lanes)
            return self.set_vector(a[0], mask, lambda old: 'ee_v%s(%d, %s, %s)' % (name, mask, fs, old))
        if name == 'rinit':
            reg, field = self.with_field(a[1])
            return self.emit('%s = ee_vrinit(ee_field(%s, %d));' % (self.state('r', 'r', True), self.vector(reg, FIELD[field]), FIELD[field]))
        if name == 'rget':
            r = self.state('r', 'r')
            return self.set_vector(a[0], mask, lambda old: 'ee_vrget(%d, %s, %s)' % (mask, r, old))
        if name == 'rnext':
            r = self.state('r', 'r')
            self.state('r', 'r', True)
            return self.set_vector(a[0], mask, lambda old: 'ee_vrnext(%d, %s, %s)' % (mask, r, old))
        if name in ('clipw', 'clip'):
            reg, _ = self.with_field(a[1], 'w')
            old = self.state('clip', 'clip')
            code = 'ee_vclip(%s, %s, %s)' % (old, self.vector(a[0], 7), self.vector(reg, 8))
            return self.emit('%s = %s;' % (self.state('clip', 'clip', True), code))
        if name in ('opmula', 'opmsub'):
            fs, ft = self.vector(a[1], 7), self.vector(a[2], 7)
            if (name == 'opmula') != (a[0] == 'ACC'):
                raise No('destination of ' + op)
            if name == 'opmula':
                self.fmac('mul', 7, None, 'ee_yzx(%s)' % fs, 'ee_zxy(%s)' % ft)
                return self.set_vector('ACC', 7, lambda old: 'ee_vopmula(%s, %s, %s)' % (fs, ft, old))
            acc = self.state('acc', 'acc')
            self.fmac('msub', 7, acc, 'ee_yzx(%s)' % fs, 'ee_zxy(%s)' % ft)
            return self.set_vector(a[0], 7, lambda old: 'ee_vopmsub(%s, %s, %s, %s)' % (acc, fs, ft, old))
        m = re.fullmatch(r'(add|sub|mul|madd|msub|max|mini)(a?)([xyzwqi]?)', name)
        if not m or (m[2] and m[1] in ('max', 'mini')) or len(a) != 3:
            raise No('unknown instruction "%s"' % op)
        base, to_acc, second = m[1], m[2], m[3]
        if bool(to_acc) != (a[0] == 'ACC'):
            raise No('destination of ' + op)
        fs = self.vector(a[1], mask)
        if second in FIELD:
            reg, field = self.with_field(a[2], second)
            ft, bc = self.vector(reg, FIELD[field]), FIELD[field]
            ft_all, form, arg = 'ee_bc(%s, %d)' % (ft, bc), 'bc', '%s, %d' % (ft, bc)
        elif second:
            if a[2] != second.upper():
                raise No('operand of ' + op)
            ft_all = self.use_q() if second == 'q' else 'ee_splat(%s)' % self.state('i', 'i')
            form, arg = '', ft_all
        else:
            ft_all = arg = self.vector(a[2], mask)
            form = ''
        if base in ('madd', 'msub'):
            acc = self.state('acc', 'acc')
            self.fmac(base, mask, acc, fs, ft_all)
            if to_acc:
                return self.set_vector('ACC', mask, lambda old: 'ee_v%sa%s(%d, acc, %s, %s)' % (base, form, mask, fs, arg))
            return self.set_vector(a[0], mask, lambda old: 'ee_v%s%s(%d, acc, %s, %s, %s)' % (base, form, mask, fs, arg, old))
        if base in ('add', 'sub', 'mul'):
            self.fmac(base, mask, None, fs, ft_all)
        self.set_vector(a[0], mask, lambda old: 'ee_v%s%s%s(%d, %s, %s, %s)' % (base, to_acc, form, mask, fs, arg, old))

    def current_line(self, op, a):
        for l in self.lines[getattr(self, 'div_from', 0):]:
            if l['op'] == op and split_top(l['rest']) == a:
                self.div_from = self.lines.index(l) + 1
                return l
        return self.lines[-1]

    # ------------------------------------------------ output

    def function(self):
        self.run()
        if self.branches:
            self.state_read |= self.state_written
        outputs = [o for o in self.operands if o.output and not o.indirect]
        values = [self.give_result(o) for o in outputs]
        ident = self.entry['id']
        types = self.results
        for t in types:
            if t not in CTYPES:
                raise No('result of type %s' % t)
        out = []
        params = ', '.join('%s%s%s' % (CTYPES[t], '' if CTYPES[t].endswith('*') else ' ', p) for t, p in self.params)
        if len(types) > 1:
            out.append('struct ee_res_%s { %s };' % (ident, ' '.join('%s v%d;' % (CTYPES[t], i) for i, t in enumerate(types))))
            result = 'ee_res_%s' % ident
        else:
            result = CTYPES[types[0]] if types else 'void'
        for line in self.entry['template'].replace('\\0A', '\n').replace('\\09', ' ').split('\n'):
            if line.strip():
                out.append('// ' + re.sub(r'\s+', ' ', line.strip()).rstrip('\\'))
        out.append('extern "C" %s%see_asm_%s(%s)' % (result, '' if result.endswith('*') else ' ', ident, params))
        out.append('{')
        again = ' '.join('%s = ee_state.%s;' % (name, self.state_names[name]) for name in sorted(self.state_names))
        self.body = [again if line is None else line for line in self.body]
        used = ' '.join(self.body + values)
        for t, p in self.params:
            if not re.search(r'\b%s\b' % p, used):
                out.append('    (void)%s;' % p)
        for v in self.vars:
            if re.search(r'\b%s\b' % v.name, used):
                start = getattr(v, 'start', 0)
                out.append('    [[maybe_unused]] %s %s%s;' % ('ee_u128' if v.kind == 'g' else 'ee_v4', v.name,
                                                              ' = %#x' % start if start else ' = 0' if v.kind == 'g' else ' = {}'))
        for name in sorted(self.state_read | self.state_written):
            kind = 'ee_v4' if re.match(r'vf|acc|word', name) else 'float' if name in ('q', 'i', 'facc') else 'EePair' if name in ('lo', 'hi') else 'uint32_t'
            if name in ('lo', 'hi'):
                value = '{{ee_state.%s[0], ee_state.%s[1]}}' % (name, name)
            else:
                value = 'ee_state.' + self.state_names[name] if name in self.state_read else '{}'
            out.append('    %s %s = %s;' % (kind, name, value))
        if getattr(self, 'uses_taken', False):
            out.append('    bool taken = false;')
        if any(re.search(r'\bcond\b', b) for b in self.body):
            out.append('    bool cond = false;')
        out += ['    ' + b for b in self.body]
        for name in sorted(self.state_written):
            if name in ('lo', 'hi'):
                out.append('    ee_state.%s[0] = %s.d[0]; ee_state.%s[1] = %s.d[1];' % (name, name, name, name))
            else:
                out.append('    ee_state.%s = %s;' % (self.state_names[name], name))
        if len(types) > 1:
            out.append('    return {%s};' % ', '.join(values))
        elif types:
            out.append('    return %s;' % values[0])
        out.append('}')
        if len(types) > 1:
            names = ', '.join(p for _, p in self.params)
            out.append('extern "C" void ee_asm_%s_to(ee_res_%s *out%s) { *out = ee_asm_%s(%s); }'
                       % (ident, ident, ', ' + params if params else '', ident, names))
        return '\n'.join(out)


HEAD = '''// Made by asm2cpp.py. Do not edit.
#include "ee_state.h"

union EePair { uint64_t d[2]; ee_v4 v; };
extern "C" void vu0_program(uint32_t address); // vu::vu0_call of game/vu/
'''


def translate(entries):
    functions, report = [], {'translated': [], 'needs_attention': [], 'not_possible': []}
    for e in entries:
        row = {'id': e['id'], 'uses': e.get('uses', 1), 'template': e['template']}
        if 'example' in e:
            row['example'] = e['example']
        try:
            s = Statement(e)
            text = s.function()
        except No as why:
            row['why'] = str(why)
            report['not_possible'].append(row)
            continue
        functions.append(text)
        if s.assumes:
            row['assumes'] = s.assumes
        if s.state_read:
            row['reads_state'] = sorted(s.state_names[n] for n in s.state_read)
        if s.state_written:
            row['writes_state'] = sorted(s.state_names[n] for n in s.state_written)
        if len(s.results) > 1:
            row['function'] = 'ee_asm_%s, ee_asm_%s_to' % (e['id'], e['id'])
        if s.attention:
            row['why'] = s.attention
            report['needs_attention'].append(row)
        else:
            report['translated'].append(row)
    report['counts'] = {k: {'signatures': len(v), 'uses': sum(r['uses'] for r in v)} for k, v in report.items()}
    return HEAD + '\n' + '\n\n'.join(functions) + '\n', report


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('signatures')
    ap.add_argument('-o', '--output', required=True)
    ap.add_argument('-r', '--report')
    ap.add_argument('--gp', type=lambda text: int(text, 0), default=GLOBAL_POINTER, help='what $gp holds')
    args = ap.parse_args()
    globals()['GLOBAL_POINTER'] = args.gp
    with open(args.signatures, encoding='utf-8') as f:
        data = json.load(f)
    text, report = translate(data['statements'] if isinstance(data, dict) else data)
    with open(args.output, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    if args.report:
        with open(args.report, 'w', encoding='utf-8', newline='\n') as f:
            json.dump(report, f, indent=1)
    for name, c in report['counts'].items():
        print('%-16s %5d signatures %6d uses' % (name, c['signatures'], c['uses']))
    return 0


if __name__ == '__main__':
    sys.exit(main())
