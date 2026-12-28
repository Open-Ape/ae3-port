"""The command find: functions, variables and files of the game by a part of their name, an address or a number, and where each one is in the three versions.

Names, types and addresses come from the facts of the kit. With a disc of the maker it also looks into the game's program there: what a number is, and the
texts and numbers that nobody has given a name yet. The developers of the game had tables with a name for each number, and those names are still in the program.
"""
import bisect
import math
import re
import struct

from gamebuild import agree, report
from gamebuild.symbols import END_OF_CODE

from .disc import Disc
from .kit import RELEASES, Trouble, listed

SOURCE = "https://github.com/Open-Ape/ae3-decomp/blob/{commit}/{path}"
MOST = 20  # lines of each kind, without --all
ADDRESS = re.compile(r"^(?:0x|func_|D_|jtbl_|(?=\D*\d))([0-9A-Fa-f]{6,8})$")  # a digit has to be in it if nothing stands in front of it: "facade" is a word
DECIMAL = re.compile(r"^([-+]?(?:\d+[.,]\d*|[.,]\d+))[fF]?$")  # also 4,2 and 4.2f
LARGEST = struct.unpack("<f", b"\xff\xff\x7f\x7f")[0]  # that an f32 can be
LAST_MARK = "F9"
KINDS = {"f32": "f", "s32": "i", "u32": "I", "int": "i", "s16": "h", "u16": "H", "s8": "b", "u8": "B", "bool": "B", "char": "b"}  # for struct
NAMES = {"int": "s32", "bool": "u8", "char": "s8"}  # in values.json
EXACT = "a file with #define AE3_EXACT as its first line"
CALL = re.compile(r"(?m)^(\d+) ([0-9A-F]{8})\r?$")  # in the file of --coverage: the field in which a function ran first, and where it is in this version
MARK = re.compile(r"The player has marked this moment: number \d+, field (\d+)")  # in the log, when somebody presses F9
THE_DISC = re.compile(r"The disc: (S\w{3}_\d{3}\.\d\d)")


