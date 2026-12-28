"""The kit for makers of mods for ae3-port. README.md beside it is the guide.

    python modkit new <id>              a folder with a mod that runs: a picture, a file, a number or program code
    python modkit find <word>           functions, variables and files of the game with this word in their name
    python modkit build <mod>           source\\*.c and *.cpp become code\\*.o, compared with all three versions of the game
    python modkit check <mod>           everything that can be known about a mod without starting the game
    python modkit try <mod> [us|eu|jp]  builds, checks, and starts the game with only this mod
    python modkit textures [us|eu|jp]   starts the game and writes down every texture that it shows
    python modkit unpack <disc>         the files of your own disc as folders
    python modkit zip <mod>             checks it and packs it for others

<mod> is a folder with a mod.json, or the name of one in mods\\. "python modkit <command> --help" says more about each.
"""
import pathlib
import sys
import traceback

if sys.version_info < (3, 12):  # before anything that an older one cannot read
    sys.exit("The kit needs Python 3.12 or newer.")

HERE = pathlib.Path(__file__).resolve().parent
sys.dont_write_bytecode = True
sys.path[:0] = [str(HERE.parent), str(HERE / "tools")]  # the kit itself, and tools/gamebuild. In the repository both lie in tools/

from modkit import commands  # noqa: E402, it needs the lines above
from modkit.kit import Trouble  # noqa: E402

if __name__ == "__main__":
    for stream in (sys.stdout, sys.stderr):  # a folder can have letters that the console, or a file in its place, does not know
        stream.reconfigure(errors="backslashreplace")
    try:
        sys.exit(commands.run(sys.argv[1:], __doc__))
    except Trouble as trouble:
        sys.exit(str(trouble))
    except KeyboardInterrupt:
        sys.exit("Stopped.")
    except Exception:  # nobody has thought of this. The lines are for a public page, so the name of the maker's own folder does not stand in them
        sys.exit(traceback.format_exc().replace(str(pathlib.Path.home()), "~") + "\nThis is a mistake in the kit and not in your mod. "
                 "Please tell us, with all of these lines: https://github.com/Open-Ape/ae3-port/issues")
