"""The command line of the kit: what each command takes, and in which order it does its work. The work itself is in the other files of this folder."""
import argparse

from . import building, checking, disc, looking, making, packing, port, unpacking
from .kit import RELEASES, Kit, Trouble, about_a_file, find_mod, listed, say, shown

DISCS = tuple(release.short for release in RELEASES)
OF_MOD = "a folder with a mod.json, or the name of one in mods\\ or examples\\. Without it: the folder where you are"
SCRIPTS = "what-scripts-say"  # a mod in the folder of the kit
BLANKS = "If the name of a folder or a file has a blank in it, put quotation marks around all of it."
FOR_THE_PORT = "What stands behind a lone -- goes to the port as it is, for example: -- --draw hidden --fields 3000"


def run(arguments, about):
    """Runs one command and returns the exit code. What stands behind a lone -- is for the port."""
    at = arguments.index("--") if "--" in arguments else len(arguments)
    arguments, for_the_port = arguments[:at], arguments[at + 1:]
    parser = argparse.ArgumentParser(prog="python modkit", description=about, formatter_class=argparse.RawDescriptionHelpFormatter, usage=argparse.SUPPRESS)
    commands = parser.add_subparsers(prog=parser.prog, dest="command", metavar="<command>")  # Python 3.12 would leave it empty, as usage is

    places = argparse.ArgumentParser(add_help=False)
    places.add_argument("--port", metavar="<folder>", help=f"where {port.PROGRAM} is. The kit remembers it")
    discs = argparse.ArgumentParser(add_help=False)
    discs.add_argument("--disc", metavar="<image>", action="append", default=[], help="the image of a disc of yours, once for each. The kit remembers them")

    def command(name, does, about, *parents):
        its = commands.add_parser(name, description=about, parents=parents, formatter_class=argparse.RawDescriptionHelpFormatter)
        its.set_defaults(run=does)
        return its

    new = command("new", do_new, "Makes the folder mods\\<id> with a mod that runs already, to begin with.")
    new.add_argument("id", metavar="<id>", help="small letters, digits and -, as in my-mod")
    new.add_argument("--kind", type=str.lower, choices=making.KINDS, help="what it shall change. Without it the kit asks")
    find = command("find", do_find, "Looks for functions, variables, files, texts and numbers of the game.\n\n"
                   "    python modkit find EntityTable_update\n    python modkit find seaside_a\n    python modkit find 0051E198\n"
                   "    python modkit find 131.868", discs)
    find.add_argument("words", nargs="*", metavar="<word>", help="a part of a name, or several of them, an address or a decimal number")
    find.add_argument("--calls", metavar="<field>", nargs="?", const=looking.LAST_MARK, help="after a start with try --calls: the functions that ran "
                      "for the first time since you pressed F9, or since this field of the log")
    find.add_argument("--all", action="store_true", help="all that there is, however much it is")
    build = command("build", do_build, "Makes the program code of a mod: source\\*.c and *.cpp become code\\*.o. It compares every function and variable "
                    "of the game\nthat they use with all three versions of the game. Needs clang.")
    build.add_argument("mod", nargs="?", metavar="<mod>", help=OF_MOD)
    check = command("check", do_check, "Asks the port whether a mod fits, for each disc that the kit knows. No game starts.", places, discs)
    check.add_argument("mod", nargs="?", metavar="<mod>", help=OF_MOD)
    try_ = command("try", do_try, "Builds and checks a mod, then starts the game and allows the mod's code to run. Only try code you trust. "
                   f"The kit uses separate settings and saves in its try folder. {FOR_THE_PORT}", places, discs)
    try_.add_argument("words", nargs="*", metavar="<mod> [us|eu|jp]", help=f"{OF_MOD}. And the version of the game")
    try_.add_argument("--set", metavar="<key>=<value>", action="append", default=[], help="a setting of the mod for this start, once for each")
    try_.add_argument("--calls", action="store_true", help="notes when each function of the game runs for the first time. Press F9 before something happens, "
                      "and find --calls names those behind it")
    textures = command("textures", do_textures, f"Starts the game and writes every texture that it shows into the folder textures\\ of the kit, "
                       f"each with the name that a mod\nhas to give to its picture. {FOR_THE_PORT}", places, discs)
    textures.add_argument("version", nargs="?", type=str.lower, choices=DISCS, metavar="us|eu|jp", help="the version of the game")
    unpack = command("unpack", do_unpack, "Writes the files of your disc into the folder unpacked\\ of the kit, with the packed ones open. "
                     "They are for looking at.")
    unpack.add_argument("disc", metavar="<disc>", help="its image, or us, eu or jp if the kit knows it already")
    unpack.add_argument("--only", metavar="<part of a path>", help="only files with this in their path, as stage\\seaside_a")
    unpack.add_argument("--all", action="store_true", help="also the films, the spoken lines and the monkey book")
    zip_ = command("zip", do_zip, "Builds and checks a mod and makes <id>-<version>.zip of it for others. It takes no file of the game.", places, discs)
    zip_.add_argument("mod", nargs="?", metavar="<mod>", help=OF_MOD)

    if broken := next((word for word in arguments if '"' in word), None):  # Windows takes \" for a quotation mark that belongs to the text
        raise Trouble(f"There is a quotation mark inside of this: {broken}\n"
                      "Mostly a folder ends with \\ in front of the second quotation mark then. Leave that \\ out.")
    options, unknown = parser.parse_known_args(arguments)
    if unknown and unknown[0].startswith("-"):
        raise Trouble(f"There is no {unknown[0]} here. python modkit {options.command or ''} --help shows what there is.".replace("  ", " ")
                      + (f" {FOR_THE_PORT}" if options.command in ("try", "textures") else ""))
    if unknown:
        raise Trouble(f"What does {unknown[0]} mean here? {BLANKS}")
    if not options.command:
        say(about)
        return 0
    if for_the_port and options.command not in ("try", "textures"):
        raise Trouble("Only try and textures start the game, so nothing can stand behind -- here.")
    options.for_the_port = for_the_port
    try:
        return options.run(Kit(), options) or 0
    except disc.Damaged as problem:
        raise Trouble(f"One of the images of your discs is damaged: {problem}.") from None
    except OSError as problem:
        raise Trouble(about_a_file(problem)) from None