class Look:
    """A look for one word. .lines() is what the command prints."""

    def __init__(self, kit, word, discs, everything=False):
        """discs: {short name of a release: image}, as far as the maker has them"""
        self.kit, self.word, self.discs, self.most = kit, word.strip(), discs, 10 ** 9 if everything else MOST
        self.parts = [part.lower().replace("_", "") for part in self.word.split()]
        self.games = {release.short: kit.game(release) for release in RELEASES}
        self.american = self.games["us"]
        self.programs = {}

    def lines(self):
        if match := ADDRESS.match(self.word):
            return self.at(int(match[1], 16))
        if match := DECIMAL.match(self.word):
            return self.numbers(float(match[1].replace(",", ".")))
        functions, variables, (files, available), texts = self.functions(), self.variables(), self.files(), self.texts()
        if not (functions or variables or files or texts):
            near = agree.close_to(self.word, set(self.names()))
            more = (f'Did you mean {listed(near, "or")}?' if near else
                    "A shorter part of a word can find more: the makers of the game liked short names, as swm for swimming.")
            raise Trouble(f'Nothing in the game has "{self.word}" in its name. {more}')
        exact = [key for rank, _, key in functions if rank == 0]
        if len(exact) == 1:
            return self.function(exact[0])
        exact = [name for rank, name in variables if rank == 0]
        if exact:
            return self.variable(exact[0])
        if len(functions) == 1 and not (variables or files or texts):
            return self.function(functions[0][-1])
        if len(variables) == 1 and not (functions or files or texts):
            return self.variable(variables[0][1])
        lines = []
        for title, found in (("Functions", [self.short_function(key) for *_, key in functions]),
                             ("Variables", [self.short_variable(name) for _, name in variables]),
                             ("Files, as a mod names them", files), (self.of_which_disc("Texts in the program"), texts)):
            if found:
                lines += ["", f"{title}:", *("  " + line for line in found[:self.most])]
                if len(found) > self.most:
                    lines.append(f"  and {len(found) - self.most} more. A longer word gives fewer of them, --all shows all.")
        if functions or variables or texts:
            lines += ["", f"More about one of them: python modkit find <its {'name' if functions or variables else 'address'}>"]
        if files:
            disc = next(short for short in (*self.discs, *self.games) if short in available)
            lines += ["", f"To look into a file: python modkit unpack {disc} --only <a part of its path>"]
        return lines[1:]

    # --- by name ----------------------------------------------------------------------------------------------------

    def names(self):
        for game in self.games.values():
            yield from (entry["name"] for entry in game.known["functions"].values())
            yield from game.known["variables"]

    def rank(self, name):
        """0: this is the name, 1: it begins like this, 2: every word is in it, None: none of that. Capitals and underlines do not matter."""
        name, whole = name.lower().replace("_", ""), "".join(self.parts)
        return 0 if name == whole else 1 if name.startswith(whole) else 2 if all(part in name for part in self.parts) else None

    def functions(self):
        """[(rank, name, key)] of the functions, each with the first version that has it."""
        found = {}
        for game in self.games.values():
            for key, entry in game.known["functions"].items():
                if key in found:
                    continue
                file = entry["source"].rsplit("/", 1)[-1].rsplit(".", 1)[0]
                name = entry["name"] if not entry["name"].startswith("_Z") else entry.get("readable", "").split("(")[0]
                rank = self.rank(name)
                rank = rank if rank is not None else 3 if self.rank(entry.get("readable", "")) is not None else 4 if self.rank(file) is not None else None
                if rank is not None:
                    found[key] = rank, name, key
        return sorted(found.values())

    def variables(self):
        found = {}
        for game in self.games.values():
            for name in game.known["variables"]:
                if name not in found and (rank := self.rank(name)) is not None:
                    found[name] = rank
        return sorted((rank, name) for name, rank in found.items())

    def files(self):
        """The files with every word in their path."""
        words = [re.sub(r"^files(?:\.\w\w)?/", "", word) for word in self.word.lower().replace("\\", "/").split()]  # as they stand in a mod
        result, available = [], set()
        for path, places in self.kit.files.items():
            if all(word in path.lower() for word in words):
                languages = " ".join(places).split()
                matches = [r for r in RELEASES if r.short in languages or r.short == "eu" and not {"us", "jp"} >= set(languages)]
                available.update(r.short for r in matches)
                discs = [r.word for r in matches]
                result.append(f"{'files/' + path.removesuffix('.sz'):60} " + ("on all three discs" if len(discs) == 3 else f"on the {listed(discs)} disc"))
        return result, available

    # --- one of them ------------------------------------------------------------------------------------------------

    def entry(self, key):
        """(short name of the first version that has the function, what is known about it)"""
        for short, game in self.games.items():
            if key in game.known["functions"]:
                return short, {**game.known["functions"][key], "key": key}
        return None, None

    def short_function(self, key):
        _, entry = self.entry(key)
        return f"{agree.name_for_mods(entry):40} {entry.get('readable') or agree.declaration(entry)}"

    def function(self, key):
        """Everything about one function: how it is called, where it is, and what a mod has to write to change it."""
        short, entry = self.entry(key)
        name, declared = agree.name_for_mods(entry), agree.declaration(entry)
        lines = [f"{name}, a function" + (f": {entry['readable']}" if "readable" in entry else ""), "    " + declared]
        for other, game in self.games.items():  # does another version call it in another way?
            theirs = game.known["functions"].get(key)
            if theirs and report.interface(theirs["signature"]) != report.interface(entry["signature"]):
                lines.append(f"    In the {word_of(other)} version: {agree.declaration({**theirs, 'key': key})}")
        lines += [self.where({other: game.known["functions"][key]["here"] for other, game in self.games.items() if key in game.known["functions"]}),
                  "    " + SOURCE.format(commit=self.games[short].known["commit"], path=entry["source"])]
        american = int(key, 16) if re.fullmatch("[0-9A-F]{8}", key) else None
        if american in agree.closed(self.kit.folder / "closed.txt"):
            return [*lines, "    It is closed: a mod can call it, but neither go around it nor replace it, because the port does its work itself."]
        european = "eu" in self.games and american in agree.closed(self.kit.folder / "closed.txt", "eu")
        if european:
            lines.append("    On the European disc the port does its work. A mod can call it there but cannot change it.")
        out = report.interface(entry["signature"])[1]
        arguments = agree.parts(entry)
        why = agree.beyond_the_usual(arguments, entry, out) or ("leaves something behind that some of its callers use" if entry.get("left") else None)
        if why or american is None:
            lines.append(f"    A mod can only use it in {EXACT}: it {why or 'is not in the American version'}.")
        if forms := entry.get("other_forms"):
            lines.append(f"    It makes or removes an object, and the game has it a second time as {listed([f'func_{form}' for form in forms])}. "
                         "Whoever changes one changes both.")
        if "..." in declared:
            return [*lines, "    A mod can call it, but not go around it, because nobody can hand such arguments on."]
        by_address = [i for i, (kind, _) in enumerate(arguments, 1) if kind.lower() == "r"]
        for i in by_address:
            lines.append(f"    Argument {i} is the address of a structure. Before changing it, make a copy and pass the address of the copy.")
        header = None if by_address else self.kit.header_for(entry)
        lines += ["", "To go around it" + (", in a .cpp file, because the header file is C++:" if self.kit.is_only_cpp(header) else ":"), ""]
        if header:
            lines += [f'    #include "{header}"', ""]
        macro = "AE3_WRAP" if all(key in game.known["functions"] for game in self.games.values()) or american is None else "AE3_WRAP_IF_THERE"
        written = hook(entry, macro, bool(header))
        if european:
            written = ["#ifndef VERSION_SCES_53642", *written, "#endif"]
        if american is None:  # without that the others would look for it, too
            written = [f"#ifdef {agree.VERSIONS[self.games[short].known['version']][2]}", *written, "#endif"]
        return [*lines, *("    " + line for line in written)]

    def short_variable(self, name):
        game = next(game for game in self.games.values() if name in game.known["variables"])
        return f"{name:40} {game.known['variables'][name]['type']}"

    def variable(self, name):
        entries = {short: game.known["variables"][name] for short, game in self.games.items() if name in game.known["variables"]}
        short, entry = next(iter(entries.items()))
        type_ = entry["type"].removeprefix("const ")
        american = self.games[short].american(name)
        lines = [f"{name}, a variable of the type {entry['type']}", self.where({other: its["here"] for other, its in entries.items() if its["here"]})]
        return [*lines, *(self.value(american, type_) if american is not None else [])]

    def where(self, places):
        """places: {short name: address as text}"""
        missing = [release.word for release in RELEASES if release.short not in places]
        text = ", ".join(f"{word_of(short)} {address}" for short, address in places.items())
        return f"    {text}" + (f". Not in the {listed(missing)} version" if missing else "")

    # --- by address and by number -----------------------------------------------------------------------------------

    def at(self, address):
        """What is at this address of the American version, or, if that says nothing, of another one."""
        key, (first, last) = f"{address:08X}", agree.MEMORY[0]
        if not first <= address < last:
            raise Trouble(f"Nothing of the game lies at {key}: its program and its variables are between {first:08X} and {last:08X}.")
        if key in self.american.known["functions"]:
            return self.function(key)
        for short, game in self.games.items():
            if short != "us" and address in game.functions:
                return [f"In the American version there is no function at {key}. In the {word_of(short)} one it is this:", "",
                        *self.function(game.functions[address]["key"])]
        if address < END_OF_CODE:
            before = max((there for there in self.american.functions if there < address), default=None)
            if before is None:
                raise Trouble(f"There is nothing of the game at {key}.")
            return [f"{key} lies inside of this function:", "", *self.function(f"{before:08X}")]
        places = {short: f"{here:08X}" for short, game in self.games.items() if (here := game.version.here(address)) is not None}
        name = self.beside(address)
        if name == f"D_{key}" or "+" not in name:
            return self.variable(name)
        label = self.label(address)
        return [f"{key}, {name}" + (f', the game calls it "{label}"' if label else ""), self.where(places), *self.value(address, decimals=bool(label))]

    def beside(self, address):
        """The variable at an American address, or the one in front of it, "D_00697658 + 0x118"."""
        if not hasattr(self, "sorted"):
            self.sorted = sorted((there, name) for name in self.american.known["variables"] if (there := self.american.address(name)) is not None)
        i = bisect.bisect_right(self.sorted, (address, "\x7f")) - 1
        if i < 0:
            return f"D_{address:08X}"
        there, name = self.sorted[i]
        return name if there == address else f"{name} + 0x{address - there:X}"

    def value(self, address, type_=None, decimals=False):
        """What stands there on the discs of the maker, and how values.json names it. decimals: it stands in a table of decimal numbers, so a 0 is one, too"""
        if names := self.users(address):
            return [f"    It is a number inside of a calculation: {listed(names)} {'has its' if len(names) == 1 else 'have their'} own copy of it, "
                    "and a change here does nothing.",
                    f"    Go around {'that function' if len(names) == 1 else 'these functions'} instead."]
        found, texts, kind = {}, {}, KINDS.get(type_)
        for short in self.discs:
            here = self.games[short].version.here(address)
            data = self.program(short).read(here, 4) if here is not None else None
            if data is None:
                continue
            if text := "" if KINDS.get(type_) else self.no_number(short, here, data):
                texts[short] = text
                continue
            kind = kind or ("f" if looks_like_a_decimal(data) or decimals and data == b"\0" * 4 else "i")
            found[short] = struct.unpack_from("<" + kind, data)[0]
        if not found and not texts:
            return ["    It has no value when the game starts, or the kit does not know a disc of yours."]
        shown = texts or {short: decimal(value) if kind == "f" else str(value) for short, value in found.items()}
        first, same = next(iter(shown.values())), len(set(shown.values())) == 1
        lines = ["    On your disc: " + (first if same else ", ".join(f"{word_of(short)} {value}" for short, value in shown.items()))]
        if texts:  # values.json is for numbers
            return lines
        name = NAMES.get(type_, type_) if KINDS.get(type_) else "f32" if kind == "f" else "s32"
        was = first if same else "{ " + ", ".join(f'"{short}": {value}' for short, value in shown.items()) + " }"
        return [*lines, f'    In values.json: {{ "at": "{address:08X}", "kind": "{name}", "was": {was}, "is": {first} }}']

    def no_number(self, short, here, data):
        """What stands at a place of this version that holds a text or an address. Empty if it is more likely a number. data: the four bytes there"""
        program, functions, there = self.program(short), self.games[short].functions, struct.unpack("<I", data)[0]
        if len(text := program.text(here)) > 3:  # an address can look like three signs
            return f'"{text}"'
        if there in functions:
            return f"the address of the function {agree.name_for_mods(functions[there])}"
        if program.read(there, 4) is None:
            return ""
        if len(text := program.text(there)) > 3:
            return f'the address of "{text}"'
        american = self.american_place(short, there)
        return f"the address of {self.beside(american)}" if american is not None else "an address"

    def users(self, address):
        """The functions that have the number at this American address in a calculation of their own."""
        known = self.american.known
        return [agree.name_for_mods({**known["functions"][key], "key": key}) for key in known["numbers"].get(f"{address:08X}", ()) if key in known["functions"]]

    def program(self, short):
        if short not in self.programs:
            with Disc(self.discs[short]) as disc:
                self.programs[short] = disc.program()
        return self.programs[short]

    def one_disc(self):
        """The first disc that is there: (short name, its program), or None."""
        short = next((release.short for release in RELEASES if release.short in self.discs), None)
        return (short, self.program(short)) if short else None

    def of_which_disc(self, text):
        return f"{text} of your {word_of(next(r.short for r in RELEASES if r.short in self.discs))} disc" if self.discs else text

    def american_place(self, short, here):
        """The American address of a place in the data of another version, or None."""
        version = self.games[short].version
        if version.is_base:
            return here
        if not hasattr(version, "back"):
            version.back = {there: american for american, there in version.moved.items()}
        candidates = [version.back.get(here), *(here - distance for _, distance in version.ranges["data"] if distance is not None)]
        return next((a for a in candidates if a is not None and version.here(a) == here), None)

    def texts(self):
        """Texts in the program with the word in them, and what stands beside the places that name them: mostly numbers that belong to it."""
        one, others = self.one_disc(), self.word.lower().split()
        longest = max(others, key=len, default="")
        if not one or len(longest) < 3:
            return []
        short, program = one
        result, seen, word = [], set(), longest.encode("latin1", "replace")
        low = program.data.lower()
        for first, place, length in program.parts:
            at = low.find(word, place, place + length)
            while at >= 0:
                begin, end = program.data.rfind(b"\0", place, at) + 1, program.data.find(b"\0", at, place + length)
                address, at = first + begin - place, low.find(word, max(end, at + 1), place + length)
                text = program.text(address)
                if address in seen or not text or not all(other in text.lower() for other in others):
                    continue
                seen.add(address)
                for there in program.places(struct.pack("<I", address), 4):
                    if numbers := self.numbers_behind(short, program, there + 4):
                        result.append(f'"{text}" with {numbers}')
        return result

    def label(self, address):
        """The text that stands in front of a number in one of the game's tables: "jp1.power.Y" for 00697770. Empty if there is none."""
        one = self.one_disc()
        here = self.games[one[0]].version.here(address) if one else None
        for there in range(here - 4, here - 24, -4) if here is not None else ():
            data = one[1].read(there, 4)
            if data is None:
                break
            if text := one[1].text(struct.unpack("<I", data)[0]):
                return text
            if data != b"\0" * 4 and not looks_like_a_decimal(data):
                break
        return ""

    def numbers_behind(self, short, program, here):
        """The decimal numbers that follow in a table, as "00697770 = 131.868", or nothing if these are none."""
        found = []
        for there in range(here, here + 24, 4):
            data = program.read(there, 4)
            if data is None or not (data == b"\0" * 4 or looks_like_a_decimal(data)):
                break
            american = self.american_place(short, there)
            if american is not None:
                found.append((american, struct.unpack("<f", data)[0]))
        while found and not found[-1][1]:  # zeros behind it belong to something else
            found.pop()
        return ", ".join(f"{address:08X} = {decimal(value)}" for address, value in found) if sum(bool(value) for _, value in found) > 1 else ""

    def numbers(self, value):
        """Where this number stands in the data of the program."""
        if abs(value) > LARGEST:
            raise Trouble("No number of the game can be as large as that.")
        one = self.one_disc()
        if not one:
            raise Trouble('To look for a number the kit needs the image of your disc. Name it once: --disc "D:\\Games\\my disc.iso"')
        short, program = one
        free, inside = [], []
        for here in program.places(struct.pack("<f", value), 4):
            address = self.american_place(short, here)
            if address is None or address < END_OF_CODE:
                continue
            (inside if f"{address:08X}" in self.american.known["numbers"] else free).append(address)

        def what(address):
            label = self.label(address)
            return f'"{label}"' if label else self.beside(address)
        if not free and not inside:
            raise Trouble(f"{decimal(value)} stands nowhere in the program of your {word_of(short)} disc.")
        lines = []
        for title, places, words in ((f"{self.of_which_disc('In the program')}, {decimal(value)} stands at:", free, what),
                                     ("It is part of a calculation at these places. Only program code can change that:", inside,
                                      lambda address: f"in {listed(self.users(address))}")):
            if places:
                lines += ["", title, *(f"  {address:08X}  {words(address)}" for address in places[:self.most])]
                if len(places) > self.most:
                    lines.append(f"  and at {len(places) - self.most} more places. --all shows all.")
        return [*lines[1:], *(["", "More about one of them: python modkit find <its address>"] if free else [])]


