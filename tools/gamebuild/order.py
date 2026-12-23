"""The order in which the old compiler works out assignments and arguments.

C leaves both open, and clang decides otherwise than EE GCC. It shows if two parts of a statement call something, or if one
changes what the other reads. (Checked with x040921, about fifty forms, C and C++, -Os and -O2, and a few with the others.)

Assignments. In `a->b = f()` f has to be called, and the place of b has to be found. clang calls first. The old compiler:

    left side                                   right side               begins with
    member, element of an array                 anything                 the place
    *p, p[i], a cast of an address              only a call              the call
    *p, p[i], a cast of an address              a call and more, new,    the place
                                                an inline function
    anything                                    a structure from a call  the place
    x op= f(), and an operator= of a class      anything                 the place

Arguments. Both go from left to right, with one exception. EE GCC 3.2 tries to make a jump of each call (a "sibling call"), and for that
it works some arguments out beforehand: those that contain the code of an inline function, the last of them first. So
`f(g(), small(1), small(2))` is small(2), small(1), g(). It does not try this
    for a call that is itself part of an argument of another call,
    while an object with a destructor is alive,
    with -fno-optimize-sibling-calls. The older compilers never do it.

clang writes each part in one piece, so whole pieces of lines change places. Their values get new names, because LLVM wants
numbered names to stand in order.
"""
import re

from . import ir
from .signatures import calls_game, is_game_call

DEFINED = re.compile(r"^  (%[\w.]+) = ")
NAME = re.compile(r"%[\w.]+")
ALLOCA = re.compile(r"^  (%[\w.]+) = alloca ")
STORE = re.compile(r"^  store (?:volatile )?(.*), ptr (%[\w.]+), align \d+$")
COPY = re.compile(r"^  call void @llvm\.memcpy\.p0\.p0\.i32\(ptr [^%,]*(%[\w.]+), ptr [^%,]*(%[\w.]+), ")
OPERATOR = re.compile(r"@_ZN\w*?(?:aS|pL|mI|mL|dV|rM|aN|oR|eO|lS|rS)E")
NEW = re.compile(r"@_Zn[wa]|@_ZN\w*?n[wa]E")
MEMBER = re.compile(r" = getelementptr [^(]*?(?:%\"?(?:struct|class|union)\.|\[\d+ x )")
LABEL = re.compile(r"^" + ir.NAME + r":")
DESTRUCTOR = re.compile(r" call .*@_ZN\w*?D[012]Ev\(ptr [^%,)]*(%[\w.]+)")


