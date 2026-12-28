"""Runs the steps of a build and keeps their results by content, so that a second run does only what changed.

    1. every source through the text rules and clang to IR, and the facts of each module   (cache/ir)
    2. the facts of the whole program
    3. every module through the passes and clang to an object                               (cache/obj)
    4. the PS2 instructions of game/ee/ and the helpers of game/fixes/
    5. link, game.json, reports
    6. facts.json.xz for the kit of the makers of mods, and with it moments.o from game/mods/

A cache key holds everything that can change a result: the text of the source and of all headers it can see, the rules,
the options, the compiler, and in step 3 what the passes ask about the rest of the program.
"""
import hashlib
import json
import pathlib
import re
import time
import zlib
from concurrent.futures import ProcessPoolExecutor

from . import constants, eelib, elf, facts, fixes, frontend, ir, kit_facts, link, moments, passes, report, sources, toolchain
from .data_map import DataMap, file_of
from .symbols import END_OF_CODE, Symbols, has_address
from .versions import Version

OBJECT_FLAGS = ["--target=x86_64-pc-linux-gnux32", "-msse4.1", "-O2", "-fno-strict-aliasing", "-fwrapv",
                "-ffp-contract=off", "-fno-exceptions", "-fno-rtti", "-mno-red-zone", "-fno-stack-protector", "-fno-pic",
                "-fno-asynchronous-unwind-tables", "-w", "-x", "ir", "-c"]
HELPERS = [fixes.FOLDER / "support.c", fixes.FOLDER / "assembly.s"]
PC_VERSIONS = [fixes.FOLDER / "assembly.s", eelib.MOVIES]  # they say themselves how their functions are called
ASSEMBLY_FUNCTION = re.compile(r"^LEAF\((\w+)\)", re.M)
RULES_CODE = ("textrules", "folding", "fixes", "frontend", "ir", "facts", "convention", "signatures")
PASSES_CODE = ("ir", "passes", "members", "order", "wide", "calls", "convention", "signatures", "facts", "symbols", "versions", "mangling",
               "elf", "data", "folding")


def digest(*parts):
    """One hash over several texts."""
    total = hashlib.sha256()
    for part in parts:
        data = part if isinstance(part, bytes) else str(part).encode("utf-8")
        total.update(len(data).to_bytes(8, "little") + data)
    return total.hexdigest()[:40]


def own_code(names):
    """A hash of the build's own modules: a change of a rule makes the old results useless."""
    folder = pathlib.Path(__file__).parent
    return digest(*[(folder / f"{name}.py").read_bytes() for name in names])


class Job:
    """What a worker process needs; set once per process by prepare()."""


def prepare(settings):
    """Runs at the start of each worker process."""
    for name, value in settings.items():
        setattr(Job, name, value)


def cache_file(kind, key, suffix):
    path = Job.cache / kind / key[:2] / (key + suffix)
    path.parent.mkdir(parents=True, exist_ok=True)
    return path


def store(path, data):
    """Writes a cache file in one step, so that an interrupted build leaves no half file."""
    part = path.with_name(path.name + ".part")
    part.write_bytes(data)
    part.replace(path)


def to_ir(task):
    """Step 1 for one source: (source, key). Returns {"key", "rules", "facts"} or {"errors", "rules"}."""
    source, key = task
    text = (Job.tree / source.name).read_text(encoding="utf-8", errors="replace")
    corrections = Job.fixes.get(source.name, ())
    result_file = cache_file("ir", key, ".json")
    if result_file.exists():
        return json.loads(result_file.read_bytes())
    ir_text, errors, used = frontend.to_ir(source, text, corrections, Job.cache / "stage")
    if ir_text is None:
        result = {"errors": errors, "rules": used}
    else:
        # The IR is stored under its own hash: another rule or option that gives the same IR changes nothing after this step.
        ir_key = digest(ir_text)
        store(cache_file("ir", ir_key, ".ll.z"), zlib.compress(ir_text.encode("utf-8"), 1))
        result = {"key": ir_key, "rules": used, "facts": facts.collect(ir.parse(ir_text), source.old)}
    store(result_file, json.dumps(result).encode("utf-8"))
    return result


