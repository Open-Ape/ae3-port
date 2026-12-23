"""How a function takes its arguments and gives back its result, as a short text, and what follows from it.

A signature is a letter for each argument (convention.KINDS; a capital letter if the function never looks at it), "." if more
arguments may follow, ">", and the result: "wpQ>w8" takes an int, a pointer and 128 bits that it does not use, and returns
a number of 8 bits. "+" at the end: the function hands on what the last function it called has left in v0 and f0; the letter
behind it is the result of that function ("?" if it is not known, "v" if that one leaves nothing either).

    view(...)           what one side of a call believes
    describe(...)       signature of a definition, its first calls and its last one: facts of one module
    resolve(...)        the same for the whole program: which registers travel through a function
    Form(signature)     places and IR types
"""
import re

from . import convention, ir

PAIR = "{ i64, <4 x float> }"  # v0 with all its bits, and f0
OWN = ("llvm.", "ee_", "ee.", "__builtin_mips5900_", "gb_")  # functions of game/ee/ and of the compiler, not of the game
STRUCTURE = re.compile(r'\b(byval|sret)\(((?:"[^"]*"|[^()"]|\((?:"[^"]*"|[^()"])*\))*)\)')
ALIGN = re.compile(r"\balign (\d+)")
RESULT = re.compile(r"^(\w)(\d*)(?:\+(.))?$")
NUMBER = re.compile(r"%(\d+)(?![\w.])")
STORE = re.compile(r"^  store (?:<[^>]*>|\S+) (%\d+), ptr (%\d+), align \d+$")
LOAD = re.compile(r"^  (%\d+) = load (?:<[^>]*>|[^,]+), ptr (%\d+), align \d+$")
NARROW = re.compile(r"^  (%\d+) = (?:sext|zext)(?: nneg)? i(?:1|8|16) (%\d+) to i\d+$")
# On the PS2 these are calls of the compiler's own library, which use the argument registers.
LIBRARY = re.compile(r" (?:fpext|fptrunc) | double | = [su](?:div|rem) (?:exact )?i64 | = (?:[su]itofp i64|fpto[su]i .* to i64)")


def structure(value, types):
    """(word, type, shape) if a parameter is a structure passed by value or the place for a result, else None."""
    if "(" not in value.attributes:
        return None
    match = STRUCTURE.search(value.attributes)
    if not match:
        return None
    align = ALIGN.search(value.attributes)
    return match[1], match[2], types.shape(match[2], int(align[1]) if align else 0)


def kinds_of(value, types, old):
    """(letter of the argument, None); for the place of a result that comes back in a register (None, letter of the result)."""
    found = structure(value, types)
    if not found:
        return convention.scalar(value.type), None
    word, _, shape = found
    if word == "byval":
        return convention.structure_argument(shape), None
    result = "h" if '"hidden"' in value.attributes else convention.structure_result(shape, old)
    return ("h", None) if result == "h" else (None, result)


def view(values, result, types, old):
    """What one side of a call believes: "letters>result". values: parameters or arguments, with their attributes."""
    letters, back = "", convention.scalar(result)
    if back == "w" and result != "i32":
        back += result[1:]
    for value in values:
        letter, other = kinds_of(value, types, old)
        letters += letter or ""
        back = "h" if letter == "h" else other or back
    return f"{letters}>{back}"


# --- one definition -------------------------------------------------------------------------------------------------

def describe(function, types, old):
    """[signature, first calls, last call] of a definition. A first call: [name, signature of the call, registers in which an
    argument of the function goes on unchanged]. last call: the name, "" for a pointer, or None."""
    letters, back = view(function.parameters, function.result, types, old).split(">")
    passed = [p.value for p in function.parameters if kinds_of(p, types, old)[0]]
    used = used_parameters(function)
    letters = "".join(c if name in used else c.upper() for c, name in zip(letters, passed))
    last = tail(function)
    if back == "v" and function.result == "void":
        back += "+?" if any(calls_game(line) for line in function.body) else ""
    elif last is not None and unset_result(function):
        back += "+?"
    elif last is not None and not returns_call(function):
        last = None
    return [f"{letters}{'.' * function.variadic}>{back}", first_calls(function, passed, letters.lower(), types, old), last]


def used_parameters(function):
    """The names of the parameters that the body looks at. Without optimisation each is stored into a variable first; a
    parameter whose variable is never touched again is not used."""
    names = {p.value for p in function.parameters}
    places, used = {}, set()
    for line in function.body:
        if "%" not in line:
            continue
        store = STORE.match(line)
        if store and store[1] in names and store[1] not in places.values():
            places[store[2]] = store[1]
            continue
        for number in NUMBER.findall(line):
            name = "%" + number
            if name in places:
                used.add(places[name])
            elif name in names:
                used.add(name)
    return used


