"""The command check: everything that can be known about a mod without starting the game.

What fits and what does not, the port alone decides: it is asked with each disc that the maker has (docs/mods/FORMATS.md, section 11). The kit adds
what helps a maker to go on: which function has a number in a calculation, which files are new in the game, and whether a new one looks like a wrong name.
"""
import codecs
import difflib
import re

from . import port as ports
from .kit import ENCODING, RELEASES, listed, say, shown

# {folder of a mod: the languages for which its files count}
LANGUAGES = {"files": tuple(language for release in RELEASES for language in release.languages),
             **{f"files.{release.short}": release.languages for release in RELEASES},
             **{f"files.{language}": (language,) for release in RELEASES for language in release.languages}}
IN_A_CALCULATION = re.compile(r"the number at ([0-9A-Fa-f]{8}) is part of a calculation")
SCRIPT = re.compile(r"(.+?)\.lu[ac](\.txt)?", re.IGNORECASE)  # how people call one. The game wants .luc, with small letters (func_0025182C)
USES_THE_ONE_BEFORE = re.compile(rb"=\s*setupArea\b")  # as the example of the kit does: local before = setupArea
MARKS = codecs.BOM_UTF8, codecs.BOM_UTF16_LE, codecs.BOM_UTF16_BE  # what some editors put in front of a text
MOST = 10  # new files that are named one by one


def check(kit, mod, port, discs, releases, *, sums=None):
    """Prints what there is to say about the mod with these versions of the game. discs: {short name: image}.
    Does it fit all of them, as far as there is a disc?"""
    is_half = "from_disc" in mod.text and "jp" not in discs and any(release.short in discs for release in releases)
    say(f"{mod.id} {mod.version}".strip())
    answers, remarks, is_wrong = {}, {}, False
    for release in releases:
        if release.short in discs:
            entry, its_remarks = ports.check(port, discs[release.short], mod, kit.version, ports.second_disc(mod, discs), expected=release)
            sentences = [explained(kit, sentence) for sentence in entry["says"]]
            is_out = entry["state"] == "left out"
            is_wrong |= is_out and not (is_half and entry.get("why") == "other_disc")  # without that disc nobody can say whether it is right
            answers.setdefault((is_out, *sentences), []).append(release)
            remarks.update(dict.fromkeys(its_remarks))
            if sums is not None:  # zip must send the same mod that the port compared with each disc
                sums.append(entry.get("sum"))
    for (is_out, *sentences), those in answers.items():
        words = "On all three discs" if len(those) == 3 else f"On the {listed([release.word for release in those])} disc{'s' if len(those) > 1 else ''}"
        reason, *more = sentences if is_out else ["", *sentences]
        say(f"  {words} it {'does not run: ' + reason if is_out else 'fits.'}")
        for sentence in more:
            say("    " + sentence)
    if others := [f"the {release.word}" for release in releases if release.short not in discs]:
        say(f"  Not compared with {listed(others)} version: the kit does not know an image of {'this disc' if len(others) == 1 else 'these discs'} (--disc).")
    if is_half:
        say("  Not looked at what it takes from the Japanese disc: the kit does not know an image of this disc (--disc).")
    for remark in [*remarks, *remarks_about_letters(mod), *remarks_about_files(kit, mod), *old_objects(mod)]:
        say("  For you: " + remark)
    return not is_wrong


def explained(kit, sentence):
    """A sentence of the port, with the name of the function that a maker needs next."""
    if match := IN_A_CALCULATION.search(sentence):
        return f"{sentence} python modkit find {match[1]} names the function."
    return sentence


def remarks_about_letters(mod):
    """Texts that are saved in a way that their reader does not know. The port and the game then only say that something is wrong at the very beginning."""
    if (values := mod.folder / "values.json").is_file():
        try:
            values.read_text(encoding="utf-8")
        except UnicodeDecodeError:
            yield f"values.json is not saved as UTF-8. {ENCODING}"
    for path in files_of(mod):
        if path.endswith(".luc") and (mod.folder / path).read_bytes().startswith(MARKS):
            yield f"{shown(path)} begins with a mark that the game does not understand. Save it as UTF-8, and not as UTF-8 with BOM or as UTF-16. {ENCODING}"


def old_objects(mod):
    """Is there something in source\\ that is newer than what has been built of it?"""
    objects = [path.stat().st_mtime for path in (mod.folder / "code").rglob("*.o")] if (mod.folder / "code").is_dir() else []
    sources = [path for path in (mod.folder / "source").rglob("*") if path.is_file()] if mod.sources() else []
    newer = sorted(shown(path.relative_to(mod.folder)) for path in sources if not objects or path.stat().st_mtime > min(objects))
    if newer:
        yield f"{newer[0]} is {'not built yet' if not objects else 'newer than what has been built of it'}: python modkit build {mod.id}"


# --- files ----------------------------------------------------------------------------------------------------------

def files_of(mod):
    """{path in the mod with /: (languages for which it counts, path behind the folder)} of what is in files\\ and its sisters."""
    found = {}
    for folder in sorted(mod.folder.iterdir()):
        if folder.is_dir() and (languages := LANGUAGES.get(folder.name.lower())):
            for path in sorted(folder.rglob("*")):
                if path.is_file():
                    found[path.relative_to(mod.folder).as_posix()] = languages, path.relative_to(folder).as_posix()
    return found


