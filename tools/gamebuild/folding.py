"""Arithmetic with float constants, as the old compiler did it.

EE GCC reads a number such as 0.1f to the nearest float, like every compiler. But what it calculates itself it rounds towards
zero, as the PS2's processor does: 1.0f / 3.0f is 3EAAAAAA, not 3EAAAAAB, and `float x = 0.1` is 3DCCCCCC, not 3DCCCCCD.
(Checked with x040921, thirty expressions and the sums of 1 and 2 to the power of -24 to -129. About sixty functions have
such constants, most of the C library's mathematics among them.)

clang does the same after `#pragma STDC FENV_ROUND FE_TOWARDZERO` (game/shim/ee_shim.h), with two side effects that are undone
here. It also cuts off the numbers of the source, so exact_literals() writes those out in a form that needs no rounding. And
it writes every operation with float or double as a call of llvm.experimental.constrained..., so plain_arithmetic() makes
ordinary instructions of them again and calculates what has only constants.
"""
import re
import struct
from fractions import Fraction

NUMBER = re.compile(r"(?<![\w.])(?:0[xX][0-9A-Fa-f]+\w*|\.?\d(?:[eE][+-]|[\w.])*)")
DECIMAL = re.compile(r"^((?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?)([fFlL]?)$")
# digits, lowest and highest exponent, formats for struct, length in hexadecimal
FORMS = {"float": (24, -149, 127, "<f", "<I", 8), "double": (53, -1074, 1023, "<d", "<Q", 16)}


def exponent_of(value):
    """The largest n with 2 to the power of n not above the size of a number."""
    size = abs(value)
    exponent = size.numerator.bit_length() - size.denominator.bit_length()
    return exponent if Fraction(2) ** exponent <= size else exponent - 1


def rounded(value, kind, to_nearest=False):
    """A fraction as the next float or double of smaller size, or the nearest one."""
    digits, lowest, *_ = FORMS[kind]
    size = abs(value)
    if not size:
        return Fraction(0)
    unit = Fraction(2) ** max(exponent_of(size) - digits + 1, lowest)
    steps = size / unit
    whole = round(steps) if to_nearest else steps.numerator // steps.denominator
    return whole * unit * (1 if value > 0 else -1)


def exact_literals(text, on_code):
    """Decimal numbers with a fraction that no float or double holds exactly, written as the nearest one in hexadecimal."""
    def change(match):
        number = DECIMAL.match(match[0])
        if not number or not re.search(r"[.eE]", number[1]):
            return match[0]
        kind = "float" if number[2] in ("f", "F") else "double"
        value = Fraction(number[1])
        nearest = rounded(value, kind, True)
        if nearest == value or not nearest:
            return match[0]
        try:
            return float(nearest).hex() + number[2]
        except OverflowError:
            return match[0]
    return on_code(text, lambda code: NUMBER.sub(change, code)) if "." in text or re.search(r"\d[eE]", text) else text


CALL = re.compile(r"^(\s*(%[\w.]+) = )(?:tail )?call (?:\w+ )*?(\S+) @llvm\.experimental\.constrained\.(\w+)\.[\w.]+"
                  r"\((.*)\)(?: #\d+)?$")
NEGATIVE = re.compile(r"^\s*(%[\w.]+) = fneg (float|double) (\S+)$")
FURTHEST = 81  # bits: what lies further below the first bit of the larger number is lost in a sum (measured)


def total(a, b):
    """The sum of two constants, with the precision that the old compiler had for its own calculations."""
    if a and b and abs(exponent_of(a) - exponent_of(b)) > FURTHEST:
        return max(a, b, key=abs)
    return a + b


OPERATIONS = {"fadd": total, "fsub": lambda a, b: total(a, -b), "fmul": lambda a, b: a * b, "fdiv": lambda a, b: a / b}


COMPARISONS = {"eq": lambda a, b: a == b, "ne": lambda a, b: a != b, "lt": lambda a, b: a < b, "le": lambda a, b: a <= b,
               "gt": lambda a, b: a > b, "ge": lambda a, b: a >= b}


