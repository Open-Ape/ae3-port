"""What the kit for makers of mods has to know about one version of the game: facts.json.xz beside game.json, written while the image is built.

The kit (tools/modkit) has no part of the big build but the header files and the tables of names. Everything else that it says to a maker stands in this file:

    functions   {American address, or the name of a function that only this version has: {
                     "here": address in this version, "name": as the sources call it, "signature": how it is called (signatures.py), "type": in LLVM's
                     notation, "source": where it is defined, "where": a header file, if one declares it, "declared": the line there, otherwise its
                     first line in the source,
                     "readable": for the names of C++, "left": 1 if a caller looks at what it leaves behind although it gives nothing back,
                     "other_forms": addresses of the other forms of the same constructor or destructor, which call each other without a jump}}
    variables   {name: {"here": address, "type": as the sources declare it, "where": a header file, if one declares it}}
    numbers     {American address of a number that is part of the compiled game (constants.py): American addresses of the functions with it}
    helpers     names in game.elf that only code in the exact form may ask for: the instructions of the PS2
    spelled     {name of C++ as clang writes it: address}, where the original compiler wrote another one
    places      where each American address lies in this version, as in game.json

It holds names, addresses and types, and nothing from the disc.
"""
import collections
import json
import lzma
import re

from . import elf, ir, link, mangling, report, textrules, versions
from .symbols import END_OF_CODE

FORMAT = 1
FILE = "facts.json.xz"
LEFT = "the function declares no result"  # how calls.Notes begins its remark about such a call
EXTERN = re.compile(r'^[ \t]*extern\s+(?!")((?:[^;{}()=#]|\n)+);', re.M)
DECLARATOR = re.compile(r"^(.*?)([*\s]*)\b([A-Za-z_]\w*)\s*((?:\[[^\]]*\]\s*)*)(?:__attribute__.*)?$", re.S)
PROTOTYPE = re.compile(r"\b([A-Za-z_]\w*)\s*(\((?:[^(){};]|\([^(){};]*\))*\))\s*(?:__asm__\s*\([^)]*\)\s*|__attribute__\s*\(\(.*?\)\)\s*)*;")
HELPERS = re.compile(r"^(?:ee_|gb_|mem(?:cpy|move|set)$)")  # what the compiled code of a mod asks for by itself
# Words that say nothing about the call
LINKAGE = re.compile(r'^(?:extern "C" |extern |static |inline |__inline__ |__attribute__\s*\(\((?:[^()]|\([^()]*\))*\)\) )+')
HEADER = 1000  # what a header file says counts more than what many sources say


def write(build):
    """Writes the file. build: the finished Build."""
    data = (build.out / "game.elf").read_bytes()
    places = American(build.symbols)
    functions, texts = {}, {}
    left = looked_at(build)
    forms = other_forms(build)
    types = collections.defaultdict(collections.Counter)
    headers = {}  # name of a function or a variable -> the header file that declares it
    prototypes = {}  # name of a function -> how it stands there
    for name, text in sources_of(build):
        texts[name] = text
        in_header = name.startswith("include/")
        for variable, kind in declared_variables(text):
            types[variable][kind] += HEADER if in_header else 1
            if in_header:
                headers.setdefault(variable, name)
        if in_header:
            text = without_classes(text)
            for function in PROTOTYPE.finditer(text):
                if function[1] not in headers:
                    headers[function[1]], prototypes[function[1]] = name, head_at(text, function.start(), function.end(2))
    heads = {source: first_lines(texts.get(source, ""), {name: type_ for name, type_ in types_.items() if not name.startswith("_Z")})
             for source, types_ in types_by_source(build).items()}
    owned = {name for _, name in build.program.owner.values() if name.startswith("_Z")}
    readable = mangling.readable(owned) if owned else {}
    for address, (source, name) in sorted(build.program.owner.items()):
        entry = {"here": f"{address:08X}", "name": name, "signature": build.program.signatures[address], "type": build.program.type[address], "source": source}
        if name in heads.get(source, {}) or name in prototypes:
            entry["declared"] = prototypes.get(name) or heads[source][name]
        if name in headers:
            entry["where"] = headers[name]
        if name in readable:
            entry["readable"] = readable[name]
        if address in left:
            entry["left"] = 1
        if address in forms:
            entry["other_forms"] = sorted(places.key(build, other) for other in forms[address])
        functions[places.key(build, address)] = entry
    for address, entry in build.pc_versions.items():
        name = entry["name"]
        functions[places.key(build, address, name)] = {"here": f"{address:08X}", "name": name, "signature": signature_of(entry["in"], entry["out"]),
                                                       "type": entry["type"], "source": build.assembly.get(address, entry["source"])}
    variables, table = {}, report.places(build)
    version = versions.Version.of_image({"version": build.version.name, "places": table})
    for name, kinds in sorted(types.items()):
        american = build.symbols.american_address(name)
        address = build.symbols.address(name) if american is None else version.here(american)
        if (american if american is not None else address or 0) >= END_OF_CODE:
            variables[name] = {"here": f"{address:08X}" if address is not None else "", "type": min(kinds, key=lambda kind: (-kinds[kind], kind))}
            if name in headers:
                variables[name]["where"] = headers[name]
    contents = {
        "format": FORMAT, "version": build.version.name, "commit": build.options.commit, "image": link.loaded(data), "places": table,
        "functions": functions, "variables": variables,
        "numbers": numbers(build, data, places),
        "helpers": sorted({s.name for s in elf.symbols(data) if s.section and s.binding != "local" and HELPERS.match(s.name)}),
        "spelled": {name: f"{address:08X}" for name, address in sorted(build.program.found.items())}}
    packed = lzma.compress(json.dumps(contents, sort_keys=True, separators=(",", ":")).encode("utf-8"), preset=6)
    (build.out / FILE).write_bytes(packed)
    return contents


