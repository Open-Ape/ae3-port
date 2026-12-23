"""Calls go by register: every function and every call of the image uses the places that the PS2 uses.

On the PS2 a call works if both sides agree about registers. The types may differ, and in the sources they often do. So the
types are taken out of the calls: whatever a source believes about a function, arguments and results travel here:

    PS2                                          here
    a0 a1 a2 a3 t0 t1                            rdi rsi rdx rcx r8 r9, all 64 bits
    t2 t3                                        the first two slots of 8 bytes on the stack
    the stack, from the ninth argument on        the slots behind them
    f12 to f19                                   the lowest float of xmm0 to xmm7
    upper 64 bits of number n of a0 ... t3       the upper half of xmm<n>
    v0, f0                                       rax, the lowest float of xmm0
    upper 64 bits of v0                          the upper half of xmm0

So a call through a pointer or a table fits by itself, even if the two sides disagree about the types. A direct call is also
compared with the definition: a register that nobody set is 0, and it is reported (Notes).

As in the registers of the PS2, a 32-bit value is extended with its sign, also an unsigned one, and a function that gets
a structure by address copies it before it changes it.
"""
import re

from . import convention, ir
from .signatures import NUMBER, PAIR, Form, is_game_call, last_line, own_values, quiet_functions, structure, undisturbed, view

WITH_RESULT = re.compile(r"^  %[\w.]+ = (?:tail )?call [^@]*(@" + ir.NAME + r")\(")
NARROW_RESULT = re.compile(r"^  (%[\w.]+) = (?:tail )?call (?:i32|ptr) @")
COPY = "call void @llvm.memcpy.p0.p0.i32(ptr align {0} {1}, ptr align 1 {2}, i32 {3}, i1 false)"
NOTHING = ("undef", "poison", "zeroinitializer")


class Lines:
    """Collects new instructions and gives their results names."""

    def __init__(self):
        self.count, self.lines = 0, []

    def new(self, text):
        self.count += 1
        self.lines.append(f"  %gb.v{self.count} = {text}")
        return f"%gb.v{self.count}"

    def add(self, text):
        self.lines.append("  " + text)

    def take(self):
        lines, self.lines = self.lines, []
        return lines

    # A register of the PS2 in two parts: low is an i64, upper a vector of which only the upper half counts.

    def widen(self, kind, value, attributes=""):
        """A value of a simple type as an i64, the way it lies in a register."""
        if value in NOTHING or value in ("null", "false"):
            return "0"
        if value == "true":
            return "1"
        if kind == "ptr":
            return self.new(f"ptrtoint ptr {value} to i64")
        if kind == "double" or kind[0] == "<":
            return self.new(f"bitcast {kind} {value} to i64")
        if kind == "i64":
            return value
        unsigned = "zeroext" in attributes or kind == "i1"
        if re.fullmatch(r"-?\d+", value):  # IR writes constants with their sign
            return str(int(value) % (1 << int(kind[1:]))) if unsigned else value
        return self.new(f"{'zext' if unsigned else 'sext'} {kind} {value} to i64")

    def narrow(self, kind, value):
        """The text of the instruction that makes a value of a simple type from a register."""
        if kind == "ptr":
            return f"inttoptr i64 {value} to ptr"
        if kind == "double" or kind[0] == "<":
            return f"bitcast i64 {value} to {kind}"
        if kind == "i1":
            return f"icmp ne i64 {value}, 0"
        return f"add i64 {value}, 0" if kind == "i64" else f"trunc i64 {value} to {kind}"

    def split(self, kind, value):
        """A 128-bit value as (low, upper)."""
        if value in NOTHING or kind == "i128" and value == "0":
            return "0", "zeroinitializer"
        pair = value if kind == "<2 x i64>" else self.new(f"bitcast {kind} {value} to <2 x i64>")
        return self.new(f"extractelement <2 x i64> {pair}, i32 0"), self.new(f"bitcast <2 x i64> {pair} to <4 x float>")

    def join(self, low, upper):
        """<2 x i64> from the two parts."""
        pair = self.new(f"bitcast <4 x float> {upper} to <2 x i64>")
        return self.new(f"insertelement <2 x i64> {pair}, i64 {low}, i32 0")

    def load_structure(self, pointer, size):
        """The bytes of a structure of up to 8 bytes as they lie in a register."""
        if size == 0:
            return "0"
        value = self.new(f"load i{8 * size}, ptr {pointer}, align 1")
        return value if size == 8 else self.new(f"{'sext' if size == 4 else 'zext'} i{8 * size} {value} to i64")

    def store_structure(self, value, pointer, size):
        if size == 0:
            return
        if size < 8:
            value = self.new(f"trunc i64 {value} to i{8 * size}")
        self.add(f"store i{8 * size} {value}, ptr {pointer}, align 1")

    def pair(self, low, upper):
        """Both result registers."""
        first = self.new(f"insertvalue {PAIR} zeroinitializer, i64 {low}, 0")
        return self.new(f"insertvalue {PAIR} {first}, <4 x float> {upper}, 1")