def fits(number, bits, signed):
    """Can an integer of so many bits hold this number?"""
    return -(1 << bits - 1) <= number < 1 << bits - 1 if signed else 0 <= number < 1 << bits


def read(text, kind):
    """The value of a constant in IR, or None for a name, for minus zero and for what is no number."""
    if text[0] == "%" or text.startswith("-0.0"):
        return None
    if kind[0] == "i":
        return Fraction(int(text)) if re.fullmatch(r"-?\d+", text) else None
    if text.startswith("f0x"):
        *_, form, bits, length = FORMS[kind]
        number = struct.unpack(form, struct.pack(bits, int(text[3:], 16)))[0]
    elif re.fullmatch(r"-?\d+\.\d+e[+-]\d+", text):  # LLVM writes the shortest number whose nearest float it is
        return rounded(Fraction(text), kind, True)
    else:
        return None
    return Fraction(number) if abs(number) < float("inf") else None


def write(value, kind):
    """A value as a constant in IR. A float that is too large is the PS2's largest number, a double is infinity."""
    if kind[0] == "i":
        return str(int(value))
    *_, highest, form, bits, length = FORMS[kind]
    if abs(value) >= Fraction(2) ** (highest + 1):
        number = (0x7FFFFFFF if kind == "float" else 0x7FF0000000000000) | ((value < 0) << (length * 4 - 1))
    else:
        number = struct.unpack(bits, struct.pack(form, float(value)))[0]
    return f"f0x{number:0{length}X}"


def plain_arithmetic(text):
    """IR without llvm.experimental.constrained: ordinary instructions, and constants where everything is constant."""
    if "llvm.experimental.constrained." not in text:
        return text.replace(" strictfp", "")
    lines, known = [], {}
    for line in text.split("\n"):
        if line.startswith(("define ", "declare ")):
            known = {}
            if "@llvm.experimental.constrained." in line:
                continue
        if known and "%" in line:
            line = re.sub(r"(?<![\w.])%[\w.]+", lambda m: known.get(m[0], m[0]), line) if not line.startswith("  %") else \
                line[:line.index("=")] + re.sub(r"(?<![\w.])%[\w.]+", lambda m: known.get(m[0], m[0]), line[line.index("="):])
        negative = NEGATIVE.match(line)
        if negative and (value := read(negative[3], negative[2])):
            known[negative[1]] = write(-value, negative[2])
            continue
        call = CALL.match(line)
        if not call:
            lines.append(line)
            continue
        start, name, result, operation, rest = call.groups()
        arguments = [a.strip() for a in rest.split(", ")]
        values = [a.split(" ")[-1] for a in arguments if not a.startswith("metadata ")]
        kind = arguments[0].split(" ")[0]
        numbers = [read(v, kind) for v in values]
        whole = None not in numbers
        if operation in ("fcmp", "fcmps"):
            condition = next(a for a in arguments if a.startswith("metadata "))[11:-1]
            if whole and condition[1:] in COMPARISONS:
                known[name] = str(COMPARISONS[condition[1:]](*numbers)).lower()
                continue
            line = f"{start}fcmp {condition} {kind} {values[0]}, {values[1]}"
        elif operation in OPERATIONS:
            if whole and (operation != "fdiv" or numbers[1]):
                known[name] = write(rounded(OPERATIONS[operation](*numbers), kind), kind)
                continue
            line = f"{start}{operation} {kind} {values[0]}, {values[1]}"
        elif operation in ("fpext", "fptrunc", "sitofp", "uitofp", "fptosi", "fptoui"):
            if whole and result in FORMS and not (operation == "uitofp" and numbers[0] < 0):
                known[name] = write(rounded(numbers[0], result), result)
                continue
            if whole and operation in ("fptosi", "fptoui") and fits(int(numbers[0]), int(result[1:]), operation == "fptosi"):
                known[name] = write(Fraction(int(numbers[0])), result)
                continue
            line = f"{start}{operation} {kind} {values[0]} to {result}"
        else:
            raise ValueError(f"unknown operation: {line.strip()[:200]}")
        lines.append(line)
    return re.sub(r" strictfp\b|\bstrictfp ", "", "\n".join(lines))
