"""Compares what the source of a mod believes about the functions and variables of the game with what a build of the game knows about them.

On this PC, as on the PS2, a call works only if both sides agree about the registers. Within the game the build sees to that. A mod that is wrong gets a random
number, or the game stops somewhere else and much later. So everything that can be known before a start is said here: with the file, the line and a way out.

    Look(text, folder)              what one source says, from its IR with debug information: its hooks, calls, variables, and where they stand
    Agreement(game, closed, base)   one version of the game (alone.Game), and the American one
        .findings(look, mine)       what is wrong or strange in it. With signature_of, for a source in the exact form
    together(looks, game)           what stands twice in the sources of one mod
    join({version: findings})       one list for several versions, in which nothing stands twice

The usual form hands over whole numbers, pointers and f32 as the game does, and nothing else. The exact form is made as the game is.
"""
import collections
import difflib
import os
import re
from dataclasses import dataclass, field

from . import convention, ir, mangling, passes, report, signatures
from .kit_facts import split_parameters

AROUND, REPLACES, IF_THERE = 1, 2, 3  # ae3_row.kind of ae3_mod.h, and one more for AE3_WRAP_IF_THERE
MACROS = {AROUND: "AE3_WRAP", REPLACES: "AE3_REPLACE", IF_THERE: "AE3_WRAP_IF_THERE"}
MOMENTS = {"start": "", "step": "", "input": "", "area": "const char *name", "before_picture": "", "after_picture": "",
           "loaded": "s32 slot", "saved": "s32 slot"}
# What the code of a mod may ask for without the game: the services of the port (ae3_...), and what a compiler writes by itself.
OF_THE_COMPILER = ("memcpy", "memmove", "memset")
ROOT = "sqrtf"  # the sources of the game declare it as a function of C, but it is an instruction: of the console in the exact form, of this PC in the usual one
# These put a value into a table of named values, by its name. One of the tables goes into the save.
NAMED_VALUES = {0x00371424: "a number", 0x003714F4: "a text", 0x0036D610: "a name"}
VERSIONS = {"SCUS_975.01": ("American", "us", None), "SCES_536.42": ("European", "eu", "VERSION_SCES_53642"),
            "SCPS_150.96": ("Japanese", "jp", "VERSION_SCPS_15096")}
MEMORY = ((0x00100000, 0x02000000), (0x20100000, 0x22000000), (0x30100000, 0x32000000), (0x70000000, 0x70004000))  # of the console, as runtime/memory.h has it
EXACT = "Only the exact form hands that over as the game does: write #define AE3_EXACT as the first line of this file."


@dataclass(frozen=True)
class Finding:
    """One remark. stops: the mod is not built because of it."""
    path: str
    line: int
    text: str
    way_out: str = ""
    stops: bool = True

    def __str__(self):
        return " ".join(part for part in (self.text, self.way_out) if part)


# --- a source -------------------------------------------------------------------------------------------------------

ROW = re.compile(r"\{ i32 (\d), ptr @(" + ir.NAME + r"), ptr @(" + ir.NAME + r"), ptr (?:@(" + ir.NAME + r")|null) \}")
MARK, NEXT = "ae3_row_", "ae3_next_"
FIELD = re.compile(r'(\w+): (!\d+|"[^"]*"|-?\w+)')
DEBUG = re.compile(r"!dbg (!\d+)")
VALUE = re.compile(r"%[\w.]+")
ANOTHER_WAY = re.compile(r"  (?:br|switch|indirectbr|ret|unreachable)\b")  # what stands behind such a line does not happen each time


@dataclass
class Hook:
    """AE3_WRAP and its two sisters."""
    name: str
    kind: int
    path: str
    line: int
    view: str             # what the source believes about the function (signatures.view)
    kinds: list           # the types of the arguments in the IR, and that of the result at the end
    goes_on: bool         # AE3_NEXT is used
    again: list = field(default_factory=list)  # (path, line, whether that happens each time): where it calls the function by its name, and so itself


@dataclass
class Use:
    """A place where the source names something that lies outside of it."""
    name: str
    path: str
    line: int
    view: str = None      # of a call; None: only the address is taken
    kinds: list = None
    result_used: bool = False
    may_be_missing: bool = False


@dataclass
class Variable:
    """A variable that the source declares with extern, or makes itself."""
    name: str
    path: str
    line: int
    type: str
    written: bool = False


