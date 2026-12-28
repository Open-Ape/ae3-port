"""moments.o: the code of the port that tells mods when something has happened in the game (game/mods/), one object for each version, beside game.elf.

It is compiled as a mod in the exact form is (alone.py), and compared with the game in the same way (agree.py): a function of game/mods/ that does not fit to
the one that it goes around is a problem of the build. The port loads the object only if there is something for it to do.
"""
from . import agree, alone, frontend

SOURCES = frontend.REPOSITORY / "game" / "mods"
KIT = frontend.REPOSITORY / "tools" / "modkit"
FILE = "moments.o"


def write(build, known):
    """Writes the object, if there are sources. known: the facts of kit_facts.py. Returns what is wrong, as sentences."""
    target = build.out / FILE
    target.unlink(missing_ok=True)
    files = sorted([*SOURCES.glob("*.c"), *SOURCES.glob("*.cpp")])
    if not files:
        return []
    game = alone.Game(known, build.tree)
    units = alone.to_ir(game, files, build.cache / f"stage-{build.version.name}", KIT / "include", SOURCES)
    refused = [f"game/mods/{unit.path} does not compile: {unit.errors.strip()[:300]}" for unit in units if unit.errors]
    if refused:
        return refused
    program = alone.to_objects(game, units)
    target.write_bytes(alone.joined([unit.object for unit in units]))
    build.say(f"{FILE}: {target.stat().st_size} bytes from {len(files)} sources")
    agreement, looks = agree.Agreement(game, agree.closed(KIT / "closed.txt", agree.VERSIONS[known["version"]][1])), {unit.path: agree.Look(unit.looks) for unit in units}
    found = agree.together(looks.values(), game)
    for unit in units:
        found += agreement.findings(looks[unit.path], agree.made_by(looks.values()), lambda name, source=unit.source.name: program.own_signature(name, source))
    return [f"game/mods/{finding.path}, line {finding.line}: {finding}" for finding in found if finding.stops]
