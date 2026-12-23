"""Rules that turn source text for EE GCC 3.2 into text that clang reads with the same meaning.

apply(text, language, library) runs all rules in a fixed order and returns the new text and the names of the rules that
changed something. Rules in SECOND_TRY are only used when the compiler complains about what they solve (frontend.py).
A rule never guesses: what it does not recognise stays as it is, and the compiler reports it. Lines keep their numbers,
so a message of the compiler points to the right place of the original.
"""
import re

from . import folding

# Comments, strings and character constants: rules for code must not touch them.
NOT_CODE = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:[^"\\]|\\.)*"|\'(?:[^\'\\\n]|\\.)*\'', re.S)


def without_comments(text):
    """The text with blanks in place of its comments; every other character keeps its position."""
    return NOT_CODE.sub(lambda m: re.sub(r"[^\n]", " ", m[0]) if m[0][0] == "/" else m[0], text)


def on_code(text, change):
    """Applies change() to the parts of the text that are code."""
    parts, end = [], 0
    for match in NOT_CODE.finditer(text):
        parts += [change(text[end:match.start()]), match[0]]
        end = match.end()
    return "".join(parts + [change(text[end:])])


# --- long -----------------------------------------------------------------------------------------------------------

LONG = re.compile(r"\blong\b(?!\s+double\b)")
LONG_LONG = re.compile(r"\blong(\s+)long\b")
NUMBER = re.compile(r"(?<![\w.])(?:0[xX][0-9A-Fa-f]+\w*|\.?\d(?:[eE][+-]|[\w.])*)")
LONG_NUMBER = re.compile(r"(0[xX][0-9A-Fa-f]+|\d+)(?:[lL]([uU]?)|([uU])[lL])$")
MARK = "\x01"  # stands for a `long long` of the original while `long` is replaced


def long_number(number, form):
    """A number of type long, written with the suffix LL; form is how the caller wants it. Others stay as they are."""
    match = LONG_NUMBER.match(number)
    if match:
        unsigned = "U" if match[2] or match[3] else ""
        return form.format(f"{match[1]}{unsigned}LL", "unsigned " if unsigned else "")
    if number.isdigit() and number[0] != "0" and int(number) > 0x7FFFFFFF:
        return form.format(number + "LL", "")
    return number


def long_is_64_bits(text):
    """`long` has 64 bits on the PS2 and 32 bits here: it becomes `long long`, and 1L becomes 1LL. A decimal number
    without a suffix that does not fit into an int was a long as well."""
    def change(code):
        code = LONG_LONG.sub(lambda m: MARK + m[1] + MARK, code)
        code = LONG.sub("long long", code).replace(MARK, "long")
        return NUMBER.sub(lambda m: long_number(m[0], "{0}"), code)
    if "long" not in text and not re.search(r"\d[uU]?[lL]|\d{10}", text):
        return text
    return on_code(text, change)


LONG_WORDS = re.compile(r"\b(?:(?:unsigned|signed|int)\s+)*long(?:\s+(?:unsigned|signed|int)\b)*(?!\s+(?:double|\x01))")


def long_is_a_type_of_its_own(text):
    """The C++ library has separate functions and classes for `long` and `long long`, so there `long` becomes a 64-bit
    type that is not `long long`: _BitInt(64)."""
    def words(match):
        kind = "unsigned _BitInt(64)" if "unsigned" in match[0] else "_BitInt(64)"
        return kind + "\n" * match[0].count("\n")

    def change(code):
        code = LONG_LONG.sub(lambda m: MARK + m[1] + MARK, code)
        code = LONG_WORDS.sub(words, code).replace(MARK, "long")
        lines = code.split("\n")
        for i, line in enumerate(lines):
            # the preprocessor knows no casts
            form = "{0}" if line.lstrip().startswith("#") else "(({1}_BitInt(64)){0})"
            lines[i] = NUMBER.sub(lambda m: long_number(m[0], form), line)
        return "\n".join(lines)
    return on_code(text, change) if "long" in text or re.search(r"\d[uU]?[lL]", text) else text


# --- registers ------------------------------------------------------------------------------------------------------

PIN = re.compile(r'\bregister\b((?:[^;(){}"]|\((?:[^(){};"]|\([^(){};"]*\))*\))*?)'
                 r'\b(?:__asm__|__asm|asm)\s*\(\s*(?:"([^"]*)"|\w+)\s*\)')
ZERO_ONE = " = {0.0f, 0.0f, 0.0f, 1.0f}"
GLOBAL_POINTER = 0x00734070  # what the start code (src/asm/crt0.S) puts into gp; no other code changes it
OUTER_BRACE = re.compile(r'(?:\bnamespace\s*\w*|\bextern\s*)\s*$')