# --- definitions ----------------------------------------------------------------------------------------------------

class Definition:
    """Rewrites one function: its head, its returns, and with the help of Caller the calls in it."""

    WIDER = re.compile(r"^(  %\S+ = )(?:zext|sext)(?: nneg)? i(?:1|8|16) (%\S+) to (i\d+)$")

    def __init__(self, function, form, types):
        self.function, self.form, self.types = function, form, types
        self.lines = Lines()
        self.raw = {}         # name of a result narrower than 32 bits -> the whole register it came in
        self.bytes = {}       # name of a bool parameter -> the byte it came in
        self.first = True     # nothing has used the argument registers yet
        self.held = {}        # value -> name of the register in which the function got it
        self.whole = {}       # the same for values that are the whole register: numbers of 32 or 64 bits and pointers
        self.kept = {}        # value -> place of the whole register that a call has left, see keep_results()
        self.slots = {}       # result of a call -> that place
        self.handed = None    # both result registers after the last call
        self.leaves = form.result == "v" and bool(form.handed)  # no result of its own, but calls: see left()
        self.tracks = self.leaves  # notes what each call leaves in v0 and f0
        self.returned = None  # the name of the result
        self.uses = None

    def rewrite(self, caller):
        f = self.function
        last = last_line(f) if self.form.handed and not self.leaves else None
        self.returned = f.body[-1].split()[-1] if f.body[-1].startswith("  ret ") else None
        count = len(f.parameters)
        renamed, back = self.parameters()
        new = [f"{count}:", *self.lines.take()]
        # `x = g();` where g returns nothing and calls nothing: x gets what the last call before has left.
        self.tracks |= any(match and (target := caller.target(ir.unquote(match[1]))) and target.back == "v"
                           for line in f.body if "call " in line for match in [WITH_RESULT.match(line)])
        if self.tracks:
            new[1:1] = [f"  %gb.left = alloca {PAIR}, align 16", f"  store {PAIR} zeroinitializer, ptr %gb.left, align 16"]
        text = "\n".join(f.body)
        if renamed:
            pattern = re.compile("%(" + "|".join(str(i) for i in range(count - 1, -1, -1)) + r")(?![\w.])")
            text = pattern.sub(lambda m: renamed.get(m[0], m[0]), text)
        self.text, body = text, text.split("\n")
        clean, self.held, self.whole = undisturbed(body, caller.quiet), own_values(body, self.held), own_values(body, self.whole, True)
        self.keep_results(body, caller)
        new[1:1] = [f"  {place} = alloca i64, align 8" for place in self.slots.values()]
        for i, line in enumerate(body):
            self.first = i in clean
            if "call " in line:
                call = ir.Call.parse(line)
                if call is None:
                    new.append(line)
                    continue
                if not is_game_call(call):
                    new.append(line)
                    continue
                new += caller.call(self, call, i == last)
            elif line.startswith("  ret "):
                new += self.returns(line, back)
            else:
                new.append(self.follow(line))
        f.body = new
        f.parameters = [ir.Value(kind, "", name) for kind, name in zip(self.form.types, self.form.names)]
        f.result = self.form.result_type
        f.prefix = re.sub(r"\b(?:signext|zeroext|noalias|nonnull|align \d+)(?: |$)", "", f.prefix).strip()

    def keep_results(self, body, caller):
        """`s32 a = f(); g(a);`: if f returns 64 bits, the register on the PS2 keeps them, whatever the source says about a, and g
        gets them. So the whole register is kept beside a variable that is written only once."""
        wide = {}
        for line in body:
            match = NARROW_RESULT.match(line)
            call = ir.Call.parse(line) if match else None
            if call and is_game_call(call) and call.callee[0] == "@":
                target = caller.target(ir.unquote(call.callee))
                if target and target.result == "l":
                    wide[match[1]] = match[1]
        if wide:
            values = {value: root for value, root in own_values(body, wide, True).items() if value != root}
            self.slots = {root: f"%gb.kept.{root[1:]}" for root in sorted(set(values.values()))}
            self.kept = {value: self.slots[root] for value, root in values.items()}

    def register(self, value):
        """The whole register that a value of the source stands for, or None."""
        if value in self.kept:
            return self.lines.new(f"load i64, ptr {self.kept[value]}, align 8")
        return self.whole.get(value)

    def parameters(self):
        """The instructions that take the arguments from their places. Returns {old name: new name} and, if a structure goes
        back in a register, (its shape, its place in memory)."""
        lines, form = self.lines, self.form
        renamed, back = {}, None
        places = iter(zip(form.places, form.kinds))
        for value in self.function.parameters:
            found = structure(value, self.types)
            if found and found[0] == "sret" and form.result != "h":
                place = lines.new(f"alloca {found[1]}, align {max(16, found[2].align)}")
                renamed[value.value], back = place, (found[2], place)
                continue
            place, kind = next(places)
            low, upper, number = self.incoming(place, kind)
            if found and kind == "r":
                # The caller may have passed the object itself instead of a copy: changes must stay in here.
                align = max(16, found[2].align)
                name = lines.new(f"alloca {found[1]}, align {align}")
                lines.add(COPY.format(align, name, lines.new(lines.narrow("ptr", low)), found[2].size))
            elif found and found[0] == "byval":
                content, size = {"f": (number, "float"), "q": (None, "<2 x i64>")}.get(kind, (low, "i64"))
                name = lines.new(f"alloca {size}, align 16")
                lines.add(f"store {size} {content or lines.join(low, upper)}, ptr {name}, align 16")
            elif kind == "f":
                name = number
            elif kind == "q":
                name = lines.join(low, upper)
                name = name if value.type == "<2 x i64>" else lines.new(f"bitcast <2 x i64> {name} to {value.type}")
            elif value.type == "i1":
                byte = lines.new(f"trunc i64 {low} to i8")
                name = lines.new(f"icmp ne i8 {byte}, 0")
                self.bytes[name] = byte
            else:
                name = low if value.type == "i64" else lines.new(lines.narrow(value.type, low))
            renamed[value.value] = name
            self.held[name] = str(place)
            if place.row == "a" and not found and value.type in ("i32", "i64", "ptr"):
                self.whole[name] = f"%gb.a{place.number}"
        return renamed, back

    def incoming(self, place, kind):
        """(i64, vector with the upper half, float) of a place, as far as the kind needs them."""
        lines, form = self.lines, self.form
        if place.row == "a":
            return f"%gb.a{place.number}", f"%gb.x{place.number}", None
        if place.row == "f":
            return None, None, self.own_float(place.number)
        name = f"%gb.s{place.number}"
        if kind == "f":
            return None, None, lines.new(f"bitcast i32 {lines.new(f'trunc i64 {name} to i32')} to float")
        if kind == "q":
            pair = lines.new(f"insertelement <2 x i64> zeroinitializer, i64 %gb.s{place.number + 1}, i32 1")
            return name, lines.new(f"bitcast <2 x i64> {pair} to <4 x float>"), None
        return name, None, None

    def own_float(self, number):
        name = f"%gb.x{number}"
        if self.form.vectors[number] != "float":
            name = self.lines.new(f"extractelement <4 x float> {name}, i32 0")
        return name

    def follow(self, line):
        """Other instructions. The PS2's compilers trust a narrow result: they use the whole register without extending it."""
        if " to i" in line and (self.raw or self.bytes):
            match = self.WIDER.match(line)
            if match and match[2] in self.raw:
                return match[1] + self.lines.narrow(match[3], self.raw[match[2]])
            if match and match[2] in self.bytes:
                byte = self.bytes[match[2]]
                return f"{match[1]}or i8 {byte}, 0" if match[3] == "i8" else f"{match[1]}zext i8 {byte} to {match[3]}"
        return line

    def left(self, pair):
        """v0 and f0 stay as a call has left them. A function without a result hands them on, on each way through it: a caller,
        or a table, may know more about it than its source (0036C778 is zlib's zalloc and says that it returns nothing)."""
        self.lines.add(f"store {PAIR} {pair}, ptr %gb.left, align 16")

    def returns(self, line, back):
        """The instructions for a "ret"."""
        lines, form = self.lines, self.form
        kind, value = "void", ""
        if line != "  ret void":
            kind, rest = ir.take_type(line[6:])
            value = ir.split_list(rest)[0]
        if self.leaves:
            pair = lines.new(f"load {PAIR}, ptr %gb.left, align 16")
            lines.add(f"ret {PAIR} {pair}")
        elif form.handed or form.result == "v":
            lines.add(f"ret {PAIR} {self.handed or 'zeroinitializer'}")
        elif form.result == "h":
            lines.add("ret i64 %gb.a0")
        elif back:
            shape, pointer = back
            if form.result == "f":
                lines.add(f"ret float {lines.new(f'load float, ptr {pointer}, align 4')}")
            elif form.result == "q":
                low, upper = lines.split("<2 x i64>", lines.new(f"load <2 x i64>, ptr {pointer}, align 16"))
                lines.add(f"ret {PAIR} {lines.pair(low, upper)}")
            else:
                lines.add(f"ret i64 {lines.load_structure(pointer, shape.size)}")
        elif form.result == "f":
            lines.add(f"ret float {'0.0' if value in NOTHING else value}")
        elif form.result == "q":
            low, upper = lines.split(kind, value)
            lines.add(f"ret {PAIR} {lines.pair(low, upper)}")
        elif value in self.raw or value in self.whole or value in self.kept:
            whole = self.raw.get(value) or self.register(value)
            lines.add(f"ret i64 {whole}")
        else:
            words = "zeroext" if "zeroext" in self.function.prefix else ""
            lines.add(f"ret i64 {lines.widen(kind, value, words)}")
        return lines.take()

    def is_used(self, name):
        """Does the function look at this value anywhere?"""
        if self.uses is None:
            self.uses = {}
            for number in NUMBER.findall(self.text):
                self.uses[number] = self.uses.get(number, 0) + 1
        return self.uses.get(name[1:], 2) > 1


