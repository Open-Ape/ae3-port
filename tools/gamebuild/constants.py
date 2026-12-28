"""Numbers inside of calculations: where they lie in the memory of the original, and which function reads them there.

`speed * 4.2f` needs the number 4.2. The original keeps it beside its data and loads it from there. The compiled game has it in its own code. So whoever
changes the one in the memory changes nothing, and nobody would tell him. The port refuses such a change of a mod (runtime/image.h, GameMap::constants), and the
kit for mods names the function that the number belongs to (tools/modkit).

Where they lie stands only in the original's machine code. So a developer makes the file game/constants.json.gz, and one more for each other version, with the
player's executable. It holds addresses and nothing else, and the build only reads it. A new commit of the decompilation needs no new one: the original stays
the same.

    {"numbers": {PS2 address of a function: [address of a float, ...]}, "lists": {PS2 address of a function: [[address, size], ...]}}

    python -m gamebuild.constants <folder of a build with --link board> <program>

An address gets into the file if a function loads a float from it, and the compiled function has the same number in its own code. That tells it apart from a
variable, which the compiled game reads where the original does. What the data of the disc points to is left out too: somebody may read it over the pointer.
The lists are the first values of arrays that live on the stack, as in `float at[4] = {0, 1, 2, 3};`. The compiled game has a copy of each, and they are found
by their contents.
"""
import array
import bisect
import collections
import gzip
import json
import pathlib
import re
import struct
import sys

from . import check_code, elf, r5900, toolchain, versions
from .data_map import GAME

CHANGED_BY_CALLS = {*range(1, 16), 24, 25, 31}  # the registers that a called function may use for itself
LIKELY = (20, 21, 22, 23)
LITERAL = re.compile(r"(dword|qword|xmmword) ptr \[(?:rip [+-] 0x[0-9a-f]+\] # )?0x([0-9a-f]+)")
SIZES = {"dword": 4, "qword": 8, "xmmword": 16}
LIST = re.compile(r"^__const\.(.+?)\.[A-Za-z_]\w*(?:\.\d+)?$")
SHORTEST_LIST = 8  # bytes. Something shorter is found in too many places


def file_of(version):
    """The addresses for a version of the game."""
    return GAME / ("constants.json.gz" if version == versions.BASE else f"constants.{version}.json.gz")


class Constants:
    """The file, for the build."""

    def __init__(self, path):
        self.numbers, self.lists = {}, {}
        if path and pathlib.Path(path).exists():
            text = json.loads(gzip.decompress(pathlib.Path(path).read_bytes()))
            self.numbers = {int(function, 16): [int(a, 16) for a in found] for function, found in text["numbers"].items()}
            self.lists = {int(function, 16): [(int(a, 16), size) for a, size in found] for function, found in text["lists"].items()}

    def readers(self, image):
        """{address of a number: the functions that read it}. image: the bytes of game.elf. What it names itself is left out: there it reads the memory."""
        found = collections.defaultdict(set)
        for function, addresses in self.numbers.items():
            for address in addresses:
                found[address].add(function)
        for address in named(image, found):
            del found[address]
        for function, lists in self.lists.items():
            for address, size in lists:
                for place in range(address, address + size, 4):
                    found[place].add(function)
        return {address: sorted(functions) for address, functions in sorted(found.items())}


def ranges(addresses):
    """[(first, behind the last), ...] of numbers of 4 bytes."""
    found = []
    for address in sorted(addresses):
        if found and found[-1][1] == address:
            found[-1] = found[-1][0], address + 4
        else:
            found.append((address, address + 4))
    return found


def named(data, addresses):
    """Which of these addresses stand in these bytes, at any place."""
    wanted, found = set(addresses), set()
    for shift in range(4):
        words = array.array("I")
        words.frombytes(data[shift:len(data) - (len(data) - shift) % 4])
        found.update(wanted.intersection(words))
    return found


# ---- The original's machine code

def step(word, known, pointer):
    """What one instruction does to the registers whose content is known: {register: value}, changed in place. Returns the address from which it loads a float,
    or None."""
    code, a, b, d, low = word >> 26, word >> 21 & 31, word >> 16 & 31, word >> 11 & 31, word & 0xFFFF
    signed = low - 0x10000 if low & 0x8000 else low
    changed = None
    if code == 49 and a in known:  # lwc1
        return known[a] + signed & 0xFFFFFFFF
    if code == 15:  # lui
        known[b] = low << 16
    elif code in (9, 13) and a in known:  # addiu, ori
        known[b] = known[a] + signed & 0xFFFFFFFF if code == 9 else known[a] | low
    elif code == 0 and word & 63 in (33, 45) and 0 in (a, b) and a + b in known:  # addu, daddu with register 0: a copy
        known[d] = known[a + b]
    elif code in (0, 28):
        changed = d
    elif 8 <= code <= 14 or 24 <= code <= 27 or code in (30, 55) or 32 <= code <= 39 or code in (16, 17, 18) and a in (0, 1, 2):
        changed = b
    if changed:
        known.pop(changed, None)
    known.pop(0, None)
    known[28] = pointer
    return None


