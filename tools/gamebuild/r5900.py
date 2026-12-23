"""What the machine code of the original reads, sets and calls: the PS2's side of check_interfaces.py.

    Executable(path)              the player's program file: words by address, sections
    functions(program, starts)    {address: Function}, each cut into blocks
    needs(functions, limit)       which argument registers every function reads before anything sets them, which result
                                  registers one of its callers reads: through calls and jumps, for the whole program
    extents(program, starts)      how far every function writes, or reads, through the pointers it gets

A register set is a number with one bit for each half of a general register and one for each float register: bits 0 to 31 are
bits 0 to 63 of a register, bits 32 to 63 its bits 64 to 127, bits 64 to 95 the float registers.

The decoder is rabbitizer (MIT), which is no part of the build: only this check needs it. Two instructions that it does not know
are decoded here.
"""
import bisect
import collections
import struct

LOW, HIGH, FLOAT = 0, 32, 64


def low(register):
    return 1 << register


def both(register):
    return 1 << register | 1 << register + HIGH


def flt(register):
    return 1 << register + FLOAT


NAMES = {2: "v0", 3: "v1", **{r: f"a{r - 4}" for r in range(4, 8)}, **{r: f"t{r - 8}" for r in range(8, 12)}}
REGISTERS = {name: register for register, name in NAMES.items()}
ARGUMENTS = sum(both(r) for r in range(4, 12)) | sum(flt(r) for r in range(12, 20))
RESULTS = both(2) | both(3) | flt(0)
CHANGED_BY_CALLS = sum(both(r) for r in (1, 2, 3, *range(4, 16), 24, 25)) | sum(flt(r) for r in range(20))

# Instructions of the multimedia unit read all 128 bits of their operands, but for these.
READ_LOW = {"pcpyld", "pextlb", "pextlh", "pextlw"}
READ_HIGH = {"pcpyud", "pextub", "pextuh", "pextuw"}
TO_ACCUMULATOR = {"adda_s", "suba_s", "mula_s", "madda_s", "msuba_s"}


def reads_all_bits(name):
    if name in READ_LOW or name in READ_HIGH:
        return False
    return name.startswith("p") and name not in ("pref", "plzcw") or name in ("sq", "qfsrv", "qmtc2_ni", "qmtc2_i")


def register_set(name):
    """The bits of a place in game.json: "a1", "f12", also "a1:128". Nothing for the stack and for "..."."""
    name = name.split(":")[0]
    return both(REGISTERS[name]) if name in REGISTERS else flt(int(name[1:])) if name[:1] == "f" and name[1:].isdigit() else 0


def spelled(registers):
    """The names of a register set, for people."""
    found = []
    for r in range(32):
        if registers >> r & 1 or registers >> r + HIGH & 1:
            found.append(NAMES.get(r, f"${r}") + (":128" if registers >> r + HIGH & 1 else ""))
    return found + [f"f{r}" for r in range(32) if registers >> r + FLOAT & 1]


class Executable:
    """The player's program file."""

    def __init__(self, data):
        self.segments = []
        start, = struct.unpack_from("<I", data, 28)
        size, count = struct.unpack_from("<HH", data, 42)
        for i in range(count):
            kind, offset, address, _, length = struct.unpack_from("<5I", data, start + i * size)
            if kind == 1 and length:
                self.segments.append((address, data[offset:offset + length]))
        start, = struct.unpack_from("<I", data, 32)
        size, count, names = struct.unpack_from("<HHH", data, 46)
        rows = [struct.unpack_from("<10I", data, start + i * size) for i in range(count)]
        text = data[rows[names][4]:rows[names][4] + rows[names][5]]
        self.sections = {text[r[0]:text.index(b"\0", r[0])].decode(): (r[3], r[5], r[1]) for r in rows}  # address, size, kind

    def words(self, start, end):
        for address, data in self.segments:
            if address <= start and end <= address + len(data):
                return struct.unpack_from(f"<{(end - start) // 4}I", data, start - address)
        raise KeyError(f"{start:08X}")


class Instruction:
    """reads and sets: register sets. kind: "" for one that goes on, else what it does with the program counter."""
    __slots__ = ("reads", "sets", "kind", "target", "likely")

    def __init__(self, reads=0, sets=0, kind="", target=None, likely=False):
        self.reads, self.sets, self.kind, self.target, self.likely = reads, sets, kind, target, likely


