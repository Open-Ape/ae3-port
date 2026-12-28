"""Compares every call through a pointer with the original's machine code: does the image pass all that the original has put into the argument
registers? A check for developers, like check_interfaces.py, which cannot see these calls.

    python -m gamebuild.check_pointers --program <SCUS_975.01> --decomp <tree> --image <folder of a build> --cache <cache of the build>

The source of a function behind a table may say nothing about its arguments: `((int (*)())(*child)[m])(child)` matches although the original has a
second argument in its register, left there by an instruction in front of a branch. Then the called function reads junk here.

For each function the calls are counted, not paired, because the two compilers arrange them in other ways: how many calls have a value in
a1, how many have none? A line is a function where the image has more of those without one, if any function at that place of any table reads the
register. The image's calls are taken from the optimised code, where branches that never happen are gone.

A register that the original uses for something else at that moment looks the same. Such places are in known-interfaces.txt ("pointer").
"""
import argparse
import collections
import json
import pathlib
import re
import sys
import zlib

from . import build, check_interfaces, facts, fixes, ir, passes, r5900, sources, toolchain
from .build import Job
from .data_map import DataMap, file_of
from .symbols import Symbols

ROWS = (tuple(["a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3"]), tuple(f"f{12 + i}" for i in range(8)))
FUNCTION = re.compile(r"f_([0-9A-F]{8})$")


def passed(function, module, above=()):
    """What the calls through pointers of one function of the image pass: [(number of integers, number of floats)], with the calls in small
    functions that exist only in its source, once for each call of those."""
    found = []
    for line in function.body:
        call = ir.Call.parse(line) if "call " in line else None
        if call is None:
            continue
        if call.callee[0] == "%":
            found.append((sum(a.type == "i64" for a in call.arguments), sum(a.type == "float" for a in call.arguments)))
        elif (name := ir.unquote(call.callee)) in module and name not in above and not FUNCTION.match(name):
            found += passed(module[name], module, (*above, function.name))
    return found


def of_module(task):
    """{PS2 address: passed()} for the functions of one source."""
    source, key, built = task
    text = zlib.decompress(build.cache_file("ir", key, ".ll.z").read_bytes()).decode("utf-8")
    context = passes.Context(source, Job.program, Job.exact, *built, Job.places.get(source))
    code, text, messages = toolchain.run([toolchain.program("clang"), *(f for f in build.OBJECT_FLAGS if f != "-c"), "-S", "-emit-llvm", "-", "-o", "-"],
                                         passes.run(ir.parse(text), context))
    if code:
        raise RuntimeError(f"{source}: {messages[:300]}")
    module = {f.name: f for f in ir.parse(text).functions if f.body is not None}
    return {int(match[1], 16): passed(f, module) for f in module.values() if (match := FUNCTION.match(f.name))}


def lines_of(there, here, need, tables, declared):
    """The registers of one function that the original fills more often: [(register, sentence)]. there: r5900.pointer_calls(), here: passed(),
    declared: the registers with an argument of the function. a0 is not looked at: that is the object, which nobody forgets."""
    lines = []
    for which, row in enumerate(ROWS):
        below = 0
        for i, register in enumerate(row):
            bit, places = r5900.register_set(register), []
            for address, distance, new, old in there:
                if new & bit and not below & ~(new | old & declared):  # arguments fill the registers without a gap
                    places.append((address, distance))
            below |= bit
            ours = sum(call[which] > i for call in here)
            # The same place of a table is called once more without this register: so it wants none.
            without = {distance for _, distance, new, old in there if not (new | old & declared) & bit}
            wanted = [(address, distance) for address, distance in places if distance is None or distance not in without
                      and any(need.get(f, 0) & bit for f in tables.get(distance, ()))]
            # Two equal calls may have become one, and calls may stand in functions of their own: only calls that lack it say something.
            lacking = len(here) - ours > len(there) - len(places)
            if register != "a0" and len(places) > ours and lacking and wanted:
                lines.append((register, f"{len(places)} calls there, {ours} here: " + " ".join(
                    f"{address:08X}" + ("" if distance is None else f" (+{distance})") for address, distance in wanted[:4])))
                break  # what follows in the row is the same mistake
    return lines


def optimised(options, wanted):
    """{PS2 address: passed()} for the functions of the sources that hold one of these addresses."""
    game = json.loads((options.image / "game.json").read_text(encoding="utf-8"))
    settings = argparse.Namespace(decomp=options.decomp, out=options.image, cache=options.cache, arith=game["arithmetic"], link=game["link"], only=None,
                                  unset="zero", jobs=options.jobs, data_map=None, commit=game["decompilation"], keep=False,
                                  version=game["version"])
    run = build.Build(settings)
    run.symbols, run.data_map = Symbols.load(run.tree, version=run.version), DataMap(file_of(run.version.name))
    run.sources, extras = sources.list_sources(run.tree)
    run.read_sources(extras)
    run.compile_sources(extras, fixes.place(fixes.load(), run.defined, run.symbols, run.source_text)[0])
    program = facts.Program({name: r["facts"] for name, r in run.modules.items()}, run.symbols)
    functions = collections.defaultdict(list)
    for address, (source, _) in program.owner.items():
        functions[source].append(address)
    built = {s.name: (s.old, s.unchecked, s.no_jumps) for s in run.sources}
    tasks = [(source, run.modules[source]["key"], built[source]) for source in sorted(functions) if wanted.intersection(functions[source])]
    places = {source: run.data_map.places(addresses) for source, addresses in functions.items()}
    found = {}
    for result in run.parallel(of_module, tasks, {"cache": run.cache, "program": program, "exact": run.exact, "places": places}):
        found.update(result)
    return found


def main():
    parser = argparse.ArgumentParser(prog="gamebuild.check_pointers", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--program", required=True, type=pathlib.Path)
    parser.add_argument("--decomp", required=True)
    parser.add_argument("--image", required=True, type=pathlib.Path)
    parser.add_argument("--cache", required=True)
    parser.add_argument("--jobs", type=int, default=6)
    options = parser.parse_args()
    image = check_interfaces.Image(json.loads((options.image / "game.json").read_text(encoding="utf-8")))
    program = r5900.Executable(options.program.read_bytes())
    address, size, _ = program.sections[".text"]
    starts = [*sorted(a for a in image.starts if address <= a < address + size), address + size]
    functions = r5900.functions(program, starts)
    need, _ = r5900.needs(functions, {a: image.declared[a] for a in image.open if a in functions})
    jumps, tables = r5900.jump_tables(program, starts), r5900.table_places(program, starts)
    there = {start: calls for start, f in functions.items()
             if (calls := r5900.pointer_calls(program.words(start, f.end), start, [t for t in jumps if start < t < f.end]))}
    here = optimised(options, set(there))
    lines = [("pointer", f"{start:08X}", register, f"{image.name(start)[9:]}: {text}") for start, calls in there.items() if start in here
             for register, text in lines_of(calls, here[start], need, tables, image.declared.get(start, 0))]
    known = check_interfaces.load_known(image.version)
    new = [line for line in lines if line[:3] not in known]
    print(f"{sum(map(len, there.values()))} calls through pointers in {len(there)} functions; pointer: {len(lines)}, {len(new)} of them new")
    print("".join(f"{kind} {start} {register}  {text}\n" for kind, start, register, text in new), end="")
    sys.exit(1 if new else 0)


if __name__ == "__main__":
    main()