class Look:
    def __init__(self, text, folder=""):
        """text: IR of the source with debug information. folder: where the compiler ran, seen from the folder of the mod."""
        self.module = module = ir.parse(text)
        self.folder = folder
        self.types = convention.Types(module)
        self.metadata = {line.split(" = ", 1)[0]: line for line in module.metadata if line[1:2].isdigit()}
        self.functions = {f.name: f for f in module.functions}
        self.hooks, self.uses, self.variables, self.defines, self.moments, self.own_variables = [], [], [], [], [], []
        self.find_hooks()
        self.find_definitions()
        self.find_uses()

    # Places

    def fields(self, number):
        return dict(FIELD.findall(self.metadata.get(number, "")))

    def place(self, text):
        """(path, line) of a line of IR with !dbg behind it."""
        number = DEBUG.search(text)
        number = number[1] if number else None
        line, seen = None, 0
        while number and seen < 50:
            fields, seen = self.fields(number), seen + 1
            if "DIGlobalVariableExpression(" in self.metadata.get(number, ""):
                number = fields.get("var")
                continue
            if "inlinedAt" in fields:
                number = fields["inlinedAt"]
                continue
            line = line or int(fields.get("line", 0))
            if "file" in fields:
                return self.file(fields["file"]), line
            number = fields.get("scope")
        return "", line or 0

    def file(self, number):
        fields = self.fields(number)
        name = re.sub(r"\\([0-9A-Fa-f]{2}|\\)", lambda m: "\\" if m[1] == "\\" else chr(int(m[1], 16)), fields.get("filename", '""')[1:-1]).replace("\\", "/")
        name = name if os.path.isabs(name) or name[1:2] == ":" else os.path.normpath(os.path.join(self.folder, name)).replace("\\", "/")
        return name.encode("latin-1", "replace").decode("utf-8", "replace") if any("\x80" <= c <= "\xff" for c in name) else name

    # What stands there

    def find_hooks(self):
        """The rows of the usual form, or the marks that the macros leave in the exact form."""
        everything = "\n".join(line for f in self.module.functions for line in f.body or () if NEXT in line)
        for v in self.module.globals:
            row = ROW.search(v.value or "") if MARK in v.name else None
            if row:
                kind, name, own = int(row[1]), ir.unquote(row[2]), ir.unquote(row[3])
                believed, after = self.functions.get(name), ir.unquote(row[4]) if row[4] else None
                kind = IF_THERE if believed and "extern_weak" in believed.prefix else kind
            elif v.name.startswith(MARK) and v.value and v.value.isdigit():
                kind, name = int(v.value), v.name.removeprefix(MARK)
                believed, after, own = self.functions.get(name), NEXT + name, name
            else:
                continue
            if believed:
                goes_on = after is not None and re.search(re.escape(after) + r"(?![\w$.])", everything) is not None
                self.hooks.append(Hook(name, kind, *self.place(v.suffix), *self.belief(believed.parameters, believed.result), goes_on,
                                       list(self.calls_of(name, own))))
        self.hooks.sort(key=lambda hook: (hook.path, hook.line))

    def calls_of(self, name, inside):
        """Where the function `inside` of this source calls the function `name`, itself or over others of the source:
        (path, line, whether that happens each time)"""
        ways, seen = [(inside, True)], {inside}
        for function, always in ways:  # it grows meanwhile
            for line in self.functions[function].body or () if function in self.functions else ():
                always = always and not ANOTHER_WAY.match(line)
                call = ir.Call.parse(line) if "call " in line else None
                callee = ir.unquote(call.callee) if call and call.callee[0] == "@" else None
                if callee == name:
                    yield *self.place(line), always
                elif callee in self.functions and callee not in seen:
                    seen.add(callee)
                    ways.append((callee, always))

    def belief(self, values, result):
        """(what these arguments and this result look like on the PS2, the types of the arguments in the IR and that of the result)"""
        try:
            passed = [v.type for v in values if signatures.kinds_of(v, self.types, False)[0]]  # not the place for a result that comes back in a register
            return signatures.view(values, result, self.types, False), [*passed, result]
        except ValueError:  # a type that the PS2 does not have
            return "?>v", [result]

    def find_definitions(self):
        """Functions and variables that others can see, and that have come without a macro."""
        hooked = {hook.name for hook in self.hooks}
        for f in self.module.functions:
            if f.body is None:
                continue
            if f.name.startswith("ae3_on_"):
                self.moments.append((f.name.removeprefix("ae3_on_"), *self.place(f.suffix), self.belief(f.parameters, f.result)[0]))
            elif f.name not in hooked and not re.search(r"\b(internal|private|linkonce\w*|weak\w*|available_externally)\b", f.prefix):
                self.defines.append((f.name, *self.place(f.suffix), self.belief(f.parameters, f.result)[1]))
        for v in self.module.globals:
            is_open = not re.search(r"\b(internal|private|linkonce\w*|weak\w*|available_externally|appending)\b", v.prefix)
            if v.value is not None and is_open and MARK not in v.name:
                self.own_variables.append(Variable(v.name, *self.place(v.suffix), v.type))

    def find_uses(self):
        outside = {f.name: f for f in self.module.functions if f.body is None and not f.name.startswith("llvm.")}
        declared = {v.name: v for v in self.module.globals if v.value is None and NEXT not in v.name}
        own = {v.name: v for v in self.module.globals if v.value is not None}
        found = {}  # variables
        for f in self.module.functions:
            body = f.body or ()
            text = None
            for line in body:
                if "@" not in line:
                    continue
                call = ir.Call.parse(line) if "call " in line else None
                callee = ir.unquote(call.callee) if call and call.callee[0] == "@" else None
                if callee in outside:
                    if text is None:
                        text = collections.Counter(name for other in body for name in VALUE.findall(other))
                    view, kinds = self.belief(call.arguments, call.type)
                    place = self.place(line)
                    if not place[1]:  # the compiler has added this call by itself, for one of the source's global objects
                        place = next((there for name in ir.names_in(line) if name in own and (there := self.place(own[name].suffix))[1]), place)
                    self.uses.append(Use(callee, *place, view, kinds, bool(call.result) and text[call.result] > 1,
                                         "extern_weak" in outside[callee].prefix))
                names = ir.names_in(line)
                if callee in names:
                    names.remove(callee)
                for name in names:
                    if name in outside:
                        self.uses.append(self.address_of(outside[name], line))
                    elif name in declared:
                        variable = found.setdefault(name, Variable(name, *self.place(line), declared[name].type))
                        # Whatever is no plain reading may change it: a store, or the address that goes somewhere.
                        variable.written |= not re.match(r"  %\S+ = load ", line)
        for v in self.module.globals:
            if v.value is None or MARK in v.name or v.name.startswith("llvm."):
                continue
            for name in ir.names_in(v.value):
                if name in outside:
                    self.uses.append(self.address_of(outside[name], v.suffix))
                elif name in declared:
                    found.setdefault(name, Variable(name, *self.place(v.suffix), declared[name].type)).written = True
        self.variables = list(found.values())

    def address_of(self, function, line):
        """The function goes somewhere as a value. What the source believes about it stands in its declaration."""
        view, kinds = self.belief(function.parameters, function.result)
        return Use(function.name, *self.place(line), view, kinds, False, "extern_weak" in function.prefix)


