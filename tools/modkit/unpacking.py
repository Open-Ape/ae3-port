"""The command unpack: the files of the maker's own disc in folders, with the packed ones open. For looking at them, never for sharing them."""
import re
import shutil

from . import disc as discs
from .kit import Trouble, check_output, in_one_step, listed, say

THE_GAME = "This is the game. Do not share it."
# Most of the disc, and hardly anybody wants them: they come only with --all, or if --only asks for them.
LARGE = {"the films": re.compile(r"\.str$"), "the spoken lines": re.compile(r"^sound/stream"), "the pictures of the monkey book": re.compile(r"\.dat$")}
NOT_IN_NAMES = re.compile(r'[<>:"/\\|?*\x00-\x1f]')
DEVICES = re.compile(r"^(?:con|prn|aux|nul|conin\$|conout\$|(?:com|lpt)[0-9¹²³]) *(?:\.|$)", re.I)
NOTICE = "DO NOT SHARE.txt"


def chosen(disc, only, everything):
    """({path in the archive: path in the folder}, the kinds of large files that are left out)"""
    found, left_out = {}, []
    for path in sorted(disc.archive):
        top, _, name = path.partition("/")
        behind = name.partition("/")[2]  # without the language
        if top != "debug" or only and only.lower().replace("\\", "/") not in name.lower():
            continue
        what = next((what for what, pattern in LARGE.items() if pattern.search(behind)), None)
        if what and not everything and not only:
            left_out += [what] if what not in left_out else []
        else:
            found[path] = name
    return found, left_out


def destinations(folder, paths):
    """Check the generated folders and filenames before writing. Two disc paths can become the same name on Windows."""
    check_output(folder, folder=True)
    check_output(folder / NOTICE)
    taken, targets = {NOTICE.lower(): None}, {}
    for path, name in paths.items():
        target = folder
        parts = name.removesuffix(".sz").split("/")
        for index, part in enumerate(parts):
            target /= safe(part, set())
            relative = target.relative_to(folder).as_posix()
            key = relative.lower()
            parent = index + 1 < len(parts)
            if key in taken:
                if parent and taken[key] == relative:
                    continue
                raise Trouble(f"More than one path would go to {target}. Use --only to unpack them separately.")
            taken[key] = relative if parent else None
            package = not parent and target.suffix == ".pck"
            if check_output(target, folder=parent or package) and package:
                for member in target.iterdir():  # A package expands into a single folder of files.
                    check_output(member)
        targets[path] = target
    return targets


def unpack(kit, image, folder, only=None, everything=False):
    """Writes the files of a disc below `folder`: us\\stage\\..., on the European disc uk\\, fr\\ and so on."""
    with discs.Disc(image) as disc:
        paths, left_out = chosen(disc, only, everything)
        if not paths:
            raise Trouble(f'No file on this disc has "{only}" in its path.')
        targets = destinations(folder, paths)
        needed = sum(size_of(disc, path) for path in paths)
        folder.mkdir(parents=True, exist_ok=True)
        if (free := shutil.disk_usage(folder).free) < needed + (100 << 20):
            raise Trouble(f"{needed >> 20:,} MB would go into {folder}, and there are only {free >> 20:,} MB free. --only stage\\seaside_a takes a part of it.")
        say(f"{len(paths):,} file{'s' if len(paths) > 1 else ''}, {max(1, needed >> 20):,} MB, into {folder}")
        with in_one_step(folder / NOTICE) as part:
            part.write_text(f"{THE_GAME} These files come from a disc of Ape Escape 3 and belong to its makers. "
                            "They are here so that you can look at them.\n", encoding="utf-8")
        problems = []
        for path, target in targets.items():
            try:
                write(target, disc.contents(path))
            except ValueError as problem:
                problems.append(f"{path}: {problem}")
        for problem in problems:
            say("  " + problem)
    if left_out:
        say(f"Left out, because they are large: {listed(left_out)}. --all takes them too, and --only a part of the disc.")
    say(THE_GAME)


def size_of(disc, path):
    """So many bytes come out of a file."""
    place = disc.archive[path]
    return int.from_bytes(disc.read(place, 4), "little") if path.endswith(".sz") else place[1]


def write(target, contents):
    """A file, or a folder with the name of a .pck and all that lies in it."""
    entries = discs.package(contents) if target.suffix == ".pck" else None
    if entries is None:
        target.parent.mkdir(parents=True, exist_ok=True)
        with in_one_step(target) as part:
            part.write_bytes(contents)
        return
    taken = set()
    files = [(target / safe(name, taken), data) for name, data in entries]
    for path, _ in files:
        check_output(path)
    target.mkdir(parents=True, exist_ok=True)
    for path, data in files:
        with in_one_step(path) as part:
            part.write_bytes(data)


def safe(name, taken):
    """A name of the game as one that Windows takes, and that is not in `taken` yet. Names in a .pck can have anything in them."""
    name = NOT_IN_NAMES.sub("_", name).rstrip(" .") or "_"
    name = "_" + name if DEVICES.match(name) else name
    first, number = name[:120].rstrip(" .") or "_", 1
    name = first
    while name.lower() in taken:
        number += 1
        stem, dot, end = first.rpartition(".")
        name = f"{stem} ({number}).{end}" if dot else f"{first} ({number})"
    taken.add(name.lower())
    return name
