"""Reads the symbol table of a 32-bit ELF file (objects and the linked image)."""
import pathlib
import struct
from collections import namedtuple

Symbol = namedtuple("Symbol", "name value size kind binding section")
KINDS = {0: "none", 1: "data", 2: "func", 3: "section", 4: "file"}
BINDINGS = {0: "local", 1: "global", 2: "weak"}


def sections(data):
    """The section headers as tuples (name, type, flags, address, offset, size, link)."""
    if data[:5] != b"\x7fELF\x01":
        raise ValueError("not a 32-bit ELF file")
    start, = struct.unpack_from("<I", data, 32)
    count, names = struct.unpack_from("<HH", data, 48)
    raw = [struct.unpack_from("<10I", data, start + i * 40) for i in range(count)]
    base = raw[names][4]
    return [(data[base + r[0]:data.index(b"\0", base + r[0])].decode(), *r[1:7]) for r in raw]


def symbols(data):
    """All symbols of the file. section is 0 for a symbol that is defined elsewhere."""
    found = []
    table = sections(data)
    for _, kind, _, _, offset, size, link in table:
        if kind != 2:  # SHT_SYMTAB
            continue
        base = table[link][4]
        for name, value, length, info, _, section in struct.iter_unpack("<IIIBBH", data[offset:offset + size]):
            text = data[base + name:data.index(b"\0", base + name)].decode("utf-8")
            found.append(Symbol(text, value, length, KINDS.get(info & 15, "other"), BINDINGS.get(info >> 4, "other"), section))
    return found


def undefined_and_defined(path):
    """(names that an object needs, names that it offers)"""
    needs, offers = [], []
    for s in symbols(pathlib.Path(path).read_bytes()):
        if s.name and s.binding != "local":
            (offers if s.section else needs).append(s.name)
    return needs, offers
