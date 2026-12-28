"""game.json, the map of the image, and readable lists of what is open (folder reports/):

    failed.txt                sources that do not compile
    missing.txt               missing pieces, with the reason and the number of functions that use them
    defined-twice.txt         functions that several sources define for all
    same-name.txt             functions that have the name of another one with a PS2 address, but do something else
    data-without-address.txt  data that stays in the image
    data-map.txt              entries of the data map that fit to nothing: their source holds something else now
    problems.txt              what the build looked for and did not find; if there is a line, the build ends with 1
    calls.txt                 calls that disagree with the definition, by what is wrong: the work list for the decompilation
    unset-variables.txt       variables that are read and never set; they are 0 here, and on the PS2 what a register held
"""
import collections
import json
import re
import zlib

from . import constants, data_places, elf, link, signatures


NO_ADDRESS = "function without a PS2 address"


def reason(name, build):
    """Why is this piece of code missing?"""
    if name.startswith("ee_asm_"):
        why = build.ee_reasons.get(name[7:].split("_")[0])
        return "PS2 instructions: asm statement" + (f": {why}" if why else "")
    if name.startswith("__builtin_mips5900_"):
        return "PS2 instructions: built into the old compiler"
    if name.startswith("ee_"):
        return "PS2 arithmetic"
    if re.fullmatch("f_[0-9A-F]{8}", name):
        address = int(name[2:], 16)
        if address in build.assembly:
            return f"assembly in the original: {build.assembly[address]}"
        if address in build.not_compiled:
            return f"its source does not compile: {build.not_compiled[address]}"
        return "no source defines it"
    return NO_ADDRESS


def interface(signature):
    """How a function is called, for game.json: (list of arguments, result). A function without a result of its own leaves what
    the last function it called has left. That is a result only if it is known what it was: not behind a pointer, and not
    the address of a structure that the called function has written somewhere. Then it is "left"."""
    arguments, back = signatures.readable(re.sub(r"\+[?h]$", "", signature))
    return arguments, back or ("left" if re.search(r">v\+[?h]$", signature) else "")


def places(build):
    """Where each American address lies in this version, for game.json. Mods name any address, and the map of the decompilation is only sure about the data that
    its sources name. So the parts for the data are those of data_places.py, and what the sources of this version use has an entry of its own where these parts
    do not know it."""
    table = build.version.table()
    if build.version.is_base:
        return table
    table["data"] = data_places.of(build.version.name)
    here = data_places.lookup([(int(start, 16), distance) for start, distance in table["data"]])
    for name in sorted({name for module in build.modules.values() for name in module["facts"]["uses_data"]}):
        american, address = build.symbols.american_address(name), build.symbols.address(name)
        if american is not None and address is not None and data_places.FIRST <= american < data_places.LAST and here(american) != address:
            table["single"][f"{american:08X}"] = f"{address:08X}"
    return table


def group(text):
    """An error message without names and numbers, for counting."""
    text = re.sub(r"^\S+:\d+: ", "", text)
    return re.sub(r"'[^']*'", "'...'", re.sub(r"\b(?:func|D|C|B)_[0-9A-F]{6,8}\w*", "SYM", text))[:120]