def to_object(task):
    """Step 3 for one module: (source name, key of its IR, key of the result, (old compiler?, divisions unchecked?, no sibling
    calls?)). Returns the result as plain data."""
    source, ir_key, key, built = task
    result_file = cache_file("obj", key, ".json")
    if result_file.exists():
        return json.loads(result_file.read_bytes())
    ir_text = zlib.decompress(cache_file("ir", ir_key, ".ll.z").read_bytes()).decode("utf-8")
    context = passes.Context(source, Job.program, Job.exact, *built, Job.places.get(source), Job.mark)
    try:
        new_text = passes.run(ir.parse(ir_text), context)
    except Exception as problem:  # a mistake of the build itself: reported per source, the rest goes on
        return {"errors": [f"passes: {type(problem).__name__}: {problem}"[:300]]}
    listing, target = cache_file("obj", key, ".ll"), cache_file("obj", key, ".o")
    listing.write_text(new_text, encoding="utf-8", newline="\n")
    code, _, messages = toolchain.run([toolchain.program("clang"), *OBJECT_FLAGS, str(listing), "-o", str(target) + ".part"])
    if code:
        return {"errors": [f"object: {messages.strip()[:300]}"]}
    pathlib.Path(str(target) + ".part").replace(target)
    if not Job.keep:
        listing.unlink()
    needs, offers = elf.undefined_and_defined(target)
    result = {"object": key, "needs": needs, "offers": offers, "asm": context.asm, "data": context.data, "uses": context.uses,
              "notes": {name: sorted(texts) for name, texts in context.notes.items()},
              "calls": context.calls, "counts": context.counts, "unset": context.unset, "items": context.items,
              "placed": context.placed, "lost": context.lost}
    store(result_file, json.dumps(result).encode("utf-8"))
    return result


class Memory:
    """What the last run knew, in one file, so that a run with few changes need not open 60,000 small ones: the hash of each
    source with its time and size (as Git's index does), and the results of steps 1 and 3 by key."""

    def __init__(self, path):
        self.path = path
        self.old, self.new = ({"reader": own_code(("sources",)), "texts": {}, "ir": {}, "obj": {}} for _ in range(2))
        try:
            old = json.loads(zlib.decompress(path.read_bytes()))
            self.old = old if old.get("reader") == self.new["reader"] else {**old, "texts": {}}
        except (OSError, ValueError, zlib.error):
            pass  # no last run, or its file is damaged: everything is looked at again

    def text(self, tree, name):
        """(hash of a source's content, names of the sources that it includes, names of the functions that it may define, its marks)"""
        path = tree / name
        state = path.stat()
        known = self.old["texts"].get(name)
        if not known or known[:2] != [state.st_mtime_ns, state.st_size] or len(known) != 6:
            data = path.read_bytes()
            text = data.decode("utf-8", "replace")
            known = [state.st_mtime_ns, state.st_size, digest(data), sources.INCLUDED.findall(text), sources.defines(text), sources.marks(text)]
        self.new["texts"][name] = known
        return known[2:]

    def fill(self, kind, keys, work):
        """The results for a list of keys: remembered ones, and work([positions]) for the others."""
        found = [self.old[kind].get(key) for key in keys]
        open_ones = [i for i, result in enumerate(found) if result is None]
        for i, result in zip(open_ones, work(open_ones) if open_ones else ()):
            found[i] = result
        self.new[kind].update((key, result) for key, result in zip(keys, found) if "errors" not in result)
        return found

    def save(self):
        if self.new != self.old:
            store(self.path, zlib.compress(json.dumps(self.new).encode("utf-8"), 1))


