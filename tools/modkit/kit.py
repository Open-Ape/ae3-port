"""Where the kit has its things, what it knows about the three versions of the game, and how it talks to a maker."""
import configparser
import contextlib
import difflib
import errno
import functools
import json
import lzma
import os
import pathlib
import re
import shutil
import stat
import sys
import tempfile
import threading
from dataclasses import dataclass

HERE = pathlib.Path(__file__).resolve().parent
SOURCES = (".c", ".cpp")
ONLY_CPP = re.compile(r"^\s*(?:class|template|namespace|virtual|using)\b|\boperator\b|^\s*struct\s+\w+\s*:", re.M)
FOR_THE_CONSOLE = re.compile(r"\bregister\b[^;]*\basm\b")  # names a register of the PS2: only the exact form can read such a header file


class Trouble(Exception):
    """Something that the maker can read and do something about. Ends the command."""


def about_a_file(problem):
    """An OSError in a sentence: what is in the way of a file or a folder."""
    name = problem.filename2 or problem.filename
    if isinstance(problem, PermissionError):
        return (f"Windows does not let the kit use {name}. Is it open in another program? "
                "Below C:\\Program Files nobody may write at all, so the kit needs a folder of your own.")
    if problem.errno == errno.ENOSPC:
        return "There is no room left on the drive" + (f" for {name}." if name else ".")
    return f"{name}: {problem.strerror}." if name else f"{problem}."


def copy_folder(source, target, without=()):
    """All files of a folder, but nothing with one of these names. shutil.copytree would go on behind a mistake and tell of all in one long list."""
    for path in sorted(source.rglob("*")):
        name = path.relative_to(source)
        if path.is_file() and not set(name.parts) & set(without):
            (target / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, target / name)


def check_output(path, *, folder=False):
    """Check one component below the chosen root, parents first. A missing output can be made."""
    try:
        info = path.lstat()
    except FileNotFoundError:
        return False
    # Windows marks links and junctions with the name surrogate bit. Other reparse points include ordinary cloud files.
    tag = getattr(info, "st_reparse_tag", None) or 0
    if stat.S_ISLNK(info.st_mode) or tag & 0x20000000:
        raise Trouble(f"{path} is a link. Choose a folder without links inside it.")
    if not (stat.S_ISDIR(info.st_mode) if folder else stat.S_ISREG(info.st_mode) and info.st_nlink <= 1):
        raise Trouble(f"The kit needs a {'folder' if folder else 'regular file with no other names'} at {path}. Move what is there first.")
    return True


@contextlib.contextmanager
def in_one_step(path):
    """Write to a new file beside the old one. On failure leave the old file and other writers' temporary files alone."""
    check_output(path)
    with tempfile.NamedTemporaryFile(dir=path.parent, suffix=".part", delete=False) as file:
        part = pathlib.Path(file.name)
        original = part.lstat()

    def ours():
        try:
            return os.path.samestat(original, part.lstat())
        except FileNotFoundError:
            return False

    try:
        yield part
        if not ours():
            raise Trouble(f"The temporary file for {path} changed. Try again.")
        part.replace(path)
    except BaseException:
        if ours():
            part.unlink(missing_ok=True)
        raise


@dataclass(frozen=True)
class Release:
    """One version of the game."""
    name: str           # of the program on its disc
    short: str          # in mod.json and on the command line
    word: str           # for people
    languages: tuple    # its folders in the game's archive


RELEASES = (Release("SCUS_975.01", "us", "American", ("us",)), Release("SCES_536.42", "eu", "European", ("uk", "fr", "de", "es", "it")),
            Release("SCPS_150.96", "jp", "Japanese", ("jp",)))