def write(build):
    data = (build.out / "game.elf").read_bytes()
    placed = {s.name: s for s in elf.symbols(data) if s.section and s.binding != "local"}
    missing = set(build.missing)
    users = collections.defaultdict(list)  # name of a missing piece -> functions that use it
    functions = {}
    for address, (source, name) in sorted(build.program.owner.items()):
        symbol = placed.get(f"f_{address:08X}")
        if symbol is None or source not in build.objects or symbol.name in missing:
            continue
        result = build.objects[source]
        uses = result["uses"].get(name, [])
        lacks = [n for n in uses if n in missing or "f_" + n[2:] in missing or n in build.missing_data]
        for n in lacks:
            users["f_" + n[2:] if n.startswith("c_") else n].append(f"{address:08X}")
        arguments, back = interface(build.program.signatures[address])
        entry = {"at": f"{symbol.value:08X}", "size": symbol.size, "source": source, "name": name,
                 "type": build.program.type[address], "in": arguments, "out": back}
        if result["notes"].get(name):
            entry["adapted"] = result["notes"][name]
        if lacks:
            entry["missing"] = lacks
        functions[f"{address:08X}"] = entry
    for address, entry in build.pc_versions.items():
        symbol = placed[f"f_{address:08X}"]
        functions[f"{address:08X}"] = {"at": f"{symbol.value:08X}", "size": symbol.size, **entry}
    pieces = {}
    for name in build.missing:
        pieces[name] = {"at": f"{placed[name].value:08X}", "reason": reason(name, build), "used_by": len(users[name]),
                        "example": users[name][0] if users[name] else ""}
    build.problems += [f"{name} has no PS2 address and no source defines it, but {piece['example'] or 'something'} calls it" for name, piece in sorted(pieces.items())
                       if piece["reason"] == NO_ADDRESS and name not in link.NEVER_REACHED]
    # "assembly in the original: src/asm/crt0.S" counts as "assembly in the original"
    reasons = collections.Counter(p["reason"].replace("instructions: ", "instructions, ").split(": ")[0]
                                  for p in pieces.values())
    kept = [[source, *item] for source, r in build.objects.items() for item in r["data"]]
    lost = [f"{address:08X}  {source}\n" for source, r in sorted(build.objects.items()) for _, address in r["lost"]]
    lost += [f"{address:08X}  function {first:08X}, which no source defines\n" for first, items in sorted(build.data_map.sources.items())
             if first not in build.program.owner for address in items.values()] if not build.options.only else []
    save(build.out / "reports" / "data-map.txt", "".join(lost))
    if lost:
        build.problems.append(f"{len(lost)} entries of the data map fit to nothing: {''.join(lost[:2]).strip()} ... Make it again with data_map.py")
    remarks = [[source, *remark] for source, r in build.objects.items() for remark in r["calls"]]
    unset = [[source, *variable] for source, r in build.objects.items() for variable in r["unset"]]
    counts = collections.Counter()
    for r in build.objects.values():
        counts.update(r["counts"])
    totals = {
        "sources": len(build.sources), "modules": len(build.objects), "sources that do not compile": len(build.failed),
        "functions": len(functions), "functions without missing pieces": sum("missing" not in f for f in functions.values()),
        "missing pieces": len(pieces), "missing pieces by reason": dict(sorted(reasons.items())),
        "functions with the name of another": len(build.program.others),
        "missing data": len(build.missing_data), "data without an address, in the image": len(kept),
        "data found by the map": sum(len(r["placed"]) for r in build.objects.values()), "entries of the map that fit to nothing": len(lost),
        "variables that are read and never set": len(unset),
        "calls": dict(sorted(counts.items())),
        "remarks about calls": dict(sorted(collections.Counter(remark[3] for remark in remarks).items())),
        "code bytes": sum(f["size"] for f in functions.values()), "image bytes": len(data)}
    game = {
        "decompilation": build.options.commit, "version": build.version.name, "places": places(build),
        "arithmetic": build.options.arith, "link": build.options.link,
        "image_base": f"{link.IMAGE_BASE:08X}", "runtime_missing": f"{link.RUNTIME_MISSING:08X}", "totals": totals,
        "functions": functions, "missing": pieces,
        "missing_data": {name: f"{address:08X}" for name, address in build.missing_data.items()},
        "constants": [[f"{first:08X}", f"{end:08X}"] for first, end in constants.ranges(build.constants.readers(data))],
        "failed": {name: r["errors"] for name, r in sorted(build.failed.items())},
        "rules": {name: r["rules"] for name, r in sorted(build.modules.items()) if r["rules"]}}
    save(build.out / "game.json", json.dumps(game, indent=1, sort_keys=True) + "\n")
    lists(build, pieces, kept)
    items = {"commit": build.options.commit, "version": build.version.name, "sources": {source: r["items"] for source, r in build.objects.items() if r["items"]},
             "first": {source: f"{build.first[source]:08X}" for source, r in build.objects.items() if r["items"] and source in build.first}}
    (build.out / "data").mkdir(exist_ok=True)
    (build.out / "data" / "items.json.z").write_bytes(zlib.compress(json.dumps(items).encode("utf-8"), 6))  # for data_map.py
    modules = {"sources": {s.name: [build.modules[s.name]["key"], s.old] for s in build.sources if s.name in build.modules},
               "names": {name: f"{address:08X}" for name, address in {**build.program.found, **build.symbols.addresses}.items()},
               "absent": sorted({f[0] for name, r in build.modules.items() for f in r["facts"]["functions"]
                                 if f[1] == "strong" and build.program.absent(f[0], name)})}
    (build.out / "data" / "modules.json.z").write_bytes(zlib.compress(json.dumps(modules).encode("utf-8"), 6))  # for check_interfaces.py
    save(build.out / "reports" / "calls.txt", calls(remarks))
    save(build.out / "reports" / "unset-variables.txt", "".join(f"{source}  {name}  {kind}\n" for source, name, kind in unset))
    build.say(json.dumps(totals))


def save(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")


def calls(remarks):
    """The text of calls.txt: for each kind of remark the calls, one line for each function that makes them."""
    kinds = collections.defaultdict(lambda: collections.defaultdict(collections.Counter))
    for source, function, callee, what, detail in remarks:
        kinds[what][source, function][f"{callee or 'a pointer'}{f' ({detail})' if detail else ''}"] += 1
    text = []
    for what, places in sorted(kinds.items(), key=lambda kind: (-len(kind[1]), kind[0])):
        text.append(f"{what}: {sum(sum(c.values()) for c in places.values())} calls in {len(places)} functions\n")
        text += [f"    {source}  {function}: " + ", ".join(f"{name}{f' x{n}' if n > 1 else ''}" for name, n in sorted(c.items()))
                 + "\n" for (source, function), c in sorted(places.items())]
        text.append("\n")
    return "".join(text)


def lists(build, pieces, kept):
    """Lists for people: what does not compile, what is missing, what is defined twice, which data has no address."""
    folder = build.out / "reports"
    groups = collections.defaultdict(list)
    for name, r in sorted(build.failed.items()):
        groups[group(r["errors"][0])].append(f"{name}: {r['errors'][0][:200]}")
    save(folder / "failed.txt", "".join(f"{len(items)}  {text}\n" + "".join(f"    {i}\n" for i in items)
                                        for text, items in sorted(groups.items(), key=lambda g: -len(g[1]))))
    save(folder / "missing.txt", "".join(
        f"{p['used_by']:6d}  {name:28s} {p['reason']}, e.g. {p['example']}\n"
        for name, p in sorted(pieces.items(), key=lambda i: (i[1]["reason"], -i[1]["used_by"], i[0]))))
    save(folder / "defined-twice.txt", "".join(
        f"{address:08X}  {' '.join(where)}\n" for address, where in sorted(build.program.several.items())) + "".join(
        f"{name}  {' '.join(where)}\n" for name, where in sorted(build.program.clashes.items())))
    save(folder / "same-name.txt", "".join(f"{source}  {name}\n" for source, name in sorted(build.program.others)))
    save(folder / "data-without-address.txt", "".join(f"{source}  {name}  {kind}  {form}\n"
                                                      for source, name, form, kind in kept))