def is_game_call(call):
    """A call that is a call on the PS2 as well, not an instruction."""
    if call.callee.startswith("asm "):
        return False
    return call.callee[0] != "@" or not ir.unquote(call.callee).startswith(OWN)


def calls_game(line):
    """Is this line a call that is one on the PS2 as well?"""
    call = ir.Call.parse(line) if "call " in line else None
    return call is not None and is_game_call(call)


LABEL = re.compile(r"^(" + ir.NAME + r"):")
LABEL_USE = re.compile(r"\blabel %(" + ir.NAME + r")")
ANY_STORE = re.compile(r"^  store .* ptr (%\S+), align \d+")


def disturbs(line, quiet=()):
    """Does this line use the argument registers on the PS2? Calls do, asm statements may, and so do operations for which the
    old compiler called its own library. quiet: names of functions that do not, see quiet_functions()."""
    if "call " in line:
        call = ir.Call.parse(line)
        if call is not None and call.callee[0] == "@" and ir.unquote(call.callee) in quiet:
            return False
        return call is not None and (is_game_call(call) or call.callee[0] != "@" or
                                     re.match(r"@(?:llvm\.va_|ee_asm_|ee_\w+_(?:d|l|ul)(?:_|$))", call.callee) is not None)
    return LIBRARY.search(line) is not None


def quiet_functions(module, is_inline):
    """The functions of a module that the original has built into their callers and that call nothing: they leave the argument
    registers alone. is_inline: tells by the name whether a function was built in."""
    left = {f.name: f.body for f in module.functions if f.body is not None and is_inline(f.name)}
    quiet = set()
    while more := {name for name, body in left.items() if name not in quiet and not any(disturbs(line, quiet) for line in body)}:
        quiet |= more
    return quiet


def undisturbed(body, quiet=()):
    """The numbers of the lines before which no way through the function has used the argument registers yet. The first lines
    that use them are among these."""
    blocks, order = {None: []}, [None]
    for i, line in enumerate(body):
        match = LABEL.match(line)
        if match and (i or len(order) > 1):
            order.append(match[1])
            blocks[match[1]] = []
        blocks[order[-1]].append(i)
    ends = {}    # block -> number of the first line that disturbs, or None
    ways = {name: [] for name in order}
    for name in order:
        ends[name] = next((i for i in blocks[name] if disturbs(body[i], quiet)), None)
        for i in blocks[name][-1:] if blocks[name] else ():
            j = i
            while j >= blocks[name][0] and "label %" in body[j]:  # a switch stands on several lines
                for label in LABEL_USE.findall(body[j]):
                    if label in ways:
                        ways[label].append(name)
                j -= 1
        if blocks[name] and body[blocks[name][-1]] == "  ]":  # the end of a switch
            for i in blocks[name]:
                for label in LABEL_USE.findall(body[i]):
                    if label in ways:
                        ways[label].append(name)
    dirty, todo = set(), [name for name in order if ends[name] is not None]
    left = set(todo)  # blocks at whose end the registers are used
    while todo:
        name = todo.pop()
        for other in order:
            if other not in dirty and name in ways[other]:
                dirty.add(other)
                if other not in left:
                    left.add(other)
                    todo.append(other)
    lines = set()
    for name in order:
        if name not in dirty:
            lines.update(i for i in blocks[name] if ends[name] is None or i <= ends[name])
    return lines


STORED = re.compile(r"^  store (<[^>]*>|\S+) (%\S+), ptr (%\S+), align \d+")
LOADED = re.compile(r"^  (%\S+) = load (<[^>]*>|[^,]+), ptr (%\S+), align \d+$")
CAST = re.compile(r"^  (%\S+) = (ptrtoint|inttoptr|sext|zext|trunc|bitcast)(?: nneg)? (\S+) (%\S+) to (\S+)$")
WORDS_OF_A_REGISTER = ("i32", "ptr")


def own_values(body, held, whole=False):
    """{value: register} for the values that are an argument of the function, unchanged. held: the arguments. Each lies in a
    variable of its own, and from there it may go into others. A variable does not count if it is written twice, or if its
    address goes anywhere, because then others may write to it.
    whole: only values that are still the whole register, not a part of it or a number made from it."""
    stores, shared = {}, set()
    for line in body:
        match = ANY_STORE.match(line)
        if match:
            if "!annotation" not in line:  # that is the 0 that every variable starts with
                stores.setdefault(match[1], []).append(line)
            shared.update(re.findall(r"%[\w.]+", line[:line.rindex(", ptr %")]))
        elif " = alloca " not in line and not LOADED.match(line):
            shared.update(re.findall(r"%[\w.]+", line.split(" = ", 1)[-1]))
    single = {place: STORED.match(lines[0]) for place, lines in stores.items() if len(lines) == 1 and place not in shared}
    values, places = dict(held), {}
    while True:
        known = len(values) + len(places)
        for place, store in single.items():
            if store and store[2] in values and place not in places:
                places[place] = values[store[2]], store[1]
        for line in body:
            if not line.startswith("  %"):
                continue
            copy = LOADED.match(line)
            if copy and copy[3] in places:
                register, kind = places[copy[3]]
                if not whole or copy[2] == kind or {copy[2], kind} <= {*WORDS_OF_A_REGISTER}:
                    values[copy[1]] = register
                continue
            copy = CAST.match(line)
            if copy and copy[4] in values and (not whole or copy[2] in ("ptrtoint", "inttoptr", "bitcast")
                                               or copy[2] == "sext" and copy[3] == "i32"):
                values[copy[1]] = values[copy[4]]
        if len(values) + len(places) == known:
            return values


