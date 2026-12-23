"""Results of asm statements that are wider than the variable that takes them.

A comparison of 128 bits ends in 64: ppach leaves 16 bits for each of the four words, and nor turns them round. Some sources
keep that in an int. On the PS2 the variable is the register, so the next instruction still sees all 64 bits. Here the
upper half would be gone, and two names that differ only behind their eighth letter would be the same.

So such a statement is asked for 64 bits, and a second variable beside the source's own carries them to the places where the
original looks at the whole register: a comparison, the operand of the next asm statement, `~x`, and the result of an inline
function that hands the value on. Everything else keeps using the 32 bits.
"""
import re

from . import ir

# Instructions of 64 bits. ppach always fills them; the others only if one of their operands does.
ALWAYS, IF_WIDE = {"ppach"}, {"nor", "not", "and", "or", "xor"}
WIDE_TYPE = re.compile(r"i64|i128|<")

VALUE = r"%[-\w.$]+"
STORE = re.compile(rf"^(\s*)store (volatile )?i32 (\S+), ptr ({VALUE}), align \d+(.*)$")
LOAD = re.compile(rf"^(\s*)({VALUE}) = load (volatile )?i32, ptr ({VALUE}), align \d+")
LOGIC = re.compile(rf"^(\s*)({VALUE}) = (xor|and|or) (?:disjoint )?i32 (\S+), (\S+)$")
COMPARE = re.compile(rf"^(\s*{VALUE} = icmp (?:samesign )?\w+) i32 (\S+), (\S+)$")
RETURN = re.compile(rf"^(\s*)ret i32 ({VALUE})$")
ROOM = re.compile(rf"^\s*({VALUE}) = alloca i32, align \d+$")
USE = re.compile(rf"({VALUE})(?![-\w.$])")
INSTRUCTION = re.compile(r"^\s*([a-z][\w.]*)\s+(?:\$0|\$\{0[^}]*\})(?!\d)")


def last_instruction(template):
    """The instruction that gives an asm statement its result, the first operand."""
    found = None
    for line in re.split(r"\\0A|\n|;", template.replace("\\09", " ")):
        match = INSTRUCTION.match(line)
        found = match[1] if match else found
    return found


def wide_statement(call, wide):
    """Does this asm statement fill 64 bits while the source takes 32?"""
    if call.type != "i32":
        return False
    name = last_instruction(ir.ASM.match(call.callee)[2])
    return name in ALWAYS or name in IF_WIDE and any(WIDE_TYPE.match(a.type) or a.value in wide for a in call.arguments)


class Function:
    """What is wide in one function: values, and variables that take one."""

    def __init__(self, function, givers):
        self.function, self.givers = function, givers
        self.values, self.places, self.returns = set(), set(), False
        rooms = {m[1] for line in function.body if " = alloca i32" in line and (m := ROOM.match(line))}
        for line in function.body:  # a variable whose address goes elsewhere cannot be followed
            if not (ROOM.match(line) or STORE.match(line) or LOAD.match(line)):
                rooms.difference_update(USE.findall(line))
        self.rooms = rooms
        size = -1
        while size != len(self.values) + len(self.places):  # a loop may use a variable above the line that fills it
            size = len(self.values) + len(self.places)
            for line in function.body:
                self.look(line)

    def look(self, line):
        if match := STORE.match(line):
            if match[3] in self.values and match[4] in self.rooms:
                self.places.add(match[4])
        elif match := LOAD.match(line):
            if match[4] in self.places:
                self.values.add(match[2])
        elif match := LOGIC.match(line):
            if match[4] in self.values or match[5] in self.values:
                self.values.add(match[2])
        elif match := RETURN.match(line):
            self.returns = self.returns or match[2] in self.values
        elif " call " in line and (" asm " in line or self.givers) and (call := ir.Call.parse(line)):
            asm = call.callee.startswith("asm ")
            if wide_statement(call, self.values) if asm else call.result and call.callee in self.givers:
                self.values.add(call.result)


def other(value):
    """The name of the 64 bits that belong to a value or a variable of 32."""
    return "%gb.whole." + value[1:]


def rewrite(function, seen, returns):
    """Writes the function again. `returns`: its own result has 64 bits from now on."""
    body = []

    def whole(value, indent):
        """The 64 bits of an operand: known, a constant, or the 32 bits extended with their sign."""
        if value in seen.values:
            return other(value)
        if value[0] != "%":
            return value
        body.append(f"{indent}{other(value)}.{len(body)} = sext i32 {value} to i64")
        return f"{other(value)}.{len(body) - 1}"

    for line in function.body:
        if (match := ROOM.match(line)) and match[1] in seen.places:
            body += [line, f"  {other(match[1])} = alloca i64, align 8"]
        elif (match := STORE.match(line)) and match[4] in seen.places:
            body.append(line)
            body.append(f"{match[1]}store {match[2] or ''}i64 {whole(match[3], match[1])}, ptr {other(match[4])}, align 8{match[5]}")
        elif (match := LOAD.match(line)) and match[2] in seen.values:
            body += [line, f"{match[1]}{other(match[2])} = load {match[3] or ''}i64, ptr {other(match[4])}, align 8"]
        elif (match := LOGIC.match(line)) and match[2] in seen.values:
            a, b = whole(match[4], match[1]), whole(match[5], match[1])
            body += [line, f"{match[1]}{other(match[2])} = {match[3]} i64 {a}, {b}"]
        elif (match := COMPARE.match(line)) and (match[2] in seen.values or match[3] in seen.values):
            a, b = whole(match[2], "  "), whole(match[3], "  ")
            body.append(f"{match[1]} i64 {a}, {b}")
        elif (match := RETURN.match(line)) and returns:
            body.append(f"{match[1]}ret i64 {whole(match[2], match[1])}")
        elif " call " in line and (call := ir.Call.parse(line)):
            asm = call.callee.startswith("asm ")
            taken = asm and any(a.type == "i32" and a.value in seen.values for a in call.arguments)
            if taken:
                for a in call.arguments:
                    if a.type == "i32" and a.value in seen.values:
                        a.type, a.value = "i64", other(a.value)
            tied = taken and call.type == "i32" and re.search(r"(^|,)0(,|$)", ir.ASM.match(call.callee)[3])
            if call.result in seen.values or tied:
                name, call.result, call.type = call.result, other(call.result), "i64"
                body += [str(call), f"{call.indent}{name} = trunc i64 {call.result} to i32"]
            else:
                body.append(str(call) if taken else line)
        else:
            body.append(line)
    function.body = body


def wide_results(module, context):
    """The pass. Inline functions that hand such a value on get a result of 64 bits as well."""
    if not any(" asm " in line for f in module.functions for line in f.body or ()):
        return
    defined = [f for f in module.functions if f.body is not None]
    inside = {"@" + ir.quote(f.name) for f in defined if f.result == "i32" and "internal" in f.prefix.split()}
    givers, before = set(), None
    while before != givers:
        before = set(givers)
        seen = {f.name: Function(f, givers) for f in defined}
        givers |= {name for f in defined if seen[f.name].returns and (name := "@" + ir.quote(f.name)) in inside}
    for f in defined:
        returns = "@" + ir.quote(f.name) in givers
        if seen[f.name].values:
            rewrite(f, seen[f.name], returns)
            context.note(f, "whole register")
        if returns:
            f.result = "i64"
