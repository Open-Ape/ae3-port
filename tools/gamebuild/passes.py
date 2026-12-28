"""The changes to the IR of one module, in a fixed order (see run()).

Every pass takes the module and the context and changes the module in place. What it did goes into context.notes, per
function, for game.json.
"""
import hashlib
import re

from . import convention, data, ir, toolchain
from .calls import calls
from .facts import linkage
from .mangling import is_copy
from .members import member_pointers
from .order import old_order
from .wide import wide_results

MEMORY = "ps2"  # the symbol at address 0 that all data of the game is addressed from


class Context:
    """What the passes of one module need, and what they report."""

    def __init__(self, source, program, exact, old=False, unchecked=False, no_jumps=False, places=None, mark=False):
        self.source, self.program, self.exact = source, program, exact
        self.mark = mark      # variables that nobody sets hold a mark instead of 0, for the test board
        self.places = places or {}  # key of an item of data -> PS2 address (data_map.py)
        self.placed = {}      # name of an item of this module -> its PS2 address, from places
        self.lost = []        # entries of places that fit to nothing in the module: [key, address]
        self.items = []       # items of data for data_map.py
        self.old = old        # built with a compiler older than 3.2
        self.unchecked = unchecked  # built without a check for divisions by 0
        self.no_jumps = no_jumps    # built with -fno-optimize-sibling-calls
        self.calls = []       # remarks about calls: [function, called function, what, detail]
        self.counts = {}      # kind of call -> number
        self.notes = {}       # function name -> set of adaptions
        self.uses = {}        # function name -> names outside of the module that it uses, after the renaming
        self.asm = {}         # key -> description of an asm statement
        self.data = []        # data without an address that stays in the image: [name, type, "constant" or "variable"]
        self.unset = []       # variables that are read and never set: [function, type]

    def address(self, name):
        address = self.program.address(name, self.source)
        return self.placed.get(name) if address is None else address

    def note(self, function, text):
        self.notes.setdefault(function.name, set()).add(text)


# --- exceptions -----------------------------------------------------------------------------------------------------

LABEL = re.compile(r"^(" + ir.NAME + r"):")
LABEL_USE = re.compile(r"\blabel %(" + ir.NAME + r")")
INVOKE_LABELS = re.compile(r"^\s*to label %(" + ir.NAME + r") unwind label %(" + ir.NAME + r")(.*)$")
PHI_ENTRY = re.compile(r"\[ ((?:[^\[\]]|\[[^\]]*\])*?), %(" + ir.NAME + r") \]")


def exceptions(module, context):
    """The game never throws; its try blocks only clean up and throw again. So a call that could be left by an exception
    is an ordinary call, and the code for the other way out goes. A `throw` itself stays a call of the original's
    __cxa_throw."""
    for function in module.functions:
        if function.body is None or not any(line.lstrip().startswith(("invoke ", "to label")) or " = invoke " in line
                                            for line in function.body):
            if function.body is not None and " personality " in " " + function.suffix:
                function.body = reachable(function.body)
                function.suffix = re.sub(r"\s*\bpersonality ptr @" + ir.NAME, "", function.suffix)
            continue
        body = []
        for line in function.body:
            labels = INVOKE_LABELS.match(line)
            if labels:
                body.append(f"  br label %{labels[1]}")
            else:
                body.append(re.sub(r"^(\s*(?:%\S+ = )?)invoke ", r"\1call ", line))
        function.body = reachable(body)
        function.suffix = re.sub(r"\s*\bpersonality ptr @" + ir.NAME, "", function.suffix)
        context.note(function, "exceptions")


def reachable(body):
    """Drops the blocks that no way leads to any more, and their entries in phi instructions."""
    blocks, name = {None: []}, None
    for line in body:
        match = LABEL.match(line)
        if match:
            name = match[1]
            blocks[name] = []
        blocks[name].append(line)
    seen, todo = {None}, [None]
    while todo:
        for line in blocks[todo.pop()]:
            if "label %" in line:
                for label in LABEL_USE.findall(line):
                    if label not in seen:
                        seen.add(label)
                        todo.append(label)
    # The first block has no label in the text, but phi instructions name it by its number: keep unknown names.
    gone = set(blocks) - seen
    kept = []
    for name, lines in blocks.items():
        if name in seen:
            for line in lines:
                if gone and " = phi " in line:
                    line = drop_phi_entries(line, gone)
                kept.append(line)
    return kept


def drop_phi_entries(line, gone):
    """Removes "[ value, %block ]" for the blocks in gone."""
    head = line[:line.index("[")]
    entries = [m[0] for m in PHI_ENTRY.finditer(line) if m[2] not in gone]
    return head + ", ".join(entries)


