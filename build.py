"""build.py: from a clone of this repository to a finished port in build/ae3-port/, on Windows, and to the kit for makers of mods in build/ae3-modkit/.

    python build.py                          the program and the compiled game, for the discs of all three regions, the kit and the port's own mods
    python build.py --only program           one of the two: program, game
    python build.py --disc SCUS_975.01       the game for one disc only: SCUS_975.01 (American), SCES_536.42 (European), SCPS_150.96 (Japanese)
    python build.py --test                   runs the tests of the program, of the game build and of the kit as well
    python build.py --jobs 8                 compilers at the same time; as many as the PC has processors by default
    python build.py --decomp <clone>         a clone of ae3-decomp that is there already

docs/BUILDING.md says what has to be installed, and shows the single steps for those who want to go them by hand.
No file of the game is needed. To play you need the image of your own disc.
"""
import argparse
import json
import os
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent
BUILD = ROOT / "build"
sys.path.insert(0, str(ROOT / "tools"))
import for_wine  # noqa: E402

DISCS = ("SCUS_975.01", "SCES_536.42", "SCPS_150.96")  # the names of the program on them
GAME = ("game.elf", "game.json", "moments.o")  # what the program needs of each compiled game
FACTS = "facts.json.xz"  # what the kit needs of it, and tools/release.py
CLANG = "23.1.5"  # the version of the downloads and of the checks on GitHub; another one gives the game image other bytes


def stop(text):
    sys.exit("build.py: " + text)


def run(step, arguments, **more):
    print(f"\n== {step}\n   {' '.join(map(str, arguments))}", flush=True)
    if subprocess.run(list(map(str, arguments)), **more).returncode:
        stop(f"{step} has failed, see above")


def llvm():
    """The folder with clang and ld.lld."""
    named = os.environ.get("GAMEBUILD_LLVM")
    folders = [named] if named else [r"C:\Program Files\LLVM\bin", *os.environ["PATH"].split(os.pathsep)]
    for folder in map(pathlib.Path, folders):
        if (folder / "clang.exe").exists() and (folder / "ld.lld.exe").exists():
            version = subprocess.run([folder / "clang.exe", "--version"], capture_output=True, text=True).stdout.split("\n")[0]
            if CLANG not in version:
                print(f"note: {version.strip()}. The port is built with {CLANG}. Another version works if it is 22 or newer, "
                      "but the game image gets other bytes than the one in the downloads.")
            return folder
    stop(f"clang is not here. Install LLVM: winget install LLVM.LLVM --version {CLANG}")