# --- calls ----------------------------------------------------------------------------------------------------------

class Caller:
    """Rewrites the calls of a module and compares them with the definitions."""

    def __init__(self, types, context, own, quiet=()):
        self.types, self.context, self.own = types, context, own  # own: {name: Form} of the functions in this module
        self.quiet = quiet    # those that leave the argument registers alone
        self.forms = {}

    def target(self, name):
        """The form of the function that a direct call reaches, or None if nobody defines it."""
        if name not in self.forms:
            text = self.context.program.signature(name, self.context.source)
            self.forms[name] = Form(text) if text else self.own.get(name)
        return self.forms[name]

    def call(self, definition, call, last):
        """The new lines for a call. last: the function hands on its result."""
        lines = definition.lines
        name = ir.unquote(call.callee) if call.callee[0] == "@" else None
        mine = Form(view(call.arguments, call.type, self.types, self.context.old))
        given = Arguments(lines, mine)
        given.take(call, self.types)
        for number, value in given.source.items():
            whole = definition.register(value)
            if whole:  # it goes on as it came: all 64 bits, even if the source calls it an int. They may be more.
                given.integers[number] = whole
        target = self.target(name) if name else None
        notes = Notes(self.context, definition, name)
        if name:
            notes.compare(mine, target, call)
        else:
            notes.pointer(mine)
        form = mine
        if target and target.variadic:  # everything goes over, not only what the definition names
            form = Form(f"{mine.letters}>{target.back}")
        elif target:
            form = target
        if definition.first:
            self.own_registers(definition, given, form, mine)
        # Look at the register that the source wants to see, even if the function does not say that it leaves something there.
        empty = target is not None and target.back == "v"  # it leaves v0 and f0 alone
        keeps = definition.tracks and not empty  # after it v0 or f0 may hold something of value
        other = last or keeps or mine.result == "q" or (mine.result == "f") != (form.result == "f")
        outside = name is None or self.context.address(name) is not None  # a call inside of the module has to fit exactly
        kind = PAIR if other and outside else form.result_type
        words = call.keyword.replace("musttail ", "tail ").replace("notail ", "")
        text = f"{words} {kind} {call.callee}({', '.join(given.fill(form))}){call.suffix}"
        result = lines.new(text)
        if mine.result in "vh" and not last and not keeps:
            return lines.take()
        if empty and definition.tracks and mine.result not in "vh":
            kind, result = PAIR, lines.new(f"load {PAIR}, ptr %gb.left, align 16")
        low, upper, number = self.registers(lines, kind, result)
        if keeps and (outside or form.handed):  # the original has the functions without an address in their callers
            definition.left(result if kind == PAIR else lines.pair(low, upper))
        if last:
            if kind == PAIR:
                definition.handed = result
            else:
                if number != "0.0":
                    upper = lines.new(f"insertelement <4 x float> zeroinitializer, float {number}, i32 0")
                definition.handed = lines.pair(low, upper)
        self.result(definition, call, mine, low, upper, number)
        return lines.take()

    def own_registers(self, definition, given, form, mine):
        """Before its first call a function still has its own arguments in the registers. What the call does not set goes on
        to the next function like this. Nobody knows what a function behind a pointer wants, so there everything goes on."""
        own = definition.form
        if form is mine:
            if own.slots or form.slots:
                return
            for i in range(own.integers):
                if i not in given.integers:
                    given.integers[i] = f"%gb.a{i}"
                    if i in own.uppers:
                        given.uppers[i] = f"%gb.x{i}"
            for i in own.uppers - set(given.uppers):
                if definition.held.get(given.source.get(i)) == convention.ARGUMENT_REGISTERS[i]:
                    given.uppers[i] = f"%gb.x{i}"
            for i in own.floats - set(given.floats):
                given.floats[i] = definition.own_float(i)
            form.widen(len(given.integers), given.uppers, given.floats)
            return
        for i in range(form.integers):
            if i not in given.integers and i < own.integers:
                given.integers[i] = f"%gb.a{i}"
                if i in own.uppers:
                    given.uppers[i] = f"%gb.x{i}"
        for i in form.uppers - set(given.uppers):
            if i in own.uppers and definition.held.get(given.source.get(i)) == convention.ARGUMENT_REGISTERS[i]:
                given.uppers[i] = f"%gb.x{i}"
        for i in form.floats - set(given.floats):
            if i in own.floats:
                given.floats[i] = definition.own_float(i)

    @staticmethod
    def registers(lines, kind, result):
        """(v0, its upper half, f0) after a call."""
        if kind == "i64":
            return result, "zeroinitializer", "0.0"
        if kind == "float":
            return "0", "zeroinitializer", result
        upper = lines.new(f"extractvalue {PAIR} {result}, 1")
        return lines.new(f"extractvalue {PAIR} {result}, 0"), upper, lines.new(f"extractelement <4 x float> {upper}, i32 0")

    def result(self, definition, call, mine, low, upper, number):
        """Gives the result the name and the type that the source expects."""
        lines, back = definition.lines, mine.result
        found = structure(call.arguments[0], self.types) if call.arguments and back != "h" else None
        if found and found[0] == "sret":  # a structure in a register: the source has a place for it in memory
            pointer = call.arguments[0].value
            if back == "f":
                lines.add(f"store float {number}, ptr {pointer}, align 1")
            elif back == "q":
                lines.add(f"store <2 x i64> {lines.join(low, upper)}, ptr {pointer}, align 1")
            else:
                lines.store_structure(low, pointer, found[2].size)
        elif not call.result:
            return
        elif back == "f":
            lines.add(f"{call.result} = select i1 true, float {number}, float 0.0")
        elif back == "q":
            lines.add(f"{call.result} = bitcast <2 x i64> {lines.join(low, upper)} to {call.type}")
        else:
            if call.type in ("i1", "i8", "i16"):
                definition.raw[call.result] = low
            else:  # g(f()): the next function gets the register as f() left it
                definition.whole[call.result] = low
                if call.result in definition.slots:
                    lines.add(f"store i64 {low}, ptr {definition.slots[call.result]}, align 8")
            lines.add(f"{call.result} = {lines.narrow(call.type, low)}")