class Kit:
    """The folder with everything: in the zip file it is modkit/, beside the guide and the examples."""

    def __init__(self, folder=HERE):
        self.folder = pathlib.Path(folder)
        self.top = self.folder.parent
        self.include = self.folder / "include"
        self.tree = self.folder / "decompilation"  # include/ and config/ of it
        self.games, self.agreements, self.lock = {}, {}, threading.Lock()

    @functools.cached_property
    def version(self):
        try:
            return (self.folder / "version.txt").read_text(encoding="utf-8").strip()
        except OSError:
            raise Trouble("This is the source of the kit. The kit itself is made by build.py, as build\\ae3-modkit, and it is the file "
                          "ae3-modkit-<version>.zip of each release of the port.") from None

    @functools.cached_property
    def interface(self):
        """AE3_INTERFACE of ae3_mod.h."""
        return int(re.search(r"(?m)^#define AE3_INTERFACE (\d+)", (self.include / "ae3_mod.h").read_text(encoding="utf-8"))[1])

    @functools.cached_property
    def services(self):
        """What the port does for a mod, from ae3_mod.h: {name of the function: does it take a text first?}"""
        text = (self.include / "ae3_mod.h").read_text(encoding="utf-8")
        return {name: bool(first) for name, first in re.findall(r"(?m)^(?:void|[su]32|f32) \*?(ae3_\w+)\((const char \*)?", text)}

    def known(self, release):
        """The facts about a version (tools/gamebuild/kit_facts.py)."""
        from gamebuild import kit_facts
        self.version  # says so if this is not the finished kit
        return kit_facts.read(self.folder / "facts" / f"{release.name}.json.xz")

    def game(self, release):
        """The names and functions of a version (tools/gamebuild/alone.py), read once."""
        from gamebuild import alone
        with self.lock:
            if release.short not in self.games:
                self.games[release.short] = alone.Game(self.known(release), self.tree)
            return self.games[release.short]

    def agreement(self, release):
        from gamebuild import agree
        game, base = self.game(release), self.game(RELEASES[0])
        with self.lock:
            if release.short not in self.agreements:
                self.agreements[release.short] = agree.Agreement(game, agree.closed(self.folder / "closed.txt", release.short), base, self.services)
            return self.agreements[release.short]

    def header_for(self, entry):
        """The header file that somebody needs who writes down how this function is called, because a type of it stands only there. None: he needs none."""
        from gamebuild import agree
        name = entry.get("where", "").removeprefix("include/")
        text = self.header(name)
        return name if text and agree.pieces(entry, True) != agree.pieces(entry) and not FOR_THE_CONSOLE.search(text) else None

    def is_only_cpp(self, name):
        """Can no source in C use this header file?"""
        text = self.header(name)
        return bool(ONLY_CPP.search(text)) or 'extern "C"' in text and "__cplusplus" not in text

    def header(self, name):
        """The text of a header file of the game. Empty if the kit does not have it."""
        path = self.tree / "include" / (name or "")
        return path.read_text(encoding="utf-8", errors="replace") if path.is_file() else ""

    @functools.cached_property
    def files(self):
        """The files in the archives of the three discs, as tools/files_of_discs.py of the repository describes them:
        {path: {"us jp": [size on the disc, size of the contents, sum of the contents]}}"""
        return json.loads(lzma.decompress((self.folder / "files-of-discs.json.xz").read_bytes()))

    @functools.cached_property
    def cache(self):
        """A folder for things that can be made again: beside the kit, or where Windows has such things if nobody may write there."""
        for folder in (self.folder / "cache", pathlib.Path(tempfile.gettempdir()) / f"ae3-modkit-{self.version}"):
            try:
                folder.mkdir(parents=True, exist_ok=True)
                (folder / "written").write_text("", encoding="utf-8")
                return folder
            except OSError:
                continue
        raise Trouble(f"The kit can write neither into {self.folder} nor into the folder for temporary files. Unpack it into a folder of your own.")

    # What the maker has told once: where the port is, and the discs.

    @property
    def notes(self):
        return self.top / "modkit.ini"

    def remembered(self, name):
        text = self.read_notes().get("modkit", name, fallback="").strip()
        return pathlib.Path(text) if text else None

    def remember(self, name, path):
        notes = self.read_notes()
        if not notes.has_section("modkit"):
            notes.add_section("modkit")
        notes.set("modkit", name, str(path))
        try:
            with in_one_step(self.notes) as part, part.open("w", encoding="utf-8") as file:
                file.write("# What this kit remembers for you: the port, and the images of your discs. You can change it here.\n")
                notes.write(file)
        except OSError:
            pass  # then it asks again next time

    def read_notes(self):
        notes = configparser.ConfigParser(interpolation=None)
        try:
            notes.read(self.notes, encoding="utf-8-sig")
        except (configparser.Error, UnicodeDecodeError):
            raise Trouble(f"{self.notes} cannot be read. Correct it, or delete it: then the kit asks once more.") from None
        return notes