def visual_studio():
    """The environment of a "Developer PowerShell for VS": libraries, Windows SDK, CMake, Ninja."""
    finder = pathlib.Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Microsoft Visual Studio/Installer/vswhere.exe"
    found = subprocess.run([finder, "-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                            "-property", "installationPath"], capture_output=True, text=True).stdout.strip() if finder.exists() else ""
    if not found:
        stop("Visual Studio with C++ is not here, see docs/BUILDING.md")
    command = f'"{found}\\Common7\\Tools\\VsDevCmd.bat" -arch=x64 -no_logo >nul && set'
    text = subprocess.run(f'cmd /s /c "{command}"', capture_output=True, text=True, errors="replace").stdout
    return dict(line.split("=", 1) for line in text.splitlines() if "=" in line[1:])


def program(options):
    environment = visual_studio()
    path = next(name for name in environment if name.upper() == "PATH")
    environment[path] = str(llvm()) + os.pathsep + environment[path]
    for tool in ("cmake", "ninja"):
        if not shutil.which(tool, path=environment[path]):
            stop(f"{tool} is not here. Add \"C++ CMake tools for Windows\" in the Visual Studio Installer")
    cmake, folder = shutil.which("cmake", path=environment[path]), BUILD / "runtime"
    run("the program: preparing", [cmake, "-S", ROOT / "runtime", "-B", folder, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
                                   "-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++"], env=environment)
    run("the program: compiling", [cmake, "--build", folder, "--parallel", options.jobs], env=environment)
    if options.test:
        run("the program: tests", [pathlib.Path(cmake).with_name("ctest.exe"), "--test-dir", folder, "--output-on-failure"], env=environment)
    return folder / "ae3-port.exe"


def game(options):
    environment = {**os.environ, "GAMEBUILD_LLVM": str(llvm())}
    lock = json.loads((ROOT / "decomp.lock").read_text(encoding="utf-8"))
    clone = options.decomp or BUILD / "ae3-decomp"
    if not clone.exists():
        run("the game: its sources", ["git", "clone", lock["repository"], clone])
    elif subprocess.run(["git", "-C", clone, "cat-file", "-e", lock["commit"] + "^{commit}"], capture_output=True).returncode:
        run("the game: newer sources", ["git", "-C", clone, "fetch", "origin"])
    if options.test:
        run("the game: tests of the build", [sys.executable, "-m", "unittest", "discover", "-s", "gamebuild/tests", "-t", "."],
            cwd=ROOT / "tools", env=environment)
    for disc in options.disc or DISCS:  # most sources are the same for all of them, so the first one takes the longest
        run(f"the game: compiling its 21,000 sources for {disc}", [sys.executable, "-m", "gamebuild.commit", "--repository", clone, "--commit", lock["commit"],
                                                                 "--version", disc, "--work", BUILD / "game", "--jobs", options.jobs],
            cwd=ROOT / "tools", env=environment)
        yield disc, BUILD / "game" / ("image" if disc == DISCS[0] else f"image-{disc}")


def mods(options, images, finished):
    """The kit, and the port's own mods built with it. It compares a mod with all three versions of the game, so it needs all of them."""
    if missing := [disc for disc in DISCS if not (images / disc / FACTS).is_file()]:
        print(f"\nnote: the kit for makers of mods and the port's own mods are not made: they need the game for {', '.join(missing)} too")
        return
    commit = json.loads((ROOT / "decomp.lock").read_text(encoding="utf-8"))["commit"]
    environment = {**os.environ, "GAMEBUILD_LLVM": str(llvm())}
    run("the kit for makers of mods, and the port's own mods", [sys.executable, ROOT / "tools/make_modkit.py", "--image", images, "--decomp", BUILD / "game" / f"decomp-{commit[:8]}",
                                                                "--out", BUILD / "ae3-modkit", "--mods", finished / "mods"], env=environment)
    if options.test:
        run("the kit: tests", [sys.executable, "-m", "unittest", "discover", "-s", "modkit/tests", "-t", "."], cwd=ROOT / "tools", env=environment)


def main():
    sys.stdout.reconfigure(errors="backslashreplace")  # the folder can have letters that a log file does not know
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--only", choices=("program", "game"))
    parser.add_argument("--disc", action="append", choices=DISCS)
    parser.add_argument("--test", action="store_true")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    parser.add_argument("--decomp", type=lambda text: pathlib.Path(text).resolve())
    options = parser.parse_args()
    if sys.platform != "win32":
        stop("the program is for Windows. The other parts build on Linux too, see docs/BUILDING.md")
    if sys.version_info < (3, 12):
        stop("needs Python 3.12 or newer")
    finished = BUILD / "ae3-port"
    (finished / "image").mkdir(parents=True, exist_ok=True)
    if options.only != "game":
        made = program(options)
        shutil.copy2(made, finished)
        (finished / for_wine.NAME).write_bytes(for_wine.for_wine(made.read_bytes()))  # the second file, for Proton on Linux
    if options.only != "program":
        for disc, image in game(options):
            (finished / "image" / disc).mkdir(exist_ok=True)
            for name in (*GAME, FACTS):
                shutil.copy2(image / name, finished / "image" / disc)
        mods(options, finished / "image", finished)
    print(f"\nFinished: {finished}\nStart ae3-port.exe there. The first time it asks for the image of your disc.")


if __name__ == "__main__":
    main()