def first_calls(function, passed, letters, types, old):
    """The calls before which the argument registers still hold what the function got, see describe()."""
    found, values = [], None
    clean = undisturbed(function.body)
    for i in sorted(clean):
        line = function.body[i]
        if "call " not in line:
            continue
        call = ir.Call.parse(line)
        if call is None or not is_game_call(call) or call.callee[0] != "@":
            continue
        if values is None:
            values = own_values(function.body, {n: str(p) for n, p in zip(passed, convention.places(letters))})
        text = view(call.arguments, call.type, types, old)
        given = [a.value for a in call.arguments if kinds_of(a, types, old)[0]]
        same = [str(p) for p, v in zip(convention.places(text.split(">")[0]), given) if values.get(v) == str(p)]
        found.append([ir.unquote(call.callee), text, same])
    return found


def last_line(function):
    """The number of the line with the call after which the function does nothing more but return, or None."""
    body = function.body
    i = len(body) - 1
    if i < 1 or not body[i].startswith("  ret "):
        return None
    value = body[i].split()[-1]
    i -= 1
    cast = NARROW.match(body[i])
    if cast and cast[1] == value and i:  # "u8 g(); int f() { return g(); }": the register stays as it is
        i -= 1
    # a result that nothing has set is still loaded from its place: "%1 = alloca i32 ... %5 = load i32, ptr %1 ... ret i32 %5"
    if value[0] == "%" and body[i].startswith(f"  {value} = load ") and i:
        i -= 1
    return i if " = call " in body[i] or body[i].startswith(("  call ", "  tail call ")) else None


def tail(function):
    """The name of the function that is called last, right before the return; "" for a call through a pointer."""
    line = last_line(function)
    if line is None:
        return None
    call = ir.Call.parse(function.body[line])
    if call is None or not is_game_call(call):
        return None
    return ir.unquote(call.callee) if call.callee[0] == "@" else ""


def returns_call(function):
    """Is the result of the function the result of its last call, untouched?"""
    value = function.body[-1].split()[-1]
    cast = NARROW.match(function.body[-2])
    if cast and cast[1] == value:
        value = cast[2]
    return function.body[last_line(function)].startswith(f"  {value} = ")


def unset_result(function):
    """The variable for the result if nothing in the function sets it ("%1 = alloca i32 ... load ... ret"), else None."""
    if function.result == "void" or len(function.body) < 2:
        return None
    match = LOAD.match(function.body[-2])
    if not match or not function.body[-1].endswith(" " + match[1]):
        return None
    uses = [line for line in function.body[:-2] if match[2] in line and re.search(re.escape(match[2]) + r"(?![\w.])", line)]
    return match[2] if len(uses) == 1 and f"{match[2]} = alloca " in uses[0] else None


# --- the whole program ----------------------------------------------------------------------------------------------

def resolve(functions):
    """functions: {key: [signature, first calls with keys as names, last call with a key]}. Returns {key: signature}.

    On the PS2 a register that a function does not touch goes on to the function it calls. If that one wants more than the
    call passes, it gets what the caller itself received. So the caller takes this argument too, although its source does not
    say so. The same for all 128 bits of an argument that the source calls an int, and backwards for results."""
    text = {key: entry[0] for key, entry in functions.items()}
    wanting = [(key, *call) for key, entry in functions.items() for call in entry[1] if call[0] in functions]
    for _ in range(12):
        changed = False
        for key, callee, given, same in wanting:
            new = pass_through(text[key], text[callee], given, same)
            if new != text[key]:
                text[key], changed = new, True
        if not changed:
            break
    ends = {}

    def end(key, depth=0):
        """The result that a caller of this function finds."""
        if key not in functions or depth > 20:
            return "?"
        if key not in ends:
            ends[key] = "?"
            letter, _, handed = RESULT.match(text[key].split(">")[1]).groups()
            last = functions[key][2]
            below = left(last, depth + 1) if letter == "v" and last is not None else end(last, depth + 1)
            ends[key] = below if handed or last is not None and below == "v" else letter
        return ends[key]

    def left(key, depth=0):
        """What the PS2 has in v0 or f0 after a call that ends a function without a result. The original has built the functions
        without an address into their callers, so what counts is the last call inside of them."""
        if isinstance(key, int) or key not in functions or depth > 20:
            return end(key, depth)
        last = functions[key][2]
        return "?" if last is None else left(last, depth + 1)
    for key, (_, _, last) in functions.items():
        letters, back = text[key].split(">")
        letter, bits, handed = RESULT.match(back).groups()
        if last is None:
            continue
        below = left(last) if letter == "v" else end(last)
        if handed:
            text[key] = f"{letters}>{letter}{bits}+{below}"
        elif letter in "wlps" and below == "q" or below == "v":
            text[key] = f"{letters}>{letter}{bits}+{below}"  # 128 bits, or nothing, returned as if it were an int
    return text


