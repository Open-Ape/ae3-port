"""Where the data of the American version lies in the other two: game/data-places.json, the parts for data in the places of game.json.

config/<version>.map.txt of the decompilation has such parts too, made from the addresses in the code. Between two of these it can only guess, and some of them
begin at a constant that merely looks like an address, as 0x00640001. For the names in the sources that does no harm, because each of them has been checked.
But a mod names any address: with those parts, 7,610 of 93,594 words with contents led to another number in Europe, and 12,570 in Japan. With these it is 7 and
484. They are made anew from three sources, and only addresses come out:

    the contents      a row of words that is there exactly once in both versions. An address in it counts as any other address
    the pointers      in such rows: what they lead to in the one version is what they lead to in the other
    the code          the address fields of functions that are the same instruction for instruction

Everything lies in the same order in all versions, so the pairs that count are the heaviest set that goes up on both sides. Between two pairs with the same
distance everything has moved by it. Where the distance changes, the contents say up to where each of the two reaches, and for the rest nobody knows.

    python -m gamebuild.data_places <folder with the images of the three versions> <folder with SCUS_975.01, SCES_536.42 and SCPS_150.96>

It writes the file and says how well the contents fit with it, and how well with the places of the images. The programs come from your own discs.
"""
import bisect
import collections
import json
import pathlib
import struct
import sys

from . import versions

FILE = pathlib.Path(__file__).resolve().parents[2] / "game" / "data-places.json"
FIRST, CONTENTS, LAST = 0x00628260, 0x0072C600, 0x00772910  # of the American version: behind the last function; what the program file holds; all of its data
MEMORY = range(0x00100000, 0x02000000)
LUI, ORI, ADDS = 0x0F, 0x0D, (0x09, 0x19)  # addiu, daddiu
STORES = {0x1F, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x39, 0x3E, 0x3F}
LOADS = {0x1A, 0x1B, 0x1E, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x31, 0x36, 0x37}
BRANCHES = {1, 4, 5, 6, 7, 20, 21, 22, 23}


def of(version):
    """The parts for a version of the game, for game.json."""
    return json.loads(FILE.read_text(encoding="utf-8"))[version]


def program(path):
    """The memory as the program file fills it."""
    data, memory = pathlib.Path(path).read_bytes(), bytearray(MEMORY.stop)
    headers, count = struct.unpack_from("<I", data, 28)[0], struct.unpack_from("<H", data, 44)[0]
    for i in range(count):
        kind, offset, start, _, size = struct.unpack_from("<5I", data, headers + 32 * i)
        if kind == 1:
            memory[start:start + size] = data[offset:offset + size]
    return bytes(memory)


def word(memory, address):
    return struct.unpack_from("<I", memory, address)[0]