def on_the_discs(kit, path):
    """The languages whose folder has this file, in small letters and with or without .sz: {language}"""
    names = small_names(kit)
    return {language for name in (path.lower(), path.lower() + ".sz") if name in names for places in kit.files[names[name]] for language in places.split()}


def small_names(kit):
    if not hasattr(kit, "small_names"):
        kit.small_names = {name.lower(): name for name in kit.files}
    return kit.small_names


def remarks_about_files(kit, mod):
    """Which files are new in the game, and what the maker may have meant."""
    new, hints, missing = [], [], {}
    for path, (languages, name) in files_of(mod).items():
        there = on_the_discs(kit, name)
        if not there:
            new.append(path)
            if hint := meant_instead(kit, path, name):
                hints.append(hint)
            if (last := script_behind(kit, name)) and b"setupArea" in (mod.folder / path).read_bytes():
                hints.append(f"The game never calls the setupArea in {shown(path)}. It reads the scripts of a place in the order of their names, "
                             f"capitals first, so {last} comes after yours and has one of its own. "
                             f"Give yours a name that comes behind, such as z-{name.rpartition('/')[2].lower()}")
        elif there & set(languages) and name.lower().startswith("stage/") and name.lower().endswith(".luc"):
            script = (mod.folder / path).read_bytes()
            if (is_around := USES_THE_ONE_BEFORE.search(script)) or b"setupArea" not in script:
                hints.append(f"{shown(path)} takes the place of the script that sets up {name.split('/')[1]}, and cannot do that by itself: it "
                             f"{'calls the setupArea of a script before it' if is_around else 'has no setupArea'}. "
                             "Give yours a name of its own, and the game reads both")
        for release in mod.releases if there else ():  # what one version has and another one has not
            if (its := set(languages) & set(release.languages)) and not its & there:
                missing.setdefault(release, []).append(path)
    if new:
        one, them = len(new) == 1, "it" if len(new) == 1 else "them"
        yield f"{some(new)} {'is' if one else 'are'} new: no disc has a file with {'this name' if one else 'one of these names'}. " \
              f"The game only finds {them} if something names {them}, or if it reads the whole folder, as it does with the scripts of a stage."
    yield from hints[:MOST]
    for release, paths in missing.items():
        yield f"The {release.word} disc does not have {some(paths)}. There {'it is a new file' if len(paths) == 1 else 'they are new files'}."


def meant_instead(kit, path, name):
    """What is probably wrong with the path of a new file. None: nothing that anybody could see."""
    folder, _, file = name.rpartition("/")
    files = path.removesuffix(name)  # files/ or one of its sisters
    script = SCRIPT.fullmatch(file)
    right = script[1] + ".luc" if script else file
    if meant := like(kit, name):
        return f"{shown(path)} is a new file, and the discs have one that is called nearly like that: {shown(meant)}"
    if meant := like_folder(kit, folder):
        return f"No disc has a folder {shown(folder)}, but there is {shown(meant)}. Did you mean {shown(f'{files}{meant}/{right}')}?"
    if script and folder.lower() in ("", "stage"):
        return f"The game looks for the scripts of a place in the folder of this place. For the first stage that is {shown(f'{files}stage/seaside_a/{right}')}"
    if script and folder.lower().startswith("stage/") and file != right:
        return f"The game does nothing with {shown(path)}, because the names of its scripts end in .luc, with small letters. Call yours {right}" + (
            ". The Explorer does not show the end of such a name before you switch on File name extensions there, under View" if script[2] else "")
    return None


def script_behind(kit, name):
    """The script of the disc that the game reads after this new one of the same place, if there is one."""
    folder, _, file = name.rpartition("/")
    if not name.lower().startswith("stage/") or not file.lower().endswith(".luc"):
        return None
    theirs = (real.rpartition("/")[2] for small, real in small_names(kit).items() if small.rpartition("/")[0] == folder.lower() and small.endswith(".luc"))
    return next((other for other in theirs if file < other), None)


def some(paths):
    """The first of them, and how many more there are."""
    return listed([shown(path) for path in paths[:MOST]] + ([f"{len(paths) - MOST} more"] if len(paths) > MOST else []))


def like_folder(kit, folder):
    """The folder of the discs that was meant, if no disc has this one: its path has too much in front, or too little, or it is nearly right."""
    folders = {small.rpartition("/")[0]: real.rpartition("/")[0] for small, real in small_names(kit).items()}
    folder = folder.lower()
    if folder in folders:
        return None
    parts = folder.split("/")
    ends = [its for its in folders if its.endswith("/" + folder)]
    found = [its for its in ("/".join(parts[n:]) for n in range(1, len(parts))) if its in folders] or ends * (len(ends) == 1)
    found = found or difflib.get_close_matches(folder, folders, 1, 0.85)
    return folders[found[0]] if found else None


def like(kit, name):
    """A file of the discs whose name is nearly this one, in the same folder or in one that is nearly the same."""
    folder, _, file = name.lower().rpartition("/")
    folders = {}
    for small, real in small_names(kit).items():
        above, _, last = small.rpartition("/")
        folders.setdefault(above, {})[last.removesuffix(".sz")] = real.removesuffix(".sz")
    if folder not in folders:
        for other in difflib.get_close_matches(folder, folders, 3, 0.85):
            if file in folders[other]:
                return folders[other][file]
        return None
    found = difflib.get_close_matches(file, folders[folder], 1, 0.85)
    return folders[folder][found[0]] if found else None
