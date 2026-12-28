"""The source files of the decompilation and the options each of them is built with.

The rules are those of the decompilation's own build (tools/build.sh and tools/stage_sources.py there): every .c, .cpp
and .S file below src/ is one object, except the files named in a folder's build.skip (other files include them). A
folder's build.flags holds the options of the original compiler; only those that change the meaning of the source are
kept here, the others steer how the old compiler arranged its instructions, or which functions it wrote into which object
(-fno-implicit-templates): here every module holds what it uses, and the build keeps one of each.
"""
import os
import pathlib
import re
from dataclasses import dataclass, replace

from .versions import SWITCH

LANGUAGES = {".c": "c", ".cpp": "cpp", ".S": "asm"}
INCLUDED = re.compile(r'^[ \t]*#[ \t]*include[ \t]*"([^"/]+\.(?:c|cpp))"', re.M)
# Functions that a text defines: a name with something in brackets behind it and then a block; with the types of the arguments in lines of
# their own, as in old C; a second name for another function; a name that the assembler gets.
NO_CODE = re.compile(r"//[^\n]*|/\*.*?\*/|^[ \t]*#(?:[^\n\\]|\\.)*", re.S | re.M)  # comments, lines of the preprocessor
DEFINED = re.compile(r"(?<![\w.>:~])(~?[A-Za-z_]\w*(?:\s*::\s*~?[A-Za-z_]\w*)*)\s*\([^;{}]*\)[^;{}()]*(?:\([^;{}()]*\)[^;{}()]*)*\{")
OLD_STYLE = re.compile(r"\b([A-Za-z_]\w*)\s*\([\w\s,]*\)\s*(?:[A-Za-z_][\w\s*,\[\]]*;\s*)+\{")
SECOND_NAME = re.compile(r"\b([A-Za-z_]\w*)\s*\([^;{}]*\)\s*__attribute__\s*\(\(\s*alias\b")
GIVEN_NAME = re.compile(r'\b(?:__)?asm(?:__)?\s*\(\s*"([A-Za-z_]\w{3,})"\s*\)')
INCLUDE_LINE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*["<](?:[^">\n]*/)?([^">/\n]+)[">]', re.M)
GLOBAL_POINTER = "gp"  # this mark is no name of a file
PINNED_POINTER = re.compile(r'"\$?(?:gp|28)"')
NO_NAMES = {"if", "while", "for", "switch", "catch", "return", "sizeof", "__attribute__", "asm", "__asm__", "throw", "defined"}
KEPT_FLAGS = ("-nostdinc++", "-fno-rtti", "-fno-elide-constructors")


@dataclass(frozen=True)
class Source:
    """One source file: its name relative to the tree, its language and the options that matter."""
    name: str       # "src/m2c/0010/free.c"
    language: str   # "c", "cpp" or "asm"
    flags: tuple    # with {include} for the staged include folder
    old: bool = False  # built with a compiler older than 3.2, which returns small structures in another way
    unchecked: bool = False  # built with -mno-check-zero-division: a division by 0 goes on with some number
    no_jumps: bool = False  # built with -fno-optimize-sibling-calls, which changes the order of arguments (order.py)

    @property
    def folder(self):
        return self.name.rsplit("/", 1)[0]

    @property
    def file(self):
        return self.name.rsplit("/", 1)[1]


def defines(text):
    """The names of the functions that the text of a source may define, as it spells them ("Thing::~Thing")."""
    text = NO_CODE.sub(" ", text)
    found = [name for pattern in (DEFINED, OLD_STYLE, SECOND_NAME, GIVEN_NAME) for name in pattern.findall(text)]
    return sorted({re.sub(r"\s+", "", name) for name in found} - NO_NAMES)


def marks(text):
    """What can make a text another one in another version of the game: a switch, the register gp, and the files that it includes, by the last
    part of their names."""
    found = set(INCLUDE_LINE.findall(text))
    found.update(mark for mark, there in ((SWITCH, SWITCH in text), (GLOBAL_POINTER, PINNED_POINTER.search(text))) if there)
    return sorted(found)


def reaching(files, mark):
    """The names of the files that have a mark, and of those that include such a file. files: {last part of a name: its marks}"""
    found = {mark}
    while more := {name for name, own in files.items() if name not in found and not found.isdisjoint(own)}:
        found |= more
    return found


def for_version(source, own, reach, version):
    """The source with the options that it needs in this version. A source that has no switch and reaches none in its headers stays as it is:
    then the result for the American version is good for all. own: its marks; reach: {mark: what reaching() says about it}, for both."""
    if version.is_base:
        return source
    flags = version.define if not reach[SWITCH].isdisjoint(own) else ()
    if not reach[GLOBAL_POINTER].isdisjoint(own):
        flags = (*flags, f"-D__EE_GP=0x{version.global_pointer:08X}")
    return replace(source, flags=(*source.flags, *flags)) if flags else source


def kept_flags(text):
    """The options of a build.flags text that change what the source means."""
    return tuple(f for f in text.split() if f[:2] in ("-D", "-I") or f in KEPT_FLAGS)


def list_sources(tree):
    """All source files of the tree in a fixed order, and per folder the names of its other text files (local headers and
    sources that are only included)."""
    tree = pathlib.Path(tree)
    sources, extras = [], {}
    for folder, folders, names in os.walk(tree / "src"):
        folders.sort()
        path = pathlib.Path(folder)
        relative = path.relative_to(tree).as_posix()
        skipped = set((path / "build.skip").read_text(encoding="utf-8").split()) if "build.skip" in names else set()
        options = (path / "build.flags").read_text(encoding="utf-8") if "build.flags" in names else ""
        flags, unchecked = kept_flags(options), "-mno-check-zero-division" in options.split()
        no_jumps = "-fno-optimize-sibling-calls" in options.split()
        old = "build.compiler" in names and (path / "build.compiler").read_text(encoding="utf-8").startswith("x2.")
        extra = []
        for name in sorted(names):
            suffix = pathlib.PurePosixPath(name).suffix
            if suffix in LANGUAGES and name not in skipped:
                sources.append(Source(f"{relative}/{name}", LANGUAGES[suffix], flags, old, unchecked, no_jumps))
            if name.endswith((".h", ".def", ".inc")) or name in skipped or not suffix and not name.isupper():
                extra.append(name)
        if extra:
            extras[relative] = tuple(extra)
    return sorted(sources, key=lambda s: s.name), extras


def with_included(extras, included):
    """The lists of other text files, together with the sources that a source of the same folder includes although they are compiled
    on their own too: they have to lie ready before the first compiler starts. included: {source: names of the files}"""
    found = {folder: list(names) for folder, names in extras.items()}
    for source, names in included.items():
        for name in names:
            others = found.setdefault(source.folder, [])
            if name != source.file and name not in others:
                others.append(name)
    return {folder: tuple(names) for folder, names in found.items() if names}