def in_macro(text, position):
    """Is this place of the text part of a #define? Its lines end with a backslash."""
    start = text.rfind("\n", 0, position) + 1
    while start > 1 and text[:start - 1].rstrip("\r").endswith("\\"):
        start = text.rfind("\n", 0, start - 1) + 1
    return text[start:position].lstrip().startswith("#")


def outside_functions(text, position):
    """Is this place of the text outside of all functions and classes?"""
    if in_macro(text, position):
        return False
    code = NOT_CODE.sub(lambda m: "" if m[0][0] == "/" else '"' if m[0][0] == '"' else "0", text[:position])
    stack, start = [], 0
    for match in re.finditer(r"[{};]", code):
        if match[0] == "{":
            stack.append(bool(OUTER_BRACE.search(code[start:match.start()].replace('"', ""))))
        elif match[0] == "}" and stack:
            stack.pop()
        start = match.end()
    return all(stack)


def register_pins(text):
    """`register int n asm("t7")` asks for a certain register of the PS2. Here it is an ordinary variable; the constant
    register vf0 is the constant (0, 0, 0, 1), and gp holds the same address all the time. Outside of functions such a
    variable belongs to its file."""
    if "register" not in text:
        return text
    parts, end = [], 0
    for match in PIN.finditer(without_comments(text)):
        constant = match[2] in ("vf0", "$vf0")
        declaration = text[match.start(1):match.end(1)].rstrip() + (ZERO_ONE if constant else "")
        if match[2] in ("gp", "$gp", "$28"):
            declaration += f" = ({re.sub(r'[ ]*[A-Za-z_0-9]+$', '', declaration).strip()})0x{GLOBAL_POINTER:08X}"
        if outside_functions(text, match.start()):
            declaration = ("static const" if constant else "static") + declaration
        declaration = declaration.lstrip(" \t")
        parts += [text[end:match.start()], declaration]
        end = match.end()
    return "".join(parts) + text[end:]


PINNED = r'\bregister\s+([\w\s]+?)\s*\b(\w+)\s+(?:__asm__|asm)\s*\(\s*"\$?(\w+)"\s*\)'
# one statement may stand between the two declarations
TWO_VIEWS = re.compile(PINNED + r"(?:\s*=[^;]*)?;\s*(?:(?!register\b)[^;{}]*;\s*)?(?=" + PINNED + r"\s*;)")
WORDS_OF_32_BITS = ("s32", "u32", "int", "unsigned int", "unsigned")
WORDS_OF_64_BITS = ("s64", "u64", "f64", "long long", "unsigned long long", "double")


def register_views(text):
    """Two variables for one register are two views of the same value: `register s64 wide asm("t7") = x == 0; register s32 flag
    asm("t7"); return flag;`. The second becomes a reference to the first. If the second is the wider one, the first gets 64
    bits, because the PS2 extends a number of 32 bits in its register."""
    if "register" not in text:
        return text
    parts, end = [], 0
    for match in TWO_VIEWS.finditer(without_comments(text)):
        kind, name, register, other_kind, other, other_register = match.groups()
        if register != other_register or match.start() < end:
            continue
        if kind in WORDS_OF_32_BITS and other_kind in WORDS_OF_64_BITS:
            kind = "long long"
        elif not (other_kind in WORDS_OF_32_BITS or kind in WORDS_OF_64_BITS and other_kind in WORDS_OF_64_BITS):
            continue
        # The second declaration stands behind this one and goes to its place: only its text changes.
        second = re.compile(PINNED).match(text, match.end())
        first = text[match.start():match.end()]
        parts += [text[end:match.start()], f"{kind} {name}" + re.sub("^" + PINNED, "", first),
                  f"{other_kind} &{other} = *({other_kind} *)&{name}"]
        end = second.end()
    return "".join(parts) + text[end:]


ASM_START = re.compile(r"\b(?:__asm__|__asm|asm)\b\s*(?:(?:volatile|__volatile__|__volatile)\b\s*)?\(")
STRING = re.compile(r'"(?:[^"\\]|\\.)*"')


def asm_parts(text, start):
    """Splits the inside of an asm statement, text[start:], at its colons. Returns ([(start, end), ...], end of all)."""
    parts, depth, begin, i = [], 0, start, start
    while i < len(text):
        c = text[i]
        if c == '"':
            i = STRING.match(text, i).end()
            continue
        if text.startswith("/*", i):
            i = text.index("*/", i) + 2
            continue
        if c in "([{":
            depth += 1
        elif c in ")]}":
            if depth == 0:
                return parts + [(begin, i)], i
            depth -= 1
        elif c == ":" and depth == 0:
            parts.append((begin, i))
            begin = i + 1
        i += 1
    raise ValueError("asm statement without end")


