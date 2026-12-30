"""The port and the maker's discs: where they are, and what the port says about a mod.

The kit has no rules of its own about what fits (docs/mods/FORMATS.md).
"""
import configparser
import ctypes
import hashlib
import json
import os
import pathlib
import re
import shutil
import subprocess
import tempfile
import time

from . import disc as discs
from .kit import RELEASES, Trouble, ask, copy_folder, in_one_step, is_console, listed, say

PROGRAM = "ae3-port.exe"
GAME = "Ape Escape 3"  # what the launcher calls it, and the name of the player's folder
PAGE = "https://github.com/Open-Ape/ae3-port/releases"
LOG, BUTTONS, CALLS = "ae3-port.log", "buttons.txt", "first calls.txt"  # of the last start with `try`, in its folder
LINE = re.compile(r"^ *\d+\.\d+  (.*)$")  # of the log: the console's clock, and what has happened
ABOUT_MODS = re.compile(r"^(?:Mods?|Textures)\b")
STOPPED = "The game has stopped"  # how the last line of the log begins then
ENDED_BY_A_TEST = ("this is the field at which the run was to end.", "because its time was over.")  # and how it goes on behind --fields and --seconds
PLACE = re.compile(r"(?m)^  (Function: .+)$")  # what the log says about the place of a stop
CALLERS = re.compile(r"(?m)^  Functions on the stack.*\n((?:    .+\n)+)")
MOST_CALLERS = 8


class Port:
    def __init__(self, program):
        self.program = pathlib.Path(program)
        self.image = self.program.parent / "image"

    def command(self, disc, options):
        """The whole command line. What the maker has written himself counts."""
        given = set(options[::2])
        usual = {"--disc": str(disc)} if disc is not None else {}
        usual["--image"] = str(self.image)
        return [str(self.program), *(word for name, value in usual.items() if name not in given for word in (name, value)), *map(str, options)]

    def says(self, disc, options):
        """What it prints. It opens no window for that and starts no game."""
        try:
            done = subprocess.run(self.command(disc, options), stdin=subprocess.DEVNULL, capture_output=True, timeout=300)
        except OSError as problem:
            raise Trouble(f"{self.program} cannot be started: {problem.strerror}.") from None
        except subprocess.TimeoutExpired:
            raise Trouble(f"{self.program} has not answered for five minutes.") from None
        text, problem = (part.decode("utf-8", "replace").replace("\r\n", "\n").strip() for part in (done.stdout, done.stderr))
        if done.returncode or not text:
            old = "" if "--check-mods" not in problem else "\nThis port is too old: mods begin with version 0.1.4."
            raise Trouble(f"The port does not answer: {problem.splitlines()[0] if problem else 'without a reason'}{old}")
        return text


# --- where it is ----------------------------------------------------------------------------------------------------

def launcher_folder():
    """The folder of Open-Ape on this PC. OPEN_APE_HOME puts it elsewhere, as in the launcher itself."""
    home = os.environ.get("OPEN_APE_HOME")
    return pathlib.Path(home) if home else pathlib.Path(os.environ.get("LOCALAPPDATA", "")) / "Open-Ape"


def json_of(path):
    try:
        found = json.loads(path.read_text(encoding="utf-8-sig"))
        return found if isinstance(found, dict) else {}
    except (OSError, ValueError):
        return {}


def places_of_the_port(kit):
    """Where a port can be, the likeliest first."""
    if remembered := kit.remembered("port"):
        yield remembered
    yield from (kit.top, kit.top.parent)  # the kit unpacked into its folder, or beside it
    ports = launcher_folder() / "ports" / "ae3-port"
    version = json_of(ports / "in-use.json").get("version")
    if isinstance(version, str) and version:
        yield ports / version


def find_port(kit, given):
    """The port to use. given: what stands behind --port, or None."""
    if given:
        port = as_port(given)
        if not port:
            raise Trouble(f"There is no {PROGRAM} in {pathlib.Path(given).absolute()}.")
        kit.remember("port", port.program.parent)
        return port
    for place in places_of_the_port(kit):
        if port := as_port(place):
            return port
    how = f"Name the folder of {PROGRAM} once: --port C:\\Games\\ae3-port"
    if not is_console():
        raise Trouble(f"The kit does not know where the port is. {how}")
    say("The kit does not know yet where the port is.")
    return find_port(kit, ask(f"The folder with {PROGRAM}:").strip('"') or "?")