# --- against the game -----------------------------------------------------------------------------------------------

WORDS = {"p": "a pointer", "f": "an f32", "q": "128 bits", "x": "128 bits", "s": "a structure", "r": "a structure", "h": "the place for a structure",
         "w": "a whole number", "l": "a whole number of 64 bits", "?": "something that the PS2 does not have"}
C_TYPES = {"ptr": "void *", "float": "f32", "double": "f64", "i64": "s64", "i32": "s32", "i16": "s16", "i8": "s8", "i1": "u8", "void": "void", "i128": "s128"}
# Words that mean something else in the usual form: a long had 64 bits on the PS2, and C has no bool by itself.
NOT_THE_SAME = ((r"\blong double\b", "f64"), (r"\bunsigned long(?: long)?(?: int)?\b", "u64"), (r"\blong(?: long)?(?: int)?\b", "s64"),
                (r"\b(?:bool|_Bool)\b", "u8"))
PLAIN_WORDS = {"void", "char", "const", "int", "unsigned", "signed", "short", "float", "double",
               *(f"{sign}{bits}" for sign in "su" for bits in (8, 16, 32, 64, 128)), "f32", "f64"}


def word(letter, kind=""):
    return "an f64" if kind == "double" else WORDS[letter]


class Agreement:
    def __init__(self, game, closed, base=None, services=()):
        """game: alone.Game; closed: American addresses that mods can neither go around nor replace; base: the Game of the American version, which tells
        a function that one version does not have from one that nobody has; services: the functions of ae3_mod.h"""
        self.game, self.closed, self.base, self.services = game, closed, base or game, services
        self.names = None

    # What the game has

    def is_own(self, name, mine):
        """Does the name belong to the mod, to the port or to the compiler?"""
        return (name in mine or name.startswith(("ae3_", *signatures.OWN)) or name in OF_THE_COMPILER
                or name in passes.BUILT_IN and self.game.address(name) is None)

    def entry(self, name):
        """What the facts say about a function, or None."""
        return self.game.functions.get(self.game.address(name))

    def like(self, name):
        """Names that look like this one, of this version or of the American one."""
        if self.names is None:
            self.names = {name for known in (self.game.known, self.base.known)
                          for name in [*(entry["name"] for entry in known["functions"].values()), *known["variables"]] if not name.startswith("_Z")}
        return close_to(name, self.names)

    # Findings

    def findings(self, look, mine, signature_of=None):
        """What there is to say about one source. mine: the names of the functions and variables that the files of the mod make themselves. signature_of(name),
        only in the exact form: how a function that the source defines is called in the end, with all that travels through it."""
        found = list(self.common(look, mine))
        uses = [*look.hooks, *(use for use in look.uses if not self.is_own(use.name, mine))]
        for use in uses:
            found += self.compare(use, signature_of)
        for use in look.uses if self.services else ():
            if use.name.startswith("ae3_") and use.name not in self.services and use.name not in mine:
                near = close_to(use.name, self.services)
                found.append(not_gone_around(use.path, use.line, use.name) if use.name.startswith(NEXT) else
                             Finding(use.path, use.line, f'The port has no "{use.name}".',
                                     f'Did you mean "{near[0]}"?' if near else "ae3_mod.h describes all that it has."))
        if signature_of is None:
            for use in [*uses, *look.variables]:
                if self.game.address(use.name) is not None and self.game.american(use.name) is None and not self.is_own(use.name, mine):
                    found.append(Finding(use.path, use.line, f"{use.name} has no address in the American version, and by that one the usual form names it.",
                                         "Only the exact form can name it: write #define AE3_EXACT as the first line of this file."))
        return list(dict.fromkeys(found))

    def common(self, look, mine):
        """What has nothing to do with registers."""
        for hook in look.hooks:
            american = self.game.american(hook.name)
            if american in self.closed:
                yield Finding(hook.path, hook.line, f"{hook.name} is closed for mods: the port does its work itself, or it runs around the whole program.",
                              "It can be called. To change what happens there, go around a function that calls it.")
        for name, path, line, view in look.moments:
            if name not in MOMENTS:
                near = close_to(name, MOMENTS)
                yield Finding(path, line, f'There is no moment "{name}".', f'Did you mean "{near[0]}"?' if near else f"There are {', '.join(MOMENTS)}.")
            elif view != {"": ">v", "const char *name": "p>v", "s32 slot": "w>v"}[MOMENTS[name]]:
                yield Finding(path, line, f"AE3_ON({name}, ...) has other arguments here than it gets.", f"Write AE3_ON({name}, ({MOMENTS[name] or 'void'})).")
        for name, path, line, kinds in look.defines:
            entry = self.entry(name)
            if entry:
                yield Finding(path, line, f"This makes a function with the name of one of the game's, {name}. The game would go on with its own.",
                              f"Write AE3_REPLACE({head(declaration(entry))}) to take its place, AE3_WRAP to go around it, or give yours another name.")
        for variable in look.own_variables:
            if self.game.address(variable.name) is not None:
                yield Finding(variable.path, variable.line, f"This makes a variable of its own with the name of one of the game's, {variable.name}. "
                              "The game does not see it.", "Write extern in front of it and leave out the value. Values go into the game while it runs, "
                              "for example in AE3_ON(start, (void)).")
        for variable in look.variables:
            if not self.is_own(variable.name, mine):
                yield from self.variable(variable)

    def variable(self, variable):
        address = self.game.address(variable.name)
        if address is None or address in self.game.functions:
            yield self.unknown(variable, "variable")
            return
        if not any(first <= address < last for first, last in MEMORY):
            yield Finding(variable.path, variable.line, f"{variable.name} lies outside of the game's memory, which goes from 00100000 to 02000000.",
                          "Look at the address once more.")
            return
        american = self.game.american(variable.name)
        functions = self.base.known["numbers"].get(f"{american:08X}") if american is not None else None  # the American facts say it for all three
        if functions and variable.written:
            names = [self.base.known["functions"].get(key, {}).get("name", key) for key in functions]
            yield Finding(variable.path, variable.line, f"{variable.name} is a number inside of a calculation. The port has its own copy of it in "
                          f"{listed(names)}, so nothing happens when it changes here.",
                          f"Go around {'that function' if len(names) == 1 else 'these functions'} instead.", False)
            return
        known = self.game.known["variables"].get(variable.name)
        if known and (theirs := SIZES.get(known["type"])) and (ours := OF_IR.get(variable.type)) and theirs != ours:
            yield Finding(variable.path, variable.line, f"{variable.name} is of the type {known['type']} in the game, and this uses it as another one.",
                          f"Write extern {known['type']} {variable.name};", False)

    def unknown(self, use, what="function"):
        """A name that this version of the game does not have."""
        name = use.name
        american = self.game.american(name)
        version, short, define = VERSIONS[self.game.known["version"]]
        if american is not None and not self.game.version.is_base and (what == "variable") != (american in self.base.functions):
            others = '", "'.join(s for _, s, _ in VERSIONS.values() if s != short)
            macro = "AE3_WRAP_IF_THERE goes around it only where it is. Or put the lines between" if isinstance(use, Hook) else "Put the lines between"
            return Finding(use.path, use.line, f"The {version} version has no {what} {name}.",
                           f'{macro} #ifndef {define} and #endif. Or say in mod.json that the mod is only for "discs": ["{others}"].')
        if re.match(r"^(?:func|D)_(?:JP|PAL)_[0-9A-F]{8}$", name):
            tag = "Japanese" if "_JP_" in name else "European"
            other = next(d for v, _, d in VERSIONS.values() if v == tag)
            return Finding(use.path, use.line, f"Only the {tag} version has {name}.", f"Put the lines between #ifdef {other} and #endif.")
        plain = mangling.readable([name])[name] if name.startswith("_Z") else name
        bare = plain.split("(")[0]
        if what == "variable" and (entry := self.entry(name)):
            return Finding(use.path, use.line, f"{name} is a function of the game, and no variable.", f"It is {declaration(entry)}")
        if what == "function" and bare in self.game.known["variables"]:
            return Finding(use.path, use.line, f"{bare} is a variable of the game, and no function.",
                           "Only functions can be gone around. AE3_ON(step, (void)) can look at it, or set it, at each step." if isinstance(use, Hook) else
                           "To set it, write = and the value.")
        if plain != name and (bare == ROOT or self.game.address(bare) is not None):
            return Finding(use.path, use.line, f"{bare} is a {what} of C, and this file asks for one of C++.", 'Write extern "C" in front of its declaration.')
        near = self.like(bare)
        return Finding(use.path, use.line, f'There is no {what} "{plain}".',
                       f'Did you mean "{near[0]}"?' if near else "Neither the game nor a file of this mod has it. The command find looks names up.")

    def compare(self, use, signature_of):
        """One hook or one call against the function."""
        is_hook, name = isinstance(use, Hook), use.name
        entry = self.entry(name)
        if entry is None:
            if not (use.kind == IF_THERE if is_hook else use.may_be_missing) or self.game.american(name) is None:
                yield self.unknown(use)
            return
        usual, wanted = signature_of is None, parts(entry)
        out = report.interface(entry["signature"])[1]
        believed = use.view
        if usual and (why := beyond_the_usual(wanted, entry, out)):
            yield Finding(use.path, use.line, f"{name} {why}.", EXACT)
            return
        if is_hook and entry.get("left") and usual:
            yield Finding(use.path, use.line, f"{name} gives nothing back, but some of its callers use what it leaves behind.", EXACT)
        if is_hook and not usual:
            believed = signature_of(name) or believed
        shown = f"In the game it is {declaration(entry)}"
        if problem := self.arguments(use, believed, wanted, entry, usual):
            yield Finding(use.path, use.line, problem, shown)
        elif problem := self.result(use, believed, entry, out, usual):
            yield Finding(use.path, use.line, problem, shown)
        elif is_hook and entry["signature"].split(">")[1][0] == "v":
            if use.view.split(">")[1][0] != "v":
                yield Finding(use.path, use.line, f"{name} gives nothing back, and here it does. The game does not look at it.", shown, False)
            elif usual and out not in ("", "left") and not entry.get("left"):
                yield Finding(use.path, use.line, f"{name} gives nothing back, but leaves the result of the last function that it calls. "
                              "In a table of functions somebody may rely on that.",
                              "The exact form hands it on: #define AE3_EXACT as the first line of this file.", False)
        for path, line, always in use.again if is_hook else ():
            if always or use.kind != REPLACES:  # what takes the place of a function that calls itself may do that too
                yield Finding(path, line, f"{name} is called by its name here, inside of what "
                              f"{'takes its place' if use.kind == REPLACES else 'goes around it'}. "
                              f"So it comes here again{', each time, and that never ends' if always else ''}.",
                              f"What the game did before is AE3_NEXT({name})(...){', and only AE3_WRAP has that' if use.kind == REPLACES else ''}.", always)
        if is_hook and use.kind != REPLACES and not use.goes_on and not use.again:
            yield Finding(use.path, use.line, f"This goes around {name} and never calls AE3_NEXT({name}): then nothing of the game's function happens, "
                          "and nothing of other mods that go around it.", "If that is meant, write AE3_REPLACE.", False)
        if is_hook and entry.get("other_forms"):
            names = [f"func_{other}" for other in entry["other_forms"]]
            yield Finding(use.path, use.line, f"{name} makes or removes an object, and the game has it a second time as {listed(names)}, "
                          "which does not come by here.", "Go around that one as well.", False)
        if not is_hook and (american := self.game.american(name)) in NAMED_VALUES:
            yield Finding(use.path, use.line, f"{name} puts {NAMED_VALUES[american]} into one of the game's tables of named values, "
                          "and the one of func_002716BC goes into the save.",
                          "Use only names there that the game has itself. For what your mod remembers there is ae3_keep().", False)

    def arguments(self, use, believed, wanted, entry, usual):
        """What is wrong with the arguments, as a sentence, or None."""
        is_hook = isinstance(use, Hook)
        if "?" in believed.split(">")[0]:
            return f"{use.name} gets {WORDS['?']} here."
        mine, theirs = signatures.Form(believed), signatures.Form(entry["signature"])
        words = [word(letter, kind) for letter, kind in zip(mine.kinds, [*use.kinds[:-1], *[""] * len(mine.kinds)])]
        needed = max((i + 1 for i, (letter, _) in enumerate(wanted) if letter.islower()), default=0)
        number_of = f"{use.name} has {counted(len(wanted), 'argument')} in the game, and {'here' if is_hook else 'this call gives'} {len(words) or 'none'}."
        if len(use.kinds) - 1 > len(wanted) and not theirs.variadic:
            return number_of
        have = dict(zip(map(str, mine.places), mine.kinds))
        for number, (place, (letter, kind)) in enumerate(zip(theirs.places, wanted)):
            # A large structure travels by address. A declaration by value would let the PC put the bytes on the stack instead.
            if usual and letter.lower() == "r" and have.get(str(place)) not in (None, "p"):
                return f"Argument {number + 1} of {use.name} is a structure passed by address. Use a pointer and make a copy before changing it."
            if letter.isupper():
                continue
            mine_there = have.get(str(place))
            if mine_there is None:
                if len(words) < needed:
                    return number_of
                return f"Argument {number + 1} of {use.name} is {word(letter, kind)} in the game, and here it is {words[number]}."
            if letter in "qx" and mine_there not in "qx" and (is_hook or letter == "q"):
                return f"Argument {number + 1} of {use.name} has 128 bits in the game, and here fewer. They are lost on the way."
            if letter == "l" and usual and is_hook and mine_there == "w":
                return f"The game looks at 64 bits of argument {number + 1} of {use.name}, and here it has 32."
            if number < len(use.kinds) - 1 and (kind == "double") != (use.kinds[number] == "double") and letter == "l":
                return f"Argument {number + 1} of {use.name} is {word(letter, kind)} in the game, and here it is {words[number]}."
        if usual and [slot(p) for p in mine.places] != [slot(p) for p in theirs.places][:len(mine.places)]:
            return f"{use.name} has so many arguments that they lie on the stack. {EXACT}"
        return None

    def result(self, use, believed, entry, out, usual):
        """What is wrong with the result, as a sentence, or None."""
        is_hook, name = isinstance(use, Hook), use.name
        mine = report.interface(believed)[1]
        nothing, no_result = believed.split(">")[1][0] == "v", entry["signature"].split(">")[1][0] == "v"
        if is_hook and nothing and not no_result and mine != out:
            return f"{name} gives something back, and here it gives nothing. Whoever calls it would go on with a random number."
        if nothing or is_hook and no_result or not is_hook and not use.result_used:
            return None
        if out in ("", "left"):
            return f"{name} gives nothing back, and this uses its result."
        if (out == "f0") != (mine == "f0"):
            theirs = "an f32" if out == "f0" else "a whole number or a pointer"
            return f"{name} gives back {theirs}, and here it is {'an f32' if mine == 'f0' else 'something else'}."
        if out == "v0:128" and mine != out and is_hook:
            return f"{name} gives back 128 bits, and here fewer. The others are lost."
        if out == "v0:64" and mine == "v0" and is_hook:
            return f"{name} gives back 64 bits, and here 32."
        if out != "v0:128" and mine == "v0:128":
            return f"{name} gives back {'64' if out == 'v0:64' else '32'} bits, and here 128."
        return None