@dataclass(frozen=True)
class Mod:
    """A mod that somebody works on: a folder with mod.json."""
    folder: pathlib.Path
    text: dict          # mod.json

    @property
    def id(self):
        return str(self.text.get("id", self.folder.name))

    @property
    def version(self):
        return str(self.text.get("version", ""))

    @property
    def releases(self):
        """The versions of the game that it is for. Whether the entry is right is for the port to say (check)."""
        named = self.text.get("discs")
        chosen = tuple(r for r in RELEASES if r.short in named) if isinstance(named, list) else ()
        return chosen or RELEASES

    @property
    def settings(self):
        """{key: the setting}. None: they do not stand there as they have to. That, too, is for the port to say."""
        its = self.text.get("settings", [])
        good = isinstance(its, list) and all(isinstance(setting, dict) and isinstance(setting.get("key"), str) for setting in its)
        return {setting["key"]: setting for setting in its} if good else None

    def sources(self, kinds=SOURCES):
        """The files with program code, in an order that is the same everywhere. kinds: other endings, such as alone.HEADERS for what they include."""
        folder = self.folder / "source"
        return sorted((p for p in folder.rglob("*") if p.suffix.lower() in kinds and p.is_file()), key=lambda p: p.relative_to(folder).as_posix())


def find_mod(kit, name):
    """The mod with this name: a folder or the mod.json in it, the id of one in mods\\ or examples\\ beside the kit, or nothing for the folder where the maker
    stands."""
    given, mods = pathlib.Path(name) if name else pathlib.Path.cwd(), kit.top / "mods"
    if given.name.lower() == "mod.json":
        given = given.parent
    for folder in [given, *([mods / given, kit.top / "examples" / given] if name else [])]:
        if (folder / "mod.json").is_file():
            return read_mod(folder.resolve())
        if (folder / "mod.json.txt").is_file():  # as the editor of Windows likes to save it
            raise Trouble(f"mod.json is called mod.json.txt in {folder.absolute()}, and the Explorer does not show the end of it. "
                          "Switch on File name extensions there, in the menu View, and take .txt away.")
    there = sorted(path.parent.name for path in mods.glob("*/mod.json"))
    if not name:
        some = there if len(there) < 10 else [*there[:8], f"{len(there) - 8} more"]
        raise Trouble("Which mod? " + (f"Its name belongs behind the command. In mods\\ there {'are' if len(there) > 1 else 'is'} {listed(some)}." if there else
                                       'There is none in mods\\ yet, and "python modkit new my-mod" makes one.'))
    if close := difflib.get_close_matches(given.name.lower(), there, 1):
        raise Trouble(f'There is no mod "{name}". Did you mean {close[0]}?')
    if given.name != name:
        raise Trouble(f"{given.absolute()} is no mod: it has no file mod.json.")
    raise Trouble(f'There is no mod "{name}" in {mods}. "python modkit new {name}" makes one.')


