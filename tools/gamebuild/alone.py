"""Compiles program code that joins a finished image: mods in the exact form (tools/modkit), and the port's own moments.o (game/mods/).

The 21,000 sources of the game are not needed for it. What the passes ask about the game stands in the facts that the build of the image has written
(kit_facts.py); the names and their addresses come from config/ of the decompilation, and the header files from its include/.

    Game(facts, tree)           one version of the game
    to_ir(game, files, ...)     step 1: the sources as IR, or what the compiler says about them
    to_objects(game, units)     step 2: the passes, and an object for each source
    NotKnown                    from both: a source has something for which there is no rule here, because no source of the game does it

The rules are those of ae3_mod.h. A source defines a function of the game to go around it or to replace it, and calls ae3_next_<name> for what was there before.
In the object the function is called f_X, with its address X in this version, and the pointer ae3_next_func_Y, with the American address Y.
"""
import contextlib
import hashlib
import pathlib
import re
import tempfile
from dataclasses import dataclass, field

from . import build, facts, frontend, ir, mangling, passes, signatures, sources, textrules, toolchain
from .symbols import Symbols
from .versions import Version

FOLDER = "mod"  # of the sources in the staged tree
HEADERS = (".h", ".hpp", ".inc", ".inl")  # what lies beside them and can be included
NEXT, CALL_NEXT = "ae3_next_", "ae3_call_"
SERVICE = re.compile(r"^ae3_(?!next_|call_|on_|own_|row_)\w+$")
AS_USUAL = "gb_"  # names that begin like this are called as C does it on this PC, see signatures.OWN: the port is no function of the PS2
MARK = "ae3_row_"
LOAD_NEXT = re.compile(r"^  (%\S+) = load ptr, ptr @(" + NEXT + r"[\w$.]+), align \d+$")
NEXT_NAME = re.compile(r"@(" + NEXT + r")([\w$.]+)")
CALLED = re.compile(r"@" + CALL_NEXT + r"([\w$.]+)\(")
# LLVM writes in words what some numbers mean, and ir.py reads only the numbers: call i1 @llvm.is.fpclass.f32(float %1, /* (nan) */ i32 3)
IN_WORDS = re.compile(r"(?m)^(  .*@llvm\..*?)/\* .*? \*/ ")
THE_GAME = "the game"  # the module that stands for all sources of the game
WITH_LINES = ["-g", "-fdebug-compilation-dir=."]
# The front end says nothing about the sources of the game: they are as they are, and the matched code proves what they mean. In what somebody writes today,
# a number in place of an address is mostly a slip. Without the ones that the game's sources give everywhere (each of the others is in less than one of 25),
# and without what ae3_mod.h itself does or what works.
STRICT = ["-fsyntax-only", "-Wall", "-Wextra", "-Wtype-limits", *("-Wno-" + name for name in (
              "unused-parameter", "unknown-pragmas", "deprecated-attributes", "deprecated-non-prototype", "implicit-function-declaration",
              "return-type-c-linkage", "uninitialized", "gcc-compat", "extern-initializer", "c23-extensions", "unicode-whitespace", "sign-compare",
              "missing-field-initializers")),
          *(option.replace("-Wno-", "-Wno-error=") for option in frontend.RELAXED if option.startswith("-Wno-") and option != "-Wno-error")]


class NotKnown(RuntimeError):
    """unit: the source; what: the words of the step that has given up."""

    def __init__(self, unit, what):
        super().__init__(f"{unit.path}: {what}")
        self.unit, self.what = unit, what


@contextlib.contextmanager
def belongs_to(unit):
    """Whatever goes wrong inside is about this source."""
    try:
        yield
    except NotKnown:
        raise
    except Exception as problem:
        raise NotKnown(unit, f"{type(problem).__name__}: {problem}"[:2000]) from problem