SIZES = {**{f"{sign}{bits}": bits for sign in "su" for bits in (8, 16, 32, 64, 128)}, "f32": "f32", "f64": "f64", "char": 8, "bool": 8, "int": 32}
OF_IR = {"i1": 8, "i8": 8, "i16": 16, "i32": 32, "i64": 64, "i128": 128, "float": "f32", "double": "f64"}


def parts(entry):
    """What the game has for each argument, as (letter, type in the IR). A capital letter: it never looks at it. No type: its source does not mention the
    argument, and it goes on to the function that is called next."""
    letters = entry["signature"].split(">")[0].rstrip(".")
    kinds = [kind for kind in ir.split_list(entry["type"][entry["type"].index("(") + 1:entry["type"].rindex(")")]) if kind != "..."]
    if len(kinds) > len(letters):  # a structure comes back in a register: the first argument is only the place for it
        kinds = kinds[1:]
    return list(zip(letters, [*kinds, *[""] * len(letters)]))


def beyond_the_usual(wanted, entry, out):
    """Why the usual form cannot meet this function, or None."""
    if "." in entry["signature"].split(">")[0]:
        return "takes any number of arguments (...)"
    for number, (letter, kind) in enumerate(wanted):
        letter = letter.lower()
        if letter in "qx":
            return f"takes 128 bits as argument {number + 1}"
        if letter == "h":
            return "gives back a structure"
        if letter == "s":
            return f"takes a structure as argument {number + 1}"
        if kind == "double":
            return f"takes an f64 as argument {number + 1}"
    if out == "v0:128":
        return "gives back 128 bits"
    if entry["signature"].split(">")[1][0] == "s":
        return "gives back a structure"
    return "gives back an f64" if entry["type"].startswith("double") else None