# --- without the game -----------------------------------------------------------------------------------------------

def do_new(kit, options):
    mod = making.new(kit, options.id, options.kind)
    say(f"mods\\{mod.id} is there, and it runs already:")
    for path in ["mod.json", *making.files_to_change(mod)]:
        say(f"    {path}")
    say(f"\nLook into them, change something, and then:\n\n    python modkit try {mod.id}")


def do_find(kit, options):
    if options.calls:
        lines = looking.first_calls(kit, kit.top / "try" / port.CALLS, kit.top / "try" / port.LOG, options.calls, options.all)
    elif " ".join(options.words).strip(" _"):
        lines = looking.Look(kit, " ".join(options.words), port.find_discs(kit, options.disc), options.all).lines()
    else:
        raise Trouble("What shall it look for? A part of a name is enough: python modkit find jump")
    for line in lines:
        say(line)


def do_build(kit, options):
    mod = find_mod(kit, options.mod)
    if not mod.sources():
        other = next((path for path in sorted((mod.folder / "source").rglob("*")) if path.is_file()), None)
        say(f"{mod.id} has no program code (a folder source with .c or .cpp files), so there is nothing to build."
            + (f" The name of {shown(other.relative_to(mod.folder))} ends in {other.suffix or 'nothing of that'}." if other else "")
            + (" The Explorer shows the whole names when File name extensions is switched on there, under View."
               if other and other.suffix.lower() == ".txt" else ""))
        return 0
    return 0 if built(kit, mod) else 1


def built(kit, mod):
    """Builds a mod, if it has something to build, and tells about it. False if something stops it."""
    if not mod.sources():
        return True
    findings, written = building.build(kit, mod)
    building.tell(findings)
    if mistakes := sum(finding.stops for finding in findings):
        say(f"\n{mod.id} is not built: {mistakes} mistake{'s' if mistakes > 1 else ''}.")
        return False
    say(f"{mod.id} is built for the {listed([release.word for release in mod.releases])} version{'s' if len(mod.releases) > 1 else ''}: "
        + ", ".join(shown(path.relative_to(mod.folder)) for path in written))
    return True


