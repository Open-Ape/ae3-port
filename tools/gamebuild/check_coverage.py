"""Which functions of the original are in the image? A check for developers, not part of the build.

usage: python -m gamebuild.check_coverage <game.json> <function_sizes.json>

function_sizes.json is written by the decompilation's tools (tools/symbols.py, function_sizes()) from the player's own
executable: {"sizes": {"<address in decimal>": <size in bytes>}}.
"""
import json
import sys


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1], encoding="utf-8") as file:
        game = json.load(file)
    with open(sys.argv[2], encoding="utf-8") as file:
        sizes = {int(address): size for address, size in json.load(file)["sizes"].items()}
    have = {int(address, 16) for address in game["functions"]}
    absent = sorted(set(sizes) - have)
    extra = sorted(have - set(sizes))
    print(f"{len(sizes)} functions in the original, {len(set(sizes) & have)} of them in the image")
    print(f"{len(absent)} not in the image: " + " ".join(f"{a:08X}" for a in absent))
    print(f"{len(extra)} in the image that the original's list does not have: " + " ".join(f"{a:08X}" for a in extra))


if __name__ == "__main__":
    main()