def slot(place):
    """Where an argument lies on this PC."""
    if place.row == "a" and place.number >= 6:
        return "s", place.number - 6
    return (place.row, place.number + 2) if place.row == "s" else (place.row, place.number)


def counted(number, what):
    return f"{number or 'no'} {what}{'' if number == 1 else 's'}"


def listed(names):
    if len(names) > 4:
        return f"{', '.join(names[:3])} and {len(names) - 3} more"
    return names[0] if len(names) == 1 else f"{', '.join(names[:-1])} and {names[-1]}"


def not_gone_around(path, line, name):
    """name: what AE3_NEXT(...) has become"""
    name = name.removeprefix(NEXT)
    if not name:
        return Finding(path, line, "The bracket behind AE3_NEXT is empty.", "The name of the function belongs into it: AE3_NEXT(the_function)(...)")
    return Finding(path, line, f"AE3_NEXT({name}) is used, but this file does not go around {name}.",
                   f"Write AE3_WRAP(..., {name}, ...) first. A function that you only want to call is called by its name: {name}(...).")


def close_to(name, names):
    """The nearest names, the best one first: those that differ only in capitals or underlines, then those with few other letters."""
    plain = lambda text: text.lower().replace("_", "")
    same = sorted(n for n in names if plain(n) == plain(name))
    if same or re.match(r"^(?:func|D)_", name):  # one address is not near another one
        return same
    return difflib.get_close_matches(name, [n for n in names if abs(len(n) - len(name)) < 6 and not re.match(r"^(?:func|D)_", n)], 3, 0.8)


