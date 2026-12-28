"""Corrections for single sources, from game/fixes/sources.txt.

The file holds blocks of this form:

    === 0045BAC8
    Why this source needs a correction.
    --- old
    text as it stands in the source, {0029023C}
    --- new
    text that takes its place

The first line is the PS2 address of a function: the correction is for the source that defines it. The decompilation gives its functions
and files better names every week, but an address stays. {0029023C} in a text is the name that the function with this address
has in the commit that is built. Only a header is named by its path. All addresses are those of the American version, and a correction holds
for every version of the game: a source has the same text in all three.

What does not fit is not guessed: the source is compiled as it is, and the build says which correction found no place (place()).
"""
import pathlib
import re

FOLDER = pathlib.Path(__file__).resolve().parents[2] / "game" / "fixes"
ADDRESS = re.compile(r"[0-9A-F]{8}")
NAME = re.compile(r"\{([0-9A-F]{8})\}")


def load(path=FOLDER / "sources.txt"):
    """[(address or path, reason, [(old, new), ...]), ...]"""
    blocks = []
    if not path.exists():
        return blocks
    for block in re.split(r"^=== ", path.read_text(encoding="utf-8"), flags=re.M)[1:]:
        where, rest = block.split("\n", 1)
        reason, *changes = re.split(r"^--- old\n", rest, flags=re.M)
        pairs = [tuple(part.rstrip("\n") for part in re.split(r"^--- new\n", change, flags=re.M)) for change in changes]
        blocks.append((where.strip(), " ".join(reason.split()), pairs))
    return blocks


def spelled(text, symbols):
    """A text of the file with the names of this commit."""
    names = {address: symbols.plain_name(int(address, 16)) for address in NAME.findall(text)}
    return NAME.sub(lambda m: names[m[1]], text)


def place(blocks, defined, symbols, read):
    """Finds the source for each correction. defined: {name of a function: the sources that may define it}; read(name of a source)
    gives its text. Returns ({source: ((old, new), ...)}, problems as sentences)."""
    placed, problems = {}, []
    for where, _, pairs in blocks:
        if ADDRESS.fullmatch(where):
            names = symbols.spellings(int(where, 16))
            sources = sorted({source for name in names for source in defined.get(name, ())})
            called = f"{where} ({names[0]})"
        else:
            sources, called = [where], where
        pairs = tuple((spelled(old, symbols), spelled(new, symbols)) for old, new in pairs)
        if not sources:
            problems.append(f"game/fixes/sources.txt: no source defines {called}")
            continue
        fitting = [source for source in sources if not apply(read(source) or "", pairs)[1]]
        if len(fitting) == 1:
            placed[fitting[0]] = placed.get(fitting[0], ()) + pairs
        elif fitting:
            problems.append(f"game/fixes/sources.txt: the correction for {called} fits to {' and '.join(fitting)}")
        else:
            found = [f"{source}: {problem}" for source in sources for problem in apply(read(source) or "", pairs)[1]]
            problems.append(f"game/fixes/sources.txt: the correction for {called} is not used, the source is another one now or needs it no "
                            f"more. {'; '.join(found)}")
    return placed, problems


def apply(text, corrections):
    """Applies the corrections of one source. Returns (new text, problems)."""
    problems = []
    for old, new in corrections:
        if text.count(old) != 1:
            problems.append(f"the text to replace occurs {text.count(old)} times: {old[:60]!r}")
        else:
            text = text.replace(old, new)
    return text, problems