def read(path):
    """The contents of such a file."""
    contents = json.loads(lzma.decompress(path.read_bytes()))
    if contents["format"] != FORMAT:
        raise ValueError(f"{path.name} was written by another version of tools/gamebuild")
    return contents


class American:
    """From an address of the version that is built back to the American one, by the names."""

    def __init__(self, symbols):
        self.symbols = symbols
        self.places = {} if symbols.version.is_base else {
            here: american for name, american in symbols.american.items() if (here := symbols.address(name)) is not None}

    def key(self, build, address, name=None):
        """The American address as text, or the name of a function that only this version has."""
        if self.symbols.version.is_base:
            return f"{address:08X}"
        name = name or build.program.owner[address][1]
        american = self.symbols.american_address(name)
        if american is None:
            american = self.places.get(address)
        return name if american is None else f"{american:08X}"


def sources_of(build):
    """(name, text) of every header file and every source in C and C++, without the comments."""
    names = [p.relative_to(build.tree).as_posix() for p in sorted((build.tree / "include").rglob("*.h"))]
    for name in names + [s.name for s in build.sources if s.language != "asm"]:
        text = build.source_text(name)
        if text is not None:
            yield name, textrules.without_comments(text)


def types_by_source(build):
    """{source: {name of a function that it defines: its type in the IR}}"""
    found = collections.defaultdict(dict)
    for address, (source, name) in build.program.owner.items():
        found[source][name] = build.program.type[address]
    return found


def declared_variables(text):
    """[(name, type)] of what a text declares with `extern`, as "f32", "u8[4]", "Entity *"."""
    found = []
    for match in EXTERN.finditer(text):
        first, *others = match[1].split(",")
        parts = DECLARATOR.match(first.strip())
        if not parts or not parts[1].strip():
            continue
        base = " ".join(parts[1].split())
        for one in [first.strip()[len(parts[1]):], *others]:
            more = DECLARATOR.match(one.strip())
            if more:
                stars, size = "".join(more[2].split()) + "".join(more[1].split()), "".join(more[4].split())
                found.append((more[3], base + (" " + stars if stars else "") + size))
    return found


def first_lines(text, types):
    """{name of a function: its first line in this text, "void EntityTable_update(void *table)"}, as far as it defines them. types: {name: type in the IR}.
    A source may define a function for each version of the game anew. The type tells which one of them went into the build."""
    found = {}
    for name, kind in types.items():
        wanted, nearly = arguments_of(kind), None
        for match in re.finditer(r"(?<![\w.>:~])" + re.escape(name) + r"\s*\(", text):
            depth, end = 1, match.end()
            while end < len(text) and depth:
                depth += {"(": 1, ")": -1}.get(text[end], 0)
                end += 1
            if depth or not re.match(r"\s*\{", text[end:]):
                continue
            given = [part for part in split_parameters(text[match.end():end - 1]) if part not in ("", "void")]
            if len(given) != wanted and (len(given) != wanted - 1 or nearly):  # one less: the object of a method, or the place for a result
                continue
            head = head_at(text, match.start(), end)
            if len(given) == wanted:
                found[name] = head
                break
            nearly = head
        if name not in found and nearly:
            found[name] = nearly
    return found