class Block:
    """A piece of code without jumps, as lines."""

    def __init__(self, lines, inline, function, first, jumps):
        """inline: a function that says whether a function of this name is one that the old compiler put into its callers. function:
        all lines of the function, of which this block begins with number first. jumps: does the compiler make jumps of calls?"""
        self.lines, self.inline, self.function, self.first, self.jumps = lines, inline, function, first, jumps
        self.rooms = {m[1] for m in map(ALLOCA.match, function) if m}  # the variables and structures on the stack
        self.moved = []  # names of values whose lines were moved
        self.made = {}   # name -> number of its line, for the lines before the one at hand

    def needs(self, text):
        """The numbers of all lines that the names in a piece of text depend on."""
        found, todo = set(), NAME.findall(text)
        while todo:
            i = self.made.get(todo.pop())
            if i is not None and i not in found and " = alloca " not in self.lines[i] and " = phi " not in self.lines[i]:
                found.add(i)
                todo += NAME.findall(self.lines[i].split(" = ", 1)[1])
        return found

    def writer(self, place, before):
        """The number of the line with the call that writes its result, a structure, to this place."""
        for i in range(before - 1, -1, -1):
            if "sret(" in self.lines[i] and re.search(r"\(ptr [^%]*sret\((?:%\"[^\"]*\"|[^()])*\)[^%]*" + re.escape(place) + r"[,)]", self.lines[i]):
                return i
        return None

    def right_side(self, text, before):
        """The lines of an expression, with the calls that fill the structures that it names."""
        lines = self.needs(text)
        for name in NAME.findall(text):
            i = self.writer(name, before)
            if i is not None and not self.is_variable(name, i, before):
                lines |= {i} | self.needs(self.lines[i])
        return lines

    def with_structures(self, lines, first, right):
        """These lines, and those behind line first that fill the structures which they use. What belongs to the right side stays there."""
        found, todo = set(lines), list(lines)
        while todo:
            n = todo.pop()
            rooms = self.rooms.intersection(NAME.findall(self.lines[n]))
            for k in range(first + 1, n):
                if k not in found and k not in right and any(self.mentions(self.lines[k], room) for room in rooms):
                    more = {k} | {m for m in self.needs(self.lines[k]) if m > first} - right
                    todo += more - found
                    found |= more
        return found

    @staticmethod
    def start(lines, i):
        """Where the piece of code begins that ends with line i. What an expression needs from further above (`this`) does not
        belong to it."""
        while i - 1 in lines:
            i -= 1
        return i

    def arrange(self):
        """Puts all statements into the old order."""
        for i in range(len(self.lines)):
            found = self.assignment(i)
            if found and found[2]:
                self.place_first(i, *found[:2])
            self.made.update((m[1], i) for m in [DEFINED.match(self.lines[i])] if m)
        if self.jumps and any(map(self.built_in, self.lines)):
            calls = [(i, parts) for i, line in enumerate(self.lines) if "call " in line and (parts := self.parts(i, line))]
            for i, parts in calls:
                if not any(other[0][0] <= i < end for end, other in calls if end > i):
                    self.arguments(i, parts)

    def change(self, first, end, lines):
        """New lines from first to end. Values that are made there may stand in another order now."""
        self.lines[first:end] = lines
        for n in range(first, end):
            match = DEFINED.match(self.lines[n])
            if match:
                self.moved.append(match[1])
                self.made[match[1]] = n

    # --- assignments ------------------------------------------------------------------------------------------------

    def assignment(self, i):
        """(name of the place, lines of the right side, has the place to come first?) if line i assigns something."""
        line = self.lines[i]
        store = STORE.match(line)
        if store:
            value = store[1].rsplit(" ", 1)[-1]
            made = self.made.get(value)
            only_a_call = made is not None and calls_game(self.lines[made]) and not NEW.search(self.lines[made]) \
                and not self.built_in(self.lines[made])
            place = self.made.get(store[2])
            member = place is not None and MEMBER.search(self.lines[place]) is not None
            return store[2], self.needs(value), member or not only_a_call
        copy = COPY.match(line)
        if copy:
            return copy[1], self.right_side(copy[2], i), True
        if OPERATOR.search(line):
            call = ir.Call.parse(line)
            if call and len(call.arguments) > 1 and call.arguments[0].value[:1] == "%":
                return call.arguments[0].value, self.right_side(" ".join(a.value for a in call.arguments[1:]), i), True
        return None

    def place_first(self, i, name, right):
        place = self.needs(name)
        right = right - place
        calls = [n for n in right if calls_game(self.lines[n])]
        if not calls:
            return
        late = sorted(self.with_structures([n for n in place if n > min(calls)], min(calls), right))
        if not any(" = load " in self.lines[n] or calls_game(self.lines[n]) for n in late):
            return  # it does not matter when an address is added up
        parts = self.parts(min(calls), self.lines[min(calls)])  # the call begins with its arguments
        start = min(self.start(right, min(calls)), *(first for first, _ in parts[:1]), min(calls))
        if any(start <= self.made.get(used, -1) and self.made[used] not in late for n in late for used in NAME.findall(self.lines[n])):
            return  # the place depends on the right side
        self.change(start, i, [self.lines[n] for n in late] + [self.lines[n] for n in range(start, i) if n not in late])

    # --- arguments --------------------------------------------------------------------------------------------------

    def built_in(self, line):
        call = ir.Call.parse(line) if "call " in line else None
        return call is not None and call.callee[0] == "@" and self.inline(ir.unquote(call.callee))

    def parts(self, i, line):
        """The arguments of a call that need lines of their own, as (first line, behind the last one), if it is a call for the old
        compiler too. Together they are the lines above the call without a gap: what lies further up is another statement."""
        call = ir.Call.parse(line)
        if call is None or not is_game_call(call) or self.built_in(line):
            return []
        needed = [self.for_argument(a.value, i) for a in call.arguments if a.value[:1] == "%" and "sret(" not in a.attributes]
        top = i
        while any(top - 1 in lines for lines in needed):
            top -= 1
        parts, end = [], top
        for lines in needed:
            lines = [n for n in lines if n >= top]
            if lines:
                if min(lines) != end or max(lines) + 1 - end != len(lines):
                    return []  # not one piece after the other
                end += len(lines)
                parts.append((min(lines), end))
        return parts

    def for_argument(self, value, i):
        """The lines before line i that make a value: what its names need, and what fills the structures on the way."""
        found, todo = set(), [(value, i)]
        while todo:
            name, user = todo.pop()
            if name in self.rooms:  # only calls and copies get structures; what is loaded is a variable, set by another statement
                last = next((n for n in range(user - 1, -1, -1) if self.mentions(self.lines[n], name)), None)
                lines = set() if last is None or " = load " in self.lines[user] or self.is_variable(name, last, user) else {last}
            elif name in self.made and " = phi " not in self.lines[self.made[name]]:
                lines = {self.made[name]}
                if NEW.search(self.lines[self.made[name]]):  # with the constructor behind it
                    lines |= {n for n in range(self.made[name], user) if self.mentions(self.lines[n], name)}
            else:
                lines = set()
            for n in lines - found:
                found.add(n)
                todo += [(used, n) for used in NAME.findall(self.lines[n].split(" = ", 1)[-1]) if used != name]
        return found

    def is_variable(self, name, last, i):
        """Is this a variable of the source? A structure for one statement is filled by one line, used by one, and destroyed."""
        others = [line for line in self.function if self.mentions(line, name)]
        for n in (last, i):
            if self.lines[n] in others:
                others.remove(self.lines[n])
        return not all(DESTRUCTOR.search(line) for line in others)

    def alive(self, first, i):
        """Is there an object from before line first that is destroyed only after line i?"""
        before, after = self.function[:self.first + first], self.function[self.first + i + 1:]
        names = {m[1] for line in after if "call " in line and (m := DESTRUCTOR.search(line))}
        return any(self.mentions(line, name) for name in names for line in before)

    def arguments(self, i, parts):
        texts = [self.lines[a:b] for a, b in parts]
        inside = [any(map(self.built_in, text)) for text in texts]
        busy = [any(" = load " in x or self.built_in(x) or calls_game(x) for x in text) for text in texts]
        order = [n for n in reversed(range(len(parts))) if inside[n]] + [n for n in range(len(parts)) if not inside[n]]
        if not any(inside) or sum(busy) < 2 or order == sorted(order) or self.alive(parts[0][0], i):
            return
        for (first, behind), text in zip(parts, texts):  # each part may only use what it makes itself, or what was there before
            if any(parts[0][0] <= self.made.get(used, -1) < i and not first <= self.made[used] < behind
                   for x in text for used in NAME.findall(x)):
                return
        self.change(parts[0][0], i, [x for n in order for x in texts[n]])

    @staticmethod
    def mentions(line, name):
        return re.search(re.escape(name) + r"(?![\w.])", line) is not None and " = alloca " not in line


