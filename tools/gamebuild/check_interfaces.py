"""Compares how the image's functions are called with what the original's machine code reads, returns and writes. A check for developers: it
reads the player's executable, which is private, and is no part of the build.

    python -m gamebuild.check_interfaces --program <SCUS_975.01> --image <folder of a build> [--ir <cache of the build>]

A source can match the original's machine code byte by byte and still say something wrong about its interface: on the PS2 only the
registers count. The image is made from what the sources say. So this looks at the machine code alone, follows every register through all
calls, and lists where the two disagree:

    argument    the function reads a register that it does not declare, and no caller could know
    result      a caller reads a result that the function does not declare
    leftover    a function that declares no result ends with a number of its own in v0 or f0 that it looks at nowhere: the old compiler
                would have removed it, unless it is the result
    variable    a variable is smaller than what a called function writes into it (only with --ir)
    beside      a called function reads further than the variable reaches (only with --ir). In the original another variable of the caller
                lies there, which nobody of the caller reads itself: a compiler of today drops it, and the called function gets something else

Each line has to be corrected in the decompilation, or to stand in known-interfaces.txt with the reason why it does no harm. The
command ends with 1 if there is a line that does not. Needs rabbitizer (pip install rabbitizer).
"""
import argparse
import collections
import json
import multiprocessing
import pathlib
import re
import sys
import zlib

from . import convention, data, ir, r5900, signatures, versions
from .r5900 import CHANGED_BY_CALLS, HIGH, both, flt, spelled
from .symbols import Symbols

KNOWN = pathlib.Path(__file__).parent / "known-interfaces.txt"
RESULTS = {"v0": both(2) & 0xFFFFFFFF, "f0": flt(0), "v0:high": 1 << 2 + HIGH, "v1": 1 << 3}  # what is looked at
SIZED = ("memcpy", "memmove", "memset")  # their third argument says how much they write
TEXTS = ("strlen", "strcpy", "strcat", "strcmp", "strncmp", "strncpy", "strncat", "strchr", "strrchr", "strstr", "strpbrk", "strspn", "strcspn",
         "strcasecmp", "strncasecmp", "strtok", "memchr", "memcmp", "atoi", "strtol", "strtoul", "strtod")  # stop at the end of a text, or are told where
FINDING = re.compile(r"^(argument|result|leftover|variable|beside|pointer) ([0-9A-F]{8}) (\S+)")


def load_known(version, path=KNOWN):
    """{(kind, address, place)} of the lines of the list, with the addresses of this version; the rest of a line is the reason. What the
    version does not have is left out."""
    found = [m.groups() for line in path.read_text(encoding="utf-8").splitlines() if (m := FINDING.match(line))]
    return {(kind, f"{here:08X}", place) for kind, address, place in found if (here := version.here(int(address, 16))) is not None}


class Image:
    """game.json: what the image declares."""

    def __init__(self, game):
        self.version = versions.Version.of_image(game)
        self.functions = {int(address, 16): entry for address, entry in game["functions"].items()}
        self.declared = {address: sum(r5900.register_set(place) for place in set(p.split(":")[0] for p in entry["in"]))
                         for address, entry in self.functions.items()}
        self.open = {address for address, entry in self.functions.items() if "..." in entry["in"]}
        self.starts = {*self.functions, *(int(name[2:], 16) for name in game["missing"] if re.fullmatch("f_[0-9A-F]{8}", name))}

    def name(self, address):
        entry = self.functions.get(address)
        return f"{address:08X} {entry['name']}" if entry else f"{address:08X}"