class Game:
    """One version of the game: its names, and what a finished build knows about its functions."""

    def __init__(self, known, tree):
        """known: the contents of facts.json.xz; tree: a folder with include/ and config/ of the decompilation"""
        self.known, self.tree = known, pathlib.Path(tree)
        self.version, places = Version.load(self.tree, known["version"]), Version.of_image(known)
        # config/ is only sure about the names that the sources use, and a mod names any address (report.places).
        self.version.ranges, self.version.starts, self.version.moved = places.ranges, places.starts, places.moved
        self.symbols = Symbols.load(self.tree, version=self.version)
        self.functions = {int(entry["here"], 16): {**entry, "key": key} for key, entry in known["functions"].items()}  # by the address in this version
        self.keys = {address: entry["key"] for address, entry in self.functions.items()}  # -> American address as text, or a name
        self.spelled = {name: int(address, 16) for name, address in known["spelled"].items()}

    def address(self, name):
        """The address of a function or a variable in this version, or None."""
        address = self.symbols.address(name)
        if address is None and name.startswith("_Z"):
            if name not in self.spelled:
                self.spelled.update({name: None, **mangling.match([name], self.symbols.addresses)})
            address = self.spelled[name]
        return address

    def american(self, name):
        """Its American address, or None: also for one that this version does not have."""
        address = self.symbols.american_address(name)
        if address is None and (own := self.address(name)) in self.keys and re.fullmatch("[0-9A-F]{8}", self.keys[own]):
            address = int(self.keys[own], 16)
        return address

    def options(self):
        """What the sources get to see of the version."""
        return () if self.version.is_base else (*self.version.define, f"-D__EE_GP=0x{self.version.global_pointer:08X}")


@dataclass
class Unit:
    """One source on its way."""
    path: str                  # as the messages name it
    language: str              # "c" or "cpp"
    source: sources.Source
    text: str = ""             # IR
    errors: str = ""           # what the compiler says if it refuses the source
    doubts: str = ""           # what it warns of in a source that it accepts
    looks: str = ""            # the same IR with the lines of the source, for agree.py
    facts: dict = field(default_factory=dict)
    object: bytes = b""
    asm: dict = field(default_factory=dict)      # statements in the machine language of the PS2 (passes.describe)


def headers(tree, folder):
    """The header files of the game as the compiler takes them. They stay in `folder` for the next time, below a name that says what they were made from:
    a newer kit or a newer decompilation has others. Returns the folders for its -I."""
    made_from = hashlib.sha256()
    for path in [pathlib.Path(frontend.__file__), pathlib.Path(textrules.__file__), *sorted(path for path in (tree / "include").rglob("*") if path.is_file())]:
        made_from.update((path.relative_to(tree).as_posix() if path.is_relative_to(tree) else path.name).encode() + b"\0" + path.read_bytes())
    folder = pathlib.Path(folder) / f"headers-{made_from.hexdigest()[:16]}"
    if not (folder / "ready").exists():
        frontend.stage_headers(tree, folder, {}, {})
        (folder / "ready").write_text("", encoding="utf-8")
    return folder / "include", folder / "include" / "libc"


def to_ir(game, files, cache, include, root):
    """files: paths of .c and .cpp below the folder `root`. include: the folder with ae3_mod.h. cache: a folder for this version that may stay for the
    next time. Returns the Units; those with .errors did not compile."""
    theirs = headers(game.tree, cache)
    # The sources go into a folder of this build alone. So nothing is found there that an earlier one has left, and two builds can run at the same time.
    with tempfile.TemporaryDirectory(dir=cache, ignore_cleanup_errors=True) as stage:
        return staged_to_ir(game, files, pathlib.Path(stage), [pathlib.Path(include), *theirs], root)


def strict(command):
    """The same call of the compiler, for its warnings alone, and only for those about the maker's own files."""
    gone = {"-w", "-S", "-emit-llvm", "-o", "-", *WITH_LINES, "-fno-caret-diagnostics"}
    kept = [option for option in command if option not in gone and not option.startswith("-Wno-")]
    return [kept[0], *STRICT, *("-isystem" + option[2:] if option.startswith("-I") else option for option in kept[1:])]


