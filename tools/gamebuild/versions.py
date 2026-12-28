"""The three releases of the game, and where the names of the decompilation lie in each of them.

The decompilation has one source tree for all three. What is not the same everywhere stands behind a switch in the source
(VERSION_SCES_53642, VERSION_SCPS_15096; nothing for the American version), and names such as func_00159B68 carry the
address of the American version. Two files of its config/ say where that is in another version:

    <version>.map.txt             "text 0x00122F58 +0x120": from this address on, everything lies so much further on. "none"
                                  marks a function that has no equal counterpart
    <version>.symbol_addrs.txt    single names: functions that differ, and data that the map puts in the wrong place

A name with a tag exists in one version only, and carries its address there: func_JP_001E80D0, D_PAL_006F7860.

The build for a version has all its addresses in that version (Symbols.address). What people write by hand stays in American
addresses and is moved with here(): the corrections in game/fixes/, and the addresses that the runtime knows (table()).
"""
import bisect
import pathlib
import re

BASE = "SCUS_975.01"
TAGS = {"SCES_536.42": "PAL", "SCPS_150.96": "JP"}
NAMES = (BASE, *TAGS)
GLOBAL_POINTER = 0x00734070  # what the start code (src/asm/crt0.S) puts into gp; no other code changes it
TAGGED_NAME = re.compile(r"^(?:func|D|jtbl)_(JP|PAL)_([0-9A-F]{8})(?:\s*\+\s*(0x[0-9A-Fa-f]+|\d+))?$")
ENTRY = re.compile(r"^\s*([A-Za-z_]\w*)\s*=\s*(0x[0-9A-Fa-f]+)\s*;(.*)$")
IN_TEXT = re.compile(r"(?<![0-9A-Za-z])((?:[fc]_)?)(00[1-9A-F][0-9A-F]{5})(?![0-9A-Za-z_])")
SWITCH = "VERSION_S"


class Version:
    """One release of the game."""

    def __init__(self, name=BASE, global_pointer=GLOBAL_POINTER, text=(), data=(), single=None):
        """text, data: [(first American address, distance or None), ...] in order; single: {name: address in this version}"""
        self.name, self.global_pointer, self.ranges = name, global_pointer, {"text": list(text), "data": list(data)}
        self.starts = {kind: [start for start, _ in ranges] for kind, ranges in self.ranges.items()}
        self.single, self.moved = dict(single or {}), {}

    @classmethod
    def load(cls, tree, name=BASE):
        if name not in NAMES:
            raise SystemExit(f"there is no version {name}: {', '.join(NAMES)}")
        if name == BASE:
            return cls()
        config = pathlib.Path(tree) / "config"
        gp, ranges, single = None, {"text": [], "data": []}, {}
        for line in (config / f"{name}.map.txt").read_text(encoding="utf-8").splitlines():
            parts = line.split("#")[0].split()
            if len(parts) == 2 and parts[0] == "gp":
                gp = int(parts[1], 16)
            elif len(parts) == 3 and parts[0] in ranges:
                ranges[parts[0]].append((int(parts[1], 16), None if parts[2] == "none" else int(parts[2], 16)))
        for line in (config / f"{name}.symbol_addrs.txt").read_text(encoding="utf-8").splitlines():
            match = ENTRY.match(line)
            if match:
                single[match[1]] = int(match[2], 16)
        return cls(name, gp, ranges["text"], ranges["data"], single)

    @classmethod
    def of_image(cls, game):
        """The version that an image was built for, from its game.json. One that does not say it is American."""
        if game.get("version", BASE) == BASE:
            return cls()
        places = game["places"]
        version = cls(game["version"], None, *([(int(start, 16), distance) for start, distance in places[kind]] for kind in ("text", "data")))
        version.moved = {int(base, 16): int(address, 16) for base, address in places["single"].items()}
        return version

    @property
    def is_base(self):
        return self.name == BASE

    @property
    def tag(self):
        return TAGS.get(self.name)

    @property
    def define(self):
        """The option that chooses the branches of this version in the sources."""
        return () if self.is_base else (f"-D{SWITCH[:-1]}{self.name.replace('.', '')}",)

    def place(self, american):
        """Where config/<version>.symbol_addrs.txt has put single names: american gives the American address of a name, or None. All names of
        such an address move together."""
        for name, address in self.single.items():
            base = american(name)
            if base is not None:
                self.moved.setdefault(base, address)

    def here(self, address):
        """The address in this version of an American address, or None if there is nothing like it."""
        if self.is_base:
            return address
        if address in self.moved:
            return self.moved[address]
        kind = "data" if self.starts["data"] and address >= self.starts["data"][0] else "text"
        i = max(bisect.bisect_right(self.starts[kind], address) - 1, 0)
        distance = self.ranges[kind][i][1] if self.starts[kind] else None
        return None if distance is None else address + distance

    def text_here(self, text):
        """A file of game/fixes/ with the addresses of this version: f_00410408, c_00421B68, and a lone 00410408 as in
        "//@ 00410408 _rix_000"."""
        def change(match):
            address = self.here(int(match[2], 16))
            if address is None:
                raise SystemExit(f"game/fixes/: {match[2]} is nowhere in {self.name}")
            return f"{match[1]}{address:08X}"
        return text if self.is_base else IN_TEXT.sub(change, text)

    def table(self):
        """The same knowledge as plain data, for game.json."""
        def distances(kind):
            return [[f"{start:08X}", distance] for start, distance in self.ranges[kind]]
        return {"text": distances("text"), "data": distances("data"),
                "single": {f"{base:08X}": f"{address:08X}" for base, address in sorted(self.moved.items())}}
