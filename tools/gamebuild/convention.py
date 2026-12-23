"""Where a value travels in a call on the PS2: docs/calling-convention.md as code.

The PS2's compilers hand arguments over in two rows of registers: a0 to a3, t0 to t3 for everything that is not a float
(also double, 128-bit values and pointers), f12 to f19 for floats. What finds no place goes to the stack, in slots of 8
bytes. A result comes back in v0 or f0.

A structure travels according to its "mode", a term of GCC: if it is no larger than one register and lies suitably in
memory, GCC treats it like the number that has its size.

    Types(module)       size, alignment and mode of the types of a module of IR
    argument(...)       how one argument of a function travels (a letter, see KINDS)
    places(kinds)       in which register or stack slot each argument of a list lies
"""
import re
from dataclasses import dataclass

from . import ir

# How a value travels. One letter each, so that the signature of a function is a short text ("wpqf").
KINDS = {
    "w": "an integer of up to 32 bits",
    "l": "an integer of 64 bits, or a double",
    "p": "a pointer",
    "q": "128 bits",
    "f": "a float",
    "s": "a structure of up to 8 bytes in an integer register",
    "r": "a structure that the caller leaves in memory; its address travels, and the callee makes a copy if it needs one",
    "h": "the address where the function writes its result, a structure",
    "x": "an integer or a pointer of which the function hands the whole register on, all 128 bits (signatures.resolve)",
    "v": "nothing (results only)",
}
ARGUMENT_REGISTERS = ("a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3")
SCALARS = {"ptr": (4, 4), "float": (4, 4), "double": (8, 8), "void": (0, 1)}
QUAD = "Q"  # mode of a structure that is one 128-bit value
BLOCK, UNALIGNED = "BLK", "blk"  # no mode; no mode, but only because of the alignment


def round_up(value, unit):
    return (value + unit - 1) // unit * unit


@dataclass(frozen=True)
class Shape:
    """Size and alignment in bytes, and GCC's mode: a number of bytes for an integer, "F" float, "Q" 128 bits, or none."""
    size: int
    align: int
    mode: object


class Types:
    """The types of one module. The front end is told to use the PS2's sizes and alignments, so they can be computed here."""

    def __init__(self, module):
        self.definitions = {}
        for line in module.types:
            name, text = line.split(" = type ", 1)
            self.definitions[name] = text
        self.known = {}

    def shape(self, kind, align=0):
        """The shape of a type; align is the alignment that the source asks for, if it is larger than the natural one."""
        key = (kind, align)
        if key not in self.known:
            self.known[key] = self.compute(kind, align)
        return self.known[key]

    def compute(self, kind, align):
        if kind in SCALARS:
            size, natural = SCALARS[kind]
            return Shape(size, natural, "F" if kind == "float" else size)
        if kind[0] == "i":
            bits = int(kind[1:])
            size = 1
            while size * 8 < bits:
                size *= 2
            return Shape(size, size, QUAD if size == 16 else size)
        if kind[0] == "[":
            return self.array(kind)
        if kind[0] == "<" and kind[1] != "{":
            count, element = kind[1:-1].split(" x ", 1)
            size = int(count) * self.shape(element).size
            return Shape(size, size, QUAD if size == 16 else size)
        if kind[0] == "%":
            text = self.definitions.get(kind, "{}")
            return self.structure(text, align, "union." in kind) if text != "opaque" else Shape(0, 1, BLOCK)
        return self.structure(kind, align, False)

    def array(self, kind):
        count, element = kind[1:-1].split(" x ", 1)
        part = self.shape(element)
        size = int(count) * part.size
        mode = BLOCK
        if part.mode != BLOCK and size in (1, 2, 4, 8):
            mode = size if part.align >= size else UNALIGNED
        return Shape(size, part.align, mode)

    def structure(self, text, asked, union):
        """GCC's compute_record_mode()."""
        packed = text[0] == "<"
        fields = [self.shape(f) for f in ir.split_list(text.strip("<>{} ") and text[text.index("{") + 1:text.rindex("}")])]
        position, align, whole, block = 0, 1, None, False
        for field in fields:
            if not packed:
                position = round_up(position, field.align)
                align = max(align, field.align)
            position += field.size
            block = block or field.mode == BLOCK and field.align > 1  # bytes in odd numbers are only filling
        align = max(align, asked)
        size = round_up(position, align)
        for field in fields:
            if field.size == size and size:
                whole = field.mode
        if block:
            return Shape(size, align, BLOCK)
        if whole is not None and not union:
            return Shape(size, align, whole)
        if size not in (1, 2, 4, 8):
            return Shape(size, align, BLOCK)
        return Shape(size, align, size if align >= size else UNALIGNED)


def structure_argument(shape):
    """How a structure travels as an argument that is passed by value."""
    if shape.mode in ("F", QUAD):
        return "f" if shape.mode == "F" else "q"
    return "s" if shape.size <= 8 else "r"


def structure_result(shape, old_compiler):
    """How a structure comes back. The compilers before 3.2 (Sony's libraries) use v0 for everything up to 8 bytes."""
    if shape.mode in ("F", QUAD):
        return "f" if shape.mode == "F" else "q"
    if shape.mode in (BLOCK, UNALIGNED) and not (old_compiler and shape.size <= 8):
        return "h"
    return "s"


def scalar(kind):
    """How a value of a simple type of the IR travels."""
    if kind in ("float", "void", "ptr"):
        return {"float": "f", "void": "v", "ptr": "p"}[kind]
    if kind == "double":
        return "l"
    if kind[0] == "i":
        bits = int(kind[1:])
        return "w" if bits <= 32 else "l" if bits <= 64 else "q"
    if kind[0] == "<":
        count, element = kind[1:-1].split(" x ", 1)
        bits = int(count) * {"float": 32, "double": 64}.get(element, 0) or int(count) * int(element[1:])
        return "q" if bits == 128 else "l"
    raise ValueError(f"no rule for the type {kind}")


@dataclass(frozen=True)
class Place:
    """Where a value travels: row "a" (integer registers), "f" (float registers) or "s" (stack), and its number there."""
    row: str
    number: int

    def __str__(self):
        if self.row == "a":
            return ARGUMENT_REGISTERS[self.number]
        return f"f{12 + self.number}" if self.row == "f" else f"stack+{8 * self.number}"


def places(kinds):
    """The place of each argument of a list of kinds."""
    integers = floats = stack = 0
    found = []
    for kind in kinds:
        if kind == "f" and floats < 8:
            found.append(Place("f", floats))
            floats += 1
        elif kind != "f" and integers < 8:
            found.append(Place("a", integers))
            integers += 1
        else:
            if kind == "q":
                stack = round_up(stack, 2)
            found.append(Place("s", stack))
            stack += 2 if kind == "q" else 1
    return found