def staged_to_ir(game, files, stage, includes, root):
    for path in sorted(path for path in root.rglob("*") if path.suffix.lower() in HEADERS and path.is_file()):
        text = path.read_text(encoding="utf-8", errors="replace")
        frontend.write(stage / FOLDER / path.relative_to(root), textrules.apply(text, "cpp", False)[0])
    units = []
    for path in files:
        name = path.relative_to(root).as_posix()
        language = "c" if path.suffix.lower() == ".c" else "cpp"
        options = ("-fno-ident", *(("-nostdinc++", "-fno-rtti") if language == "cpp" else ()), *game.options(), "-DAE3_EXACT=",
                   *(f"-I{folder.as_posix()}" for folder in includes))
        unit = Unit(name, language, sources.Source(f"{FOLDER}/{name}", language, options))
        units.append(unit)
        try:
            text, errors, used = frontend.to_ir(unit.source, path.read_text(encoding="utf-8", errors="replace"), (), stage)
        except ValueError as problem:
            unit.looks = toolchain.run(frontend.command(unit.source, stage, WITH_LINES), cwd=str(stage / unit.source.folder))[1]
            raise NotKnown(unit, str(problem)) from problem
        more = [option for _, rule, _, options in frontend.SECOND_TRY if rule in used for option in options]
        if text is None:  # once more, for the whole message with its notes
            command = [a for a in frontend.command(unit.source, stage, more) if a not in ("-fno-caret-diagnostics",)]
            unit.errors = toolchain.run(command, cwd=str(stage / unit.source.folder))[2] or "\n".join(errors)
            continue
        looks = frontend.command(unit.source, stage, [*more, *WITH_LINES])
        code, unit.looks, _ = toolchain.run(looks, cwd=str(stage / unit.source.folder))
        if code:
            unit.looks = text
        unit.doubts = toolchain.run(strict(looks), cwd=str(stage / unit.source.folder))[2]
        unit.text, unit.looks = without_words(text), without_words(unit.looks)
    return units


def without_words(text):
    """IR as ir.py reads it."""
    return IN_WORDS.sub(r"\1", text) if "/* " in text else text


class Program(facts.Program):
    """What the passes see of the whole game: the sources that are compiled now, and the functions of the game that these name, with their finished
    signatures."""

    def __init__(self, game, units):
        modules = {unit.source.name: unit.facts for unit in units}
        self.inside = set()   # (source, name): a static function or variable of the mod that happens to be called like one of the game's
        rows, wanted = [], {}
        for unit in units:
            for name, kind, *_ in [*unit.facts["functions"], *unit.facts["variables"]]:
                if kind == "internal":
                    self.inside.add((unit.source.name, name))
            # The header files of the game hold functions that the game has once. It keeps its own, and the copy in the mod goes.
            copies = [name for name, kind, *_ in unit.facts["functions"] if kind in ("copy", "weak")]
            for name in [*unit.facts["uses"], *copies]:
                original = name.removeprefix(CALL_NEXT)
                address = game.address(original)
                if address in game.functions:
                    wanted[name if name != original else self.plain(game, address)] = game.functions[address]["signature"]
        for name, signature in sorted(wanted.items()):
            handed = signatures.RESULT.match(signature.split(">")[1])[3]
            # resolve() looks at the last call of a function to know what it hands on. These stand for that call.
            last = self.plain(game, ord(handed)) if handed and handed != "?" else None
            rows.append([name, "strong", "", "", [signature, [], last]])
            if last:
                rows.append([last, "strong", "", "", [f">{handed}", [], None]])
        modules[THE_GAME] = {"functions": rows, "variables": [], "uses": [], "uses_data": [], "equations": []}
        super().__init__(modules, game.symbols)

    def find_owners(self, modules):
        self.others |= self.inside  # before anybody asks for an address
        super().find_owners(modules)

    @staticmethod
    def plain(game, address):
        """A name that says its address in this version."""
        return f"func_{'' if game.version.is_base else game.version.tag + '_'}{address:08X}"


