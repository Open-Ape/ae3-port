"""From the source file to IR: stages the text after the rules, then runs clang without optimisation.

The staged tree in <cache>/stage has the same folders as the decompilation, so a file includes its neighbours as before
and __FILE__ is the bare name, as in the original build. Headers go through the same rules.

If clang does not accept a source, its message may name something that a rule or an option for exactly this case solves
(SECOND_TRY). So these are used only where they are needed.
"""
import hashlib
import os
import pathlib
import re

from . import convention, fixes, folding, ir, textrules, toolchain
from .signatures import ALIGN, STRUCTURE

REPOSITORY = pathlib.Path(__file__).resolve().parents[2]
SHIM = REPOSITORY / "game" / "shim"

# Why SPARC, when the image is code for x86-64? For its calling convention, clang takes structures apart as soon as it writes
# IR: a class of 4 bytes becomes a plain i32, and nobody can tell any more that it was one. On 32-bit SPARC every structure
# stays visible in the IR (byval, sret), so that calls.py can pass it the way the PS2 does. Everything else that matters here
# is the same on both: 4-byte pointers, little endian, sizes and alignments of all types. passes.for_the_pc makes a module for x86-64 of it.
TARGET = ["--target=sparcel-unknown-linux-gnu", "-Xclang", "-fforce-enable-int128", "-Xclang", "-mlong-double-64", "-undef",
          "-Xclang", "-fexperimental-strict-floating-point"]  # the last one for the pragma in ee_shim.h
# What the sources mean. They were matched against machine code, not against the C standard: overflow wraps, pointers of any
# type may meet, null is an address like others, a function may end without its result. A variable that is read before it is
# set is 0, so that every run is the same.
MEANING = ["-fno-strict-aliasing", "-fwrapv", "-fwrapv-pointer", "-ffp-contract=off", "-fno-delete-null-pointer-checks",
           "-fno-strict-return", "-ftrivial-auto-var-init=zero", "-fno-builtin", "-fno-exceptions", "-fno-pic",
           "-mno-red-zone", "-fno-stack-protector", "-fno-asynchronous-unwind-tables", "-fno-threadsafe-statics",
           "-Xclang", "-mno-constructor-aliases"]
# The old compiler accepted much that clang calls an error. The matched code proves what it did with it.
RELAXED = ["-w", "-fpermissive", "-flax-vector-conversions=all", *("-Wno-" + w for w in (
    "error", "int-conversion", "incompatible-pointer-types", "incompatible-function-pointer-types",
    "implicit-function-declaration", "implicit-int", "return-type", "return-mismatch", "register", "asm-operand-widths",
    "narrowing", "reserved-user-defined-literal", "address-of-temporary"))]
LANGUAGE = {"c": ["-x", "c", "-std=gnu89", "-fgnu89-inline"], "cpp": ["-x", "c++", "-std=gnu++98"]}
ERROR = re.compile(r"^(.*?):(\d+):\d+: (?:fatal )?error: (.*)$", re.M)
# What clang says, the name of the solution, a rule for the text or None, options.
SECOND_TRY = [
    (re.compile("with exceptions disabled"), "exceptions", None, ["-fexceptions", "-fcxx-exceptions"]),
    (re.compile("matching output with type|impossible constraint in asm|invalid type .* in asm"), "tied_operands",
     textrules.tied_operands, []),
]


# The old compiler looked names up in a template only when it was used, also in base classes that depend on its parameter.
LATE_TEMPLATES = ["-fms-compatibility", "-fdelayed-template-parsing"]


def is_library(name):
    """Does this file belong to the C++ library, which needs `long` as a type of its own?"""
    return name.startswith("include/libstdcxx") or name.startswith("src/lib/libstdcxx")


# clang tells the optimizer what the language guarantees: this argument is set, that pointer is not null, a bool is 0 or 1. The
# original's machine code keeps no such promise, and code built on a broken one would silently go away.
PROMISE = re.compile(
    r"\b(?:noundef|nonnull|noalias|dead_on_unwind|dead_on_return(?:\(\d+\))?|dereferenceable(?:_or_null)?\(\d+\)) "
    r"|, !(?:nonnull|align|range|noundef|dereferenceable|noalias|alias\.scope) !\d+")