# --- asm statements -------------------------------------------------------------------------------------------------

TIE = re.compile(r"#tie (\d+)=(\d+)")
LETTERS = {"f": "x", "e": "l", "X": "r"}  # of the front end -> of game/ee/: float or vector register, LO; anything goes
CONSTRAINT = re.compile(r"^([=+&*]*)([feX])$")
FLAGS_OF_THE_PC = "~{dirflag},~{fpsr},~{flags}"  # what every asm statement may change on the PC


def asm_key(template, constraints, result, operands):
    """The name of an asm statement: the same text with the same types is the same function."""
    text = "\n".join([template, constraints, result, *operands])
    return hashlib.sha1(text.encode("utf-8")).hexdigest()[:12]


def final_constraints(text):
    """The letters that game/ee/ knows, instead of those of the front end."""
    parts = [CONSTRAINT.sub(lambda m: m[1] + LETTERS[m[2]], part) for part in text.split(",")] if text else []
    return ",".join([*parts, FLAGS_OF_THE_PC])


def untie(template, constraints):
    """Undoes what textrules.tied_operands did to get past clang: input n is again tied to output m."""
    ties = TIE.findall(template)
    if not ties:
        return template, constraints
    parts = constraints.split(",")
    outputs = sum(p.startswith("=") for p in parts)
    for index, output in ties:
        parts[outputs + int(index)] = output
    return TIE.sub("", template), ",".join(parts)


PART = re.compile(r"%(hi|lo)\((\w+)\)")


def by_address(template, context):
    """%hi(name) and %lo(name) with the address of this version in place of a name: game/ee/ knows no list of names."""
    def change(match):
        address = context.address(match[2])
        return match[0] if address is None else f"%{match[1]}(D_{address:08X})"
    return PART.sub(change, template) if "%hi(" in template or "%lo(" in template else template


NARROW = {"i1": "zeroext", "i8": "signext", "i16": "signext"}  # a called function expects 32 bits


def several_results(call):
    """Several results are written through a pointer by ee_asm_<key>_to: a structure as a result would travel differently
    here and in C++."""
    place = f"%gb.results.{call.result[1:]}"
    arguments = ", ".join([f"ptr {place}", *map(str, call.arguments)])
    return [f"{call.indent}call void {call.callee}_to({arguments})",
            f"{call.indent}{call.result} = load {call.type}, ptr {place}, align 16"], \
        f"  {place} = alloca {call.type}, align 16"


def nothing(call):
    """The line for an asm statement without text, which only told the old compiler where to keep a value: "" if there is no
    result, a copy if the result is the first operand. None if it is something else."""
    match = ir.ASM.match(call.callee)
    template, constraints = untie(match[2], match[3])
    if template.strip():
        return None
    if call.type == "void":
        return ""
    parts = constraints.split(",")
    if parts[0].startswith("=") and parts[1:2] == ["0"] and call.type[0] != "{" and call.arguments[0].type == call.type:
        value = call.arguments[0].value
        return f"{call.indent}{call.result} = select i1 true, {call.type} {value}, {call.type} {value}"
    return None


def asm_statements(module, context):
    """Every asm statement becomes a call of ee_asm_<key>. game/ee/ makes these functions from the descriptions."""
    for function in module.functions:
        if function.body is None or not any(" asm " in line for line in function.body):
            continue
        body, places = [], []
        for line in function.body:
            call = ir.Call.parse(line) if " asm " in line else None
            if call is None or not call.callee.startswith("asm "):
                body.append(line)
                continue
            simple = nothing(call)
            if simple is not None:
                body += [simple] if simple else []
                continue
            describe(call, context)
            context.note(function, "asm")
            if call.type[0] == "{":
                lines, place = several_results(call)
                body += lines
                places.append(place)
            else:
                body.append(str(call))
        function.body = places + body  # room for results is made once, at the start of the function


def describe(call, context):
    """Turns the asm statement of a call into the name of its function and keeps the description for game/ee/."""
    match = ir.ASM.match(call.callee)
    template, constraints = untie(match[2], final_constraints(match[3]))
    template = by_address(template, context)
    operands = [f"{a.type} {a.attributes}" if a.attributes.startswith("elementtype(") else a.type for a in call.arguments]
    key = asm_key(template, constraints, call.type, operands)
    known = context.asm.setdefault(key, {
        "id": key, "uses": 0, "result": call.type, "sideeffect": "sideeffect" in match[1], "template": template,
        "constraints": constraints, "operands": operands, "example": context.source})
    known["uses"] += 1
    call.callee, call.words, call.suffix = f"@ee_asm_{key}", "", ""
    for a in call.arguments:
        a.attributes = NARROW.get(a.type, "")


# --- functions the old compiler had built in ------------------------------------------------------------------------