# --- declarations ---------------------------------------------------------------------------------------------------

BY_LETTER = {"p": "void *", "f": "f32", "w": "s32", "l": "s64", "q": "s128", "x": "s128"}  # of an argument that its source does not mention
ONLY_IN_C = {"this", "class", "new", "delete", "operator", "template", "typename", "private", "public", "protected", "virtual", "friend", "using", "namespace",
             "try", "catch", "throw", "explicit", "mutable", "and", "or", "not", "xor"}  # names of parameters that C++ does not allow
PARAMETER = re.compile(r"^(.*?[\s*])([A-Za-z_]\w*)$|^(.*\(\*)\s*(\w*)\s*(\).*)$", re.S)  # Player *player, or void (*function)(void)


def pieces(entry, with_header=False):
    """(result, [(type, name)]) of a function, only with types that every mod has: void * for a pointer to something that only the game's source knows. The
    exception is a structure, which a mod has to describe itself. with_header: with the types of the header file that declares the function."""
    in_words = as_declared if with_header else plain_type
    kinds = ir.split_list(entry["type"][entry["type"].index("(") + 1:entry["type"].rindex(")")])
    before, _, inside = entry.get("declared", "").partition("(")
    given = [part for part in split_parameters(inside.rpartition(")")[0]) if part not in ("", "void")]
    words, structure = before.split(), None
    if len(given) + 1 == len(kinds) and words and words[:-1] != ["void"] and entry["type"].startswith("void ("):  # a structure comes back
        kinds, structure = kinds[1:], " ".join(words[:-1])
    if len(given) + 1 == len(kinds) and given:  # a method: the object itself comes first and has no name
        given = ["void *self", *given]
    given = given if len(given) == len(kinds) else [""] * len(kinds)
    parameters, letters = [], (letter for letter in "abcdefghijklmnopqrstuvwxyz" if not any(re.search(rf"\b{letter}\b", text) for text in given))
    arguments = parts(entry)
    for number, (kind, text) in enumerate(zip(kinds, given)):
        if kind == "...":
            parameters.append(("...", ""))
            continue
        match, name = PARAMETER.match(text), ""
        if match and match[3]:
            text, name = match[3] + match[5], match[4]
        elif match and match[2] not in PLAIN_WORDS | {"bool", "long"}:
            text, name = match[1].strip(), match[2]
        by_address = number < len(arguments) and arguments[number][0].lower() == "r"
        parameters.append(("const void *" if by_address else in_words(text, kind), name + "_" if name in ONLY_IN_C else name or next(letters)))
    more = [letter for letter, kind in arguments if not kind]  # what its source does not mention
    while more and more[-1].isupper():
        more.pop()
    parameters += [(BY_LETTER[letter.lower()], f"more{number}") for number, letter in enumerate(more, 1)]
    result = " ".join(words[:-1]) + ("" if not words or "*" not in words[-1] else " " + "*" * words[-1].count("*"))
    return structure or in_words(result, entry["type"].split(" (")[0]), parameters