# A small class comes back in a register, unless it has a copy constructor of its own; then the caller gives the address of a
# place for it. TARGET writes the same IR for both. On 64-bit MIPS clang returns up to 16 bytes in registers with exactly this
# exception, so a second look with that target shows which functions these are.
SECOND_TARGET = ["--target=mips64el-unknown-linux-gnuabin32", *TARGET[1:]]
CALLED = re.compile(r"\bcall .*?([@%]" + ir.NAME + r")\(")


def doubtful_results(text):
    """The types of results that the PS2 returns in a register if the class has no copy constructor of its own."""
    found = {(m[2], int(a[1]) if (a := ALIGN.search(text, m.end())) else 0)
             for m in STRUCTURE.finditer(text) if m[1] == "sret" and "__ee_m" not in m[2]}
    if not found:
        return set()
    module = ir.Module(types=[line for line in text.split("\n") if line[:1] == "%" and " = type " in line])
    types = convention.Types(module)
    return {kind for kind, align in found if convention.structure_result(types.shape(kind, align), False) != "h"}


def results_by_address(text):
    """The functions of a module that write their result to an address: names, and for calls through pointers (name of the
    calling function, number of the call among those)."""
    found, function, count = set(), "", 0
    for line in text.split("\n"):
        if line.startswith(("define ", "declare ")):
            function, count = ir.FUNCTION_NAME.search(line)[1], 0
            if "sret(" in line:
                found.add(function)
        elif "call " in line or "invoke " in line:
            match = CALLED.search(line.replace("invoke ", "call "))
            if match and match[1][0] == "%":
                count += 1
                if "sret(" in line:
                    found.add((function, count))
    return found


def mark_hidden(text, other):
    """Marks "sret" as "hidden" where the second look says that the result does not come back in a register."""
    doubtful, hidden = doubtful_results(text), results_by_address(other)
    lines, function, count = text.split("\n"), "", 0
    for i, line in enumerate(lines):
        key = None
        if line.startswith(("define ", "declare ")):
            key = function = ir.FUNCTION_NAME.search(line)[1]
            count = 0
        elif "call " in line or "invoke " in line:
            match = CALLED.search(line.replace("invoke ", "call "))
            if match and match[1][0] == "%":
                count += 1
                key = (function, count)
            elif match:
                key = match[1][1:]
        if key in hidden and "sret(" in line and STRUCTURE.search(line)[2] in doubtful:
            lines[i] = line.replace("sret(", '"hidden" sret(', 1)
    return "\n".join(lines)


LAYOUTS = ["-Xclang", "-fdump-record-layouts"]
LAYOUT_LINE = re.compile(r"^\s*(\d+(?::\d+-\d+|:-)?) \| (\s*)(.*)$")
SIZE = re.compile(r"\[sizeof=(\d+)")


def layouts(text):
    """{class: (size, where its parts lie)} from what clang says with LAYOUTS, without the empty bases of textrules.open_bases."""
    found, text = {}, re.sub(r"\((unnamed|anonymous)[^()]* at [^()]*\)", r"(\1)", text)  # a place in the text says nothing
    for block in text.split("*** Dumping AST Record Layout")[1:]:
        lines = [m.groups() for line in block.split("\n") if (m := LAYOUT_LINE.match(line))]
        size = SIZE.search(block)
        if lines and size:
            parts = [(place, depth, what.replace(" (empty)", "")) for place, depth, what in lines[1:] if "__ee_open<" not in what]
            found[lines[0][2].replace(" (empty)", "")] = size[1], parts
    return found


def write(path, text):
    """Writes a file only if its content changes, with LF line ends."""
    data = text.encode("utf-8")
    if not path.exists() or path.read_bytes() != data:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)


def stage_header(tree, stage, name, corrections):
    """Copies one header or included source through corrections and rules. Returns its new content."""
    text, _ = fixes.apply((tree / name).read_text(encoding="utf-8", errors="replace"), corrections.get(name, ()))
    text, _ = textrules.apply(text, "c" if name.endswith(".c") else "cpp", is_library(name))
    write(stage / name, text)
    return name.encode() + b"\0" + text.encode("utf-8")