def as_port(place):
    place = pathlib.Path(place).absolute()
    program = place if place.name.lower() == PROGRAM else place / PROGRAM
    return Port(program) if program.is_file() else None


# --- the discs ------------------------------------------------------------------------------------------------------

def look_at_disc(path):
    """Which version of the game is this an image of? Returns a Release; Trouble if it is none."""
    try:
        with discs.Disc(path) as disc:
            return next(release for release in RELEASES if release.name == disc.release)
    except OSError as problem:
        raise Trouble(f"{path} cannot be read: {problem.strerror}.") from None
    except ValueError as problem:
        raise Trouble(f"{path} cannot be used: {problem}. The kit needs an image (.iso) of one of the three discs of the game.") from None


def documents():
    """The player's folder Documents. Many a one lies in OneDrive or on another drive, and Windows knows where."""
    if os.name == "nt":
        name = ctypes.create_unicode_buffer(260)
        if ctypes.windll.shell32.SHGetFolderPathW(None, 5, None, 0, name) == 0:  # 5: the documents of this user
            return pathlib.Path(name.value)
    return pathlib.Path.home() / "Documents"


def places_of_the_discs():
    """Images that the launcher or the port knows on this PC."""
    entry = json_of(launcher_folder() / "launcher.json").get(GAME)
    if isinstance(entry, dict) and isinstance(entry.get("Path"), str):
        yield pathlib.Path(entry["Path"])
    if os.environ.get("OPEN_APE_HOME"):
        return  # a test: the player's own folder has nothing to do with it
    settings = documents() / "Open-Ape" / GAME / "ae3-port.ini"
    notes = configparser.ConfigParser(interpolation=None, strict=False)
    try:
        notes.read(settings, encoding="utf-8-sig")
    except (configparser.Error, UnicodeDecodeError, OSError):
        return
    for name in ("disc", "pal_disc", "jp_disc"):  # the one that is played, and those from which the American game takes something
        if path := notes.get("game", name, fallback="").strip():
            yield settings.parent / path


def find_discs(kit, given=()):
    """{short name of a release: path} of the discs that the kit knows. given: what stands behind each --disc."""
    found = {}
    for path in given:
        path = pathlib.Path(path).absolute()
        release = look_at_disc(path)
        found[release.short] = path
        kit.remember(f"disc {release.short}", path)
    for release in RELEASES:
        path = kit.remembered(f"disc {release.short}")
        if release.short in found or not path:
            continue
        try:
            if path.is_file() and look_at_disc(path) == release:
                found[release.short] = path
        except (OSError, Trouble):
            pass  # A remembered image can move or change. Still try the launcher's and the player's paths.
    for path in places_of_the_discs() if len(found) < len(RELEASES) else ():
        if path.is_file():
            try:
                found.setdefault(look_at_disc(path).short, path)
            except Trouble:
                pass  # not for the kit
    return found


def need_disc(kit, given, wanted=(), why="It needs the image of your disc"):
    """One disc: the first of the releases in `wanted` that is there, or any. Returns (Release, path, {short name: path})."""
    known = find_discs(kit, given)
    names = [release.short for release in wanted or RELEASES]
    for name in names:
        if name in known:
            return next(r for r in RELEASES if r.short == name), known[name], known
    which = " or ".join(release.word for release in wanted or RELEASES)
    how = 'Name it once, and the kit remembers it: --disc "D:\\Games\\my disc.iso"'
    if not is_console():
        raise Trouble(f"{why} (the {which} version). {how}")
    say(f"{why} (the {which} version).")
    return need_disc(kit, [ask("The .iso file:").strip('"') or "?"], wanted, why)


# --- what the port says about a mod ---------------------------------------------------------------------------------

def second_disc(mod, known):
    """The options of the port for a mod that takes files from the player's Japanese disc. known: {short name: image}"""
    return ["--jp-disc", str(known["jp"])] if "from_disc" in mod.text and "jp" in known else []