def plain_type(text, kind):
    """A type of C as the source writes it if every mod has it, else the one that fits to the type of the IR."""
    for theirs, ours in NOT_THE_SAME:
        text = re.sub(theirs, ours, text)
    words = re.findall(r"\w+", text)
    if words and set(words) <= PLAIN_WORDS and re.fullmatch(r"[\w\s*]+", text) and ("*" in text) == (kind == "ptr") and (text == "void") == (kind == "void"):
        return re.sub(r"\s*\*", " *", text, count=1).replace("* *", "**") if "*" in text else text
    return C_TYPES.get(kind, "struct { ... }" if kind[:1] in "%{[" else "s128")


def as_declared(text, kind):
    """A type as the source writes it."""
    return re.sub(r"\s*(\*+)\s*$", r" \1", text) if text else plain_type(text, kind)


def spelled(type_, name):
    if "(*)" in type_:  # a pointer to a function has its name inside
        return type_.replace("(*)", f"(*{name})", 1)
    return (type_ if type_.endswith("*") else type_ + " ") + name if name else type_


def name_for_mods(entry):
    """The name under which C reaches a function of the game: its own, or for one of C++ the address."""
    if re.fullmatch(r"[A-Za-z_]\w*", entry["name"]) and not entry["name"].startswith("_Z"):
        return entry["name"]
    return entry["key"] if "_" in entry["key"] else f"func_{entry['key']}"