class Check:
    """The three checks that need only the machine code and game.json. .lines: [(kind, address, place, text)]"""

    def __init__(self, image, functions):
        self.image, self.functions, self.lines = image, functions, []
        self.need, self.result = r5900.needs(functions, {a: image.declared[a] for a in image.open if a in functions})
        self.callers = collections.defaultdict(set)
        for f in functions.values():
            for target in f.calls:
                self.callers[target].add(f.start)

    def add(self, kind, address, place, text):
        self.lines.append((kind, f"{address:08X}", place, f"{self.image.name(address)[9:]}  {self.image.functions[address]['type']}: {text}"))

    def readers(self, f, block, step, bit):
        """Who reads this register first, from a step of a block on: "itself", or (called function, place)."""
        found, seen, todo = set(), set(), [(block, step)]
        while todo:
            b, i = todo.pop()
            if (b, i) in seen:
                continue
            seen.add((b, i))
            for kind, *rest in f.blocks[b][i:]:
                if kind == "run" and rest[0] & bit:
                    found.add("itself")
                    break
                if kind == "run" and rest[1] & bit or kind == "syscall" and bit & (both(2) | both(3)):
                    break
                if kind in ("call", "jump") and self.need.get(rest[0], 0) & bit:
                    found.add((rest[0], rest[1]))
                    break
                if kind in ("jump", "return") or kind in ("call", "pointer") and bit & CHANGED_BY_CALLS:
                    break
            else:
                todo += [(n, 0) for n in f.next[b]]
        return found

    def arguments(self):
        for start, f in self.functions.items():
            lacks = self.need[start] & ~self.image.declared.get(start, -1)
            for r in range(96):
                if not lacks >> r & 1:
                    continue
                roots = []
                for reader in sorted(self.readers(f, 0, 0, 1 << r), key=str):
                    if reader == "itself":
                        roots.append("reads it itself")
                    elif self.image.declared.get(reader[0], -1) >> r & 1 or reader[0] in self.image.open:
                        roots.append(f"hands it to {self.image.name(reader[0])}")
                if roots:  # otherwise the mistake is in the called function, which has a line of its own
                    self.add("argument", start, spelled(1 << r)[0], "; ".join(roots))

    def results(self):
        for start in self.functions:
            entry = self.image.functions.get(start)
            if entry is None:
                continue
            declared = {"v0": ("v0",), "v0:128": ("v0", "v0:high"), "f0": ("f0",)}.get(entry["out"].replace("v0:64", "v0"), (entry["out"],))
            for place, bit in RESULTS.items():
                if not self.result[start] & bit or place in declared:
                    continue
                found = []
                for caller in sorted(self.callers[start]):
                    f = self.functions[caller]
                    for b, steps in enumerate(f.blocks):
                        found += [f"{self.image.name(caller)} at {step[2]:08X}" for i, step in enumerate(steps)
                                  if step[:2] == ("call", start) and "itself" in self.readers(f, b, i + 1, bit)]
                if found:
                    self.add("result", start, place, f"declares {entry['out'] or 'nothing'}; read by {', '.join(found[:3])}")

    def leftovers(self):
        for start, f in self.functions.items():
            entry = self.image.functions.get(start)
            for place in ("v0", "f0") if entry and entry["out"] in ("", "left") else ():
                ends = self.at_the_end(f, RESULTS[place])
                if "own" in ends:
                    ways = "on every way" if ends <= {"own", "used"} else "on some ways"
                    self.add("leftover", start, place, f"ends with a number of its own {ways} that it looks at nowhere")

    @staticmethod
    def at_the_end(f, bit):
        """What a register holds where the function returns: "entry" what was there before, "call" the result of a call, "own" what the
        function has put there and looks at on no way through it, "used" the same but it is looked at somewhere."""
        states, todo, ends, read = {0: {"entry"}}, [0], set(), set()
        while todo:
            b = todo.pop()
            now = set(states[b])
            for i, step in enumerate(f.blocks[b]):
                if step[0] == "run":
                    if step[1] & bit:
                        read |= now
                    if step[2] & bit:
                        now = {(b, i)}  # the place says which number it is
                        read |= set() if step[3] & bit else now
                elif step[0] in ("call", "pointer", "syscall"):
                    now = {"call"}
                else:
                    ends |= now if step[0] == "return" else {"jump"}
            for n in f.next[b]:
                if n not in states or not now <= states[n]:
                    states[n] = states.get(n, set()) | now
                    todo.append(n)
        return {end if isinstance(end, str) else "used" if end in read else "own" for end in ends}


