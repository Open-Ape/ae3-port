"""A source in the usual form of ae3_mod.h: plain code for this PC, that calls the game's functions as the game itself does.

clang writes its intermediate form (IR) without any optimisation. In that text the names of the game get their addresses in the American version, which the port
knows for all three. Whole numbers go to the game as they lie in a register of the console: all 64 bits, with their sign. Then clang makes the object.
"""
from gamebuild import calls, ir, toolchain
from gamebuild.agree import ROOT
from gamebuild.alone import without_words
from gamebuild.symbols import END_OF_CODE

# As runtime/CMakeLists.txt has them at made_up_mods. tests/test_kit.py compares the two. A call at the end of a function stays a call and does not become
# a jump: so a mod that has only handed on something wrong is still on the stack when the game stops behind it, and the port can name it.
TARGET = ["--target=x86_64-pc-linux-gnux32", "-Xclang", "-fforce-enable-int128", "-O2", "-msse4.1", "-ffreestanding", "-fno-pic", "-mno-red-zone",
          "-fstack-clash-protection", "-fno-stack-protector", "-fno-asynchronous-unwind-tables", "-fno-optimize-sibling-calls", "-fno-strict-aliasing",
          "-fwrapv", "-ffp-contract=off"]
LANGUAGE = {".c": ["-x", "c", "-std=gnu17"], ".cpp": ["-x", "c++", "-std=c++20", "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics"]}
# Without a result the game goes on with a random number. A function that goes around another one need not look at all its arguments, and the others that
# are left out here are about what works.
WARNINGS = ["-Wall", "-Wextra", "-Wtype-limits", "-Werror=return-type", *("-Wno-" + name for name in (
                "unused-parameter", "unknown-pragmas", "deprecated-attributes", "extern-initializer", "c23-extensions", "unicode-whitespace", "sign-compare",
                "missing-field-initializers"))]
MESSAGES = ["-fno-color-diagnostics", "-ferror-limit=40"]  # one wrong type in a macro gives four of them
IR = ["-S", "-emit-llvm", "-fno-ident", "-Xclang", "-disable-llvm-passes", "-o", "-"]  # "-O2" without its passes: nothing is marked as "leave this as it is"
OBJECT = [*TARGET, "-Wno-unused-command-line-argument", "-x", "ir", "-c"]
SMALL = ("i1", "i8", "i16", "i32")
SERVICES = "ae3_"


def to_ir(kit, release, root, name, lines):
    """(exit code, IR, messages) of a source. name: its path below `root` with /, where the compiler runs, so that nothing in the object says on which PC it was
    made. lines: with debug information, for gamebuild/agree.py."""
    suffix = name[name.rindex("."):].lower()
    include, game = kit.include.as_posix(), (kit.tree / "include").as_posix()
    command = [toolchain.program("clang"), *TARGET, *LANGUAGE[suffix], *WARNINGS, *MESSAGES, *(["-g", "-fdebug-compilation-dir=."] if lines else []), *IR,
               *kit.game(release).version.define, "-isystem", include, "-nostdlibinc", "-isystem", game, "-isystem", game + "/libc", name]
    code, text, messages = toolchain.run(command, cwd=str(root))
    return code, without_words(text), messages


def for_the_game(text, game, others):
    """The IR with the names of the game as addresses, and its numbers as wide as its registers. others: names that other files of the mod make."""
    module = ir.parse(text)
    own = {*others, *(f.name for f in module.functions if f.body is not None), *(v.name for v in module.globals if v.value is not None),
           *(a.name for a in module.aliases)}
    places = {ROOT: "llvm.sqrt.f32"} if ROOT not in own and any(f.name == ROOT and f.type == "float (float)" for f in module.functions) else {}

    def place(name):
        """func_XXXXXXXX or D_XXXXXXXX for a name of the game, else None."""
        if name not in places:
            is_ours = name in own or name.startswith((SERVICES, "llvm.")) or name in ("memcpy", "memmove", "memset")
            address = None if is_ours else game.american(name)
            places[name] = None if address is None else f"{'func' if address < END_OF_CODE else 'D'}_{address:08X}"
        return places[name]

    def renamed(text):
        return ir.rename(text, lambda name: "@" + place(name) if place(name) else None) if "@" in text else text

    lines = calls.Lines()
    for function in module.functions:
        if function.body is None:
            continue
        body = []
        for line in function.body:
            call = ir.Call.parse(line) if "call " in line else None
            if call and (call.callee[0] == "%" or call.callee[0] == "@" and place(ir.unquote(call.callee))):
                for argument in call.arguments:
                    if argument.type in SMALL:
                        argument.value = lines.widen(argument.type, argument.value, argument.attributes)
                        argument.type, argument.attributes = "i64", ""
                body += lines.take()
                line = str(call)
            body.append(renamed(line))
        function.body = body
    kept = []
    for function in module.functions:
        if function.body is None and place(function.name):
            function.name = place(function.name)
            if any(other.name == function.name for other in kept):  # two names for one function
                continue
            for parameter in function.parameters:
                if parameter.type in SMALL:
                    parameter.type, parameter.attributes = "i64", ""
        kept.append(function)
    module.functions = kept
    variables = {}
    for variable in module.globals:
        if variable.value is None:
            variable.name = place(variable.name) or variable.name
        else:
            variable.value = renamed(variable.value)
        variables.setdefault(variable.name, variable)
    module.globals = list(variables.values())
    return str(module)
