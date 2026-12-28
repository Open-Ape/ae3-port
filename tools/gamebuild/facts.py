"""What the whole program knows: which module defines what, under which PS2 address, and who is the owner.

collect(module) looks at one module and returns plain data (it is cached as JSON). Program puts the facts of all modules
together and answers the questions of the passes.

Two functions may have the same name and still be different: static helpers (`lookup` in expat and in many sources of the
game), or members of classes that different sources call `T`. config/ gives an address to only one of them. Program finds
out which one, and the others are functions without an address (see Program.others).
"""
import hashlib
import re

from . import ir, convention, mangling, signatures
from .symbols import has_address

WEAK = re.compile(r"\b(weak_odr|weak|linkonce_odr|linkonce|available_externally|common)\b")
INTERNAL = re.compile(r"\b(internal|private)\b")
# Who is the owner, if several modules define a function? One that defines it for all; then a template that a source asks
# for by name (weak_odr), because the original compiler wrote that into the object; then a static function; and last a
# copy that every user of an inline function gets.
RANK = {"strong": 0, "weak": 1, "internal": 2, "copy": 3}
# Names of the C++ library mean the same everywhere. The original has one function for each, also where a source of the game
# writes that one in C.
LIBRARY = re.compile(r"^_ZN?K?S[tsabiod]")
NEAR = 0x10000  # functions of one source lie next to each other in the original
FAR = 1 << 32   # nothing in a source tells where it lies


def linkage(prefix):
    """"strong", "weak" (asked for by name, but other modules may have it too), "copy" (each user of an inline function has
    one) or "internal" (only visible in its module)."""
    if INTERNAL.search(prefix):
        return "internal"
    match = WEAK.search(prefix)
    return "strong" if not match else "copy" if match[1].startswith("linkonce") else "weak"


NUMBERS = re.compile(r", !\w+ !\d+| #\d+")
TYPE_NAME = re.compile(r'%(?:"(?:struct|class|union)\.[^"]*"|(?:struct|class|union)\.[-\w$.]+)')


def fingerprint(function):
    """A hash of what a function does: equal in all modules that have the same function."""
    text = "\n".join([function.type, *function.body])
    return hashlib.sha1(TYPE_NAME.sub("%T", NUMBERS.sub("", text)).encode("utf-8")).hexdigest()[:12]


EQUATION = re.compile(r'"([\w.$]+) = ([\w.$]+)(?: ([+-]) (\d+))?\s*(?:\\0A)?"')


def equations(module):
    """asm("A = B - 8"); outside of functions says that two names mean the same place. Returns [[A, B, distance], ...]."""
    found = []
    for line in module.assembly:
        for a, b, sign, number in EQUATION.findall(line):
            found.append([a, b, int(sign + (number or "0"))])
    return found


def body_of(name, described, marks):
    """The fingerprint of the form of a constructor or destructor that has the body: C1 calls C2, D0 calls D1, D1 calls D2."""
    seen = set()
    while name not in seen:
        seen.add(name)
        calls = described[name][1] if described.get(name) else ()
        name = next((call[0] for call in calls if mangling.is_copy(name, call[0]) and call[0] in marks), name)
    return marks[name]


def collect(module, old=False):
    """The facts of one module: what it defines (name, linkage, type, fingerprint, and how it is called, see
    signatures.describe), which other names it uses, which names it equates."""
    types = convention.Types(module)
    functions = [[f.name, linkage(f.prefix), f.type, fingerprint(f), signatures.describe(f, types, old)]
                 for f in module.functions if f.body is not None]
    described = {f[0]: f[4] for f in functions}
    marks = {f[0]: f[3] for f in functions}
    for f in functions:  # one form of a constructor calls the other one: what they do stands in the other one
        f[3] = body_of(f[0], described, marks)
    functions += [[a.name, linkage(a.prefix), "alias " + a.type, "", described.get(ir.unquote(a.target.split()[-1]))]
                  for a in module.aliases]
    variables = [[v.name, linkage(v.prefix), v.type] for v in module.globals
                 if v.value is not None and not v.name.startswith("llvm.")]
    return {"functions": functions, "variables": variables,
            "uses": sorted(f.name for f in module.functions if f.body is None and not f.name.startswith("llvm.")),
            "uses_data": sorted(v.name for v in module.globals if v.value is None), "equations": equations(module)}


