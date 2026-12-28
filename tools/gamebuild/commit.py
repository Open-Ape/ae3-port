"""From a commit of the decompilation to a checked image, in one go (README.md, "A new commit").

    python -m gamebuild.commit --repository <clone of the decompilation> --commit <hash> --work <folder outside of the repository>
                               --version SCES_536.42        the release of the game; the American one without this option

    export      the sources of the commit                                      <work>/decomp-<commit>/
    image       game.elf and game.json, exact arithmetic                       <work>/image/, <work>/image-<version>/ for another one
    data map    only with --objects: the commit compiled with the original compilers (tools/build.sh there), with the player's executable
                in its baserom/. Makes the file game/data-map*.json.gz of this version again and the image a second time. Without it the
                present map is used, and the build says what in it does not fit any more.
    checks      only with --program <SCUS_975.01, or that of the other version>: what every function reads, returns and writes, what it passes to functions behind
                pointers, the calls, their order and the float constants, against the original's machine code

Each step writes <work>/<step>.log. The command ends with 1 if a step finds something that has to be looked at, and says what. The image is
there all the same. What no tool can see shows when the game runs: see "Is it right?" in README.md.
"""
import argparse
import io
import json
import pathlib
import subprocess
import sys
import tarfile

from . import data_map, toolchain, versions

TOOLS = pathlib.Path(__file__).resolve().parents[1]


def export(repository, commit, folder):
    """Writes the files of a commit to a folder, with the line ends that they have in the repository. A finished export is used again."""
    if (folder / "COMMIT").exists():
        return (folder / "COMMIT").read_text(encoding="utf-8").strip()
    git = ["git", "-C", str(repository), "-c", "core.autocrlf=false"]
    full = subprocess.run([*git, "rev-parse", commit + "^{commit}"], check=True, capture_output=True, text=True).stdout.strip()
    archive = subprocess.run([*git, "archive", "--format=tar", full], check=True, capture_output=True, creationflags=toolchain.LOW_PRIORITY).stdout
    with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
        tar.extractall(folder, filter="data")
    (folder / "COMMIT").write_text(full + "\n", encoding="utf-8")  # last: an export without it is not finished
    return full


class Steps:
    """Runs the steps as programs of their own, with a log for each, and remembers what they found."""

    def __init__(self, work, ending):
        self.work, self.ending, self.found = work, ending, []

    def run(self, step, module, *arguments):
        """True if the step has nothing to say."""
        log = f"{step.replace(' ', '-')}{self.ending}.log"
        print(f"{step} ...", flush=True)
        done = subprocess.run([sys.executable, "-m", f"gamebuild.{module}" if module else "gamebuild", *map(str, arguments)], cwd=TOOLS,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, creationflags=toolchain.LOW_PRIORITY)
        text = done.stdout.decode("utf-8", "replace")
        (self.work / log).write_text(text, encoding="utf-8", newline="\n")
        print("".join(f"    {line}\n" for line in text.splitlines()[-3:]), end="", flush=True)
        if done.returncode:
            self.found.append(f"{step}: see {log}")
        return done.returncode == 0


def main():
    parser = argparse.ArgumentParser(prog="gamebuild.commit", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--repository", required=True, type=pathlib.Path)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--work", required=True, type=pathlib.Path)
    parser.add_argument("--version", choices=versions.NAMES, default=versions.BASE)
    parser.add_argument("--cache", type=pathlib.Path, help="<work>/cache by default")
    parser.add_argument("--objects", type=pathlib.Path)
    parser.add_argument("--program", type=pathlib.Path)
    parser.add_argument("--jobs", type=int, default=12)
    parser.add_argument("--arith", choices=("exact", "fast"), default="exact")
    parser.add_argument("--link", choices=("board", "game"), default="board")
    o = parser.parse_args()
    o.work.mkdir(parents=True, exist_ok=True)
    ending = "" if o.version == versions.BASE else f"-{o.version}"
    tree, image = o.work / f"decomp-{o.commit[:8]}", o.work / f"image{ending}"
    full = export(o.repository, o.commit, tree)
    print(f"commit {full}, {o.version}")
    steps = Steps(o.work, ending)
    build = ("--decomp", tree, "--out", image, "--cache", o.cache or o.work / "cache", "--jobs", o.jobs, "--arith", o.arith, "--link", o.link,
             "--version", o.version)
    if o.objects:  # the first image only has to say what is in the sources: it knows no map
        steps.run("image without a map", "", *build, "--data-map", "none")
        steps.found.clear()
        steps.run("data map", "data_map", image, o.objects)
    elif data_map.DataMap(data_map.file_of(o.version)).commit != full:
        print(f"game/{data_map.file_of(o.version).name} is from another commit; --objects makes it again")
    steps.run("image", "", *build)
    if o.program:
        steps.run("interfaces", "check_interfaces", "--program", o.program, "--image", image, "--ir", o.cache or o.work / "cache")
        steps.run("pointers", "check_pointers", "--program", o.program, "--decomp", tree, "--image", image, "--cache", o.cache or o.work / "cache",
                  "--jobs", o.jobs)
        steps.run("code", "check_code", image, o.program)
    totals = json.loads((image / "game.json").read_text(encoding="utf-8"))["totals"]
    print(f"{image / 'game.elf'}: {totals['functions']} functions, {totals['missing pieces']} missing pieces")
    print("\n".join(["to look at:", *("    " + line for line in steps.found)]) if steps.found else "nothing to look at")
    sys.exit(1 if steps.found else 0)


if __name__ == "__main__":
    main()