def asm_statements(text):
    """The parts of every asm statement of a text: template, outputs, inputs, overwritten registers, as (start, end)."""
    code, end = without_comments(text), 0
    for match in ASM_START.finditer(code):
        if match.start() < end:
            continue
        try:
            parts, end = asm_parts(code, match.end())
        except (ValueError, AttributeError):  # no asm statement after all: the compiler will say so
            continue
        yield parts


REGISTER = re.compile(r'"\$?(?:v[01]|a[0-3]|t[0-9]|s[0-8]|k[01]|gp|sp|fp|ra|at|hi|lo|hilo|zero|f\d+|vf\d+|vi\d+|ACC)"|"\$\d+"')
LETTER = re.compile(r'"(=&?|\+&?)?([jl])"')


def asm_constraints(text):
    """Names of PS2 registers in the list of overwritten registers say nothing here ("cc" stands for them). The letters for a
    VU0 register (j) and for LO (l) are f and e here, which the front end knows; passes.py makes the final letters."""
    if "asm" not in text:
        return text
    result, end = [], 0
    for parts in asm_statements(text):
        for index, (begin, stop) in enumerate(parts[1:4]):
            piece = text[begin:stop]
            piece = REGISTER.sub('"cc"', piece) if index == 2 else LETTER.sub(
                lambda m: f'"{m[1] or ""}{"f" if m[2] == "j" else "e"}"', piece)
            result += [text[end:begin], piece]
            end = stop
    return "".join(result) + text[end:]


# --- operators ------------------------------------------------------------------------------------------------------

def minimum_and_maximum(text):
    """GCC's operators a <? b and a >? b become a <<__ee_mn<< b and a <<__ee_mx<< b; ee_shim.h defines these."""
    if "?" not in text:
        return text

    def change(code):
        code = re.sub(r"<\?(?!=)", "<<__ee_mn<<", code)
        code = re.sub(r"(?<!-)>\?(?!=)", " <<__ee_mx<<", code)
        code = re.sub(r"([\w.\->\[\]]+)\s*<\?=\s*([^;]+);", r"\1 = \1 <<__ee_mn<< (\2);", code)
        return re.sub(r"([\w.\->\[\]]+)\s*>\?=\s*([^;]+);", r"\1 = \1 <<__ee_mx<< (\2);", code)
    return on_code(text, change)


A_TYPE = r"[A-Za-z_][\w:]*(?:\s*<[^;{}()]*?>)?"
REFERENCE_CAST = re.compile(r"(?<![\w>\])])(\(\s*)(const\s+(?:struct\s+|class\s+|union\s+)?" + A_TYPE + r"(?:\s+[A-Za-z_]\w*)*|" + A_TYPE + r"\s+const)(\s*)&"
                            r"(\s*\)\s*)(?=[A-Za-z_(*&])(?!(?:const|throw|volatile|asm|__asm__|__attribute__)\b)")


def reference_casts(text):
    """`(const T &)x` looks at x as if it was a T. That is what the old compiler does, whatever T and x are. Today's C++ first asks whether a T
    can be made from x, so a constructor would be called, and `(const float &)n` would be another number. `*(const T *)&x` means the old thing.
    Checked with the old compiler: for classes, numbers, results of functions, and base classes at a distance."""
    if "&" not in text or "const" not in text:
        return text
    return on_code(text, lambda code: REFERENCE_CAST.sub(r"*\1\2\3*\4&", code))


SDK_VA_START = re.compile(r"(#define\s+va_start\(ap, last\)) \(ap = \(\(va_list\)__builtin_next_arg\(last\)[^\n]*")


def arguments_in_slots(text):
    """Five sources of the SDK walk over variable arguments themselves, 8 bytes each. ee_shim.h makes such a row."""
    return SDK_VA_START.sub(r"\1 EE_VA_START_SLOTS(ap, last)", text) if "__builtin_next_arg" in text else text


WORD_MODE = re.compile(r"\b(?:__mode__|mode)\s*\(\s*(?:__word__|word)\s*\)")


def word_mode(text):
    """mode(word) is a number of the size of a register: 64 bits on the PS2."""
    return WORD_MODE.sub("__mode__(__DI__)", text) if "word" in text else text


EXTERN_TEMPLATE = re.compile(r"\bextern(\s+)template\b([^;{}]*);")


def extern_templates(text):
    """`extern template ...;` says that another object holds the functions of a template. Here every module holds what it
    uses, also the small functions that the old compiler built into their callers."""
    if "template" not in text:
        return text
    return on_code(text, lambda code: EXTERN_TEMPLATE.sub(lambda m: "\n" * m[0].count("\n"), code))


# --- second try -----------------------------------------------------------------------------------------------------