def declaration(entry, name=None, with_header=False):
    """void func_0051E198(void *d)"""
    result, parameters = pieces(entry, with_header)
    inside = ", ".join(spelled(*p) for p in parameters) or "void"
    return f"{spelled(result, name or name_for_mods(entry))}({inside})"


def head(declared):
    """The three parts of a macro from such a line: void, func_0051E198, (void *d)"""
    before, _, inside = declared.partition("(")
    match = re.match(r"^(.*?[\s*])(\w+)$", before)
    return f"{match[1].strip()}, {match[2]}, ({inside}"


# --- several sources -----------------------------------------------------------------------------------------------

def made_by(looks):
    """The names of all functions and variables that these sources make for each other."""
    return {name for look in looks for name, *_ in look.defines} | {variable.name for look in looks for variable in look.own_variables}


def together(looks, game):
    """What stands twice in the sources of one mod: a function of the game that is taken, a moment, or a function or a variable of the maker's own. The port
    does not load such a mod, and in the exact form one of the two would be left out without a word."""
    looks, first, found = list(looks), {}, []
    entries = [
        # A function of the game has two names: its own, and the one with its address
        *(("game", game.address(hook.name) or hook.name, hook.name, hook.path, hook.line) for look in looks for hook in look.hooks),
        *(("moment", ("moment", name), name, path, line) for look in looks for name, path, line, _ in look.moments),
        *(("function", ("own", name), name, path, line) for look in looks for name, path, line, _ in look.defines),
        *(("variable", ("own", its.name), its.name, its.path, its.line) for look in looks for its in look.own_variables)]
    for what, key, *here in entries:
        there = first.setdefault(key, here)
        if there is not here:
            found.append(twice(what, *here, *there))
    return found


def twice(what, name, path, line, its_name, its_path, its_line):
    """The Finding about the second one of two things, which stands in this line of this file. The first one: its_..."""
    where = f"in this mod: {'above' if its_path == path else 'in ' + its_path.replace('/', os.sep)}, line {its_line}, as well."
    if what == "game":
        return Finding(path, line, f"{name}{f' is the same function as {its_name}, and' if its_name != name else ''} is taken twice {where}",
                       "Do both things in one function.")
    if what == "moment":
        return Finding(path, line, f"AE3_ON({name}, ...) stands twice {where}", "Do both things in one function.")
    name = mangling.readable([name])[name] if name.startswith("_Z") else name
    if (its_path, its_line) == (path, line):  # a header file
        return Finding(path, line, f"More than one file of this mod includes this one, so each of them makes {name}, and there can be only one.",
                       "Write static in front of it: then each has its own." + (
                           "" if what == "function" else " If all shall use the same one, write extern in front of it and no value, "
                           "and put the line as it is into one of the files."))
    return Finding(path, line, f"{name} is made twice {where}", "Give one of them another name, or write static in front of both." if what == "function" else
                   "If both files shall use the same one, write extern in front of it here, and no value. If each shall have its own, write static in front of both.")


def closed(path, short=None):
    """American addresses closed on every disc, plus the lines for a particular disc when requested."""
    result = set()
    for line in path.read_text(encoding="utf-8").splitlines():
        if short:
            line = line.removeprefix(f"# {short} ")
        if line.strip() and line[0] != "#":
            result.add(int(line.split()[0], 16))
    return result


def join(found):
    """found: {version: [Finding]}. One list in the order of files and lines. What not all versions have in common says which one it is about."""
    versions = list(found)
    where = {}
    for version in versions:
        for finding in dict.fromkeys(found[version]):
            where.setdefault((finding.path, finding.line, finding.text, finding.way_out, finding.stops), []).append(version)
    result = []
    for (path, line, text, way_out, stops), those in where.items():
        if len(those) < len(versions) and not re.match(r"^(?:The|Only the) (?:American|European|Japanese) version ", text):
            names = [VERSIONS[v][0] for v in those]
            text = f"In the {' and the '.join(names)} version: {text}"
        result.append(Finding(path, line, text, way_out, stops))
    return sorted(result, key=lambda f: (f.path, f.line, not f.stops, f.text.startswith("The compiler says"), f.text))  # what is known better stands first