class Arguments:
    """The arguments of a call, sorted into the places of the PS2."""

    def __init__(self, lines, form):
        self.lines, self.form = lines, form
        self.integers, self.uppers, self.floats, self.slots = {}, {}, {}, {}
        self.source = {}  # number of an integer register -> the value of the source that goes there

    def take(self, call, types):
        places = iter(zip(self.form.places, self.form.kinds))
        for a in call.arguments:
            found = structure(a, types)
            if found and found[0] == "sret" and self.form.result != "h":
                continue
            place, kind = next(places)
            low, upper, number = self.parts(a, kind, found if found and found[0] == "byval" else None)
            if place.row == "f":
                self.floats[place.number] = number
            elif place.row == "a":
                self.integers[place.number] = low
                if kind in "wlpr":  # not the content of a structure
                    self.source[place.number] = a.value
                if kind == "q":
                    self.uppers[place.number] = upper
            elif kind == "f":
                word = self.lines.new(f"bitcast float {number} to i32")
                self.slots[place.number] = self.lines.new(f"zext i32 {word} to i64")
            else:
                self.slots[place.number] = low
                if kind == "q":
                    pair = self.lines.new(f"bitcast <4 x float> {upper} to <2 x i64>")
                    self.slots[place.number + 1] = self.lines.new(f"extractelement <2 x i64> {pair}, i32 1")

    def parts(self, a, kind, found):
        """(low, upper, float) of one argument."""
        lines = self.lines
        if found and kind != "r":
            if kind == "f":
                return None, None, lines.new(f"load float, ptr {a.value}, align 1")
            if kind == "q":
                return *lines.split("<2 x i64>", lines.new(f"load <2 x i64>, ptr {a.value}, align 1")), None
            return lines.load_structure(a.value, found[2].size), None, None
        if kind == "f":
            return None, None, "0.0" if a.value in NOTHING else a.value
        if kind == "q":
            return *lines.split(a.type, a.value), None
        return lines.widen(a.type, a.value, a.attributes), None, None

    def fill(self, form):
        """The arguments in the order of the form's types. What nobody has set is 0."""
        texts = [f"i64 {self.integers.get(i, 0)}" for i in range(form.integers)]
        for i, kind in enumerate(form.vectors):
            number = self.floats.get(i, "0.0")
            if kind == "float":
                texts.append(f"float {number}")
                continue
            vector = self.uppers.get(i, "zeroinitializer")
            if i in form.floats:
                vector = self.lines.new(f"insertelement <4 x float> {vector}, float {number}, i32 0")
            texts.append(f"<4 x float> {vector}")
        return texts + [f"i64 {self.slots.get(i, 0)}" for i in range(form.slots)]