def do_unpack(kit, options):
    known, version = port.find_discs(kit), options.disc.lower()
    if version in DISCS and version not in known:
        raise Trouble('The kit does not know where the image of this disc is. Name it: python modkit unpack "D:\\Games\\my disc.iso"')
    image = known.get(version) or port.find_discs(kit, [options.disc])[port.look_at_disc(options.disc).short]
    unpacking.unpack(kit, image, kit.top / "unpacked", options.only, options.all)


# --- with the port --------------------------------------------------------------------------------------------------

def do_check(kit, options):
    mod = find_mod(kit, options.mod)
    where = port.find_port(kit, options.port)
    _, _, known = port.need_disc(kit, options.disc, mod.releases, "To compare the mod with the game the kit needs the image of your disc")
    return 0 if checking.check(kit, mod, where, known, mod.releases) else 1


def do_try(kit, options):
    words = list(options.words)
    version = words.pop().lower() if words and words[-1].lower() in DISCS else None
    if len(words) > 1:
        raise Trouble(f"try takes one mod and us, eu or jp: python modkit try my-mod us. {BLANKS}")
    mod = find_mod(kit, words[0] if words else None)
    where = port.find_port(kit, options.port)
    wanted = [release for release in RELEASES if release.short == version] or mod.releases
    release, disc, known = port.need_disc(kit, options.disc, wanted, "To start the game the kit needs the image of your disc")
    from_disc = mod.text.get("from_disc")
    if isinstance(from_disc, dict) and from_disc.get("needed") is True and release.short != "jp":  # without it the game would start without the mod
        known = known | port.need_disc(kit, (), [RELEASES[DISCS.index("jp")]], "The mod needs a second disc as well")[2]
    if not built(kit, mod) or not checking.check(kit, mod, where, known, [release]):
        return 1
    folder, has_scripts = kit.top / "try", any(path.lower().endswith(".luc") for path in checking.files_of(mod))
    port.choose(folder, mod, options.set, kit.folder / SCRIPTS if has_scripts else None)
    if has_scripts:
        say(f"It has a script, so {SCRIPTS} runs beside it, a mod of the kit: it writes into the log what scripts print, and their mistakes.")
    calls = ["--coverage", str(folder / port.CALLS)] if options.calls else []
    say(f"The game starts, {release.word}. What the log says about mods:")
    second = [] if "--jp-disc" in options.for_the_port else port.second_disc(mod, known)
    return 0 if port.start(where, disc, folder, ["--mod", str(mod.folder), *second, *calls, *options.for_the_port]) else 1


def do_textures(kit, options):
    where = port.find_port(kit, options.port)
    wanted = [release for release in RELEASES if release.short == options.version] or RELEASES
    release, disc, _ = port.need_disc(kit, options.disc, wanted, "To start the game the kit needs the image of your disc")
    folder = kit.top / "textures" / release.short
    folder.mkdir(parents=True, exist_ok=True)
    say(f"The game starts, {release.word}. Each texture that it shows goes into {folder}")
    is_good = port.start(where, disc, kit.top / "try", ["--mods", "off", "--textures-out", str(folder), *options.for_the_port])
    say(f"Pictures there now: {sum(1 for path in folder.rglob('*.png')):,}. {unpacking.THE_GAME}")
    return 0 if is_good else 1


def do_zip(kit, options):
    mod = find_mod(kit, options.mod)
    where = port.find_port(kit, options.port)
    _, _, known = port.need_disc(kit, options.disc, mod.releases, "To compare the mod with the game the kit needs the image of your disc")
    sums = []
    if not built(kit, mod) or not checking.check(kit, mod, where, known, mod.releases, sums=sums):
        say("There is no zip as long as something is wrong.")
        return 1
    for key in making.not_written_yet(mod):
        say(f'  For you: "{key}" in mod.json still says "{mod.text[key]}"')
    path = packing.pack(kit, mod, known, sums)
    say(f"{path} is ready, {path.stat().st_size:,} bytes.")