def first_calls(kit, calls, log, since, everything):
    """The functions that ran for the first time in the last start with `try --calls`, since the last mark in its log or since a field.
    calls, log: its files."""
    try:
        calls, log = (path.read_text(encoding="utf-8", errors="replace") for path in (calls, log))
    except OSError:
        raise Trouble("There is no such start yet: python modkit try <your mod> --calls") from None
    if since.isdecimal():
        since, where = int(since), f"Since field {since}"
    elif since.upper() != LAST_MARK:
        raise Trouble(f'"{since}" is no field. A field is a number, as the log of the port has it: python modkit find --calls 1200')
    elif marks := MARK.findall(log):
        since, where = int(marks[-1]), f"Since your last mark, at field {marks[-1]},"
    else:
        raise Trouble("Nobody has pressed F9 in that start. Press it right before something happens for the first time.")
    look = Look(kit, "", {}, everything)
    version = THE_DISC.search(log)
    release = next((release for release in RELEASES if version and release.name == version[1]), RELEASES[0])
    functions = look.games[release.short].functions
    found = [(int(field), functions[int(address, 16)]["key"]) for field, address in CALL.findall(calls)
             if int(field) >= since and int(address, 16) in functions]
    if not found:
        raise Trouble(f"{where} no function ran that had not run before in that start.")
    lines = [f"{where} these ran for the first time:", *(f"  {field:7} {look.short_function(key)}" for field, key in found[:look.most])]
    if len(found) > look.most:
        lines.append(f"  and {len(found) - look.most} more. --all shows all.")
    return [*lines, "", "More about one of them: python modkit find <its name>"]


def word_of(short):
    return next(release.word for release in RELEASES if release.short == short)


def looks_like_a_decimal(data):
    """Four bytes that are more likely an f32 than a whole number or an address."""
    value = struct.unpack("<f", data)[0]
    return math.isfinite(value) and 1e-5 < abs(value) < 1e7


def decimal(value):
    """An f32 with as few digits as give the same one again, as docs/mods/FORMATS.md has it."""
    data = struct.pack("<f", value)
    text = next(text for digits in range(1, 10) if struct.pack("<f", float(text := f"{value:.{digits}g}")) == data)
    return text if "e" not in text else f"{float(text):.12f}".rstrip("0").rstrip(".") if abs(value) < 1 else f"{float(text):.0f}"


def hook(entry, macro, with_header):
    """The lines of a function that goes around this one and changes nothing yet. with_header: they stand below the header file that declares it."""
    name = agree.name_for_mods(entry)
    result, parameters = agree.pieces(entry, with_header)
    call = f"AE3_NEXT({name})({', '.join(name for _, name in parameters)});"
    return [f"{macro}({agree.head(agree.declaration(entry, None, with_header))})", "{", f"    {call if result == 'void' else 'return ' + call}", "}"]