def to_objects(game, units):
    """Fills .object of the units. Returns the Program: its signatures say how the functions of the units are called."""
    modules = {}
    for unit in units:
        with belongs_to(unit):
            modules[unit.path] = module = ir.parse(as_the_passes_want(unit.text))
            module.globals = [v for v in module.globals if not v.name.startswith(MARK)]
            unit.facts = facts.collect(module, False)
    program = Program(game, units)
    for unit in units:
        with belongs_to(unit):
            module = modules[unit.path]
            started = [str(v) for v in module.globals if v.name == "llvm.global_ctors"]  # the passes leave out what the original's start code does itself
            context = passes.Context(unit.source.name, program, True)
            text = finished(passes.run(module, context), game) + "".join(line + "\n" for line in started)
            unit.asm = context.asm
            code, unit.object, messages = compiled(text)
            if code:
                raise NotKnown(unit, messages.strip()[:2000])
    return program


def as_the_passes_want(text):
    """The names of a module so that the passes treat each as what it is. A call over ae3_next_X becomes a direct one of a function that is called like X: then
    everything that X looks at goes on to it, also the registers that the source says nothing about. The services of the port are called as usual in C."""
    lines, pointers = text.split("\n"), {}
    for i, line in enumerate(lines):
        if line.startswith("define "):
            pointers = {}
        elif match := LOAD_NEXT.match(line):
            pointers[match[1]] = match[2]
        elif pointers and "call " in line:
            call = ir.Call.parse(line)
            if call and call.callee in pointers:
                call.callee = "@" + CALL_NEXT + pointers[call.callee].removeprefix(NEXT)
                lines[i] = str(call)
    text = "\n".join(lines)
    services = {name for name in re.findall(r"(?m)^declare [^@\n]*@(ae3_\w+)\(", text) if SERVICE.match(name)}
    return re.sub(r"@(ae3_\w+)(?=\()", lambda m: f"@{AS_USUAL}{m[1]}" if m[1] in services else m[0], text)


def finished(text, game):
    """The other way round, after the passes, and with the American addresses in the names of the pointers."""
    lines, count = [], 0
    for line in text.split("\n"):
        match = CALLED.search(line) if "@" + CALL_NEXT in line else None
        if match and line.startswith("declare "):
            continue
        if match:
            count += 1
            lines.append(f"  %gb.next{count} = load ptr, ptr @{NEXT}{match[1]}, align 4")
            line = line.replace(match[0], f"%gb.next{count}(")
        lines.append(line)
    text = "\n".join(lines).replace(f"@{AS_USUAL}ae3_", "@ae3_")

    def change(match):
        american = game.american(match[2])
        return match[0] if american is None else f"@{NEXT}func_{american:08X}"
    return NEXT_NAME.sub(change, text)


def compiled(text, options=None):
    """IR to an object, as the game itself is made or with other options: (exit code, bytes, messages)."""
    with tempfile.TemporaryDirectory() as folder:
        listing, target = pathlib.Path(folder) / "code.ll", pathlib.Path(folder) / "code.o"
        listing.write_text(text, encoding="utf-8", newline="\n")
        code, _, messages = toolchain.run([toolchain.program("clang"), *(options or build.OBJECT_FLAGS), str(listing), "-o", str(target)])
        return code, b"" if code else target.read_bytes(), messages


def joined(objects):
    """One relocatable object of several: bytes from a list of bytes."""
    with tempfile.TemporaryDirectory() as folder:
        folder = pathlib.Path(folder)
        for i, data in enumerate(objects):
            (folder / f"{i:03}.o").write_bytes(data)
        code, _, messages = toolchain.run([toolchain.program("ld.lld"), "-m", "elf32_x86_64", "-r", "-o", str(folder / "all.o"),
                                           *(str(folder / f"{i:03}.o") for i in range(len(objects)))])
        if code:
            raise RuntimeError(messages.strip()[:2000])
        return (folder / "all.o").read_bytes()
