"""The command build: source\\*.c and *.cpp become code\\*.o and needs.json (docs/mods/FORMATS.md, section 9).

Every source is compiled for each version of the game that the mod is for, and compared with the functions of that version. If the results are the same bytes,
one object is enough. Otherwise each version gets a folder of its own.
"""
import codecs
import contextlib
import json
import re
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field

from gamebuild import agree, alone, elf, report, toolchain
from gamebuild.agree import Finding

from . import usual
from .kit import ENCODING, RELEASES, Trouble, check_output, in_one_step, say, shown
from .said import NOT_CODE, Words, bare
from .slips import FOR_PRINTF, WRITES

COMPILER = 23  # the version of LLVM that the port itself is built with
EXACT = re.compile(r"^\s*#\s*define\s+AE3_EXACT\b", re.M)
OF_THE_HEADER = re.compile(r"\b(?:AE3_(?!EXACT\b)|ae3_)\w+|\b(?:[us](?:8|16|32|64|128)|f32|f64)\b")
ASKS_FOR_A_VERSION = re.compile(r"^\s*#\s*(?:el)?if.*?\bAE3_(US|EU|JP)\b")
ASKS_FOR = re.compile(r'\bae3_setting(?:_number|_is)?\s*\(\s*"([^"\\\n]*)"')
NEARLY_A_SOURCE = re.compile(r"\.(?:cc|cxx|(?:c|cpp)\.txt)$", re.IGNORECASE)
NOT_UTF_8 = re.compile("[\udc80-\udcff]")  # what "surrogateescape" makes of such a byte
NOT_SEEN = re.compile("[\u00ad\u200b-\u200f\u2028-\u202e\u2060-\u2069\ufeff]")  # signs without a picture, which web pages have between words
IN_ASM = re.compile(r"<inline asm>:\d+:\d+: error: .*\n\s*((\S+).*)")  # clang shows the instruction, and not the line of the source
# What a compiler asks for by itself, and what it means if a mod needs it.
OF_THE_COMPILER = {
    "__cxa_atexit": "a global object with a destructor. A mod never ends, so nothing would call it. Leave the destructor out, "
                    "or make the object with a pointer",
    "__cxa_pure_virtual": "a class with a function \"= 0\". Give that function a body",
    agree.ROOT: f"it has to be declared as f32 {agree.ROOT}(f32 x)",
}


@dataclass
class Result:
    """What one version of the game got."""
    objects: dict = field(default_factory=dict)   # name of the file -> bytes
    forms: dict = field(default_factory=dict)     # American address -> {"in", "out"}
    taken: set = field(default_factory=set)       # gone around or replaced, by American address
    may_be_missing: set = field(default_factory=set)
    findings: list = field(default_factory=list)
    is_called: bool = True                        # something of the game leads into this code


def compiler():
    """Is clang there, and which one? Returns (number, line of the version)."""
    line = toolchain.version()
    match = re.search(r"version (\d+)", line)
    return int(match[1]) if match else 0, line


def needs_compiler():
    try:
        number, line = compiler()
    except SystemExit:
        raise Trouble("clang is not here. Program code needs it, and nothing else in the kit does.\n"
                      "    winget install LLVM.LLVM --version 23.1.5\n    installs it. "
                      "If it is there already, name its folder in the variable GAMEBUILD_LLVM.") from None
    if number < 21:
        raise Trouble(f"This is {line}. The kit needs LLVM {COMPILER}.\n    winget install LLVM.LLVM --version 23.1.5")
    return number


def object_names(mod):
    """{path of a source below source\\, with /: name of its object}"""
    folder, names = mod.folder / "source", {}
    for path in mod.sources():
        name = path.relative_to(folder).as_posix()
        target = name[:name.rindex(".")].replace("/", "-") + ".o"
        for other, taken in names.items():
            if taken.lower() == target.lower():
                raise Trouble(f"{shown('source/' + other)} and {shown('source/' + name)} would both become {shown('code/' + target)}. "
                              "Give one of them another name.")
        names[name] = target
    return names