def stage_headers(tree, stage, extras, corrections):
    """Copies include/ and the local headers of the source folders through the rules. Returns a hash per folder (key ""
    for include/) that stands for the content of everything a source of this folder can include."""
    common = hashlib.sha256()
    for path in sorted(SHIM.glob("*.h")):  # freestanding/ is for game/ee/ and the like
        common.update(path.name.encode() + b"\0" + path.read_bytes())
    for path in sorted((tree / "include").rglob("*")):
        if path.is_file():
            common.update(stage_header(tree, stage, path.relative_to(tree).as_posix(), corrections))
    hashes = {"": common.hexdigest()}
    for folder, names in extras.items():
        own = hashlib.sha256()
        for name in names:
            own.update(stage_header(tree, stage, f"{folder}/{name}", corrections))
        hashes[folder] = own.hexdigest()
    return hashes


def command(source, stage, options, target=TARGET):
    """The compiler's arguments for a source, run in its staged folder."""
    include = (stage / "include").as_posix()
    flags = [f.replace("{include}", include) for f in source.flags]
    return [toolchain.program("clang"), *target, "-S", "-emit-llvm", "-O0", "-Xclang", "-disable-O0-optnone", "-o", "-",
            "-ferror-limit=5", "-fno-color-diagnostics", "-fno-caret-diagnostics", *LANGUAGE[source.language], *MEANING,
            *RELAXED, *options, "-include", (SHIM / "ee_shim.h").as_posix(), f"-I{SHIM.as_posix()}", *flags,
            "-nostdlibinc", f"-I{include}", f"-I{include}/libc", "-I.", source.file]


def other_layout(source, stage, options, text, opened):
    """Does the old compiler lay out a class of this source in another way? It does if the class lies differently with textrules.open_bases. None
    if clang does not accept that text."""
    found = []
    for version in (text, opened):
        write(stage / source.name, version)
        arguments = command(source, stage, options + LAYOUTS)
        arguments[arguments.index("-o") + 1] = os.devnull
        code, said, _ = toolchain.run(arguments, cwd=str(stage / source.folder))
        found.append(None if code else layouts(said))
    write(stage / source.name, text)
    before, after = found
    return None if after is None else any(before.get(name, after[name]) != after[name] for name in after)


def to_ir(source, text, corrections, stage):
    """Takes the text of a source through corrections, rules and clang. Returns (IR or None, errors, names of the rules)."""
    text, _ = fixes.apply(text, corrections)  # fixes.place has seen that they fit
    text, used = textrules.apply(text, source.language, is_library(source.name))
    used += ["fix"] * bool(corrections)
    options = LATE_TEMPLATES if is_library(source.name) else []
    opened = textrules.open_bases(text) if source.language == "cpp" else text
    while True:
        write(stage / source.name, text)
        code, result, messages = toolchain.run(command(source, stage, options), cwd=str(stage / source.folder))
        if code == 0 and opened != text:
            other = other_layout(source, stage, options, text, opened)
            if other is None or other:
                used.append("open_bases" if other else "open_bases_not_possible")
            text, opened = (opened, opened) if other else (text, text)
            if other:
                continue
        if code == 0:
            result = folding.plain_arithmetic(PROMISE.sub("", result))
            if source.language == "cpp" and doubtful_results(result):
                code, other, _ = toolchain.run(command(source, stage, options, SECOND_TARGET), cwd=str(stage / source.folder))
                if code:
                    return None, ["the second look at its classes failed"], used
                result = mark_hidden(result, other)
            return result, [], used
        for sign, name, rule, more in SECOND_TRY:
            if name not in used and sign.search(messages):
                used.append(name)
                text, opened = (rule(text), rule(opened)) if rule else (text, opened)
                options = options + more
                break
        else:
            errors = [f"{m[1]}:{m[2]}: {m[3]}" for m in ERROR.finditer(messages)]
            return None, errors or [messages.strip()[-300:] or f"clang stopped with code {code}"], used