def check(port, disc, mod, version, more=(), *, expected=None):
    """(the entry of the port about this mod, sentences for its maker), see "--check-mods" in FORMATS.md. version: that of the kit. more: options for the port."""
    options = ["--mod", str(mod.folder), *more, "--check-mods"]
    try:
        lines = [json.loads(line) for line in port.says(disc, [*options, "json"]).split("\n")]
        number = lines[0]["format"]
        is_known = not isinstance(number, bool) and number == 1
    except (ValueError, KeyError, TypeError):
        is_known = False
    if not is_known:
        raise Trouble(f"The port answers in a way that this kit does not know. Take both from the same release: {PAGE}")
    if len(lines) < 2:
        raise Trouble("The port has seen no mod: " + (" ".join(lines[0].get("says", [])) or "without a reason") + ".")
    about, entry = lines[:2]
    if disc is not None:
        release = expected or look_at_disc(disc)
        if about.get("disc") != release.short:
            raise Trouble(f"The port did not identify the {release.word} disc. Check the image named with --disc.")
        if about.get("compared") is not True:
            raise Trouble(f"The port could not confirm a comparison with the {release.word} game. "
                          f"Use the port from the same release as the kit, with its image folder: {PAGE}")
    remarks = [line.strip().removeprefix("For its maker: ") for line in port.says(disc, [*options, "text"]).split("\n") if line.startswith("  For its maker: ")]
    if entry.get("why") in ("older", "newer") and about.get("port") != version:  # then it does not help to build the mod once more with this kit
        remarks.append(f"This kit is {version}, and the port is {about.get('port')}. Take the kit of the same release: {PAGE}")
    return entry, remarks


# --- starting the game ----------------------------------------------------------------------------------------------

def choose(folder, mod, settings, helper=None):
    """The settings of the mod for the next start in this folder, as the launcher would write them. settings: ["height=double"]. All others are the usual ones.
    mod.json is as it has to be: the port has looked at it before. helper: the folder of a mod of the kit that runs beside it."""
    known, chosen = mod.settings, {}
    for text in settings:
        key, sign, value = text.partition("=")
        if not sign:
            raise Trouble(f'--set needs a key and a value, as in --set height=double. This is "{text}".')
        if key not in known:
            raise Trouble(f'mod.json has no setting with the key "{key}".' + (f" It has {listed(list(known))}." if known else ""))
        chosen[key] = as_chosen(known[key], value)
    path = folder / "mods" / "list.json"
    path.parent.mkdir(parents=True, exist_ok=True)
    entries = [{"id": mod.id, "on": True, "settings": chosen}]
    if helper:
        shutil.rmtree(path.parent / helper.name, ignore_errors=True)  # an older kit can have had other files, and then the sum below would be wrong
        copy_folder(helper, path.parent / helper.name)
        allow_helper(folder / "ae3-port.ini", helper)
        entries.append({"id": helper.name, "on": True})
    path.write_text(json.dumps({"format": 1, "mods": entries}), encoding="utf-8")


def allow_helper(path, helper):
    """Change just the kit helper's permission, in the kit's own settings."""
    before = path.read_bytes().decode("utf-8") if path.exists() else ""
    lines = before.splitlines(keepends=True)
    inside, at = False, None
    for i, line in enumerate(lines):
        text = line.removeprefix("\ufeff").strip().lower()
        if text.startswith("["):
            inside = text.partition("]")[0][1:].strip() == "allowed code" and "]" in text
            if inside:
                at = i + 1
        elif inside and text.partition("=")[0].strip() == helper.name:
            lines[i] = ""
    if at is None:
        if before and not before.endswith("\n"):
            lines.append("\n")
        lines.append("[allowed code]\n")
        at = len(lines)
    if not lines[at - 1].endswith("\n"):
        lines[at - 1] += "\n"
    lines.insert(at, f"{helper.name} = {code_sum(helper)}\n")
    after = "".join(lines)
    if after != before:
        with in_one_step(path) as part:
            part.write_bytes(after.encode("utf-8"))