def build(kit, mod):
    """Builds the code of a mod. Returns (findings, names of the written files): if a finding stops, nothing has been written."""
    names = object_names(mod)
    if not names:
        return [], []
    letters = list(odd_letters(mod))
    if any(finding.stops for finding in letters):
        return letters, []
    number = needs_compiler()
    exact = {name for name in names if EXACT.search((mod.folder / "source" / name).read_text(encoding="utf-8", errors="replace"))}
    if exact and number != COMPILER:
        raise Trouble(f"{shown('source/' + min(exact))} is in the exact form, which is made with LLVM {COMPILER} only. This is {compiler()[1]}.")
    with ThreadPoolExecutor(len(RELEASES)) as pool:
        results = dict(zip(mod.releases, pool.map(lambda release: one_version(kit, mod, release, names, exact), mod.releases)))
    for result in results.values() if not any(result.is_called for result in results.values()) else ():
        result.findings.append(Finding(f"source/{next(iter(names))}", 0, "Nothing ever calls this code.",
                                       "AE3_WRAP and AE3_REPLACE bind it to a function of the game, AE3_ON to a moment. ae3_mod.h describes them.", False))
    findings = agree.join({release.name: [*result.findings, *letters, *without_the_compiler(mod, names)] for release, result in results.items()})
    if any(finding.stops for finding in findings):
        return findings, []
    return findings, write(kit, mod, results, apart=bool(exact), number=number)


def one_version(kit, mod, release, names, exact):
    """All sources for one version of the game."""
    result, words, game = Result(), Words(kit, release), kit.game(release)
    root, looks, texts = mod.folder / "source", {}, {}
    for name in names:
        if name in exact:
            continue
        code, text, messages = usual.to_ir(kit, release, mod.folder, "source/" + name, True)
        found = words.findings(messages, "", mod.folder)
        if code:
            result.findings += why_not(mod, name, found, messages)
            continue
        result.findings += found
        if look := looked_at(result, name, text):
            looks[name] = look
            texts[name] = usual.to_ir(kit, release, mod.folder, "source/" + name, False)[1]
    units = []
    if exact:
        try:
            units = alone.to_ir(game, [root / name for name in names if name in exact], kit.cache / release.name, kit.include, root)
        except alone.NotKnown as problem:
            result.findings.append(beyond_the_game(problem))
        for unit in units:
            folder = "source/" + unit.path.rpartition("/")[0]
            if unit.errors:
                result.findings += why_not(mod, unit.path, words.findings(unit.errors, folder, mod.folder), unit.errors)
            elif look := looked_at(result, unit.path, unit.looks, folder):
                looks[unit.path] = look
                result.findings += words.findings(unit.doubts, folder, mod.folder, only_doubts=True)
        units = [unit for unit in units if not unit.errors]
    if any(f.stops for f in result.findings):
        return result
    result.findings += agree.together(looks.values(), game)
    if units and any(f.stops for f in result.findings):  # the passes of the exact form keep only one of two things with the same name
        return result
    try:
        program = alone.to_objects(game, units) if units else None
    except alone.NotKnown as problem:
        result.findings.append(beyond_the_game(problem))
        return result
    mine, agreement = agree.made_by(looks.values()), kit.agreement(release)
    sources = {unit.path: unit.source.name for unit in units}
    for name, look in looks.items():
        signature_of = (lambda function, source=sources[name]: program.own_signature(function, source)) if name in exact else None
        result.findings += [explained(finding) for finding in agreement.findings(look, mine, signature_of)
                            if '"__dso_handle"' not in finding.text]  # belongs to __cxa_atexit
        note_forms(result, look, mine, agreement)
    result.is_called = any(look.hooks or look.moments or any(v.name == "llvm.global_ctors" for v in look.module.globals) for look in looks.values())
    if any(f.stops for f in result.findings):
        return result
    for name, text in texts.items():
        code, data, messages = alone.compiled(usual.for_the_game(text, game, mine), usual.OBJECT)
        if code:
            result.findings.append(failed(mod, name, messages))
        result.objects[names[name]] = data
    result.objects.update({names[unit.path]: unit.object for unit in units})
    if all(result.objects.values()):
        result.findings += nobody_has(game, result.objects, names, looks)
    return result


