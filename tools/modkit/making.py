"""The command new: a folder with a mod that runs, to begin with. It is one of the examples under another name."""
import re
import shutil

from .kit import RELEASES, Trouble, ask, copy_folder, is_console, read_mod, say
from .unpacking import DEVICES

ID = re.compile(r"[a-z][a-z0-9-]{1,39}")
# What a mod can change, the example that shows it, and where that lies below the folder with the guide
KINDS = {
    "picture": ("a picture in place of one of the game's", "examples/arrow-cursor"),
    "number": ("a number of the game, and a setting for it", "examples/higher-jumps"),
    "file": ("a file of the game: a script, a sound, a film", "modkit/file-example"),
    "code": ("what the game does, with a function in C", "examples/more-chips"),
}
YOURS = {"author": "your name", "about": "What it does, in a sentence or two."}  # the maker has to write these himself. zip reminds him


def new(kit, id_, kind):
    """Makes mods\\<id> beside the kit and returns the mod."""
    if not ID.fullmatch(id_):
        better = re.sub(r"[^a-z0-9]+", "-", id_.lower()).strip("-")
        better = better if ID.fullmatch(better) else "my-mod"
        raise Trouble(f'"{id_}" cannot be the id of a mod: it has 2 to 40 small letters, digits and -, and a letter first, as in "{better}".')
    if DEVICES.match(id_):
        raise Trouble(f'"{id_}" cannot be the id of a mod: Windows keeps this name for a device.')
    if release := next((release for release in RELEASES if release.short == id_), None):
        raise Trouble(f'"{id_}" cannot be the id of a mod: behind the commands of the kit it means the {release.word} version of the game.')
    if (kit.top / "examples" / id_).is_dir():
        if any(place == f"examples/{id_}" for _, place in KINDS.values()):
            raise Trouble(f"The kit has an example with the id {id_}. Yours needs another one.")
        raise Trouble(f"The port brings a mod with the id {id_} itself. Yours needs another one.")
    target = kit.top / "mods" / id_
    if target.exists():
        raise Trouble(f'{target} is there already. "python modkit try {id_}" starts it, and a second one needs another name.')
    if kind is None:
        kind = asked()
    example = kit.top / KINDS[kind][1]
    text = (example / "mod.json").read_text(encoding="utf-8")
    for key, value in {"id": id_, "name": id_.replace("-", " ").capitalize(), "version": "0.1.0", **YOURS}.items():
        text, count = re.subn(rf'(?m)^(  "{key}": )"[^"\n]*"', lambda match, value=value: f'{match[1]}"{value}"', text, count=1)
        if count != 1:
            raise ValueError(f"{example} has no line for {key}")
    try:
        copy_folder(example, target, without=("code", "README.txt"))
        (target / "mod.json").write_text(text, encoding="utf-8", newline="\n")
    except BaseException:
        shutil.rmtree(target, ignore_errors=True)  # half of a mod would only be in the way of the next try
        raise
    return read_mod(target)


def asked():
    if not is_console():
        raise Trouble("What shall it change? " + ", ".join(f"--kind {kind}" for kind in KINDS))
    say("What shall it change?")
    for number, (kind, (what, _)) in enumerate(KINDS.items(), 1):
        say(f"  {number}  {kind}: {what}")
    kinds = list(KINDS)
    while True:
        answer = ask("Number or word:").lower()
        if answer in kinds:
            return answer
        if answer.isdecimal() and 1 <= int(answer) <= len(kinds):
            return kinds[int(answer) - 1]


def not_written_yet(mod):
    """The entries of mod.json that still stand there as `new` has written them."""
    return [key for key, value in YOURS.items() if mod.text.get(key) == value]


def files_to_change(mod):
    """What a maker looks at first in the new folder."""
    return sorted(path.relative_to(mod.folder) for path in mod.folder.rglob("*") if path.is_file() and path.name != "mod.json")