def decode(word, address):
    """One instruction. kind is call, pointer call, jump, return, table (jr), always, branch, branch and link, syscall, eret or bad."""
    import rabbitizer
    if word == 0:
        return Instruction()
    rs, rt, rd, sa = word >> 21 & 31, word >> 16 & 31, word >> 11 & 31, word >> 6 & 31
    if word >> 21 == 0x230 and word & 63 in (0x04, 0x16):  # sqrt.s fd, ft and rsqrt.s fd, fs, ft: other numbers than on a usual MIPS
        return Instruction(flt(rt) | (flt(rd) if word & 63 == 0x16 else 0), flt(sa))
    i = rabbitizer.Instruction(word, vram=address, category=rabbitizer.InstrCategory.R5900)
    name = i.uniqueId.name.split("_", 1)[-1]
    if not i.isValid():
        return Instruction(kind="" if word >> 26 == 0x12 else "bad")  # the vector unit: no register of the processor
    all_bits = reads_all_bits(name)

    def operand(r):
        return 0 if r == 0 else low(r) if name in READ_LOW else 1 << r + HIGH if name in READ_HIGH else both(r) if all_bits else low(r)

    found = Instruction()
    if i.readsRs():
        found.reads |= (low(rs) if rs else 0) if i.doesDereference() else operand(rs)
    if i.readsRt():
        found.reads |= operand(rt)
    if name not in ("movn", "movz"):  # those two may leave the old value
        for modifies, r in ((i.modifiesRs(), rs), (i.modifiesRt(), rt), (i.modifiesRd(), rd)):
            found.sets |= both(r) if modifies and r else 0
    if name in TO_ACCUMULATOR:
        found.reads |= flt(rd) | flt(rt)
    else:
        for reads, modifies, r in ((i.readsFs(), i.modifiesFs(), rd), (i.readsFt(), i.modifiesFt(), rt), (i.readsFd(), i.modifiesFd(), sa)):
            found.reads |= flt(r) if reads else 0
            found.sets |= flt(r) if modifies else 0
    if name == "jal":
        found.kind, found.target, found.sets = "call", i.getInstrIndexAsVram(), 0
    elif name == "jalr":
        found.kind, found.sets = "pointer call", 0
    elif name == "j":
        found.kind, found.target = "jump", i.getInstrIndexAsVram()
    elif name == "jr":
        found.kind = "return" if rs == 31 else "table"
    elif i.isBranch():
        found.target, found.likely = i.getBranchVramGeneric(), i.isBranchLikely()
        found.kind = "branch and link" if name in ("bgezal", "bltzal", "bal", "bgezall", "bltzall") else \
            "always" if i.isUnconditionalBranch() or name == "beq" and rs == rt else "branch"
    elif name in ("syscall", "eret"):
        found.kind = name
    return found


class Function:
    """A function in blocks. A block is a list of steps:

        ("run", reads, sets, unread)     instructions without a call; unread: what they set and do not look at themselves
        ("call", target, place)          ("jump", target, place): the function ends in another one
        ("pointer",) ("syscall",) ("return",)
    """

    def __init__(self, start, end):
        self.start, self.end, self.blocks, self.next, self.calls = start, end, [], [], []

    def before(self):
        """For each block, the blocks that lead to it."""
        found = [[] for _ in self.blocks]
        for b, following in enumerate(self.next):
            for n in following:
                found[n].append(b)
        return found


class Run:
    """Collects instructions without a call."""

    def __init__(self, steps):
        self.steps, self.reads, self.sets, self.unread = steps, 0, 0, 0

    def add(self, instruction, for_one_way=False):
        """for_one_way: it stands behind a branch, so the old compiler may have taken it from one of the two ways; on the other one its
        result says nothing."""
        if instruction is not None:
            self.reads |= instruction.reads & ~self.sets
            self.sets |= instruction.sets
            self.unread = self.unread & ~instruction.reads & ~instruction.sets | (0 if for_one_way else instruction.sets)

    def end(self, *step):
        if self.reads or self.sets:
            self.steps.append(("run", self.reads, self.sets, self.unread))
        self.reads = self.sets = self.unread = 0
        if step:
            self.steps.append(step)


