"""What a variable of the IR holds, as bytes and addresses, and a key for it.

Strings, tables and class tables that a source spells out exist in the game's data as well. data_map.py finds out where, and
passes.py takes them from there. Both have to recognise an item without its name: clang numbers strings as it likes, and the
decompilation gives its variables, functions and classes better names as it goes on. So a key is made of what an item holds:

    content(kind, value, types)     the bytes of a constant of the IR, with its pointers set apart
    Items(module, types, address)   all variables that a module defines, each with its key
"""
import hashlib
import re
import struct

from . import folding, ir

# Texts that the compiler makes of a name: they change with it, so they say nothing about an item.
OF_A_NAME = re.compile(r"^(_ZTS|__PRETTY_FUNCTION__|__FUNCTION__|__func__)")
ESCAPE = re.compile(rb"\\([0-9A-Fa-f]{2})")
GROUP = re.compile(r"^\s*(?:inbounds|nuw|nusw|inrange\([^)]*\))")
NOTHING = ("zeroinitializer", "null", "undef", "poison", "none")


class Content:
    """The bytes of an item. Where a pointer stands the bytes are 0, and pointers has (name, distance) for that place."""

    def __init__(self, size):
        self.data, self.pointers = bytearray(size), {}


def content(kind, value, types):
    """The Content of a constant with this type. Raises ValueError for what has no fixed content."""
    found = Content(types.shape(kind).size)
    fill(found, 0, kind, value, types)
    return found


def fill(found, at, kind, value, types):
    """Writes one constant to its place."""
    if value in NOTHING:
        return
    size = types.shape(kind).size
    if value[:2] == 'c"':
        text = ESCAPE.sub(lambda m: bytes([int(m[1], 16)]), value[2:-1].encode("latin-1"))
        found.data[at:at + size] = text
    elif kind == "ptr" or value.startswith(("ptrtoint (", "getelementptr")):
        found.pointers[at] = pointer(value, types)
    elif value[0] in "[{<":
        parts = [ir.take_type(part) for part in ir.split_list(value.strip("<>") [1:-1] if value[:2] == "<{" else value[1:-1])]
        for place, (part, text) in zip(offsets(kind, types, len(parts)), parts):
            fill(found, at + place, part, text.strip(), types)
    else:
        found.data[at:at + size] = number(kind, value, size)


def offsets(kind, types, count):
    """Where the parts of an array, a vector or a structure lie."""
    if kind[0] in "[<" and kind[1] != "{":
        size = types.shape(kind[1:-1].split(" x ", 1)[1]).size
        return [i * size for i in range(count)]
    text = types.definitions.get(kind, kind)
    places, position = [], 0
    for field in ir.split_list(text[text.index("{") + 1:text.rindex("}")]):
        shape = types.shape(field)
        if text[0] != "<":
            position = (position + shape.align - 1) // shape.align * shape.align
        places.append(position)
        position += shape.size
    return places


def number(kind, value, size):
    """The bytes of an integer or a float."""
    if kind[0] == "i":
        whole = {"true": 1, "false": 0}.get(value)
        return (int(value) if whole is None else whole).to_bytes(size + 8, "little", signed=True)[:size]
    if value.startswith(("f0x", "0x")):
        return int(value[value.index("x") + 1:], 16).to_bytes(size, "little")
    if value.startswith("-0.0"):
        return struct.pack("<f" if kind == "float" else "<d", -0.0)
    known = folding.read(value, kind)
    if known is None:
        raise ValueError(f"no number: {kind} {value}")
    return struct.pack("<f" if kind == "float" else "<d", float(known))