def looked_at(result, name, text, folder=""):
    """What a source says (agree.Look), or None and a Finding: the compiler takes more than anybody has thought of here."""
    try:
        return agree.Look(text, folder)
    except Exception as problem:
        result.findings.append(Finding("source/" + name, 0, f"The compiler takes this file, but the kit cannot read what it makes of it: {problem}.",
                                       "Something unusual stands in it. Write that in another way."))
        return None


def why_not(mod, name, found, messages):
    """What to say about a source that the compiler has refused. found: what it has said, as Findings. If the source uses what ae3_mod.h has
    and asks for this file nowhere, all of that follows from it, and one sentence is enough."""
    text = (mod.folder / "source" / name).read_text(encoding="utf-8", errors="replace")
    headers = [path.read_text(encoding="utf-8", errors="replace") for path in mod.sources(alone.HEADERS)]
    use = OF_THE_HEADER.search(text)
    if use and not any("ae3_mod" in part for part in (text, *headers)) and not any(finding.text.startswith("There is no header file") for finding in found):
        return [Finding("source/" + name, text.count("\n", 0, use.start()) + 1, f"The compiler does not know what {use[0]} is.",
                        'Write above: #include "ae3_mod.h"')]
    return found if any(finding.stops for finding in found) else [failed(mod, name, messages)]


def odd_letters(mod):
    """Files that an editor or the > of PowerShell has saved in another way, and signs that nobody can see. The compiler names no place in a file
    with UTF-16, and in the exact form it never sees a wrong letter, because it gets a copy of the source."""
    folder = mod.folder / "source"
    for path in [*mod.sources(), *mod.sources(alone.HEADERS)]:
        name, data = "source/" + path.relative_to(folder).as_posix(), path.read_bytes()
        if data.startswith((codecs.BOM_UTF16_LE, codecs.BOM_UTF16_BE)):
            yield Finding(name, 0, "This file is saved as UTF-16, and the compiler reads only UTF-8.", ENCODING)
            continue
        text = data.removeprefix(codecs.BOM_UTF8).decode("utf-8", "surrogateescape")
        for match in NOT_CODE.finditer(text) if NOT_UTF_8.search(text) else ():
            if match[0][0] in "\"'" and NOT_UTF_8.search(match[0]):  # and not a comment, where it does nothing
                yield Finding(name, text.count("\n", 0, match.start()) + 1, "This has letters that are not saved as UTF-8, and others would come out.",
                              ENCODING, False)
        for number, line in enumerate(bare(text).split("\n") if NOT_SEEN.search(text) else (), 1):
            if NOT_SEEN.search(line):
                yield Finding(name, number, "In this line is a sign that nobody can see, and the compiler does not take it.",
                              "Mostly it has come along from a web page. Delete the line, and type it anew.")


def without_the_compiler(mod, names):
    """What the compiler cannot know, because it stands in mod.json or in the name of a file. None of it stops a build."""
    keys = mod.settings
    for name in names:
        for number, line in enumerate((mod.folder / "source" / name).read_text(encoding="utf-8", errors="replace").split("\n"), 1):
            if match := ASKS_FOR_A_VERSION.match(line):
                define = next(define for _, short, define in agree.VERSIONS.values() if short == match[1].lower())
                yield Finding(f"source/{name}", number,
                              f"AE3_{match[1]} is a number for the running game. A line with # does not know it, and leaves out what follows.",
                              f"Write #ifdef {define}, or ask in a function: if (ae3_disc() == AE3_{match[1]})", False)
            for key in ASKS_FOR.findall(line) if keys is not None else ():
                if key not in keys:
                    near = agree.close_to(key, keys)
                    yield Finding(f"source/{name}", number, f'mod.json has no setting "{key}", so this is always 0.', f'Did you mean "{near[0]}"?' if near else
                                  f"It has {', '.join(keys)}." if keys else 'Settings stand there under "settings", each with its "key".', False)
    for path in sorted((mod.folder / "source").rglob("*")):
        if NEARLY_A_SOURCE.search(path.name) and path.is_file():
            yield Finding("source/" + path.relative_to(mod.folder / "source").as_posix(), 0,
                          "This is not built, because its name does not end in .c or .cpp.", "", False)