def pass_through(own, callee, given, same):
    """The signature of a function whose first call passes `given` to a function with the signature `callee`."""
    form, target = Form(own), Form(callee)
    have = dict(zip(map(str, Form(given).places), Form(given).kinds))
    letters = list(form.letters)
    for place, kind, letter in zip(target.places, target.kinds, target.letters):
        if letter.isupper() or place.row == "s" or form.variadic:
            continue
        name = str(place)
        if name in have and not (kind in "qx" and have[name] not in "qx" and name in same):
            continue
        count = form.integers if place.row == "a" else len(form.floats)
        while count <= place.number:  # registers in between, which nobody looks at
            letters.append("W" if place.row == "a" else "F")
            count += 1
        form = Form("".join(letters) + ">v")
        if form.slots:  # more than eight: the places would move
            return own
        position = [str(p) for p in form.places].index(name)
        if kind in "qx" and letters[position].lower() not in "q":
            letters[position] = "x"
        elif letters[position].isupper():
            letters[position] = kind if letters[position] == "W" and position >= len(Form(own).letters) else \
                letters[position].lower()
    return "".join(letters) + ("." if Form(own).variadic else "") + ">" + own.split(">")[1]


class Form:
    """The places and the IR types of a function with a certain signature."""

    def __init__(self, text):
        letters, self.back = text.split(">")
        self.variadic = letters.endswith(".")
        self.letters = letters.rstrip(".")
        self.kinds = self.letters.lower()
        self.places = convention.places(self.kinds)
        self.slots, self.uppers, self.floats, integers = 0, set(), set(), 0
        for place, kind in zip(self.places, self.kinds):
            if place.row == "s":
                self.slots = place.number + (2 if kind == "q" else 1)
            elif place.row == "f":
                self.floats.add(place.number)
            else:
                integers = place.number + 1
                if kind in "qx":
                    self.uppers.add(place.number)
        # Slots on the stack come after t2 and t3, which lie there too: then all eight registers are written out.
        self.widen(8 if self.slots else integers, self.uppers, self.floats)
        count = len(self.vectors)
        self.types = ["i64"] * self.integers + self.vectors + ["i64"] * self.slots
        self.names = [f"%gb.a{i}" for i in range(self.integers)] + [f"%gb.x{i}" for i in range(count)] \
            + [f"%gb.s{i}" for i in range(self.slots)]
        self.result, self.bits, self.handed = RESULT.match(self.back).groups()
        # A function without a result leaves 0 in both registers, so that a caller that looks at them gets the same each time.
        self.result_type = PAIR if self.handed or self.result in "qv" else "float" if self.result == "f" else "i64"

    def widen(self, integers, uppers, floats):
        """Sets how many integer registers are passed, which of them with 128 bits, and which float registers."""
        self.integers, self.uppers, self.floats = integers, set(uppers), set(floats)
        count = max(self.uppers | self.floats, default=-1) + 1
        self.vectors = ["<4 x float>" if i in self.uppers else "float" for i in range(count)]


WORDS = {"w": "", "p": "", "f": "", "l": ":64", "q": ":128", "x": ":128", "s": ":structure", "r": ":copy", "h": ":result"}


def readable(text):
    """For game.json: a list such as ["a0", "a1:128", "a2:unused", "f12"], and the result ("v0", "v0:128", "f0", "")."""
    form = Form(text)
    arguments = [f"{p}{WORDS[k]}{':unused' if c.isupper() else ''}" for p, k, c in zip(form.places, form.kinds, form.letters)]
    arguments += ["..."] * form.variadic
    # What the last called function leaves goes on: that is what a caller finds, whatever the source says about the result.
    result = form.handed if form.handed and (form.result == "v" or form.handed in "qv") else form.result
    return arguments, {"v": "", "f": "f0", "q": "v0:128", "l": "v0:64"}.get(result, "v0")