# The first three are declared in ee_shim.h with the types of the old compiler; game/fixes/ee_names.cpp has them.
BUILT_IN = {"__builtin_mips5900_vrinit": "ee_random_init", "__builtin_mips5900_vrnext": "ee_random_next",
            "__builtin_mips5900_vrget": "ee_random_get",
            "ee.sqrt_s": "ee_sqrt_s", "ee.min_s": "ee_min_s", "ee.max_s": "ee_max_s", "sqrtf": "ee_sqrt_s",
            "llvm.sqrt.f32": "ee_sqrt_s", "llvm.fabs.f32": "ee_abs_s", "llvm.fabs.f64": "ee_abs_d"}


BUILT_IN_SIGN = re.compile(r"@(?:ee\.|sqrtf\(|llvm\.fabs|llvm\.sqrt|__builtin_mips5900_vr[ing])")
UNDECLARED = re.compile(r" call i32 @((?:fabs|sqrt|sin|cos|exp|log)f?)\(double ")


def built_in(module, context):
    """Single instructions of the PS2's FPU that the source writes as a function of the C library."""
    for function in module.functions:
        for i, line in enumerate(function.body or ()):
            if " call i32 @" in line and (match := UNDECLARED.search(line)):
                # The old compiler knew the type of these. C takes an unknown function for one that returns an int.
                raise ValueError(f"{function.name} calls {match[1]} without a declaration")
            if BUILT_IN_SIGN.search(line):
                call = ir.Call.parse(line)
                name = call and BUILT_IN.get(ir.unquote(call.callee))
                if name and context.address(ir.unquote(call.callee)) is None:
                    call.callee, call.words, call.suffix = "@" + name, "", ""
                    function.body[i] = str(call)


# --- float arithmetic -----------------------------------------------------------------------------------------------

ARITHMETIC = {"fadd": "add", "fsub": "sub", "fmul": "mul", "fdiv": "div"}
COMPARE = {  # predicate -> (function, swap the operands, negate). The PS2 has no NaN, so ordered and unordered agree.
    "oeq": ("eq", 0, 0), "ueq": ("eq", 0, 0), "one": ("eq", 0, 1), "une": ("eq", 0, 1),
    "olt": ("lt", 0, 0), "ult": ("lt", 0, 0), "ogt": ("lt", 1, 0), "ugt": ("lt", 1, 0),
    "ole": ("le", 0, 0), "ule": ("le", 0, 0), "oge": ("le", 1, 0), "uge": ("le", 1, 0)}
FLOAT_OPERATION = re.compile(
    r"^(\s*)(%\S+) = (fadd|fsub|fmul|fdiv|fneg|fcmp|sitofp|uitofp|fptosi|fptoui|fpext|fptrunc) (.*)$")
FLAGS = re.compile(r"^(?:(?:nnan|ninf|nsz|arcp|contract|afn|reassoc|fast) )+")


def float_operations(module, context):
    """Arithmetic with float and double becomes calls into game/ee/. The fast build keeps the float instructions of the PC
    for +, - and *; comparison, division, conversion and all of double go through the calls there too.

    A constant is the second factor, also in `0.5f * x`: the old compiler always puts it there, and it matters. The PS2's multiplier
    treats its two operands in different ways, and 0.5f * x is one bit too small for nearly every x, where x * 0.5f is right."""
    for function in module.functions:
        if function.body is None:
            continue
        body, changed = [], False
        for line in function.body:
            match = FLOAT_OPERATION.match(line)
            new = float_operation(match, context) if match else None
            body += new or [line]
            changed = changed or bool(new)
        if changed:
            function.body = body
            context.note(function, "float")


def float_operation(match, context):
    """The lines for one float instruction, or None to keep it."""
    indent, result, name, rest = match.groups()
    rest = FLAGS.sub("", rest)
    metadata = ""
    if name == "fcmp":
        predicate, rest = rest.split(" ", 1)
    kind, rest = ir.take_type(rest)
    if kind not in ("float", "double") and name not in ("sitofp", "uitofp"):
        return None  # vectors: only game/ee/ makes them
    letter = {"float": "s", "double": "d"}.get(kind)
    if name in ARITHMETIC:
        if letter == "s" and not context.exact and name != "fdiv":
            return None
        a, b = ir.split_list(rest)[:2]
        if name == "fmul" and a[0] != "%":  # a constant in front
            a, b = b, a
        return [f"{indent}{result} = call {kind} @ee_{ARITHMETIC[name]}_{letter}({kind} {a}, {kind} {b})"]
    if name == "fneg":
        if letter == "s" and not context.exact:
            return None
        return [f"{indent}{result} = call {kind} @ee_neg_{letter}({kind} {ir.split_list(rest)[0]})"]
    if name == "fcmp":
        if predicate not in COMPARE:
            return None
        operation, swap, negate = COMPARE[predicate]
        a, b = ir.split_list(rest)[:2]
        if swap:
            a, b = b, a
        call = f"call zeroext i1 @ee_{operation}_{letter}({kind} {a}, {kind} {b})"
        if not negate:
            return [f"{indent}{result} = {call}"]
        inner = "%gb.not." + result[1:].strip('"')
        return [f"{indent}{inner} = {call}", f"{indent}{result} = xor i1 {inner}, true"]
    # conversions: "float %1 to i32"
    value, target = rest.strip().split(" to ")
    target = ir.split_list(target)[0]
    if name in ("fpext", "fptrunc"):
        return [f"{indent}{result} = call {target} @ee_cvt_{'d_s' if name == 'fpext' else 's_d'}({kind} {value})"]
    return convert_integer(indent, result, name, kind, value, target)


