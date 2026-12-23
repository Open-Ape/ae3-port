"""Pointers to member functions, stored the way the game stores them.

Both compilers use two numbers, but they put the mark "this is a virtual function" in different places:

                          EE GCC 3.2                            clang
    ordinary function     { function, 2 * distance }            { function, distance }
    virtual function      { place in the table, 2 * distance + 1 }  { place in the table + 1, distance }

`distance` is what has to be added to `this`. (Checked with x040921; the null pointer is { 0, 0 } on both sides, and both
look only at the first number to recognise it.) The game's tables and objects hold the first form, and functions written in
C read it, so the code that clang writes for calls, constants and conversions is changed to it.

In the IR such a pointer has the type { i32, i32 }. Without optimisation clang writes each use in one way only; anything
else stops the build of this source with a message.
"""
import re

PART = re.compile(r"^  (%[\w.]+) = extractvalue \{ i32, i32 \} (%[\w.]+), ([01])$")
CONSTANT = re.compile(r"\{ i32, i32 \} \{ i32 (ptrtoint \(ptr @(?:\"[^\"]*\"|[-\w$.]+) to i32\)|-?\d+), i32 (-?\d+) \}")


def constant(match):
    """The constant &Class::function."""
    first, distance = match[1], int(match[2])
    if first[0] == "p":
        return f"{{ i32, i32 }} {{ i32 {first}, i32 {2 * distance} }}"
    place = int(first)
    if place % 2 == 0:
        raise ValueError(f"no pointer to a member function: {match[0]}")
    return f"{{ i32, i32 }} {{ i32 {place - 1}, i32 {2 * distance + 1} }}"


def member_pointers(module, context):
    """The pass. C has no such pointers."""
    if not context.source.endswith(".cpp"):
        return
    for v in module.globals:
        if v.value and "{ i32, i32 }" in v.value:
            v.value = CONSTANT.sub(constant, v.value)
    for function in module.functions:
        if function.body is None or not any("{ i32, i32 }" in line for line in function.body):
            continue
        body = [CONSTANT.sub(constant, line) for line in function.body]
        new = uses(body)
        if new != function.body:
            function.body = new
            context.note(function, "member pointer")


def uses(body):
    """Changes the lines that take such a pointer apart."""
    made = {}  # value -> its line
    for line in body:
        if line.startswith("  %"):
            made[line[2:line.index(" = ")]] = line
    first, second = {}, {}  # pointer -> names of its first numbers; name of a second number -> pointer
    for line in body:
        part = PART.match(line)
        if part and " asm " not in made.get(part[2], ""):
            if part[3] == "0":
                first.setdefault(part[2], []).append(part[1])
            else:
                second[part[1]] = part[2]
    if not second and not first:
        return body
    called = {}  # first number of a pointer that is called -> name of its second number
    for name, pointer in second.items():
        if any(re.match(r"  %\S+ = getelementptr inbounds i8, ptr \S+, i32 " + re.escape(name) + "$", line) for line in body):
            called.update((n, name) for n in first.get(pointer, ()))
    names = {n for group in first.values() for n in group}
    new = []
    for line in body:
        part = PART.match(line)
        if part and part[1] in second:
            if part[1] in called.values():
                line = f"  %gb.second.{part[1][1:]} = extractvalue {{ i32, i32 }} {part[2]}, 1\n" \
                       f"  {part[1]} = ashr i32 %gb.second.{part[1][1:]}, 1"
            new += line.split("\n")
            continue
        for name in re.findall(r"%[\w.]+", line.split(" = ", 1)[-1]):
            if not part and (name in second or name in names):
                line = use(line, name, name in second, called)
        new.append(line)
    return new


def use(line, name, is_second, called):
    """The line for one use of the first or the second number."""
    text = line.split(" = ", 1)[1] if " = " in line else line
    other = r"(?:%[\w.]+|0|ptrtoint \(ptr @\S+ to i32\))"
    if re.fullmatch(rf"icmp (?:eq|ne) i32 (?:{re.escape(name)}, {other}|{other}, {re.escape(name)})", text):
        return line  # two pointers are compared, or one with null
    if is_second:
        if text.startswith("getelementptr inbounds i8, ptr "):
            return line
        moved = re.fullmatch(r"(add|sub) nsw i32 %[\w.]+, (-?\d+)", text)  # to a base class or a derived class
        if moved:
            return f"{line[:line.rindex(' ')]} {2 * int(moved[2])}"
    elif name in called:
        if text == f"and i32 {name}, 1":
            return line.replace(name + ",", f"%gb.second.{called[name][1:]},")
        if text == f"sub i32 {name}, 1":
            return line.replace("sub i32", "and i32").removesuffix("1") + "-4"
        if text == f"inttoptr i32 {name} to ptr":
            return line
    raise ValueError(f"unknown use of a pointer to a member function: {line.strip()}")