def tied_operands(text):
    """`asm("..." : "=r"(f) : "0"(v))` puts v into the register of f. EE GCC allows this for a float and a vector; clang
    wants equal sizes. The operand gets a letter of its own, and a note in the template says which output it is tied to
    ("#tie 0=0"); passes.py reads the note and restores the constraint."""
    result, end = [], 0
    for parts in asm_statements(text):
        if len(parts) < 3:
            continue
        outputs = [m[0] for m in re.finditer(r'"([^"]*)"\s*\(', text[parts[1][0]:parts[1][1]])]
        begin, stop = parts[2]
        inputs = text[begin:stop]
        notes, new, last = [], [], 0
        for index, m in enumerate(re.finditer(r'"([^"]*)"(?=\s*\()', inputs)):
            if m[1].isdigit() and int(m[1]) < len(outputs):
                letter = "f" if "f" in outputs[int(m[1])] else "r"
                notes.append(f"#tie {index}={m[1]}")
                new += [inputs[last:m.start()], f'"{letter}"']
                last = m.end()
        if not notes:
            continue
        template_end = parts[0][1]
        result += [text[end:template_end], ' "' + "".join(notes) + '"', text[template_end:begin], *new, inputs[last:]]
        end = stop
    return "".join(result) + text[end:]


PLACEMENT_NEW = re.compile(r"(\boperator\s+new\s*(?:\[\s*\]\s*)?\(\s*[^(),]+,\s*)void\s*\*\s*(\w+)(\s*\)\s*(?:throw\s*\(\s*\)\s*)?\{)"
                           r"(?!\s*return\s+\2\s*;\s*\})")


def placement_new(text):
    """`void *operator new(size_t, void *pool) { return take(pool); }`: clang never calls a function with these parameters. It
    takes for granted that the function returns its argument, as the standard says, and builds the object there. With
    `const void *` it is a function like others."""
    if "operator" not in text:
        return text
    return on_code(text, lambda code: PLACEMENT_NEW.sub(
        lambda m: f"{m[1]}const void *{m[2]}__{m[3]} void *{m[2]} = (void *){m[2]}__;", code))


EMPTY_DESTRUCTOR = re.compile(r"~\s*\w+\s*\(\s*(?:void\s*)?\)\s*(?:throw\s*\(\s*\)\s*)?\{(?=\s*\})")


def empty_destructors(text):
    """`C::~C() {}` still has something to do: it writes the address of its class's table into the object before it calls the
    destructor of the base class. clang leaves that out if the braces are empty, so they get an empty statement."""
    if "~" not in text:
        return text
    parts, end = [], 0
    for match in EMPTY_DESTRUCTOR.finditer(without_comments(text)):
        parts += [text[end:match.end()], ";"]
        end = match.end()
    return "".join(parts) + text[end:]


def exact_literals(text):
    """Numbers such as 0.1f as the nearest float, before the compiler rounds towards zero: folding.py."""
    return folding.exact_literals(text, on_code)


WITH_BASE = re.compile(r"\b(?:struct|class)\s+(?:__attribute__\s*\(\([^;{}]*?\)\)\s*)?[A-Za-z_]\w*\s*:(?!:)([^;{}()]*)\{")
NOT_A_BASE = {"public", "private", "protected", "virtual"}


def open_bases(text):
    """For the second look at the classes of a source (frontend.py): every class of the text that is a base of another one gets an empty base of
    its own. That changes nothing but one thing. If the base is a plain structure, clang leaves the gap at its end empty, as today's rules
    say, and the old compiler puts the first members of the derived class there."""
    code = without_comments(text)
    lists = [re.sub(r"<[^<>]*>", "", bases) for bases in WITH_BASE.findall(code)]
    for name in sorted({name for bases in lists for name in re.findall(r"[A-Za-z_]\w*", bases)} - NOT_A_BASE):
        definition = re.compile(r"(?<!> )(?<!>)(\b(?:struct|class)\s+(?:__attribute__\s*\(\([^;{}]*?\)\)\s*)?" + name + r")(\s*\{)")
        text = on_code(text, lambda part, d=definition, n=name: d.sub(rf"\1 : public __ee_open<struct {n}>\2", part))
    return text


RULES = [(exact_literals, ("c", "cpp")), (register_views, ("cpp",)), (register_pins, ("c", "cpp")), (asm_constraints, ("c", "cpp")),
         (minimum_and_maximum, ("cpp",)), (arguments_in_slots, ("c",)), (word_mode, ("c", "cpp")), (extern_templates, ("cpp",)),
         (placement_new, ("cpp",)), (empty_destructors, ("cpp",)), (reference_casts, ("cpp",))]


def apply(text, language, library=False):
    """All rules for a language; library: this text belongs to the C++ library. Returns (new text, names of the rules that
    changed it)."""
    used = []
    first = long_is_a_type_of_its_own if library else long_is_64_bits
    for rule, languages in [(first, ("c", "cpp")), *RULES]:
        if language in languages:
            new = rule(text)
            if new != text:
                used.append(rule.__name__)
                text = new
    return text, used