def convert_integer(indent, result, name, kind, value, target):
    """Conversions between float and integer go through 32 or 64 bits, as on the PS2, whose FPU knows only words."""
    inner = "%gb.int." + result[1:].strip('"')
    if name in ("sitofp", "uitofp"):
        letter = {"float": "s", "double": "d"}.get(target)
        bits = int(kind[1:]) if re.fullmatch(r"i\d+", kind) else 0
        if letter is None or not bits:
            return None
        if bits < 32:
            widen = "sext" if name == "sitofp" else "zext"
            return [f"{indent}{inner} = {widen} {kind} {value} to i32",
                    f"{indent}{result} = call {target} @ee_cvt_{letter}_w(i32 {inner})"]
        suffix = {("sitofp", 32): "w", ("uitofp", 32): "uw", ("sitofp", 64): "l", ("uitofp", 64): "ul"}.get((name, bits))
        return suffix and [f"{indent}{result} = call {target} @ee_cvt_{letter}_{suffix}({kind} {value})"]
    letter = {"float": "s", "double": "d"}[kind]
    bits = int(target[1:]) if re.fullmatch(r"i\d+", target) else 0
    if not bits:
        return None
    if bits < 32:
        return [f"{indent}{inner} = call i32 @ee_cvt_w_{letter}({kind} {value})",
                f"{indent}{result} = trunc i32 {inner} to {target}"]
    suffix = {("fptosi", 32): "w", ("fptoui", 32): "uw", ("fptosi", 64): "l", ("fptoui", 64): "ul"}.get((name, bits))
    return suffix and [f"{indent}{result} = call {target} @ee_cvt_{suffix}_{letter}({kind} {value})"]


# --- what the old compiler did in another way -----------------------------------------------------------------------

LOCAL = re.compile(r"^(  %\S+ = alloca (?:\[|%|\{|<\{).*, align )(\d+)$")


def aligned_locals(module, context):
    """The old compiler put every local array and structure at a multiple of 16. Sources rely on it: they declare bytes or
    floats and use them as vectors, and a PC stops at a vector that does not lie at such a place."""
    for function in module.functions:
        for i, line in enumerate(function.body or ()):
            match = LOCAL.match(line) if " = alloca " in line else None
            if match and int(match[2]) < 16:
                function.body[i] = match[1] + "16"


ROOM = re.compile(r"^  (%[\w.]+) = alloca (.+), align (\d+)$")
DIRECT = re.compile(r"^  (?:%\S+ = load (?:volatile )?[^@]+?|store (?:volatile )?[^@]*?), ptr (%[\w.]+), align \d+(?:, !annotation !\d+)?$")
VALUE = re.compile(r"%[\w.]+")


def room_on_the_stack(module, context):
    """The old compiler gave every variable that lives in memory at least 16 bytes, and structures and arrays a multiple of 16. Where a
    function writes a little more than its caller has declared, nothing was there. Here the next variable would be, or a saved register.
    So a variable whose address goes anywhere gets the same room. Those that are only loaded and stored stay as they are: they become
    registers."""
    types = convention.Types(module)
    for function in module.functions:
        rooms = {m[1]: (i, m[2]) for i, line in enumerate(function.body or ()) if " = alloca " in line and (m := ROOM.match(line))
                 and not m[1].startswith("%gb.")}  # the build's own places are as large as what is written to them
        if not rooms:
            continue
        used = set()
        for line in function.body:
            if "%" in line and " = alloca " not in line:
                names = VALUE.findall(line)
                direct = DIRECT.match(line)
                if direct and names.count(direct[1]) == 1:
                    names.remove(direct[1])
                used.update(name for name in names if name in rooms)
        for name in used:
            i, kind = rooms[name]
            if ", " in ir.take_type(kind)[1]:
                continue  # as many as a number says; those begin at a multiple of 16 and have the room up to the next one
            size = types.shape(kind).size
            more = -size % 16 if size else 16
            function.body[i] = f"  {name} = alloca {f'{{ {kind}, [{more} x i8] }}' if more else kind}, align 16"