# --- reports --------------------------------------------------------------------------------------------------------

class Notes:
    """Compares a call with the definition, for the reports. context.calls gets [function, called function, what, detail]."""

    def __init__(self, context, definition, name):
        self.context, self.definition, self.name = context, definition, name

    def tell(self, what, detail=""):
        self.context.calls.append([self.definition.function.name, self.name or "", what, detail])

    def count(self, what):
        self.context.counts[what] = self.context.counts.get(what, 0) + 1

    def pointer(self, mine):
        self.count("through a pointer")
        if not mine.kinds:
            own = self.definition.form
            handed = self.definition.first and (own.integers or own.floats)
            self.tell("a call through a pointer passes nothing" + (", the function's own arguments go on" if handed else ""))

    def compare(self, mine, target, call):
        self.count("direct")
        if target is None:
            self.count("direct, nobody defines the function")
            return
        if (mine.kinds, mine.result, mine.bits) == (target.kinds, target.result, target.bits):
            self.count("the same view")
            return
        fits = self.compare_arguments(mine, target)
        fits = self.compare_result(mine, target, call) and fits
        self.count("another view, fits by register" if fits else "does not fit")
        if fits:
            self.count("fits: " + difference(mine, target))

    def compare_arguments(self, mine, target):
        given = dict(zip(mine.places, mine.kinds))
        own, first, fits = self.definition.form, self.definition.first, True
        for place, kind, letter in zip(target.places, target.kinds, target.letters):
            have = given.get(place)
            if letter.isupper():
                continue  # the function never looks at it
            if have is None:
                goes_on = first and (place.number < own.integers if place.row == "a" else
                                     place.row == "f" and place.number in own.floats)
                self.tell("an argument is not passed" + (", the function's own goes on" if goes_on else ", it is 0"), str(place))
                fits = False
            elif kind in "qx" and have not in "qx" and (kind == "q" or place.number in own.uppers):
                self.tell("128 bits handed on through a narrower parameter" if first and place.number in own.uppers else
                          "128 bits wanted, fewer passed", f"{place} is {convention.KINDS[have]}")
                fits = fits and place.number in own.uppers
        return fits

    def compare_result(self, mine, target, call):
        """False if the call uses something that the function does not leave."""
        want, have = mine.result, target.handed if target.handed and target.handed != "?" else target.result
        if want in "vh" or call.result and not self.definition.is_used(call.result):
            return True
        if have == "v":  # by itself, or because it only hands on what another one leaves
            last = self.definition.form.handed == "v" and call.result == self.definition.returned
            self.tell("returns what a function without a result has left" if last else
                      "uses the result of a function that returns nothing")
            return False
        if target.handed and target.result == "v":
            self.tell("the function declares no result; " + ("what the last call in it has left is used" if have == "?" else
                                                             "the one of the function it calls last is used"))
            return True
        if (want == "f") != (have == "f"):
            self.tell("wants the result in the other kind of register", f"{convention.KINDS[want]} from "
                                                                               f"{convention.KINDS[have]}")
            return False
        if want == "q" and have != "q":
            self.tell("128 bits of result wanted, fewer returned", convention.KINDS[have])
            return False
        if mine.bits and mine.bits != target.bits:
            self.tell("a result is declared narrower than it is, the whole register is used", f"{mine.bits} bits")
        return True