def beyond_the_game(problem):
    """An alone.NotKnown for the maker."""
    unit, folder = problem.unit, "source/" + problem.unit.path.rpartition("/")[0]
    place, operation = ("source/" + unit.path, 0), re.search(r"@llvm\.experimental\.constrained\.(\w+)", problem.what)
    if operation:  # what the compiler makes of __builtin_floorf and its sisters. The console has no instructions for them
        look = agree.Look(unit.looks, folder)
        place = next(look.place(line) for function in look.module.functions for line in function.body or () if operation[0] in line)
    return Finding(*place, "The exact form can do only what the sources of the game do. There is no rule for this: "
                   + (operation[1] if operation else problem.what.strip()[:300]) + ".",
                   "Write it in another way, or put it into a file of its own in the usual form.")


def failed(mod, name, messages):
    """The compiler has given up, and has named no line."""
    if match := IN_ASM.search(messages):
        text = (mod.folder / "source" / name).read_text(encoding="utf-8", errors="replace")
        use = re.search(rf"\b(?:__)?asm(?:__)?\b[^;]*?{re.escape(match[2])}", text)
        return Finding("source/" + name, text.count("\n", 0, use.start()) + 1 if use else 0, f'The processor of this PC does not know "{match[1].strip()}".',
                       "Write it in C. What the game's own sources tell the PS2 with asm works only in the exact form: "
                       "#define AE3_EXACT as the first line of this file.")
    return Finding("source/" + name, 0, f"clang stopped without a message that the kit knows: {messages.strip()[-600:]}")


def explained(finding):
    """Better words for a name that the maker has never written."""
    for name, what in OF_THE_COMPILER.items():
        if f'"{name}"' in finding.text:
            return Finding(finding.path, finding.line, f"This is {what}.")
    if finding.text.startswith(("printf takes any number of arguments", *(f'There is no function "{name}"' for name in WRITES))):
        return Finding(finding.path, finding.line, *FOR_PRINTF)
    if finding.text.startswith("This makes a function with the name of one of the game's, main."):
        return Finding(finding.path, finding.line, "A mod has no main of its own: it is a part of the game.",
                       "What it does when the game starts stands in AE3_ON(start, (void)) { ... }, "
                       "and what it does all the time in AE3_ON(step, (void)) { ... }")
    return finding


def note_forms(result, look, mine, agreement):
    """Which functions of the game the source uses, and how they are called in this version, for needs.json."""
    game = agreement.game
    for use in [*look.hooks, *look.uses]:
        american = game.american(use.name)
        # What this version alone has goes by its whole name: func_JP_001E80D0
        key = f"{american:08X}" if american is not None else game.keys.get(game.address(use.name))
        if agreement.is_own(use.name, mine) or key is None:
            continue
        entry, is_hook = agreement.entry(use.name), isinstance(use, agree.Hook)
        if entry:
            arguments, back = report.interface(entry["signature"])
            result.forms[key] = {"in": arguments, "out": back}
        if is_hook:
            result.taken.add(key)
        if use.kind == agree.IF_THERE if is_hook else use.may_be_missing:
            result.may_be_missing.add(key)


def nobody_has(game, objects, names, looks):
    """Names that the finished objects ask for and that nobody has: things that the compiler has added by itself."""
    helpers, found = set(game.known["helpers"]), []
    offered = {s.name for data in objects.values() for s in elf.symbols(data) if s.section and s.binding != "local"}
    for source, target in names.items():
        for symbol in elf.symbols(objects[target]):
            name = symbol.name
            if symbol.section or not name or name in offered or name in helpers or name == "ps2" or name.startswith("ae3_") or name in agree.OF_THE_COMPILER \
                    or re.fullmatch(r"(?:func|D|[fc])_[0-9A-F]{8}", name):
                continue
            if name.startswith("ee_asm_"):
                found.append(Finding("source/" + source, 0, "This has an instruction of the PS2 (asm) that the game itself does not have in this way.",
                                     "Only those that the game has work here. Write it in C, or call a function of the game that does it."))
            elif (own := looks[source].functions.get(name)) and own.body:  # C puts it in where it is called, or not, and then looks for it in another file
                found.append(Finding(*looks[source].place(own.suffix), f"C makes no function of its own out of {name}, because inline stands alone in front of it.",
                                     "Write static inline."))
            else:
                what = OF_THE_COMPILER.get(name, "the compiler has added it by itself, for example to divide numbers of 128 bits")
                found.append(Finding("source/" + source, 0, f"This needs {name}, which nobody has here: {what}."))
    return found


