"""Compares the finished image with the original's machine code, function by function. A check for developers: it reads the player's
executable, which is private, and is no part of the build.

    python -m gamebuild.check_code <folder of a build with --link board> <SCUS_975.01>

It lists functions
    that only call themselves (two forms of a constructor at one address),
    that call other functions than the original does,
    that call the same functions in another order, in a piece of code without jumps,
    that hold a float constant one unit beside the original's.
Not every line is a mistake. The old compiler may have built a small function into its caller where clang calls it, or the other
way round, and 64-bit and double arithmetic are calls only in the original. But a wrong name shows here, and nowhere else.
"""
import bisect
import json
import pathlib
import re
import struct
import sys

from . import r5900, toolchain

START = re.compile(r"^([0-9a-f]{8}) <(.*)>:$")
INSTRUCTION = re.compile(r"^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$")
CONSTANT = re.compile(r"dword ptr \[rip [+-] 0x[0-9a-f]+\] # 0x([0-9a-f]+)")
IMAGE = 0x03000000


def original(path):
    """{address: instruction word} of the whole program."""
    program = r5900.Executable(pathlib.Path(path).read_bytes())
    start, size, _ = program.sections[".text"]
    return dict(zip(range(start, start + size, 4), program.words(start, start + size)))


def original_facts(words, start, end, number):
    """(called addresses, 32-bit numbers that the function makes itself or loads as a float from fixed places) of a function."""
    calls, numbers, known = set(), set(), {}
    for place in range(start, end, 4):
        word = words.get(place, 0)
        code, a, b, low = word >> 26, word >> 21 & 31, word >> 16 & 31, word & 0xFFFF
        signed = low - 0x10000 if low & 0x8000 else low
        if code in (2, 3):
            target = (word & 0x3FFFFFF) << 2
            if code == 3 or not start <= target < end:
                calls.add(target)
        elif code == 15:  # lui
            known[b] = low << 16
            numbers.add(low << 16)
        elif code in (9, 13) and a in known:  # addiu, ori
            known[b] = (known[a] | low if code == 13 else known[a] + signed) & 0xFFFFFFFF
            numbers.add(known[b])
        elif code == 49 and a in known:  # lwc1
            numbers.add(number((known[a] + signed) & 0xFFFFFFFF))
    return calls, numbers


def image_facts(folder):
    """The same as listing_facts for the image of a build."""
    _, text, _ = toolchain.run([toolchain.program("llvm-objdump"), "-d", "--no-show-raw-insn", "--x86-asm-syntax=intel",
                                str(folder / "game.elf")])
    return listing_facts(text)


def listing_facts(text):
    """{address in the image: [name, called addresses, addresses of float constants, does it only call itself?, its calls in
    order, as lists without a jump in between]}"""
    found, with_choice, current = {}, set(), None
    for line in text.split("\n"):
        match = START.match(line)
        if match:
            current = int(match[1], 16)
            found[current] = [match[2], set(), set(), False, [[]]]
            continue
        match = INSTRUCTION.match(line)
        if not match or current is None:
            continue
        place, name, rest = match.groups()
        if (name == "call" or name[0] == "j") and rest.startswith("0x"):
            target = int(rest.split()[0], 16)
            found[current][1].add(target)
            if name not in ("call", "jmp"):
                with_choice.add(current)
            elif target in (int(place, 16), current) and current not in with_choice:
                found[current][3] = True
            if name == "call" or target < IMAGE:
                if target < IMAGE:
                    found[current][4][-1].append(target)
            else:
                found[current][4].append([])
        elif name in ("call", "jmp"):  # through a register
            found[current][4][-1].append(0)
        constant = CONSTANT.search(rest)
        if constant:
            found[current][2].add(int(constant[1], 16))
    return found


