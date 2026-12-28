"""Command line: python -m gamebuild --decomp <tree> --out <folder> [--arith fast|exact] [--link game|board] [--only X]"""
import argparse
import json
import pathlib
import sys

from . import build, versions

LOCK = pathlib.Path(__file__).resolve().parents[2] / "decomp.lock"


def main():
    parser = argparse.ArgumentParser(prog="gamebuild", description="Builds game.elf and game.json from the decompilation.")
    parser.add_argument("--decomp", required=True, help="exported tree of the commit in decomp.lock, or of the one that its file COMMIT names")
    parser.add_argument("--out", required=True, help="folder for the results and the cache, outside of the repository")
    parser.add_argument("--version", choices=versions.NAMES, default=versions.BASE, help="the release of the game, by the name of its program")
    parser.add_argument("--arith", choices=("fast", "exact"), default="fast", help="float arithmetic: of the PC, or of the PS2")
    parser.add_argument("--link", choices=("game", "board"), default="game",
                        help="calls go directly to the functions (game) or over the jumps at the PS2 addresses (board)")
    parser.add_argument("--unset", choices=("zero", "mark"), default="zero",
                        help="what variables hold that no source sets: 0, or a mark that the test board recognises")
    parser.add_argument("--only", help="only sources whose name contains this text, or one function by PS2 address")
    parser.add_argument("--cache", help="folder for intermediate results, <out>/cache by default; builds may share one")
    parser.add_argument("--data-map", help="where the game's data lies, by default the file in game/ for this version")
    parser.add_argument("--jobs", type=int, default=12, help="compilers at the same time")
    parser.add_argument("--keep", action="store_true", help="keep the IR after the passes next to each object")
    options = parser.parse_args()
    own = pathlib.Path(options.decomp) / "COMMIT"  # written by commit.py
    options.commit = own.read_text(encoding="utf-8").strip() if own.exists() else json.loads(LOCK.read_text(encoding="utf-8"))["commit"]
    sys.exit(0 if build.Build(options).run() else 1)


if __name__ == "__main__":
    main()