# --- addresses of 16 bytes ------------------------------------------------------------------------------------------

WHOLE = re.compile(r"\balign (?:16|32|64|128)\b")
MOVE = re.compile(r"  (?:%\S+ = )?(?:load|store) (?:volatile )?")
STEP = re.compile(r"^  (%[\w.]+) = getelementptr (?:inbounds |nuw |nusw )*(.+)$")


def quadwords(module, context):
    """The PS2 ignores the lowest four bits of an address when it loads or stores 16 bytes. A PC stops if they are not 0. So they are
    cleared here, except where the address is known: a variable of the function, or a fixed place in memory. A copy of a structure
    is made of such loads and stores if its size and its type allow it. Everything smaller works at any address on a PC; where the
    front end promises a multiple of 16 for it, the promise goes, because the compiler would join several of them and rely on it."""
    types = convention.Types(module)
    for function in module.functions:
        if not any(WHOLE.search(line) and " = alloca " not in line for line in function.body or ()):
            continue
        own, steps, body = set(), {}, []

        def origin(pointer):
            """What a pointer was made of by adding numbers that are known, and their sum"""
            distance = 0
            while pointer in steps:
                parts = ir.split_list(steps[pointer])
                base, parts[1] = parts[1].removeprefix("ptr "), "ptr null"
                try:
                    distance += data.pointer(f"getelementptr ({', '.join(parts)})", types)[1]
                except (ValueError, KeyError, IndexError):
                    break  # a number that the program calculates
                pointer = base
            return pointer, distance

        def rounded(pointer):
            base, distance = origin(pointer)
            if base[0] != "%":  # a fixed place; what lies in the image and not in the PS2's memory has the alignment of its type
                name, start = data.pointer(base, types)
                return memory((start + distance) & ~15) if name == MEMORY and (start + distance) % 16 else pointer
            if base in own and distance % 16 == 0:
                return pointer
            if base not in own:
                if distance % 16:
                    base, distance = pointer, 0
                body.append(f"  %gb.even{len(body)} = call ptr @llvm.ptrmask.p0.i32(ptr {base}, i32 -16)")
                base = f"%gb.even{len(body) - 1}"
            if distance:
                body.append(f"  %gb.even{len(body)} = getelementptr i8, ptr {base}, i32 {distance & ~15}")
                base = f"%gb.even{len(body) - 1}"
            return base

        def somewhere(pointer):
            base = origin(pointer)[0]
            return base[0] == "%" and base not in own

        for line in function.body:
            if " = alloca " in line:
                own.add(line.split(" ", 3)[2])
            elif step := STEP.match(line):
                steps[step[1]] = step[2]
            elif not WHOLE.search(line):
                pass
            elif move := MOVE.match(line):
                parts = ir.split_list(line[move.end():])
                pointer, align = parts[1].removeprefix("ptr "), types.shape(ir.take_type(parts[0])[0]).align
                if align >= 16:
                    parts[1:3] = "ptr " + rounded(pointer), "align 16"
                elif somewhere(pointer):
                    parts[2] = f"align {align}"
                line = move[0] + ", ".join(parts)
            elif " @llvm.mem" in line:
                call = ir.Call.parse(line)
                pointers = [a for a in call.arguments if a.type == "ptr"]
                size = call.arguments[2].value
                whole = len(pointers) == 2 and size.isdigit() and int(size) % 16 == 0 and all(WHOLE.search(p.attributes) for p in pointers)
                for p in pointers:
                    if whole:
                        p.value = rounded(p.value)
                    elif somewhere(p.value):
                        p.attributes = WHOLE.sub("align 1", p.attributes)
                line = str(call)
            body.append(line)
        function.body = body


TOO_MANY = re.compile(r"^  (%\d+) = select i1 %\d+, i32 -1, i32 (%\d+|-?\d+)$")


def array_sizes(module, context):
    """new T[n]: clang asks for -1 bytes if the size does not fit into 32 bits or n is negative. The old compiler only
    multiplied."""
    for function in module.functions:
        body = function.body or ()
        for i, line in enumerate(body):
            match = TOO_MANY.match(line)
            if match and any(re.search(r"@_Zna\w*\(i32 (?:noundef )?" + match[1] + r"(?![\w.])", other) for other in body[i + 1:]):
                body[i] = f"  {match[1]} = add i32 {match[2]}, 0"


# --- variables that nobody sets -------------------------------------------------------------------------------------

