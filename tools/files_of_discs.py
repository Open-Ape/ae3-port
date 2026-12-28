"""The names of all files in the archives of the three discs, for the kit of the makers of mods: game/files-of-discs.json.xz.

    python tools/files_of_discs.py <image of a disc> <image of a disc> <image of a disc>

The command find of the kit looks into this list, check says with it which files of a mod are new, and zip refuses a file that is one of the game's, also if
it is from a disc that the maker does not have. It has to be made anew only if its form changes: the discs stay as they are.

    {path behind debug/us and its sisters: {folders of the languages with the same file, as "us jp": [size on the disc, size of the contents, their sum]}}

The sum is the CRC-32 of the contents, unpacked if the name ends in .sz. Names, sizes and sums are all that is in it.
"""
import json
import lzma
import pathlib
import sys
import zlib

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from modkit.disc import Disc, unpacked  # noqa: E402, it needs the line above
from modkit.kit import RELEASES  # noqa: E402

TARGET = pathlib.Path(__file__).resolve().parent.parent / "game" / "files-of-discs.json.xz"
LANGUAGES = [language for release in RELEASES for language in release.languages]  # each has a folder of its own in the archive


def entries(disc):
    """(folder of the language, path behind it, [size on the disc, size of the contents, sum])"""
    for path, place in sorted(disc.archive.items(), key=lambda entry: entry[1]):
        top, _, rest = path.partition("/")
        language, _, name = rest.partition("/")
        if top != "debug" or language not in LANGUAGES:
            continue  # programs of the second processor. No mod can replace them
        contents = disc.read(place)
        if path.endswith(".sz"):
            contents = unpacked(contents)
        yield language, name, [place[1], len(contents), f"{zlib.crc32(contents):08x}"]


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__.split("\n\n")[1])
    found, releases = {}, set()
    for path in sys.argv[1:]:
        with Disc(path) as disc:
            releases.add(disc.release)
            for language, name, entry in entries(disc):
                found.setdefault(name, {}).setdefault(tuple(entry), []).append(language)
    if len(releases) != 3:
        sys.exit(f"These are not the three discs, but {', '.join(sorted(releases))}")
    text = {name: {" ".join(sorted(languages, key=LANGUAGES.index)): list(entry) for entry, languages in places.items()}
            for name, places in sorted(found.items())}
    TARGET.write_bytes(lzma.compress(json.dumps(text, separators=(",", ":")).encode("utf-8"), preset=9 | lzma.PRESET_EXTREME))
    print(f"{TARGET}: {len(text)} files, {TARGET.stat().st_size:,} bytes")


if __name__ == "__main__":
    main()