class Build:
    """One run of the whole build. After run() the parts of the result are attributes, which report.py reads."""

    def __init__(self, options):
        self.options = options
        self.tree = pathlib.Path(options.decomp).resolve()
        self.out = pathlib.Path(options.out).resolve()
        self.cache = pathlib.Path(options.cache).resolve() if options.cache else self.out / "cache"
        self.exact = options.arith == "exact"
        self.version = Version.load(self.tree, options.version)
        self.start = time.time()
        self.modules, self.objects, self.failed = {}, {}, {}
        name = f"last-{options.arith}-{digest(options.only or '')[:8]}{'-mark' * (options.unset == 'mark')}" \
               f"{'' if self.version.is_base else '-' + self.version.name}.json.z"
        self.memory = Memory(self.cache / name)

    def say(self, text):
        print(f"[{time.time() - self.start:6.1f} s] {text}", flush=True)

    def parallel(self, function, tasks, settings):
        """function(task) for all tasks in worker processes, in the order of the tasks."""
        with ProcessPoolExecutor(self.options.jobs, initializer=prepare, initargs=(settings,)) as pool:
            yield from pool.map(function, tasks, chunksize=32)

    def run(self):
        self.symbols = Symbols.load(self.tree, version=self.version)
        self.data_map = DataMap(self.options.data_map or file_of(self.version.name))
        if self.data_map.commit != self.options.commit:
            self.say(f"The map of the data was made for the commit {self.data_map.commit}: strings and tables that are new stay in the "
                     "image. Make it again with data_map.py.")
        self.constants = constants.Constants(constants.file_of(self.version.name))
        self.sources, extras = sources.list_sources(self.tree)
        self.read_sources(extras)
        corrections, self.problems = fixes.place(fixes.load(), self.defined, self.symbols, self.source_text)
        if self.options.only:
            self.sources = select(self.sources, self.options.only, self.symbols, self.defined)
        self.compile_sources(extras, corrections)
        self.program = facts.Program({name: r["facts"] for name, r in self.modules.items()}, self.symbols)
        self.say(f"{len(self.program.owner)} functions with a PS2 address, {len(self.program.found)} of them by the spelling "
                 "of their C++ name")
        self.compile_modules()
        self.assembly = self.functions_in([s for s in self.sources if s.language == "asm"], ASSEMBLY_FUNCTION)
        self.not_compiled = self.functions_of([s for s in self.sources if s.name in self.failed])
        if not self.options.only:
            self.problems += without_source(self.symbols, self.known_functions())
        self.link()
        report.write(self)
        self.say(f"code and data of the image: {link.loaded((self.out / 'game.elf').read_bytes())}")
        self.memory.save()
        if not self.options.only:
            self.problems += moments.write(self, kit_facts.write(self))
        self.problems += [f"{name} does not compile: {result['errors'][0]}" for name, result in sorted(self.failed.items())]
        report.save(self.out / "reports" / "problems.txt", "".join(f"{problem}\n" for problem in self.problems))
        for problem in self.problems[:20]:
            self.say(problem)
        self.say(f"done, {len(self.problems)} problems (reports/problems.txt)" if self.problems else "done")
        return not self.problems

    def source_text(self, name):
        """The text of a source or header, or None."""
        path = self.tree / name
        return path.read_text(encoding="utf-8", errors="replace") if path.is_file() else None

    def read_sources(self, extras):
        """What the texts say without a compiler: .texts {source: (hash, included sources, functions, marks)} and .defined {name of a
        function: the sources that may define it}. Sources that are not the same in every version get the option for this one."""
        self.texts = {s: self.memory.text(self.tree, s.name) for s in self.sources if s.language != "asm"}
        if not self.version.is_base:
            files = {}
            for name in [*(p.relative_to(self.tree).as_posix() for p in (self.tree / "include").rglob("*") if p.is_file()),
                         *(f"{folder}/{name}" for folder, names in extras.items() for name in names)]:
                own = files.setdefault(name.rsplit("/", 1)[-1], set())  # two files of one name count as one
                own.update(sources.marks(self.source_text(name)))
            for s, (*_, own) in self.texts.items():
                files.setdefault(s.file, set()).update(own)  # a source can include another one
            reach = {mark: sources.reaching(files, mark) for mark in (sources.SWITCH, sources.GLOBAL_POINTER)}
            own_options = {s: sources.for_version(s, known[-1], reach, self.version) for s, known in self.texts.items()}
            self.sources = [own_options.get(s, s) for s in self.sources]
            self.texts = {own_options[s]: known for s, known in self.texts.items()}
            self.say(f"{sum(s != new for s, new in own_options.items())} sources are not the same in every version")
        self.defined = {}
        for source, (_, _, functions, _) in self.texts.items():
            for name in functions:
                self.defined.setdefault(name, []).append(source.name)

    def compile_sources(self, extras, corrections):
        """Step 1. corrections: {source: ((old, new), ...)}"""
        compiled = [s for s in self.sources if s.language != "asm"]
        self.say(f"{len(self.sources)} sources, {len(compiled)} in C or C++")
        extras = sources.with_included(extras, {s: [n for n in self.texts[s][1] if (self.tree / s.folder / n).is_file()] for s in compiled})
        headers = frontend.stage_headers(self.tree, self.cache / "stage", extras, corrections)
        rules_key = digest(toolchain.version(), own_code(RULES_CODE), frontend.TARGET, frontend.MEANING, frontend.RELAXED)
        settings = {"tree": self.tree, "cache": self.cache, "fixes": corrections}
        keys = [digest(rules_key, s, self.texts[s][0], corrections.get(s.name, ()), headers[""], headers.get(s.folder, ""))
                for s in compiled]
        results = self.memory.fill("ir", keys, lambda open_ones: self.parallel(
            to_ir, [(compiled[i], keys[i]) for i in open_ones], settings))
        for source, result in zip(compiled, results):
            (self.failed if "errors" in result else self.modules)[source.name] = result
        self.say(f"IR: {len(self.modules)} modules, {len(self.failed)} sources do not compile")

    def compile_modules(self):
        """Step 3."""
        mark = self.options.unset == "mark"
        # An address that only the text of an asm statement names is no part of the view, so the versions share nothing here.
        passes_key = digest(toolchain.version(), own_code(PASSES_CODE), OBJECT_FLAGS, self.exact, mark, self.version.name)
        built = {s.name: (s.old, s.unchecked, s.no_jumps) for s in self.sources}
        functions = {}
        for address, (source, _) in self.program.owner.items():
            functions.setdefault(source, []).append(address)
        self.first = {source: min(addresses) for source, addresses in functions.items()}
        places = {source: found for source, addresses in functions.items() if (found := self.data_map.places(addresses))}
        tasks = [(name, r["key"], digest(passes_key, name, built[name], r["key"], self.program.view(name, r["facts"]),
                                         sorted(places.get(name, {}).items())), built[name]) for name, r in self.modules.items()]
        settings = {"cache": self.cache, "program": self.program, "exact": self.exact, "keep": self.options.keep, "places": places,
                    "mark": mark}
        results = self.memory.fill("obj", [key for _, _, key, _ in tasks], lambda open_ones: self.parallel(
            to_object, [tasks[i] for i in open_ones], settings))
        for (name, _, _, _), result in zip(tasks, results):
            (self.failed if "errors" in result else self.objects)[name] = result
        self.say(f"objects: {len(self.objects)}")

    def functions_in(self, listed, pattern):
        """{PS2 address: source name} of the functions that a pattern finds in the text of sources."""
        found = {}
        for source in listed:
            for name in pattern.findall((self.tree / source.name).read_text(encoding="utf-8", errors="replace")):
                address = self.symbols.address(name)
                if address is not None:
                    found.setdefault(address, source.name)
        return found

    def functions_of(self, listed):
        """{PS2 address: source name} of the functions that sources define, by their text."""
        found = {}
        for source in listed:
            for name in self.texts[source][2] if source in self.texts else ():
                address = self.symbols.address(name)
                if address is not None:
                    found.setdefault(address, source.name)
        return found

    def known_functions(self):
        """PS2 addresses of all functions that any source is about."""
        return {*self.program.owner, *self.assembly, *self.not_compiled}

    def link(self):
        """Steps 4 and 5."""
        self.asm = {}
        for r in self.objects.values():
            for key, entry in r["asm"].items():
                if key in self.asm:
                    self.asm[key]["uses"] += entry["uses"]
                else:
                    self.asm[key] = dict(entry)
        self.ee_objects, self.ee_notes = eelib.build(self.out, self.asm, self.exact, self.version)
        self.ee_reasons = eelib.reasons(self.out)
        for note in self.ee_notes:
            self.say(note)
        extra = [*link.compile_helpers(self.out, [link.helper(self.out, source, self.version) for source in HELPERS]), *self.ee_objects]
        self.pc_versions = {address: entry for source in PC_VERSIONS for address, entry in link.pc_versions(source, self.version).items()}
        needed, offered = set(), set()
        for r in self.objects.values():
            needed.update(r["needs"])
            offered.update(r["offers"])
        for path in extra:
            needs, offers = elf.undefined_and_defined(path)
            needed.update(needs)
            offered.update(offers)
        folder = self.cache / "obj"
        # In the order of the PS2's addresses: a source that only gets another name leaves everything where it is.
        order = sorted(self.objects, key=lambda name: (self.first.get(name, END_OF_CODE), name))
        objects = [folder / key[:2] / (key + ".o") for key in (self.objects[name]["object"] for name in order)]
        self.missing, self.missing_data = link.link(self, objects, extra, needed, offered)
        self.say(f"linked, {len(self.missing) + len(self.missing_data)} missing pieces")


def without_source(symbols, known):
    """Sentences about functions that config/ lists and no source defines. It happens when a name changes in one of the two places only: then the image
    has nothing at that address. known: the addresses of all functions that a source is about. A name such as func_00100000 cannot get lost."""
    lost = sorted((address, name) for name, address in symbols.addresses.items()
                  if symbols.kinds.get(name) == "func" and address not in known and not has_address(name))
    return [f"config/ has the function {name} at {address:08X}, and no source defines it" for address, name in lost]


def select(listed, only, symbols, defined):
    """Sources whose name contains the text, or those that define the function of that name or American address."""
    chosen = [s for s in listed if only in s.name]
    if chosen:
        return chosen
    address = symbols.american_address(only) or (int(only, 16) if re.fullmatch("[0-9A-F]{8}", only) else None)
    names = {only, *(symbols.spellings(address) if address else ())}
    wanted = {source for name in names for source in defined.get(name, ())}
    if not wanted:
        raise SystemExit(f"no source for {only}")
    return [s for s in listed if s.name in wanted]