# --- variables that are too small -----------------------------------------------------------------------------------

STORED = re.compile(r"^  store (?:volatile )?ptr (%[\w.]+), ptr (%[\w.]+), align \d+$")
LOADED = re.compile(r"^  (%[\w.]+) = load ptr, ptr (%[\w.]+), align \d+$")
ALLOCA = re.compile(r"^  (%[\w.]+) = alloca (.+), align \d+$")
PLACE = re.compile(r"^  (%[\w.]+) = getelementptr (?:inbounds |nuw |nusw )*(.+)$")


def pointers(function, types):
    """{value: (what, distance)} for the pointers of a function into one of its variables ("%5") or to what an argument leads to (0, 1, ...),
    and {variable: (size, type)}."""
    found = {p.value: (i, 0) for i, p in enumerate(function.parameters)}
    rooms, stores = {}, collections.defaultdict(list)
    for line in function.body:
        if match := ALLOCA.match(line):
            kind, count = ir.take_type(match[2])
            if not count:  # otherwise as many as a number says
                rooms[match[1]] = types.shape(kind).size, kind
                found[match[1]] = match[1], 0
        elif match := STORED.match(line):
            stores[match[2]].append(match[1])
    for line in function.body:
        if match := LOADED.match(line):
            known = stores.get(match[2], ())
            if rooms.get(match[2], (0, ""))[1] == "ptr" and len(known) == 1 and known[0] in found:
                found[match[1]] = found[known[0]]
        elif match := PLACE.match(line):
            base = ir.split_list(match[2])[1].split(" ")[-1]
            if base in found and found[base][1] is not None:
                try:
                    distance = data.pointer(f"getelementptr ({match[2].replace(base, 'null')})", types)[1]
                    found[match[1]] = found[base][0], found[base][1] + distance
                except (ValueError, KeyError, IndexError):
                    pass  # a distance that the program calculates
    return found, rooms


def of_module(task):
    """The pointers to variables that the functions of one source hand to others: (source, {function: (visible only here?, places of its
    parameters, [(called function, place, what, distance, room)])})."""
    source, path, old = task
    module = ir.parse(zlib.decompress(pathlib.Path(path).read_bytes()).decode("utf-8"))
    types, found = convention.Types(module), {}
    for f in module.functions:
        if f.body is None:
            continue
        known, rooms = pointers(f, types)
        passed = []
        for line in f.body:
            call = ir.Call.parse(line) if "call " in line or "invoke " in line else None
            if call is None or call.callee[0] != "@" or not signatures.is_game_call(call):
                continue
            values = [(signatures.kinds_of(a, types, old)[0], a) for a in call.arguments]
            values = [(letter, a) for letter, a in values if letter]
            for place, (_, a) in zip(convention.places([letter for letter, _ in values]), values):
                if a.value in known and a.type == "ptr" and known[a.value][1] is not None and "byval(" not in a.attributes:
                    what, distance = known[a.value]
                    if what in rooms or isinstance(what, int):
                        passed.append((ir.unquote(call.callee), str(place), what, distance, rooms.get(what)))
        letters = [signatures.kinds_of(p, types, old)[0] for p in f.parameters]
        places = iter(convention.places([letter for letter in letters if letter]))
        inside = any(word in f.prefix.split() for word in ("internal", "linkonce_odr", "linkonce", "weak_odr", "weak"))
        found[f.name] = inside, [str(next(places)) if letter else None for letter in letters], passed
    return source, found