ENCODING = 'The editor of Windows has that beside "Encoding", in the window of "Save as".'
# What Python says about a mistake in a JSON file, and what that mostly means.
NOT_CLOSED = "A text begins here and does not end in its line: the second quotation mark is missing"
JSON_WORDS = (("Expecting ',' delimiter", "Here something is wrong. Mostly a comma is missing at the end of the line before, or a bracket"),
              ("Expecting property name", "Here a name in quotation marks has to follow, or the bracket } has to come"),
              ("Expecting ':' delimiter", "Behind a name comes a colon"),
              ("Expecting value", "Here a value has to follow. Texts need quotation marks"),
              ("Unterminated string", NOT_CLOSED),
              ("Invalid \\escape", "In a text \\ has to be written as \\\\"),
              ("Extra data", "Here the file goes on although the last bracket is closed"))


def read_json(path, shown):
    """The contents of a JSON file with the liberties that docs/mods/FORMATS.md allows: comments, and a comma behind the last entry. The port reads it again and
    more strictly; this only has to be enough to go on."""
    try:
        text = path.read_text(encoding="utf-8-sig")
    except UnicodeDecodeError:
        raise Trouble(f"{shown} is not saved as UTF-8. {ENCODING}") from None
    except OSError as problem:
        raise Trouble(f"{shown} cannot be read: {problem.strerror}.") from None
    try:
        return json.loads(plain_json(text))
    except json.JSONDecodeError as problem:
        words = next((words for start, words in JSON_WORDS if problem.msg.startswith(start)), problem.msg)
        if problem.doc[problem.pos:problem.pos + 1] in tuple("\u201c\u201d\u201e\u00ab\u00bb\u2018\u2019"):  # copied from a page or a letter
            words = 'Only straight quotation marks count, the ones like this: "'
        if problem.msg.startswith("Invalid control character"):
            words = NOT_CLOSED if problem.doc[problem.pos] in "\r\n" else "In a text a tab has to be written as \\t"
        raise Trouble(f"{shown}, line {problem.lineno}: {words}.") from None
    except RecursionError:
        raise Trouble(f"{shown} has too many brackets inside of each other.") from None
    except ValueError:  # Python reads none with more than 4,300 of them
        raise Trouble(f"{shown} has a number with thousands of digits.") from None


# A comma counts for nothing if only blanks and comments stand between it and a closing bracket. The + behind the * keeps to whole comments: a bracket in one
# closes nothing.
TOKEN = re.compile(r'"(?:[^"\\\n]|\\.)*"|//[^\n]*|/\*.*?\*/|,(?=(?:\s|//[^\n]*|/\*.*?\*/)*+[}\]])', re.S)


def plain_json(text):
    """The text without comments and without commas in front of a closing bracket. Every line stays where it is."""
    return TOKEN.sub(lambda m: m[0] if m[0][0] == '"' else re.sub(r"[^\n]", " ", m[0]), text)


def read_mod(folder):
    text = read_json(folder / "mod.json", "mod.json")
    if not isinstance(text, dict):
        raise Trouble("mod.json has to begin with { and end with }.")
    return Mod(folder, text)


def shown(path):
    """A path inside of a mod as this system writes it: with \\ on Windows."""
    return str(path).replace("/", os.sep)


def listed(words, last="and"):
    """us, eu and jp"""
    return words[0] if len(words) == 1 else f"{', '.join(words[:-1])} {last} {words[-1]}" if words else ""


def say(text=""):
    try:
        print(text, flush=True)
    except OSError:  # whoever was reading has enough, as with "| more"
        sys.stdout = open(os.devnull, "w", encoding="utf-8")
        raise SystemExit(1) from None


def is_console():
    """Does somebody sit in front of it who can answer a question?"""
    return sys.stdin is not None and sys.stdin.isatty() and sys.stdout.isatty()


def ask(question):
    try:
        return input(question + " ").strip()
    except (EOFError, KeyboardInterrupt):
        raise Trouble("Stopped.") from None