def cut(words, start, tables=()):
    """The Function of these instruction words. tables: places in it that a jump table names."""
    end = start + 4 * len(words)
    code = [decode(word, start + 4 * i) for i, word in enumerate(words)]
    count, function = len(code), Function(start, end)

    def inside(target):
        return target is not None and start <= target < end

    first = {0, *((t - start) // 4 for t in tables)}
    for i, one in enumerate(code):
        if one.kind in ("branch", "always", "branch and link", "jump") and inside(one.target):
            first.add((one.target - start) // 4)
        if one.kind in ("branch", "always", "jump", "return", "table", "branch and link"):
            first.add(i + 2)
        if one.kind == "eret":
            first.add(i + 1)
    order = sorted(i for i in first if i < count)
    number = {i: b for b, i in enumerate(order)}
    likely = []  # the instruction behind such a branch counts only on the way that jumps: a block of its own
    for b, i in enumerate(order):
        stop = order[b + 1] if b + 1 < len(order) else count
        steps, following, done = [], [], False
        run = Run(steps)

        def leave(target, place):
            run.end("jump", target, place)
            function.calls.append(target)

        while i < stop and not done:
            one, slot, place = code[i], code[i + 1] if i + 1 < count else None, start + 4 * i
            run.add(one)
            if one.kind in ("", "bad"):
                i += 1
                continue
            if one.kind in ("syscall", "eret"):
                run.end(*(["syscall"] if one.kind == "syscall" else []))
                done, i = one.kind == "eret", i + 1
                continue
            if not (one.kind == "branch" and one.likely):
                run.add(slot, one.kind == "branch")
            i += 2
            if one.kind in ("call", "branch and link"):
                run.end("call", one.target, place)
                function.calls.append(one.target)
                continue
            if one.kind == "pointer call":
                run.end("pointer")
                continue
            done = True
            if one.kind == "branch":
                if one.likely:
                    run.end()
                    likely.append((b, slot, one.target))
                elif inside(one.target):
                    run.end()
                    following.append(number[(one.target - start) // 4])
                else:
                    leave(one.target, place)
                if i < count:
                    following.append(number[i])
            elif one.kind in ("always", "jump"):
                if inside(one.target) and (one.target != start or one.kind == "always"):
                    run.end()
                    following.append(number[(one.target - start) // 4])
                else:
                    leave(one.target, place)
            elif one.kind == "return":
                run.end("return")
            else:  # table: a jump through a register
                run.end()
                following += [number[(t - start) // 4] for t in tables]
        run.end()
        if not done and b + 1 < len(order):
            following.append(b + 1)
        function.blocks.append(steps)
        function.next.append(following)
    for b, slot, target in likely:
        steps = []
        run = Run(steps)
        run.add(slot)
        run.end()
        function.next[b].append(len(function.blocks))
        if not inside(target):
            steps.append(("jump", target, None))
            function.calls.append(target)
        function.blocks.append(steps)
        function.next.append([number[(target - start) // 4]] if inside(target) else [])
    return function


def jump_tables(program, starts):
    """The places inside of functions that jump tables name: at least three words in a row that lead into one function."""
    found = set()
    for name, (address, size, kind) in program.sections.items():
        if not address or name == ".text" or kind != 1 or size < 4:
            continue
        try:
            words = program.words(address + (-address & 3), address + size & ~3)
        except KeyError:
            continue
        row, owner = [], None
        for word in (*words, 0):
            i = bisect.bisect_right(starts, word) - 1 if starts[0] <= word < starts[-1] and not word & 3 else None
            if i is not None and starts[i] == word:
                i = None
            if i is not None and i == owner:
                row.append(word)
                continue
            if len(row) >= 3:
                found.update(row)
            row, owner = ([word], i) if i is not None else ([], None)
    return sorted(found)


def functions(program, starts):
    """{address: Function} for the functions that begin at these addresses. The last one is the end of the code."""
    tables, found = jump_tables(program, starts), {}
    for start, end in zip(starts, starts[1:]):
        inside = tables[bisect.bisect_left(tables, start):bisect.bisect_left(tables, end)]
        found[start] = cut(program.words(start, end), start, [t for t in inside if t > start])
    return found


def needs(found, limit=None):
    """({address: argument registers that the function or one that it calls reads first}, {address: result registers that a caller
    reads}). limit: for functions with "...", which store all their registers, only these count."""
    limit = limit or {}
    need, result = dict.fromkeys(found, 0), dict.fromkeys(found, 0)
    callers = collections.defaultdict(set)
    for f in found.values():
        for target in f.calls:
            callers[target].add(f.start)
    entry = {start: [0] * len(f.blocks) for start, f in found.items()}  # what is read from the start of each block on
    before = {start: f.before() for start, f in found.items()}
    todo, waiting = collections.deque(found), set(found)
    while todo:
        start = todo.popleft()
        waiting.discard(start)
        f, read, wants = found[start], entry[start], collections.defaultdict(int)
        blocks = collections.deque(range(len(f.blocks) - 1, -1, -1))
        open_ones = set(blocks)
        while blocks:
            b = blocks.popleft()
            open_ones.discard(b)
            now = 0
            for n in f.next[b]:
                now |= read[n]
            for step in reversed(f.blocks[b]):
                now = read_before(step, now, need, result[start], wants)
            if now != read[b]:
                read[b] = now
                for p in before[start][b]:
                    if p not in open_ones:
                        open_ones.add(p)
                        blocks.append(p)
        new, again = read[0] & ARGUMENTS & limit.get(start, -1), []
        if new != need[start]:
            need[start] = new
            again += callers[start]
        for target, registers in wants.items():
            if target in result and registers & ~result[target]:
                result[target] |= registers
                again.append(target)
        for address in again:
            if address not in waiting:
                waiting.add(address)
                todo.append(address)
    return need, result


def read_before(step, now, need, result, wants):
    """The registers that are read from this step on, if `now` are those that are read behind it. wants: collects what a called
    function is asked for."""
    kind = step[0]
    if kind == "run":
        return now & ~step[2] | step[1]
    if kind == "call":
        wants[step[1]] |= now & RESULTS
        return now & ~CHANGED_BY_CALLS | need.get(step[1], 0)
    if kind == "pointer":
        return now & ~CHANGED_BY_CALLS
    if kind == "syscall":
        return now & ~(both(2) | both(3))
    if kind == "jump":
        wants[step[1]] |= result
        return now | need.get(step[1], 0)
    return now | result  # return


# --- how far a function writes and reads through its pointers ---------------------------------------------------------

STORES = {0x28: 1, 0x29: 2, 0x2B: 4, 0x3F: 8, 0x1F: 16, 0x39: 4, 0x3E: 16}  # opcode -> bytes
LEFT_STORES, RIGHT_STORES = {0x2A: 1, 0x2C: 1}, {0x2E: 4, 0x2D: 8}           # swl, sdl end at this byte; swr, sdr begin there
LOADS = (0x20, 0x24, 0x21, 0x25, 0x23, 0x27, 0x37, 0x1E, 0x22, 0x26, 0x1A, 0x1B)
LOADED = {0x20: 1, 0x24: 1, 0x21: 2, 0x25: 2, 0x23: 4, 0x27: 4, 0x37: 8, 0x1E: 16, 0x31: 4, 0x36: 16}  # opcode -> bytes, floats and vectors too
NOT_KEPT = (1, 2, 3, *range(4, 16), 24, 25)
FAR = 0x100000  # nobody writes a megabyte behind an argument: such a number is an address, not a distance

# What a register may hold: ("argument", number of the register, distance or None), ("number", n), ("stack", distance), or None.


def moved(value, distance):
    if value is None or distance is None and value[0] != "argument":
        return None
    if value[0] == "argument":
        return ("argument", value[1], None if value[2] is None or distance is None else value[2] + distance)
    return (value[0], value[1] + distance)


def either(a, b):
    """What is known where two ways meet."""
    if a == b:
        return a
    return ("argument", a[1], None) if a and b and a[0] == b[0] == "argument" and a[1] == b[1] else None


def signed(word):
    return ((word & 0xFFFF) ^ 0x8000) - 0x8000


class Writes:
    """Follows the pointers that one function gets. .writes: {argument: bytes behind it that are written}, .passes: [(called
    function, its argument, own argument, distance)]. With `reads` it is the bytes that are read."""

    def __init__(self, words, start, tables, sized, reads=False):
        self.words, self.start, self.end, self.sized, self.reads = words, start, start + 4 * len(words), sized, reads
        self.writes, self.passes = {}, set()
        self.tables = [(t - start) // 4 for t in tables]
        self.jumps = [self.jump(i, word) for i, word in enumerate(words)]
        self.follow()

    def jump(self, i, word):
        """(kind, number of the target instruction or address of a function, likely?) or None."""
        code, function, rs, rt = word >> 26, word & 63, word >> 21 & 31, word >> 16 & 31
        if code in (2, 3):
            return ("jump" if code == 2 else "call"), (word & 0x3FFFFFF) << 2, False
        if code == 0 and function in (8, 9):
            return ("return" if rs == 31 else "table") if function == 8 else "pointer", None, False
        if code in (4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17) or code == 1 and rt < 4 or code in (0x10, 0x11, 0x12) and rs == 8:
            likely = code >= 0x14 or code == 1 and rt in (2, 3) or code in (0x10, 0x11, 0x12) and bool(rt & 2)
            return "always" if code == 4 and rs == rt else "branch", self.start + 4 * i + 4 + 4 * signed(word), likely
        return None

    def follow(self):
        count = len(self.words)
        first = {0, *self.tables}
        for i, jump in enumerate(self.jumps):
            if jump and jump[0] in ("branch", "always", "jump") and self.start <= jump[1] < self.end:
                first.add((jump[1] - self.start) // 4)
            if jump and jump[0] in ("branch", "always", "jump", "return", "table"):
                first.add(i + 2)
        order = sorted(i for i in first if i < count)
        stops = dict(zip(order, [*order[1:], count]))
        begin = [None] * 32
        begin[0], begin[29] = ("number", 0), ("stack", 0)
        for r in range(4, 12):
            begin[r] = ("argument", r - 4, 0)
        states, todo, visits = {0: (begin, {})}, collections.deque([0]), collections.Counter()
        while todo:
            block = todo.popleft()
            visits[block] += 1
            if visits[block] > 60:
                continue
            registers, memory = list(states[block][0]), dict(states[block][1])
            for target, r, m in self.run(block, stops[block], registers, memory):
                if target >= count:
                    continue
                if target not in states:
                    states[target] = (list(r), dict(m))
                    changed = True
                else:
                    known, places = states[target]
                    joined = [either(a, b) for a, b in zip(known, r)]
                    left = {place: either(value, m.get(place)) for place, value in places.items()}
                    changed = joined != known or left != places
                    states[target] = (joined, left)
                if changed and target not in todo:
                    todo.append(target)

    def run(self, i, stop, registers, memory):
        """One block. Returns [(next block, registers, memory)]."""
        count = len(self.words)
        while i < stop:
            jump = self.jumps[i]
            if jump is None:
                self.step(self.words[i], registers, memory)
                i += 1
                continue
            kind, target, likely = jump
            slot, following = self.words[i + 1] if i + 1 < count else 0, []
            if likely and i + 2 < count:
                following.append((i + 2, list(registers), dict(memory)))
            self.step(slot, registers, memory)
            if kind in ("call", "pointer"):
                if kind == "call":
                    self.call(target, registers)
                for r in NOT_KEPT:
                    registers[r] = None
                i += 2
                continue
            if kind == "branch" and not likely and i + 2 < count:
                following.append((i + 2, registers, memory))
            if kind in ("branch", "always", "jump"):
                if self.start <= target < self.end and not (kind == "jump" and target == self.start):
                    following.append(((target - self.start) // 4, registers, memory))
                elif kind == "jump":
                    self.call(target, registers)
            elif kind == "table":
                following += [(t, registers, memory) for t in self.tables]
            return following
        return [(stop, registers, memory)]

    def call(self, target, registers):
        for number in range(8):
            value = registers[4 + number]
            if not value or value[0] != "argument":
                continue
            if target in self.sized:  # memcpy and the like: the third argument says how much
                size = registers[6]
                if number == self.reads and size and size[0] == "number" and value[2] is not None:
                    self.wrote(value, size[1])
            else:
                self.passes.add((target, number, value[1], value[2]))

    def wrote(self, value, size):
        if value[2] is not None and 0 < value[2] + size < FAR:
            self.writes[value[1]] = max(self.writes.get(value[1], 0), value[2] + size)

    def step(self, word, registers, memory):
        """What one instruction does to the values that are followed."""
        code, function, rs, rt, rd = word >> 26, word & 63, word >> 21 & 31, word >> 16 & 31, word >> 11 & 31
        size = STORES.get(code) or LEFT_STORES.get(code) or RIGHT_STORES.get(code)
        if size:
            value = moved(registers[rs], signed(word))
            if value and value[0] == "argument":
                if not self.reads:
                    self.wrote(value, size)
            elif value and value[0] == "stack":
                for place in range(value[1], value[1] + size):
                    memory.pop(place, None)
                if code in (0x2B, 0x3F, 0x1F):
                    memory[value[1]] = registers[rt]
            return
        if self.reads and code in LOADED and (value := moved(registers[rs], signed(word))) and value[0] == "argument":
            self.wrote(value, LOADED[code])
        if code in LOADS:
            value = moved(registers[rs], signed(word))
            registers[rt] = memory.get(value[1]) if value and value[0] == "stack" and code in (0x23, 0x37, 0x1E, 0x27) else None
        elif code in (0x09, 0x19):  # addiu, daddiu
            registers[rt] = ("number", signed(word)) if rs == 0 else moved(registers[rs], signed(word))
        elif code == 0x0F:  # lui
            registers[rt] = ("number", (word & 0xFFFF) << 16)
        elif code == 0x0D:  # ori
            registers[rt] = ("number", registers[rs][1] | word & 0xFFFF) if registers[rs] and registers[rs][0] == "number" else None
        elif code == 0 and function in (0x21, 0x2D):  # addu, daddu
            registers[rd] = self.sum(registers[rs], registers[rt], rs, rt)
        elif code == 0x1C and function == 0x29 and word >> 6 & 31 == 0x12:  # por, the move of 128 bits
            registers[rd] = registers[rs] if rt == 0 else registers[rt] if rs == 0 else None
        elif code == 0 and function in (0x0A, 0x0B):  # movz, movn
            registers[rd] = either(registers[rd], registers[rs])
        elif code in (0, 0x1C):
            if code == 0x1C and rd or function not in (8, 0x0C, 0x0D, 0x0F, 0x18, 0x19, 0x1A, 0x1B) or function in (0x18, 0x19) and rd:
                registers[rd] = None
        elif code in (0x08, 0x0A, 0x0B, 0x0C, 0x0E, 0x18) or code in (0x10, 0x11, 0x12) and rs in (0, 1, 2):
            registers[rt] = None
        registers[0] = ("number", 0)

    @staticmethod
    def sum(a, b, rs, rt):
        if rt == 0 or rs == 0:
            return a if rt == 0 else b
        for one, other in ((a, b), (b, a)):
            if one and other and other[0] == "number":
                return moved(one, other[1])
        pointer = a if a and a[0] == "argument" else b if b and b[0] == "argument" else None
        return moved(pointer, None)


def extents(program, starts, sized=(), reads=False, without=()):
    """{address: {number of an argument: bytes behind it that the function, or one that it calls, writes}}. sized: addresses of memcpy,
    memmove and memset, whose third argument says how much they write. With `reads` it is what they read (memcpy and memmove only). without:
    functions that stop at the end of what they get, however far their loops could go: for these nothing is known."""
    tables = jump_tables(program, starts)
    writes, users = {}, collections.defaultdict(set)
    for start, end in zip(starts, starts[1:]):
        inside = tables[bisect.bisect_left(tables, start):bisect.bisect_left(tables, end)]
        found = Writes(program.words(start, end), start, [t for t in inside if t > start], frozenset(sized), reads)
        writes[start] = {} if start in without else found.writes
        for target, number, own, distance in () if start in without else found.passes:
            if distance is not None:
                users[target, number].add((start, own, distance))
    todo = collections.deque((start, number) for start, found in writes.items() for number in found)
    while todo:
        target, number = todo.popleft()
        for start, own, distance in users.get((target, number), ()):
            size = writes[target][number] + distance
            if writes[start].get(own, 0) < size < FAR:
                writes[start][own] = size
                todo.append((start, own))
    return writes


# --- calls through pointers -----------------------------------------------------------------------------------------

def sets_zero(word):
    """Is this an instruction that only puts a 0 into a register? (addu, daddu, or with $0; addiu, daddiu; por; mtc1)"""
    code, low_bits = word >> 26, word & 0x7FF
    return code == 0 and low_bits & 63 in (0x21, 0x25, 0x2D) and not word >> 16 & 0x3FF or code in (9, 0x19) and not word >> 21 & 31 and not word & 0xFFFF \
        or code == 0x1C and low_bits == 0x4A9 and not word >> 16 & 0x3FF or code == 0x11 and word >> 21 & 31 == 4 and not word >> 16 & 31


def pointer_calls(words, start, tables=()):
    """The calls through a register of one function: [(address, distance of the called function in its table or None, argument registers that
    have been set to something since the last call, those that still hold what the function got)]. An instruction behind a branch may belong to
    the other way: it counts for both."""
    code, end, count = [decode(word, start + 4 * i) for i, word in enumerate(words)], start + 4 * len(words), len(words)

    def inside(target):
        return target is not None and start <= target < end

    first = {0, *((t - start) // 4 for t in tables)}
    for i, one in enumerate(code):
        if one.kind in ("branch", "always", "jump", "branch and link") and inside(one.target):
            first.add((one.target - start) // 4)
        if one.kind in ("branch", "always", "jump", "return", "table", "branch and link"):
            first.add(i + 2)
    order = sorted(i for i in first if i < count)
    stops, states, todo, found = dict(zip(order, [*order[1:], count])), {0: (0, ARGUMENTS)}, [0], {}

    def after(i, state):
        """state: (registers with something new, registers with what the function got)"""
        if i >= count:
            return state
        changed = code[i].sets & ARGUMENTS
        return state[0] & ~changed if sets_zero(words[i]) else state[0] | changed, state[1] & ~changed

    def both_ways(a, b):
        return b if a is None else (a[0] & b[0], a[1] & b[1])

    def distance(i, register, block):
        """The number in the instruction that has loaded the address: lw $2, 12($15)."""
        for j in range(i - 1, block - 1, -1):
            if code[j].sets & low(register):
                return signed(words[j]) if words[j] >> 26 == 0x23 else None
        return None

    while todo:
        block = todo.pop()
        i, state, following, stop = block, states[block], [], stops[block]
        while i < stop:
            one = code[i]
            through = one.kind == "pointer call" or one.kind == "table" and not tables
            if one.kind in ("call", "branch and link") or through:
                state = after(i + 1, after(i, state))
                if through:
                    pointer = words[i] >> 21 & 31  # the register with the address of the function is no argument
                    state = state[0] & ~both(pointer), state[1] & ~both(pointer)
                    found[start + 4 * i] = distance(i, pointer, block), both_ways(found.get(start + 4 * i, (0, None))[1], state)
                state, i = (0, 0), i + 2
                if one.kind == "table":
                    break
                continue
            if one.kind in ("", "bad", "syscall", "eret"):
                state, i = after(i, state), i + 1
                continue
            behind = after(i + 1, state)
            if one.kind == "branch" and i + 2 < count:
                following.append((i + 2, state if one.likely else behind))
            if one.kind in ("branch", "always", "jump") and inside(one.target):
                following.append(((one.target - start) // 4, behind))
            if one.kind == "table":
                following += [((t - start) // 4, behind) for t in tables]
            break
        else:
            following.append((stop, state))
        for target, new in following:
            if target < count and both_ways(states.get(target), new) != states.get(target):
                states[target] = both_ways(states.get(target), new)
                todo.append(target)
    return [(address, *found[address][:1], *found[address][1]) for address in sorted(found)]


def table_places(program, starts):
    """{distance: functions that stand at this distance in a table of functions}. A table begins behind a word that is no function."""
    known, found = set(starts[:-1]), collections.defaultdict(set)
    for name, (address, size, kind) in program.sections.items():
        if not address or name == ".text" or kind != 1 or size < 4:
            continue
        place = 0
        for word in program.words(address + (-address & 3), address + size & ~3):
            if word in known:
                found[4 * place].add(word)
                place += 1
            else:
                place = place + 1 if word == 0 and place else 0  # 0: a function that nobody calls
    return found