def variables(image_folder, ir_folder, extents, jobs, version=versions.Version()):
    """Yields (kind, address or name of the function, called function, place, text). extents: {"writes" and "reads": r5900.extents()}."""
    build = json.loads(zlib.decompress((image_folder / "data" / "modules.json.z").read_bytes()))
    names, spelled_out = {name: int(address, 16) for name, address in build["names"].items()}, Symbols({}, {}, version)
    absent = set(build["absent"])  # the IR of a source also has the functions that this version of the game lacks; the image has none of them

    def address_of(name):
        return names[name] if name in names else spelled_out.address(name)

    tasks = [(source, str(ir_folder / "ir" / key[:2] / f"{key}.ll.z"), old) for source, (key, old) in build["sources"].items()]
    checked = 0
    with multiprocessing.Pool(jobs) as pool:
        for source, functions in pool.imap(of_module, tasks, chunksize=50):

            def reached(does, called, place, above=()):
                """How far the called function writes or reads behind this argument; through functions that only exist in this source too."""
                address = address_of(called)
                if address is not None:
                    row = {f"a{i}" if i < 4 else f"t{i - 4}": size for i, size in extents[does].get(address, {}).items()}
                    return row.get(place, 0)
                if called not in functions or called in above:
                    return 0
                _, places, passed = functions[called]
                return max((size + distance for callee, to, what, distance, _ in passed if isinstance(what, int) and places[what] == place
                            and (size := reached(does, callee, to, (*above, called)))), default=0)

            for name, (_, _, passed) in functions.items():
                for called, place, what, distance, room in passed if name not in absent else ():
                    if room is None or called in SIZED:
                        continue
                    checked += 1
                    for does, kind in (("writes", "variable"), ("reads", "beside")):
                        size = reached(does, called, place)
                        if size > room[0] - distance:
                            yield kind, address_of(name), name, called, place, f"{source}: {room[1]} has {room[0] - distance} bytes, {called} {does} {size}"
    yield None, None, None, None, None, checked


def main():
    parser = argparse.ArgumentParser(prog="gamebuild.check_interfaces", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--program", required=True, type=pathlib.Path)
    parser.add_argument("--image", required=True, type=pathlib.Path)
    parser.add_argument("--ir", type=pathlib.Path)
    parser.add_argument("--known", type=pathlib.Path, default=KNOWN)
    parser.add_argument("--jobs", type=int, default=6)
    o = parser.parse_args()
    image = Image(json.loads((o.image / "game.json").read_text(encoding="utf-8")))
    program = r5900.Executable(o.program.read_bytes())
    address, size, _ = program.sections[".text"]
    starts = [*sorted(a for a in image.starts if address <= a < address + size), address + size]
    check = Check(image, r5900.functions(program, starts))
    check.arguments()
    check.results()
    check.leftovers()
    lines = check.lines
    print(f"{len(check.functions)} functions, {sum(bool(x) for x in check.need.values())} with arguments, "
          f"{sum(bool(x) for x in check.result.values())} whose result somebody reads")
    if o.ir:
        known = {entry["name"]: a for a, entry in image.functions.items()}
        extents = {"writes": r5900.extents(program, starts, [known[name] for name in SIZED if name in known]),
                   "reads": r5900.extents(program, starts, [known[name] for name in SIZED[:2] if name in known], reads=True,
                                            without={known[name] for name in TEXTS if name in known})}
        for kind, at, name, called, place, text in variables(o.image, o.ir, extents, o.jobs, image.version):
            if name is None:
                print(f"{text} pointers to variables handed to another function")
            else:
                lines.append((kind, f"{at:08X}" if at is not None else name, place, text))
    accepted = load_known(image.version, o.known)
    new = [line for line in lines if line[:3] not in accepted]
    gone = {k for k in accepted if k[0] != "pointer" and (o.ir or k[0] not in ("variable", "beside"))} - {line[:3] for line in lines}
    for kind, count in sorted(collections.Counter(line[0] for line in lines).items()):
        print(f"{kind}: {count}, {sum(line[0] == kind for line in new)} of them new")
    print("".join(f"{kind} {address} {place}  {text}\n" for kind, address, place, text in sorted(new)), end="")
    if gone:
        print("in known-interfaces.txt, but not there any more: " + ", ".join(" ".join(k) for k in sorted(gone)))
    sys.exit(1 if new else 0)


if __name__ == "__main__":
    main()