def original_order(words, start, end):
    """The calls of a function in the order of its code, as lists without a jump in between."""
    targets, found = set(), []
    for place in range(start, end, 4):
        word = words.get(place, 0)
        code = word >> 26
        if code in (1, 4, 5, 6, 7, 20, 21, 22, 23) or code in (16, 17, 18) and word >> 21 & 31 == 8:  # branches
            low = word & 0xFFFF
            targets.add(place + 4 + 4 * (low - 0x10000 if low & 0x8000 else low))
            found.append((place, None))
        elif code in (2, 3):
            target = (word & 0x3FFFFFF) << 2
            found.append((place, target if code == 3 or not start <= target < end else None))
        elif code == 0 and word & 63 in (8, 9):  # jr, jalr
            found.append((place, None if word & 63 == 8 else 0))
    pieces, last = [[]], start
    for place, target in found:
        if any(last < t <= place for t in targets):
            pieces.append([])
        last = place
        if target is None:
            pieces.append([])
        else:
            pieces[-1].append(target)
    return pieces


def other_order(theirs, ours):
    """The first piece of the original (a list of calls) that stands here with the same calls in another order, or None."""
    for piece in theirs:
        size = len(piece)
        if len(set(piece)) < 2:
            continue
        runs = [other[i:i + size] for other in ours for i in range(len(other) - size + 1)]
        same = [run for run in runs if sorted(run) == sorted(piece)]
        if same and piece not in runs:
            return piece, same[0]
    return None


def reached(image, start):
    """What a function calls at PS2 addresses, itself or through functions that exist only in the image."""
    starts = sorted(image)
    calls, seen, todo = set(), {start}, [start]
    while todo:
        for target in image[todo.pop()][1]:
            if target < IMAGE:
                calls.add(target)
                continue
            owner = starts[bisect.bisect_right(starts, target) - 1]
            if owner not in seen and not image[owner][0].startswith(("ee_", "__builtin", "gb_")):
                seen.add(owner)
                todo.append(owner)
    return calls


def reader(path):
    """A function that gives the 32-bit number at an address of an ELF32 file, 0 where the file has nothing."""
    data = pathlib.Path(path).read_bytes()
    table, count = struct.unpack_from("<I", data, 28)[0], struct.unpack_from("<H", data, 44)[0]
    parts = [struct.unpack_from("<8I", data, table + 32 * i) for i in range(count)]

    def number(address):
        for kind, offset, start, _, size, *_ in parts:
            if kind == 1 and start <= address < start + size - 3:
                return struct.unpack_from("<I", data, offset + address - start)[0]
        return 0
    return number


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    folder, executable = pathlib.Path(sys.argv[1]), sys.argv[2]
    functions = json.loads((folder / "game.json").read_text(encoding="utf-8"))["functions"]
    here, there = reader(folder / "game.elf"), reader(executable)
    words, image = original(executable), image_facts(folder)
    addresses = sorted(int(a, 16) for a in functions)
    loops, calls, orders, constants = [], [], [], []
    for address, end in zip(addresses, [*addresses[1:], addresses[-1] + 0x1000]):
        entry = functions[f"{address:08X}"]
        place = int(entry["at"], 16)
        theirs, numbers = original_facts(words, address, end, there)
        ours = reached(image, place)
        if image[place][3]:
            loops.append(f"{address:08X}  {entry['source']}")
        only, more = theirs - ours, ours - theirs
        if only or more:
            calls.append(f"{address:08X}  {entry['source']}  only there: {' '.join(f'{t:08X}' for t in sorted(only)) or '-'}  "
                         f"only here: {' '.join(f'{t:08X}' for t in sorted(more)) or '-'}")
        order = other_order(original_order(words, address, end), image[place][4])
        if order:
            texts = [" ".join(f"{target:08X}" for target in calls_) for calls_ in order]
            orders.append(f"{address:08X}  {entry['source']}  there: {texts[0]}  here: {texts[1]}")
        beside = [f"{n:08X}" for n in map(here, sorted(image[place][2])) if n not in numbers and {n - 1, n + 1} & numbers]
        if beside:
            constants.append(f"{address:08X}  {entry['source']}  {' '.join(beside)}")
    for title, lines in (("only call themselves", loops), ("call other functions than the original", calls),
                         ("call the same functions in another order", orders),
                         ("have a constant beside the original's", constants)):
        print(f"{len(lines)} functions {title}")
        print("".join(f"    {line}\n" for line in lines), end="")
    sys.exit(1 if loops else 0)


if __name__ == "__main__":
    main()