def code_sum(folder):
    """The sum of the program code of a mod, by which the port sees whether it is allowed (FORMATS.md, section 5)."""
    files = sorted((path.relative_to(folder).as_posix(), path.read_bytes()) for path in (folder / "code").rglob("*") if path.is_file())
    return hashlib.sha256("".join(f"{name}|{len(data)}|{hashlib.sha256(data).hexdigest()}\n" for name, data in files).encode()).hexdigest()


def as_chosen(setting, text):
    """What somebody has written behind the = of a setting, as list.json has it."""
    key, kind = setting["key"], setting["kind"]
    if kind == "tick":
        if text.lower() in ("yes", "no"):
            return text.lower() == "yes"
        raise Trouble(f'"{key}" is a tick: --set {key}=yes or --set {key}=no.')
    if kind == "number":
        if re.fullmatch(r"-?\d+(?:\.\d+)?", text) and setting["from"] <= float(text) <= setting["to"]:
            return float(text)
        raise Trouble(f'"{key}" is a number from {setting["from"]} to {setting["to"]}: --set {key}={setting["usual"]}')
    choices = [choice[0] for choice in setting["choices"]]
    if text in choices:
        return text
    raise Trouble(f'"{key}" is {listed(choices, "or")}: --set {key}={setting["usual"]}')


def start(port, disc, folder, options):
    """Starts the game with settings and saves of its own, in `folder`, and shows what the log says about mods while it runs. `options`: more of them for
    the port, which count before the usual ones. Returns whether the game has ended without a mistake."""
    folder.mkdir(parents=True, exist_ok=True)
    usual = {"--settings": folder / "ae3-port.ini", "--log": folder / LOG}
    if "--input" not in options:  # with it the buttons come from a recording, and nobody needs a second one
        usual["--record"] = folder / BUTTONS
    options = [*(word for name, value in usual.items() if name not in options for word in (name, value)), *options]
    log = pathlib.Path([*options, folder / LOG][options.index("--log") + 1])  # if nothing stands behind --log, the port says so itself
    try:
        log.unlink(missing_ok=True)
    except PermissionError:
        raise Trouble("The game of an earlier start is still open. Close its window first.") from None
    seen = Log(log)
    # A file and no pipe: in a pipe is room for 4 KB, and with a longer report the port would wait for somebody to read it.
    with tempfile.TemporaryFile() as errors:
        try:
            game = subprocess.Popen(port.command(disc, options), stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=errors)
        except OSError as problem:
            raise Trouble(f"{port.program} cannot be started: {problem.strerror}.") from None
        try:
            while game.poll() is None:
                time.sleep(0.2)
                seen.show()
        except KeyboardInterrupt:
            game.kill()
            game.wait()
            raise
        errors.seek(0)
        problem = errors.read().decode("utf-8", "replace").strip()
    seen.show()
    is_good = game.returncode == 0 or seen.last.endswith(ENDED_BY_A_TEST)
    for line in () if is_good else ("", *seen.why(problem)):
        say(line)
    if log.is_file():
        say(f"The whole log: {log}")
    return is_good


class Log:
    """The log of a start that is still being written."""

    def __init__(self, path):
        self.path, self.seen, self.rest, self.last = path, 0, b"", ""

    def show(self):
        """Prints the lines about mods that are new."""
        try:
            with self.path.open("rb") as file:
                file.seek(self.seen)
                new = file.read()
        except OSError:  # not there yet
            return
        self.seen += len(new)
        *lines, self.rest = (self.rest + new).split(b"\n")
        for line in lines:
            if match := LINE.match(line.decode("utf-8", "replace").rstrip("\r")):
                self.last = match[1]
                if ABOUT_MODS.match(match[1]):
                    say("  " + match[1])

    def why(self, problem):
        """Why the game has stopped, in which function that was, and what has called it. problem: what the port has said itself."""
        if not self.last.startswith(STOPPED):  # it did not even begin
            return [problem or "The port has ended without a word."]
        text = self.path.read_text(encoding="utf-8", errors="replace")
        places, callers = PLACE.findall(text), CALLERS.findall(text)
        return [self.last, *(f"  {place}" for place in places[-1:]),
                *(["  Called by, the last one first:", *callers[-1].splitlines()[:MOST_CALLERS]] if callers else [])]