def pointer(value, types):
    """(name, distance) of an address: "@name", or an expression that adds something to one. (None, number) for a number."""
    value = value.removeprefix("ptr ").strip()
    if value in NOTHING:
        return None, 0
    if value[0] == "@":
        return ir.unquote(value), 0
    if value.startswith("inttoptr (i32 "):
        return None, int(value[14:].split(" ")[0]) & 0xFFFFFFFF
    if value.startswith("ptrtoint ("):
        return pointer(value[10:value.rindex(" to ")], types)
    if not value.startswith("getelementptr"):
        raise ValueError(f"no address: {value[:80]}")
    rest = value[13:]
    while match := GROUP.match(rest):
        rest = rest[match.end():]
    kind, base, *steps = ir.split_list(rest.strip()[1:-1])
    name, distance = pointer(base, types)
    for level, step in enumerate(steps):
        index = int(step.split(" ")[-1])
        if level == 0:
            distance += index * types.shape(kind).size
        elif kind[0] in "[<" and kind[1] != "{":
            kind = kind[1:-1].split(" x ", 1)[1]
            distance += index * types.shape(kind).size
        else:
            text = types.definitions.get(kind, kind)
            distance += offsets(kind, types, 0)[index]
            kind = ir.split_list(text[text.index("{") + 1:text.rindex("}")])[index]
    return name, distance


class Items:
    """The variables of a module that have a value, by name."""

    def __init__(self, module, types, address):
        """address: a function that gives the PS2 address of a name, or None."""
        self.address, self.types, self.marks, self.keys, self.loops = address, types, {}, {}, set()
        self.variables = {v.name: v for v in module.globals if v.value is not None and not v.name.startswith("llvm.")}
        self.contents = {}

    def content(self, name):
        """The Content of a variable, or None if it cannot be told."""
        if name not in self.contents:
            v = self.variables[name]
            try:
                self.contents[name] = content(v.type, v.value, self.types)
            except (ValueError, KeyError, IndexError):
                self.contents[name] = None
        return self.contents[name]

    def key(self, name):
        """What identifies an item in its module: a hash of what it holds. Of several that hold the same, each has its number and how
        many there are: "0123456789ab.2.3". So one that comes or goes makes all of them unknown instead of mixing them up."""
        if not self.keys:
            same = {}
            for item in self.variables:
                same.setdefault(self.mark(item), []).append(item)
            for mark, names in same.items():
                self.keys.update({item: mark if len(names) == 1 else f"{mark}.{i + 1}.{len(names)}" for i, item in enumerate(names)})
        return self.keys[name]

    def mark(self, name, above=()):
        """A hash of what an item holds, without any name. Pointers count as the PS2 address, or as what the item holds that they
        lead to, if the module defines it."""
        inside = above and name in self.loops  # items that lead to each other look different from each side
        if inside or name not in self.marks:
            found, text = self.content(name), OF_A_NAME.match(name)
            if text:
                parts = [text[1]]
            elif found is None:
                parts = ["unknown", self.types.shape(self.variables[name].type).size]
            else:
                parts = ["constant" if self.variables[name].constant else "variable", bytes(found.data).hex()]
                for place, (target, distance) in sorted(found.pointers.items()):
                    parts.append(f"{place}: {self.target(target, (*above, name))} + {distance}")
            result = hashlib.sha1("\n".join(map(str, parts)).encode("utf-8")).hexdigest()[:12]
            if above and name in self.loops:
                return result
            self.marks[name] = result
        return self.marks[name]

    def target(self, name, above):
        """What a pointer leads to, as text."""
        if name in above:
            self.loops.update(above[above.index(name):])
            return "itself"
        if name in self.variables:
            return self.mark(name, above)
        address = 0 if name is None else self.address(name)
        return "?" if address is None else f"{address:08X}"

    def describe(self):
        """All items as plain data for data_map.py: [name, key, visible outside?, constant?, size, bytes, pointers, address]."""
        rows = []
        for name, v in self.variables.items():
            found = self.content(name)
            inside = re.search(r"\b(?:internal|private)\b", v.prefix)
            pointers = [[place, target, distance, None if target is None else self.address(target)]
                        for place, (target, distance) in sorted(found.pointers.items())] if found else []
            rows.append([name, self.key(name), not inside, v.constant, self.types.shape(v.type).size,
                         bytes(found.data).hex() if found else None, pointers, self.address(name)])
        return rows