def words(memory, start, end):
    return struct.unpack(f"<{(end - start) // 4}I", memory[start:start + (end - start) // 4 * 4])


def global_pointer(memory):
    """What the start code puts into gp: lui a0, ...; addiu a0, a0, ...; and then move gp, a0."""
    move = next(a for a in range(MEMORY.start, FIRST, 4) if word(memory, a) == 0x0080E02D)
    high, low = (next(word(memory, a) & 0xFFFF for a in range(move - 4, MEMORY.start - 4, -4) if word(memory, a) >> 16 == start) for start in (0x3C04, 0x2484))
    return (high << 16) + low - (low & 0x8000) * 2


def from_code(american, other, functions, here):
    """{(American address, address in the other version): how often}"""
    def signed(value):
        return value - 0x10000 if value & 0x8000 else value
    result, pointers = collections.Counter(), (global_pointer(american), global_pointer(other))
    for i, function in enumerate(functions):
        there = here(function)
        if there is None:
            continue
        size = (functions[i + 1] if i + 1 < len(functions) else FIRST) - function
        found, holds = [], {}  # holds: which pair is in which register
        for x, y in zip(words(american, function, function + size), words(other, there, there + size)):
            code, base, target, one, two = x >> 26, x >> 21 & 31, x >> 16 & 31, x & 0xFFFF, y & 0xFFFF
            if code in (2, 3) and y >> 26 == code:
                continue
            if x >> 16 != y >> 16 or (code == 0 and x != y):
                break
            pair = None
            if code == LUI:
                pair = one << 16, two << 16
            elif base in holds and code == ORI:
                pair = holds[base][0] | one, holds[base][1] | two
            elif code in LOADS or code in STORES or code in ADDS:
                bases = pointers if base == 28 else holds.get(base)
                if bases:
                    pair = bases[0] + signed(one), bases[1] + signed(two)
                    found.append(pair)
            if pair is None and one != two:
                break
            if code == LUI or code == ORI or code in ADDS:
                holds[target] = pair
                if pair is None:
                    del holds[target]
            elif code == 0:
                holds.pop(x >> 11 & 31, None)
            elif code not in STORES and code not in BRANCHES:
                holds.pop(target, None)
        else:
            result.update(pair for pair in found if FIRST <= pair[0] < LAST)
    return result


def from_contents(american, other, start, end):
    """{American address: address in the other version}, for each word in a row that is there only once."""
    def rows(memory, first, last, length):
        all_words = [1 if w in MEMORY else w for w in words(memory, first, last)]
        found = {}
        for i in range(len(all_words) - length + 1):
            row = tuple(all_words[i:i + length])
            if len(set(row)) >= 3:
                found[row] = None if row in found else first + 4 * i
        return found
    result = {}
    for length in (16, 12, 8, 6):
        ours, theirs = rows(american, FIRST, CONTENTS, length), rows(other, start, end, length)
        for row, address in ours.items():
            if address and theirs.get(row):
                for k in range(0, 4 * length, 4):
                    result.setdefault(address + k, theirs[row] + k)
    return result


def chain(points):
    """The heaviest set of pairs that goes up in both versions, from {(American, other): weight}."""
    pairs = sorted(points)
    place = {there: i + 1 for i, there in enumerate(sorted({there for _, there in pairs}))}
    tree, total, before = [(0, -1)] * (len(place) + 1), [0] * len(pairs), [-1] * len(pairs)
    i = 0
    while i < len(pairs):
        same = range(i, next((k for k in range(i, len(pairs)) if pairs[k][0] != pairs[i][0]), len(pairs)))  # of these only one can count
        for k in same:
            at, best = place[pairs[k][1]] - 1, (0, -1)
            while at:
                best, at = max(best, tree[at]), at & (at - 1)
            total[k], before[k] = best[0] + points[pairs[k]], best[1]
        for k in same:
            at = place[pairs[k][1]]
            while at < len(tree):
                tree[at], at = max(tree[at], (total[k], k)), at + (at & -at)
        i = same.stop
    k, result = max(range(len(pairs)), key=total.__getitem__), []
    while k >= 0:
        result.append(pairs[k])
        k = before[k]
    return result[::-1]


def without_islands(pairs, contents):
    """One or two addresses in the middle of a stretch with another distance, known from the code alone: there a register held something else."""
    runs = []
    for pair in pairs:
        if runs and runs[-1][0] == pair[1] - pair[0]:
            runs[-1][1].append(pair)
        else:
            runs.append((pair[1] - pair[0], [pair]))
    i = 1
    while i < len(runs) - 1:
        if runs[i - 1][0] == runs[i + 1][0] and len(runs[i][1]) <= 2 and not any(contents.get(a) == b for a, b in runs[i][1]):
            runs[i - 1][1].extend(runs[i + 1][1])
            del runs[i:i + 2]
        else:
            i += 1
    return [pair for _, run in runs for pair in run]


def parts(american, other, pairs):
    """[[American address, distance from there on, or None], ...]"""
    def fits(address, distance):
        if address >= CONTENTS:
            return False
        ours, theirs = word(american, address), word(other, address + distance)
        return ours == theirs or (ours in MEMORY and theirs in MEMORY)
    result = [[pairs[0][0], pairs[0][1] - pairs[0][0]]]
    for (a, b), (c, d) in zip(pairs, pairs[1:]):
        if b - a == d - c:
            continue
        behind = first = (a & ~3) + 4
        second = c & ~3
        while first < second and fits(first, b - a):
            first += 4
        while second > behind and fits(second - 4, d - c):
            second -= 4
        if first != second:  # nothing fits in between, or both do: then nobody knows
            result.append([min(first, second), None])
        result.append([max(first, second), d - c])
    return [part for i, part in enumerate(result) if i == 0 or part[1] != result[i - 1][1]]


def lookup(found):
    starts = [start for start, _ in found]

    def here(address):
        distance = found[bisect.bisect_right(starts, address) - 1][1]
        return None if distance is None else address + distance
    return here


def judged(american, other, here):
    """How the words that are neither zero nor an address fit, as a sentence."""
    count = collections.Counter()
    for address in range(FIRST, CONTENTS, 4):
        ours, there = word(american, address), here(address)
        if ours and ours not in MEMORY:
            count["without a place" if there is None or there % 4 else "the same" if word(other, there) == ours else "another number"] += 1
    return ", ".join(f"{n:,} {what}" for what, n in sorted(count.items(), reverse=True))


def main():
    images, programs = map(pathlib.Path, sys.argv[1:])
    games = {name: json.loads((images / name / "game.json").read_text(encoding="utf-8")) for name in versions.NAMES}
    american = program(programs / versions.BASE)
    functions = sorted(int(address, 16) for address in games[versions.BASE]["functions"])
    result = {}
    for name in versions.TAGS:
        version, other = versions.Version.of_image(games[name]), program(programs / name)
        last = max(int(address, 16) for address in games[name]["functions"])
        contents = from_contents(american, other, last + 0x20 & ~3, CONTENTS + 0x10000)
        points = collections.Counter({pair: 3 * n for pair, n in from_code(american, other, functions, version.here).items()})
        for a, b in contents.items():
            points[a, b] += 1
            if FIRST <= word(american, a) < LAST and word(other, b) in MEMORY:
                points[word(american, a), word(other, b)] += 2
        # No data lies at the same address in two versions. What looks like that is a constant of the code, or letters.
        pairs = without_islands(chain({pair: n for pair, n in points.items() if pair[0] != pair[1]}), contents)
        found = parts(american, other, [(FIRST, FIRST + pairs[0][1] - pairs[0][0]), *pairs])
        result[name] = [[f"{start:08X}", distance] for start, distance in found]
        print(f"{name}: {len(found)} parts. With them, of the words with contents: {judged(american, other, lookup(found))}")
        print(f"             With the places of the image: {judged(american, other, version.here)}")
    FILE.write_text(json.dumps(result, separators=(",", ":")).replace("]],", "]],\n") + "\n", encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