def difference(mine, target):
    """In which way do two views that fit differ?"""
    plain = lambda form: form.kinds.replace("x", "w")
    a, b = plain(mine), plain(target)
    if a == b:
        return "only the result, which is not used or narrower" if mine.result != target.result else "width of the result"
    if a.replace("p", "w").replace("l", "w") == b.replace("p", "w").replace("l", "w"):
        return "pointer or number, 32 or 64 bits"
    if a.replace("h", "p") == b.replace("h", "p"):
        return "the place for the result is an ordinary argument on one side"
    if sorted(a) == sorted(b):
        return "order of the arguments"
    if a.replace("r", "p").replace("s", "w") == b.replace("r", "p").replace("s", "w"):
        return "structure on one side, its address or a number on the other"
    if len(a) != len(b):
        return "more arguments than the function takes" if len(a) > len(b) else "fewer, but the function does not use them"
    return "other types"


# --- variable arguments ---------------------------------------------------------------------------------------------

VA_ARG = re.compile(r"^  (%\S+) = va_arg ptr (%\S+), (.*)$")
SLOTS = 32


def variable_arguments(function):
    """va_list is a pointer into a row of slots of 8 bytes, as on the PS2, where a function saves its argument registers in
    front of the arguments on the stack. gb_va_slots() in game/fixes/support.c makes this row."""
    if not any("va_arg ptr" in line or "@llvm.va_" in line for line in function.body):
        return
    body, count = [], 0
    if any("@llvm.va_start" in line for line in function.body):
        body = ["  %gb.list = alloca [4 x i32], align 16", f"  %gb.slots = alloca [{SLOTS} x i64], align 16"]
    for line in function.body:
        match = VA_ARG.match(line)
        count += 1
        if match:
            name, place, kind = match.groups()
            body += [f"  %gb.va{count} = load ptr, ptr {place}, align 4",
                     f"  %gb.vn{count} = getelementptr i8, ptr %gb.va{count}, i32 {16 if convention.scalar(kind) == 'q' else 8}",
                     f"  store ptr %gb.vn{count}, ptr {place}, align 4",
                     f"  {name} = load {kind}, ptr %gb.va{count}, align 8"]
        elif "@llvm.va_start" in line:
            place = ir.Call.parse(line).arguments[0].value
            body += ["  call void @llvm.va_start.p0(ptr %gb.list)",
                     f"  call void @gb_va_slots(ptr %gb.list, ptr %gb.slots, i32 {SLOTS})",
                     f"  store ptr %gb.slots, ptr {place}, align 4"]
        elif "@llvm.va_copy" in line:
            to, source = (a.value for a in ir.Call.parse(line).arguments)
            body += [f"  %gb.va{count} = load ptr, ptr {source}, align 4", f"  store ptr %gb.va{count}, ptr {to}, align 4"]
        elif "@llvm.va_end" not in line:
            body.append(line)
    function.body = body


def calls(module, context):
    """The pass."""
    types = convention.Types(module)
    # passes.set_apart has renamed functions of the source that are called like one of game/ee/
    forms = {f.name: Form(context.program.own_signature(f.name.removeprefix("own."), context.source))
             for f in module.functions if f.body is not None}
    caller = Caller(types, context, forms, quiet_functions(module, lambda name: context.address(name) is None))
    for f in module.functions:
        if f.body is not None:
            variable_arguments(f)
            Definition(f, forms[f.name], types).rewrite(caller)