def fills(line, room):
    """Does this line put something into a structure or variable on the stack?"""
    end = re.escape(room) + r"(?![\w.])"
    return re.search(r"sret\((?:%\"[^\"]*\"|[^()])*\)[^%]*" + end + r"|^  store .*, ptr " + end + r"|@llvm\.mem\w+\S*\(ptr [^%,]*" + end +
                     r"|@_ZN\w*?C[12]E\w*\(ptr [^%,)]*" + end, line) is not None


def check(old, new):
    """No line may use a structure or variable on the stack before the line that fills it. Raises an error, because the result would
    be a program that does something else."""
    if sorted(old) != sorted(new):
        raise ValueError("the order of work: a line got lost")
    place = {}
    for n, line in enumerate(new):
        place.setdefault(line, []).append(n)
    place = [place[line].pop(0) for line in old]
    rooms = {m[1] for m in map(ALLOCA.match, old) if m}
    last = {}  # room -> number of the last line that mentions it
    for n, line in enumerate(old):
        for room in rooms.intersection(NAME.findall(line)) if " = alloca " not in line else ():
            before = last.get(room)
            if before is not None and place[before] > place[n] and fills(old[before], room):
                raise ValueError(f"the order of work: {room} is used before it is filled: {line.strip()[:120]}")
            last[room] = n


def old_order(module, context):
    """The pass."""
    own = {f.name for f in module.functions if f.body is not None}
    known = {}

    def inline(name):
        if name not in known:
            known[name] = name in own and context.address(name) is None
        return known[name]

    for function in module.functions:
        if function.body is None or not any("call " in line for line in function.body):
            continue
        body, block, moved = [], [], []
        for line in [*function.body, None]:
            if line is None or LABEL.match(line):
                part = Block(block, inline, function.body, len(body), not (context.old or context.no_jumps))
                part.arrange()
                body += part.lines
                moved += part.moved
                block = []
            if line is not None:
                block.append(line)
        if moved:
            check(function.body, body)
            new = {name: f"%gb.moved.{name[1:]}" for name in moved}
            function.body = [NAME.sub(lambda m: new.get(m[0], m[0]), line) for line in body]
            context.note(function, "order")