def without_classes(text):
    """A header file with blanks in place of all that stands in { and }, but not of extern "C" { ... }: what is declared inside of a class is
    no function of C."""
    result, depth = [], 0  # depth: how many brackets are open, without those of extern "C"
    last = 0
    for match in re.finditer(r'extern\s+"C"\s*\{|[{}]', text):
        if match[0] == "{":
            depth += 1
            if depth == 1:
                result.append(text[last:match.end()])
        elif match[0] == "}" and depth:
            depth -= 1
            if not depth:
                last = match.start()
    return "".join(result) + text[last:]


def head_at(text, start, end):
    """The declaration whose name begins at `start` and whose brackets end at `end`, in one line and with the type in front of it."""
    before = text[max(text.rfind(sign, 0, start) for sign in ";{}") + 1:start].split("\n")
    # The lines in front of it belong to it if they are no line of the preprocessor and no macro with something in brackets.
    last = max((i for i, line in enumerate(before[:-1]) if line.lstrip().startswith("#") or line.rstrip().endswith((")", "\\"))), default=-1)
    return LINKAGE.sub("", " ".join(" ".join([*before[last + 1:-1], before[-1] + text[start:end]]).split()))


def arguments_of(kind):
    """How many arguments a type of the IR has, "i32 (ptr, float, ...)": "..." counts."""
    return len(ir.split_list(kind[kind.index("(") + 1:kind.rindex(")")]))


def split_parameters(text):
    """The parameters of a declaration in C: split at the commas that are not inside of brackets."""
    parts, depth, start = [], 0, 0
    for i, c in enumerate(text):
        depth += {"(": 1, "<": 1, "[": 1, ")": -1, ">": -1, "]": -1}.get(c, 0)
        if c == "," and depth == 0:
            parts.append(text[start:i])
            start = i + 1
    return [part.strip() for part in [*parts, text[start:]]]


def looked_at(build):
    """The functions that give nothing back, and of which some caller uses what they leave in the register of the result."""
    found = set()
    for source, result in build.objects.items():
        for _, callee, what, _ in result["calls"]:
            if what.startswith(LEFT) and callee and (address := build.program.address(callee, source)) is not None:
                found.add(address)
    return found


def other_forms(build):
    """{address: addresses}: the constructors and destructors that exist in two forms, where the image goes from one to the other without a jump. A mod
    that goes around one of them does not see who comes over the other."""
    found = collections.defaultdict(set)
    for address, (source, name) in build.program.owner.items():
        entry = next((f[4] for f in build.modules[source]["facts"]["functions"] if f[0] == name), None)
        for call in entry[1] if entry else ():
            other = build.program.address(call[0], source) if mangling.is_copy(name, call[0]) else None
            if other is not None and other != address and other in build.program.owner:
                found[address].add(other)
                found[other].add(address)
    return found


def numbers(build, image, places):
    """The numbers of constants.py, for American addresses: a maker writes those."""
    if not build.version.is_base:
        return {}  # the American file says it for all three, and the port checks each version by its own game.json
    known = build.constants.readers(image)
    return {f"{address:08X}": [places.key(build, function) for function in functions if function in build.program.owner]
            for address, functions in known.items()}


def signature_of(arguments, result):
    """The signature of a function that is only described by its places, as game/fixes/assembly.s does it: ["a0", "f12"] and "v0"."""
    letters = ""
    for place in arguments:
        name, _, kind = place.partition(":")
        if name != "...":
            letter = "f" if name[0] == "f" else {"128": "q", "64": "l"}.get(kind, "w")
            letters += letter.upper() if kind == "unused" else letter
    back = {"": "v", "f0": "f", "v0:128": "q", "v0:64": "l"}.get(result, "w")
    return f"{letters}{'.' * ('...' in arguments)}>{back}"