UNSET = 0x7D  # every byte of a marked variable; the test board looks for it
FIRST_VALUE = re.compile(r"^(  store (?:volatile )?)(<[^>]*>|\S+) (\S+)(, ptr %\S+, align \d+, !annotation !\d+)$")
FIRST_BYTES = re.compile(r"^(  call void @llvm\.memset\.p0\.i32\(ptr [^,]*, i8 )0(, i32 .*, !annotation !\d+)$")


def marked(kind):
    """The mark as a constant of a simple type."""
    if kind[0] == "<":
        count, part = kind[1:-1].split(" x ")
        return f"<{', '.join([f'{part} {marked(part)}'] * int(count))}>"
    if kind == "ptr":
        return f"inttoptr (i32 {marked('i32')} to ptr)"
    if kind in ("float", "double"):
        return "f0x" + f"{UNSET:02X}" * (4 if kind == "float" else 8)
    return str(int.from_bytes([UNSET] * (int(kind[1:]) // 8), "little"))


def mark_unset(module, context):
    """Only for the test board: variables start with a mark instead of 0, so that a result that depends on one shows it. The
    front end notes with "!annotation" which stores are those first values."""
    if not context.mark:
        return
    for function in module.functions:
        for i, line in enumerate(function.body or ()):
            if "!annotation" in line:
                value = FIRST_VALUE.match(line)
                if value:
                    function.body[i] = f"{value[1]}{value[2]} {marked(value[2])}{value[4]}"
                else:
                    function.body[i] = FIRST_BYTES.sub(rf"\g<1>{UNSET}\2", line)


BEFORE_USE = re.compile(r"^  store (?:<[^>]*>|\S+) \S+, ptr (%\d+), align \d+, !annotation !\d+$")
READ = re.compile(r"^  %\S+ = load (?:volatile )?(<[^>]*>|[^,]+), ptr (%\d+), align \d+$")


def unset_variables(module, context):
    """The front end sets every variable to 0 first (-ftrivial-auto-var-init=zero). If a variable is only read after that, the
    original has read a register that held something by chance or by design: that is reported. Vectors are left out: there
    it is the way to say that some lanes do not matter."""
    for function in module.functions:
        first = {m[1] for line in function.body or () if "!annotation" in line and (m := BEFORE_USE.match(line))}
        if not first:
            continue
        read = {}
        for line in function.body:
            match = READ.match(line)
            if match and match[2] in first:
                read[match[2]] = match[1]
            elif not BEFORE_USE.match(line) and " = alloca " not in line:
                first.difference_update(re.findall(r"%\d+(?![\w.])", line))
        context.unset += [[function.name, kind] for place, kind in sorted(read.items())
                          if place in first and kind[0] != "<" and kind != "i128"]


# --- integer division -----------------------------------------------------------------------------------------------

DIVISION = re.compile(r"^(\s*%\S+ = )([su])(div|rem) (?:exact )?i32 (\S+), (%\S+)$")


def divisions(module, context):
    """Some folders were built with -mno-check-zero-division. Their functions divide by 0 now and then and go on with what the
    PS2 gives; a PC stops the program. In all other folders the original stops as well ("break 7")."""
    if not context.unchecked:
        return
    for function in module.functions:
        for i, line in enumerate(function.body or ()):
            match = DIVISION.match(line)
            if match:
                start, sign, kind, a, b = match.groups()
                function.body[i] = f"{start}call i32 @ee_{kind}{'u' if sign == 'u' else ''}_w(i32 {a}, i32 {b})"
                context.note(function, "division")


# --- data -----------------------------------------------------------------------------------------------------------

def data_in_place(module, context):
    """Strings, tables and variables that a source spells out are in the game's data as well. The game sees their addresses, so
    they are taken from there (data_map.py knows where); names() then treats them like all data with an address."""
    items = data.Items(module, convention.Types(module), context.address)
    context.items = [row for row in items.describe() if row[7] is None or any(known is None for *_, known in row[6])]
    keys = {items.key(name): name for name in items.variables if context.places}
    for key, place in context.places.items():
        if key not in keys:
            context.lost.append([key, place])  # the source holds something else now
        elif context.address(keys[key]) is None:
            context.placed[keys[key]] = place


# --- names ----------------------------------------------------------------------------------------------------------

LINKAGE = re.compile(r"\b(?:internal|private|linkonce_odr|linkonce|weak_odr|weak|common|available_externally|dso_local|"
                     r"dso_preemptable|hidden|protected|default|unnamed_addr|local_unnamed_addr)\b ?")
COMDAT = re.compile(r",? ?\bcomdat\b(?:\(\$" + ir.NAME + r"\))?")


def memory(address):
    """IR for a pointer to a PS2 address."""
    return f"getelementptr (i8, ptr @{MEMORY}, i32 {address})"


def inside_unless_shared(item, program):
    """The words before the type of something without a PS2 address: it is visible only in its module, unless this is the one
    module that defines it for all."""
    shared = linkage(item.prefix) == "strong" and item.name in program.shared
    return (("" if shared else "internal ") + LINKAGE.sub("", item.prefix)).strip()


def of_this_version(module, context):
    """The sources also hold functions of the American version that the one that is built does not have. They go before anything else is done
    with them: nothing can call them, and what they call and pass is no part of this game."""
    module.functions = [f for f in module.functions
                        if f.body is None or linkage(f.prefix) != "strong" or not context.program.absent(f.name, context.source)]


def names(module, context):
    """One name per function: the definition of PS2 address X is f_X, calls go to c_X, its address as a value is X itself,
    where a jump to f_X stands. Data with an address is that address. What has no address stays inside its module."""
    program = context.program
    kept, defined = [], set()
    for f in module.functions:
        if f.body is None:
            continue
        address = context.address(f.name)
        f.source_name = f.name
        if address is None:
            f.prefix = inside_unless_shared(f, program)
            f.suffix = COMDAT.sub("", f.suffix)
        elif program.owner[address] == (context.source, f.name) and address not in defined:
            defined.add(address)
            f.prefix = LINKAGE.sub("", f.prefix).strip()
            f.suffix = COMDAT.sub("", f.suffix)
        else:
            continue  # another module defines it, or this one twice
        kept.append(f)
    aliases = []
    for a in module.aliases:
        address = context.address(a.name)
        a.prefix = LINKAGE.sub("", a.prefix).strip()
        if address is not None and "(" not in a.type:
            continue  # a second name for data: its address is all that matters
        if address is None:
            a.prefix = "internal"
            aliases.append(a)
        elif program.owner.get(address) == (context.source, a.name) and address not in defined:
            defined.add(address)
            aliases.append(a)
    # Data: with an address it is only a number; without one it belongs to this module.
    variables = []
    for v in module.globals:
        if context.address(v.name) is not None or v.name.startswith("llvm."):
            if v.name == "llvm.global_ctors":  # the original's own start code calls what sets up its data
                context.data.append([v.name, v.type, "start-up code, left out"])
            continue
        if v.value is not None:
            v.prefix = inside_unless_shared(v, program)
        v.suffix = COMDAT.sub("", v.suffix)
        variables.append(v)
        if v.value is not None and "__ee_m" not in v.name:  # the marks of <? and >? in ee_shim.h hold nothing
            context.data.append([v.name, v.type, "constant" if v.constant else "variable"])

    declared = {}
    def as_value(name):
        address = context.address(name)
        return None if address is None else memory(address)

    def as_definition(name):
        address = context.address(name)
        return None if address is None else f"@f_{address:08X}"

    for f in kept:
        for i, line in enumerate(f.body):
            if "@" not in line:
                continue
            call = ir.Call.parse(line) if ("call " in line or "invoke " in line) else None
            if call and call.callee[0] == "@":
                name = ir.unquote(call.callee)
                address = context.address(name)
                rest = ir.rename(line, as_value) if ir.names_in(line) != [name] else None
                if rest:
                    call = ir.Call.parse(ir.rename(line, lambda n, c=name: None if n == c else as_value(n)))
                    for a in call.arguments:
                        a.value = ir.rename(a.value, as_value)
                if address is not None:
                    target = f"c_{address:08X}"
                    if is_copy(f.source_name, name) and address in program.owner:
                        target = f"f_{address:08X}"  # the original has the body in place, see is_copy
                        if address == context.address(f.source_name):  # Program.find_owners has to choose the other form
                            raise ValueError(f"{f.source_name} only calls {name}, which has the same address")
                    if target not in declared:
                        kinds = [a.type for a in call.arguments]
                        declared[target] = f"declare {call.type} @{target}({', '.join(kinds)})"
                    call.callee = "@" + target
                    f.body[i] = str(call)
                elif rest:
                    f.body[i] = str(call)
            else:
                f.body[i] = ir.rename(line, as_value)
        f.suffix = ir.rename(f.suffix, as_value)
    for v in variables:
        if v.value is not None:
            v.value = ir.rename(v.value, as_value)
    for a in aliases:
        a.target = ir.rename(a.target, as_definition)
        address = context.address(a.name)
        if address is not None:
            a.name = f"f_{address:08X}"
    for f in kept:
        address = context.address(f.name)
        if address is not None:
            f.name = f"f_{address:08X}"
    module.functions, module.globals, module.aliases, module.comdats = kept, variables, aliases, []
    module.assembly = []  # facts.equations has read it
    defined_names = {f.name for f in kept} | {a.name for a in aliases}
    module.declared = [text for name, text in sorted(declared.items()) if name not in defined_names]


# --- the rest -------------------------------------------------------------------------------------------------------

def attributes(module, context):
    """Without optimisation clang marks all functions "noinline"; the image is optimised, so the mark goes. There are no
    exceptions, so nothing unwinds and no tables are needed. An endless loop may be meant ("mustprogress" denies that).
    Frame pointers belong to the front end's target; here they only cost a register. A function with more than 4 KB of variables
    touches each page of them in order, so that a full stack is noticed at the page that guards its end."""
    module.attributes = [re.sub(r'\b(?:noinline|optnone|nounwind|mustprogress|noredzone|uwtable(?:\(\w+\))?) |"frame-pointer"="\w+" ', "", line)
                         .replace("= { ", '= { nounwind noredzone "probe-stack"="inline-asm" ', 1) for line in module.attributes]


def for_the_pc(module, context):
    """The front end wrote IR for another processor (see frontend.TARGET). Nothing in it depends on that but these lines."""
    module.header = [line for line in module.header if not line.startswith("target ")] + [
        f'target datalayout = "{toolchain.data_layout()}"', f'target triple = "{toolchain.TARGET}"']


PURE = " nounwind willreturn memory(none)"  # arithmetic: the result depends on the arguments and on nothing else


def declarations(module, context):
    """Declares what the module uses and does not define: c_X functions, calls into game/ee/, the memory of the game."""
    defined = {f.name for f in module.functions} | {v.name for v in module.globals} | {a.name for a in module.aliases}
    text = list(module.declared)
    used = {}
    for f in module.functions:
        for line in f.body:
            if "@" not in line:
                continue
            for name in ir.names_in(line):
                if name not in defined and name not in used:
                    used[name] = line
        for name in ir.names_in(f.suffix):
            used.setdefault(name, None)
    for v in module.globals:
        for name in ir.names_in(v.value or ""):
            if name not in defined:
                used.setdefault(name, None)
    for a in module.aliases:
        for name in ir.names_in(a.target):
            if name not in defined:
                used.setdefault(name, None)
    known = {line.split("@", 1)[1].split("(", 1)[0] for line in text}
    for name in sorted(used):
        if name == MEMORY:
            text.append(f"@{MEMORY} = external global [1895825408 x i8]")
        elif name not in known:
            call = ir.Call.parse(used[name]) if used[name] else None
            if name.startswith("llvm.") and name in context.declared:
                declaration = context.declared[name]
            elif call and ir.unquote(call.callee) == name:
                declaration = f"declare {call.type} @{ir.quote(name)}({', '.join(a.type for a in call.arguments)})"
            else:
                declaration = f"declare void @{ir.quote(name)}()"
            text.append(declaration + (PURE if name.startswith("ee_") and not name.startswith("ee_asm_") else ""))
    module.declared = text


def set_apart(module, context):
    """A source may have a function of its own with a name that game/ee/ uses. The one of the source gets another name."""
    own = {f.name for f in module.functions if f.body is not None and f.name.startswith("ee_")}
    if own:
        def change(name):
            return f"@own.{name}" if name in own else None
        for f in module.functions:
            f.name = f"own.{f.name}" if f.name in own else f.name
            f.body = f.body and [ir.rename(line, change) for line in f.body]
        for v in module.globals:
            v.value = v.value and ir.rename(v.value, change)


def outside(module, context):
    """Notes for every function which names outside of the module it uses."""
    defined = {f.name for f in module.functions} | {v.name for v in module.globals} | {a.name for a in module.aliases}
    for f in module.functions:
        names = {n for line in f.body if "@" in line for n in ir.names_in(line)} - defined
        context.uses[f.source_name] = sorted(n for n in names if n != MEMORY and not n.startswith("llvm."))


def run(module, context):
    """All passes in their order. Returns the new IR text."""
    context.declared = {f.name: str(f) for f in module.functions if f.body is None}
    of_this_version(module, context)
    for_the_pc(module, context)
    set_apart(module, context)
    unset_variables(module, context)
    mark_unset(module, context)
    aligned_locals(module, context)
    array_sizes(module, context)
    attributes(module, context)
    member_pointers(module, context)
    exceptions(module, context)
    old_order(module, context)
    wide_results(module, context)
    asm_statements(module, context)
    built_in(module, context)
    float_operations(module, context)
    divisions(module, context)
    calls(module, context)
    data_in_place(module, context)
    names(module, context)
    quadwords(module, context)
    outside(module, context)
    declarations(module, context)
    room_on_the_stack(module, context)
    text = str(module)
    return text + "\n".join(module.declared) + "\n"