class Program:
    """The facts of all modules, by source name."""

    def __init__(self, modules, symbols):
        """modules: {source name: facts}"""
        self.symbols = symbols
        self.equal = {}       # (source, name) -> address, from equations; other sources may use the name for something else
        for source, facts in modules.items():
            for a, b, distance in facts["equations"]:
                if symbols.address(b) is not None:
                    self.equal[source, a] = symbols.address(b) + distance
                elif symbols.address(a) is not None:
                    self.equal[source, b] = symbols.address(a) - distance
        # C++ names that the original compiler spells differently -> address
        self.found = mangling.match(self.names_without_address(modules), symbols.addresses)
        self.others = set()   # (source, name) of functions that only share the name with one that has an address
        self.owner = {}       # address -> (source, name in it) of the definition that goes into the image
        self.type = {}        # address -> type of that definition
        self.several = {}     # address -> sources that define it for all modules, where there is more than one
        self.find_owners(modules)
        strong = {}
        for source in sorted(modules):
            facts = modules[source]
            for name, kind, *_ in [*facts["functions"], *facts["variables"]]:
                if kind == "strong" and self.address(name, source) is None:
                    strong.setdefault(name, []).append(source)
        self.shared = {name for name, where in strong.items() if len(where) == 1}  # exactly one module defines it for all
        self.clashes = {name: where for name, where in strong.items() if len(where) > 1}
        self.find_signatures(modules)

    def find_owners(self, modules):
        """Fills owner, type, several and others."""
        found = {}  # address -> [(sort key, source, name, type, fingerprint, is the address in the name?), ...]
        for source in sorted(modules):
            functions = modules[source]["functions"]
            certain = [self.symbols.address(f[0]) for f in functions if has_address(f[0]) or f[1] == "strong"]
            certain = [a for a in certain if a is not None]
            for name, kind, form, mark, *entry in functions:
                address = self.address(name, source)
                if address is None:
                    continue
                distance = min((abs(address - a) for a in certain), default=None)
                sure = has_address(name)
                if kind == "internal" and not sure and (distance or 0) > NEAR:
                    self.others.add((source, name))  # the original has the functions of a source side by side
                    continue
                # Different sources may hold different inline functions of one name. The original has kept one of them,
                # next to the other functions of its source.
                far = 0 if kind in ("strong", "weak") else FAR if distance is None and kind == "copy" else distance or 0
                key = (form.startswith("alias "), RANK[kind], self.hands_over(name, address, entry, source), not sure, far,
                       source, name)
                found.setdefault(address, []).append((key, source, name, form, mark, sure))
                if kind == "strong":
                    self.several.setdefault(address, set()).add(source)
        for address, definitions in found.items():
            key, source, name, form, mark, _ = min(definitions)
            self.owner[address], self.type[address] = (source, name), form.removeprefix("alias ")
            for key, source, name, form, other_mark, sure in definitions:
                if key[1] >= RANK["internal"] and not key[2] and not sure and mark and other_mark and other_mark != mark \
                        and not (key[1] == RANK["copy"] and LIBRARY.match(name)):
                    self.others.add((source, name))  # the same name, but it does something else
        self.several = {address: sorted(where) for address, where in self.several.items() if len(where) > 1}

    def hands_over(self, name, address, entry, source):
        """Does this constructor or destructor only call its other form, which has the same address? clang writes the body
        into one of them (C2, D2). That one is the function; the other would call itself for ever."""
        first = entry[0][1] if entry and entry[0] else ()
        return any(mangling.is_copy(name, call[0]) and self.address(call[0], source) == address for call in first)

    def key(self, name, source):
        """What identifies a function in the whole program: its address, its name if one module defines it for all, or
        (source, name)."""
        address = self.address(name, source)
        if address is not None:
            return address
        return name if name in self.shared else (source, name)

    def find_signatures(self, modules):
        """How each function is called, after all that goes through a function without its knowledge is known."""
        described = {}
        for source, facts in modules.items():
            for name, _, _, _, entry in facts["functions"]:
                if entry is None:
                    continue
                key = self.key(name, source)
                if isinstance(key, int) and self.owner[key] != (source, name):
                    key = (source, name)  # a copy that does not go into the image
                form, first, last = entry
                described[key] = [form, [[self.key(call[0], source), *call[1:]] for call in first],
                                  last if last is None else self.key(last, source)]
        self.signatures = signatures.resolve(described)

    def signature(self, name, source):
        """How a function wants to be called that a source calls by this name, or None if nobody defines it."""
        return self.signatures.get(self.key(name, source))

    def own_signature(self, name, source):
        """The same for a function that the source defines itself."""
        return self.signatures.get((source, name)) or self.signatures[self.key(name, source)]

    def names_without_address(self, modules):
        names = set()
        for facts in modules.values():
            names.update(f[0] for f in facts["functions"])
            names.update(facts["uses"])
        return [n for n in names if self.symbols.address(n) is None]

    def address(self, name, source):
        """The PS2 address of a name in a source, or None."""
        if (source, name) in self.others:
            return None
        address = self.symbols.address(name)
        if address is None:
            address = self.equal.get((source, name))
        return self.found.get(name) if address is None else address

    def absent(self, name, source):
        """Is this a function of the American version that the one that is built does not have? Its source is there all the same, and
        passes.of_this_version leaves it out: a call of it shows up as a missing piece. The deleting form of a destructor has no name in the
        tables: it goes with the others."""
        return self.address(name, source) is None and any(self.symbols.american_address(n) is not None and self.symbols.address(n) is None
                                                          for n in mangling.forms(name))

    def view(self, source, facts):
        """Everything the passes of one module ask about the program. Equal views give equal objects."""
        view = [(f[1], self.own_signature(f[0], source)) for f in facts["functions"] if f[4]]
        view += [self.signature(name, source) for name in facts["uses"]]
        for name in [*(f[0] for f in facts["functions"]), *(v[0] for v in facts["variables"]), *facts["uses"],
                     *facts["uses_data"]]:
            address = self.address(name, source)
            view.append((name, name in self.shared, self.absent(name, source)) if address is None else
                        (name, address, self.owner.get(address) == (source, name), address in self.owner))
        return view