def branch(word, place):
    """(where it may go on besides the next instruction, does it always leave?, likely?, is it a call?) of an instruction that changes the program counter, else
    None. An address of None: nobody knows."""
    code, a, b, low = word >> 26, word >> 21 & 31, word >> 16 & 31, word & 0xFFFF
    target = place + 4 + 4 * (low - 0x10000 if low & 0x8000 else low)
    if code in (2, 3):
        return (word & 0x3FFFFFF) << 2, code == 2, False, code == 3
    if code == 0 and word & 63 in (8, 9):
        return None, word & 63 == 8, False, word & 63 == 9
    if code == 1 and b & 15 < 4:
        return target, False, b & 2 != 0, b >= 16
    if code in (4, 5, 6, 7, *LIKELY):
        return target, code in (4, 20) and a == b, code in LIKELY, False
    if code in (16, 17, 18) and a == 8:
        return target, False, b & 2 != 0, False
    return None


def loads(words, start, pointer):
    """The addresses from which a function loads floats where it makes the address itself. words: its instructions, from `start` on; pointer: what register gp
    holds. A register counts as known only if every way through the function leads to the same value."""
    count, firsts, branches = len(words), {0}, {}
    for i, word in enumerate(words):
        found = branch(word, start + 4 * i)
        if found:
            branches[i] = found
            target, _, _, call = found
            if not call:
                firsts.add(i + 2)
                if target is not None and start <= target < start + 4 * count:
                    firsts.add((target - start) // 4)
    order = sorted(i for i in firsts if i < count)
    states, todo, addresses = {0: {28: pointer}}, [0], {}
    without_way = None  # what is known at a jump through a register: the cases of a switch begin with it
    while todo:
        first = todo.pop()
        known, i = dict(states[first]), first
        stop = order[bisect.bisect_right(order, first)] if first != order[-1] else count
        following = [stop]
        while i < stop:
            if i not in branches:
                address = step(words[i], known, pointer)
                if address is not None:
                    addresses[i] = address
                i += 1
                continue
            target, leaves, likely, call = branches[i]
            before = dict(known)
            if i + 1 < count and i + 1 not in branches:
                address = step(words[i + 1], known, pointer)
                if address is not None:
                    addresses[i + 1] = address
            if call:
                for register in CHANGED_BY_CALLS:
                    known.pop(register, None)
                i += 2
                continue
            inside = target is not None and start <= target < start + 4 * count
            following = [(target - start) // 4] if inside else []
            for way, state in [(n, known) for n in following] + ([] if leaves else [(i + 2, before if likely else known)]):
                join(states, todo, way, state, count)
            if target is None:
                without_way = dict(known) if without_way is None else {r: v for r, v in without_way.items() if known.get(r) == v}
            following = []
            break
        for way in following:
            join(states, todo, way, known, count)
        if not todo and without_way is not None:
            for way in order:
                if way not in states:
                    join(states, todo, way, without_way, count)
    return {address for address in addresses.values() if address % 4 == 0}


def join(states, todo, way, state, count):
    """One more way leads to a block: what is known there is what all ways agree about."""
    if way >= count:
        return
    old = states.get(way)
    new = dict(state) if old is None else {r: v for r, v in old.items() if state.get(r) == v}
    if new != old:
        states[way] = new
        if way not in todo:
            todo.append(way)


# ---- Making the file

class Image:
    """What the compiled functions hold themselves."""

    def __init__(self, folder):
        self.data = (folder / "game.elf").read_bytes()
        self.sections = [(address, size, offset) for _, kind, _, address, offset, size, _ in elf.sections(self.data) if address and kind == 1]
        _, listing, _ = toolchain.run([toolchain.program("llvm-objdump"), "-d", "--no-show-raw-insn", "--x86-asm-syntax=intel", str(folder / "game.elf")])
        self.names, self.calls, self.literals = {}, collections.defaultdict(set), collections.defaultdict(set)
        current = None
        for line in listing.split("\n"):
            if match := check_code.START.match(line):
                current = int(match[1], 16)
                self.names[current] = match[2]
            elif match := check_code.INSTRUCTION.match(line):
                if match[2] in ("call", "jmp") and match[3].startswith("0x"):
                    self.calls[current].add(int(match[3].split()[0], 16))
                self.literals[current].update((int(address, 16), SIZES[size]) for size, address in LITERAL.findall(match[3]))
        ends = [*sorted(self.names)[1:], None]
        self.ends = dict(zip(sorted(self.names), ends))

    def part(self, address, size):
        for start, length, offset in self.sections:
            if start <= address < start + length:
                return self.data[offset + address - start:offset + min(address - start + size, length)]
        return b""

    def own(self, start):
        """The bytes that a function holds, with those of the functions that only the image has: the original has them built in."""
        seen, todo, found = {start}, [start], []
        while todo:
            place = todo.pop()
            found.append(self.part(place, (self.ends.get(place) or place + 0x1000) - place))
            found += [self.part(address, size) for address, size in sorted(self.literals[place]) if address >= check_code.IMAGE]
            for target in self.calls[place]:
                if target in self.names and target not in seen and not self.names[target].startswith(("ee_", "__builtin", "gb_", "f_")):
                    seen.add(target)
                    todo.append(target)
        return found


def numbers_of(program, functions, image, pointer):
    """({function: addresses of floats} that the compiled function has in its own code, how many others the original's functions read)"""
    text, size, _ = program.sections[".text"]
    starts, found, others = sorted(functions), collections.defaultdict(list), set()
    pointed = {word for start, data in program.segments for word in struct.unpack_from(f"<{len(data) // 4}I", data) if not text <= start < text + size}
    for start, end in zip(starts, [*starts[1:], text + size]):
        addresses = sorted(loads(program.words(start, end), start, pointer))
        own = image.own(functions[start]) if addresses else []
        for address in addresses:
            try:
                number = struct.pack("<I", *program.words(address, address + 4))
            except KeyError:
                continue  # memory that is empty at the start: a variable
            if address not in pointed and any(number in bytes_ for bytes_ in own) and number != bytes(4):
                found[start].append(address)
            else:
                others.add(address)
    return found, len(others)


def text_at(part, address):
    """The text that ends with a zero at this address, or None. part(address, size) gives the bytes that lie there."""
    data = part(address, 256)
    return data[:data.index(b"\0")] if b"\0" in data else None


def lists_of(program, image, by_name):
    """({function: [(address, size)]} of the lists that the compiled game has a copy of, names of those that do not lie at exactly one place of the original).
    Where a list points to a text, both have to point to the same one."""
    text, size, _ = program.sections[".text"]
    found, open_ones = collections.defaultdict(list), []

    def there(address, length):
        return next((data[address - start:address - start + length] for start, data in program.segments if start <= address < start + len(data)), b"")

    def same(ours, theirs):
        return ours == theirs or ours >= check_code.IMAGE and (own := text_at(image.part, ours)) is not None and own == text_at(there, theirs)

    for symbol in elf.symbols(image.data):
        match = LIST.match(symbol.name)
        if not match or not symbol.section or symbol.size < SHORTEST_LIST:
            continue
        ours, places = struct.unpack(f"<{symbol.size // 4}I", image.part(symbol.value, symbol.size & ~3)), []
        for start, data in program.segments:
            words = struct.unpack_from(f"<{len(data) // 4}I", data)
            places += [start + 4 * i for i in range((text + size - start) // 4 if start <= text else 0, len(words) - len(ours) + 1)
                       if same(ours[0], words[i]) and all(map(same, ours, words[i:i + len(ours)]))]
        if len(places) == 1 and match[1] in by_name:
            found[by_name[match[1]]].append((places[0], symbol.size))
        else:
            open_ones.append(symbol.name)
    return found, open_ones


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    folder, program = pathlib.Path(sys.argv[1]), r5900.Executable(pathlib.Path(sys.argv[2]).read_bytes())
    game = json.loads((folder / "game.json").read_text(encoding="utf-8"))
    functions = {int(a, 16): int(entry["at"], 16) for a, entry in game["functions"].items()}
    information, _, _ = program.sections[".reginfo"]
    pointer, = program.words(information + 20, information + 24)  # what gp holds
    image = Image(folder)
    numbers, others = numbers_of(program, functions, image, pointer)
    lists, open_ones = lists_of(program, image, {entry["name"]: int(a, 16) for a, entry in game["functions"].items()})
    contents = {"numbers": {f"{function:08X}": [f"{a:08X}" for a in found] for function, found in sorted(numbers.items())},
                "lists": {f"{function:08X}": [[f"{a:08X}", size] for a, size in sorted(found)] for function, found in sorted(lists.items())}}
    path = file_of(game.get("version", versions.BASE))
    path.write_bytes(gzip.compress(json.dumps(contents, separators=(",", ":")).encode("utf-8"), 9, mtime=0))
    readers = Constants(path).readers(image.data)
    print(f"{path.name}: {len({a for found in numbers.values() for a in found})} numbers of {len(numbers)} functions, {sum(map(len, lists.values()))} lists")
    print(f"{len(readers)} addresses in {len(ranges(readers))} ranges are part of the compiled game. "
          f"{others} others are read by the original and stay as they are")
    for name in open_ones:
        print(f"not found, or at several places: {name}")


if __name__ == "__main__":
    main()