def old_outputs(folders, files):
    """Look at every destination before touching any, even when changing from separate versions to one shared build."""
    old = []
    for folder in folders:  # code before the folders in it
        if not check_output(folder, folder=True):
            continue
        for path in folder.iterdir():
            name = path.name.lower()
            if name == "needs.json" or name.endswith(".o"):
                check_output(path)
                if name == "needs.json" or path not in files:
                    old.append(path)
    return sorted(old, key=lambda path: path.name.lower() != "needs.json")


def write(kit, mod, results, apart, number):
    """The objects and needs.json, in code\\ or in a folder for each version."""
    first = next(iter(results.values()))
    same = not apart and all(r.objects == first.objects and same_forms(r, first) for r in results.values())
    code, files = mod.folder / "code", {}
    for release, result in ([(None, merged(results))] if same else results.items()):
        folder = code / release.name if release else code
        files.update((folder / name, data) for name, data in result.objects.items())
        needs = {"format": 1, "interface": kit.interface, "made_with": f"kit {kit.version}, clang {number}",
                 "discs": [release.short] if release else [r.short for r in results],
                 "forms": dict(sorted(result.forms.items())), "calls_only": sorted(set(result.forms) - result.taken)}
        if result.may_be_missing:
            needs["may_be_missing"] = sorted(result.may_be_missing)
            needs["calls_only"] = sorted((set(result.forms) | result.may_be_missing) - result.taken)
        files[folder / "needs.json"] = as_text(needs).encode("utf-8")
    folders = [code, *(code / release.name for release in RELEASES)]
    old = old_outputs(folders, files)
    used, clean = {path.parent for path in files} | {code}, set()
    try:
        for folder in folders:
            if folder in used and not check_output(folder, folder=True):
                folder.mkdir()
                clean.add(folder)
        with contextlib.ExitStack() as parts:  # all of them or none: half of a mod would run too
            for path, data in sorted(files.items(), key=lambda one: one[0].name != "needs.json"):
                parts.enter_context(in_one_step(path)).write_bytes(data)
            # Everything is written. From here on a file can still be held by another program. So needs.json goes first, and the new one comes last, because
            # the stack ends backwards: without it the port leaves the mod out until it is built again.
            for path in old:
                path.unlink()
                clean.add(path.parent)
    finally:
        for folder in reversed(folders):
            if folder in clean and check_output(folder, folder=True) and not any(folder.iterdir()):
                folder.rmdir()
    return list(files)


def as_text(needs):
    """needs.json for people too: a line for each entry, and one for each function in "forms"."""
    lines = []
    for name, value in needs.items():
        if name == "forms" and value:
            lines.append('  "forms": {\n' + ",\n".join(f'    "{address}": {json.dumps(form)}' for address, form in value.items()) + "\n  }")
        else:
            lines.append(f'  "{name}": {json.dumps(value)}')
    return "{\n" + ",\n".join(lines) + "\n}\n"


def same_forms(a, b):
    """Two versions can share an object if every function that both have is called in the same way. What one of them does not have at all may be missing."""
    return (all(a.forms[key] == b.forms[key] for key in a.forms.keys() & b.forms.keys())
            and all(key in a.may_be_missing for key in a.forms.keys() ^ b.forms.keys()))


def merged(results):
    result = Result(next(iter(results.values())).objects)
    for one in results.values():
        result.forms.update(one.forms)
        result.taken |= one.taken
        result.may_be_missing |= one.may_be_missing
    return result


def tell(findings):
    """Prints them: the place, the sentence, and the way out below it."""
    for finding in findings:
        place = shown(finding.path) + (f", line {finding.line}" if finding.line else "")
        say(f"{place}: {finding.text}")
        for line in finding.way_out.split("\n") if finding.way_out else ():
            say("    " + line)
