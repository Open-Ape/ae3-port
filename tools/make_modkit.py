"""Puts the kit for makers of mods together, build/ae3-modkit, and builds the port's own mods with it, as a maker would.

    python tools/make_modkit.py --image <folder with the compiled games> --decomp <tree of ae3-decomp> --out <folder> [--mods <folder>]

build.py does that by itself, and release.py makes ae3-modkit-<version>.zip and the folder mods/ of the port in the same way. The compiled games are those of
tools/gamebuild, with facts.json.xz beside each game.elf. --mods gets the player's mods in the order below, with their code built. In the kit are:

    README.md, FORMATS.md      the guide and the exact description of the formats, from docs/mods/
    examples/                  the three small examples and the player's mods with their source, from mods/
    modkit/                    the commands of tools/modkit, with ae3_mod.h, closed.txt and what-scripts-say, a mod that `try` needs
        tools/gamebuild/       what compiles the game compiles a mod in the exact form as well
        game/                  the parts of the port that this needs
        decompilation/         header files and names from ae3-decomp
        facts/                 what is known about the functions of each version

No file of the game is in it, and nothing that says where it was made. It works from any folder, without this repository.
"""
import argparse
import json
import pathlib
import posixpath
import re
import shutil
import subprocess
import sys
import tempfile

from gamebuild import kit_facts

ROOT = pathlib.Path(__file__).resolve().parent.parent
DISCS = ("SCUS_975.01", "SCES_536.42", "SCPS_150.96")
PLAYER_MODS = (  # in the order of a fresh list
    "new-game-plus",
    "camera-stick",
    "cheats",
)
EXAMPLES = ("arrow-cursor", "higher-jumps", "more-chips")
PAGE = "https://github.com/Open-Ape/ae3-port/blob/v{version}/"
SKIPPED = ("__pycache__", "tests", "cache")
LIBRARIES = ("libstdcxx", "newlib", "gcc")  # folders of include/ with the libraries that the game was built with. A mod has none
STANDARD_CPP = re.compile(r"^\s*#\s*include\s*<(?:vector|bits/|string>|map>|list>|deque>)", re.M)
# These are written for C, and the game has the functions with the names of C. In a source of C++ the compiler would ask for others, that nobody has.
FOR_C = re.compile(r"exdb_registry\.h|libc/.*")
ONLY_ASSEMBLY = ("asm.h", "include_asm.h", "macro.inc", "labels.inc")
LINK = re.compile(r"(\[[^\]]*\]\()([^)#\s]+)(#[^)]*)?\)")
HELPER = "modkit/what-scripts-say"  # a mod with program code in the kit itself
PAGES = {"README.md": "docs/mods/README.md", "FORMATS.md": "docs/mods/FORMATS.md", "examples/README.md": "mods/README.md"}  # {in the kit: here}
PLACES = {**{here: there for there, here in PAGES.items()}, "mods/": "examples/", "tools/modkit/": "modkit/"}  # {here: in the kit}


def files(images, decomp, version):
    """{path in the kit: bytes}. images: {disc: folder with facts.json.xz}"""
    found = {}
    for folder, pattern, place in ((ROOT / "tools/modkit", "*", "modkit"), (ROOT / "tools/gamebuild", "*.py", "modkit/tools/gamebuild"),
                                   (ROOT / "game/shim", "*", "modkit/game/shim"), (ROOT / "mods", "*", "examples")):
        for path in sorted(folder.rglob(pattern)):
            inside = path.relative_to(folder)
            if place == "examples" and inside.parts[0] not in PLAYER_MODS + EXAMPLES:
                continue
            is_built = place == "examples" and inside.parts[1:2] == ("code",)
            if path.is_file() and not set(inside.parts) & set(SKIPPED) and str(inside) != "README.md" and not is_built:
                found[f"{place}/{inside.as_posix()}"] = path.read_bytes()
    found["modkit/game/fixes/names.txt"] = (ROOT / "game/fixes/names.txt").read_bytes()
    found["modkit/files-of-discs.json.xz"] = (ROOT / "game/files-of-discs.json.xz").read_bytes()
    found["modkit/version.txt"] = (version + "\n").encode()
    for name, text in headers(decomp).items():
        found[f"modkit/decompilation/include/{name}"] = text.encode("utf-8")
    for path in sorted((decomp / "config").iterdir()):
        if re.search(r"symbol_addrs\.txt$|^cpp_symbols.*\.txt$|\.map\.txt$", path.name):
            found[f"modkit/decompilation/config/{path.name}"] = path.read_bytes()
    lock = json.loads((ROOT / "decomp.lock").read_text(encoding="utf-8"))
    found["modkit/decompilation/README.txt"] = (
        f"Header files and names from ae3-decomp, {lock['repository']}/tree/{lock['commit']}\n"
        "exdb_registry.h and those in libc/ have a few lines more than there, so that C++ can use them too. Nothing else has changed.\n").encode()
    found["modkit/decompilation/LICENSE.txt"] = (decomp / "LICENSE").read_bytes()
    for disc in DISCS:
        path = images[disc] / "facts.json.xz"
        about = kit_facts.read(path)
        if (about["version"], about["commit"]) != (disc, lock["commit"]):
            sys.exit(f"{path} is about {about['version']} from the commit {about['commit']}, and decomp.lock names {lock['commit']}: "
                     "build the compiled games anew")
        found[f"modkit/facts/{disc}.json.xz"] = path.read_bytes()
    found["LICENSE.txt"] = (ROOT / "LICENSE").read_bytes()
    inside = {*found, *PAGES}
    for name in PAGES:
        found[name] = page(name, version, inside).encode("utf-8")
    with tempfile.TemporaryDirectory() as folder:
        kit = pathlib.Path(folder)
        write(kit, found)
        build(kit, kit / HELPER)
        return found | {path.relative_to(kit).as_posix(): path.read_bytes() for path in sorted((kit / HELPER / "code").rglob("*")) if path.is_file()}


def headers(decomp):
    """{path below include/: text} of the header files that a mod can use."""
    folder, found = decomp / "include", {}
    for path in sorted(folder.rglob("*")):
        name = path.relative_to(folder)
        if path.suffix not in (".h", ".inc") or name.parts[0].startswith(LIBRARIES) or name.name in ONLY_ASSEMBLY:
            continue
        found[name.as_posix()] = path.read_text(encoding="utf-8")
    # A header that wants a library which is not here, or another header that does.
    while gone := [name for name, text in found.items() if STANDARD_CPP.search(text) or any(
            other not in found and (folder / other).is_file() for other in re.findall(r'^\s*#\s*include\s*"([^"]+)"', text, re.M))]:
        for name in gone:
            del found[name]
    return {name: for_both(text) if FOR_C.fullmatch(name) else text for name, text in found.items()}


def for_both(text):
    """A header file for C so that C++ can use it too: its declarations in extern "C", and without the type that C++ has by itself."""
    text = text.replace("typedef int wchar_t;\n", "#ifndef __cplusplus\ntypedef int wchar_t;\n#endif\n")
    begin = max([re.search(r"^#define .*\n", text, re.M).end(), *(match.end() for match in re.finditer(r"^#include .*\n", text, re.M))])
    end = text.rindex("#endif")
    return f'{text[:begin]}#ifdef __cplusplus\nextern "C" {{\n#endif\n{text[begin:end]}#ifdef __cplusplus\n}}\n#endif\n{text[end:]}'


def page(name, version, inside):
    """A page of this repository for the kit: links to what is in the kit lead there, all others to the page of the release on GitHub."""
    path = ROOT / PAGES[name]

    def change(match):
        start, target, place = match[1], match[2], match[3] or ""
        if re.match(r"[a-z]+:", target):
            return match[0]
        there = (path.parent / target).resolve().relative_to(ROOT).as_posix() + ("/" if target.endswith("/") else "")
        for own, other in PLACES.items():
            if there.startswith(own):
                new = other + there.removeprefix(own)
                if new in inside or any(file.startswith(new.rstrip("/") + "/") for file in inside):
                    return f"{start}{posixpath.relpath(new, posixpath.dirname(name) or '.')}{'/' if new.endswith('/') else ''}{place})"
        return f"{start}{PAGE.format(version=version)}{there}{place})"
    return re.sub(LINK, change, path.read_text(encoding="utf-8"))


def write(folder, contents):
    """Puts the files into a folder. What an older kit has left there goes, but not what a maker has added."""
    for old in ("modkit", "examples"):
        shutil.rmtree(folder / old, ignore_errors=True)
    for name, data in contents.items():
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)


def build(kit, mod):
    """Builds the program code of a mod with the kit in the folder `kit`, as its maker would. With -B, so that Python leaves nothing in the kit."""
    done = subprocess.run([sys.executable, "-B", str(kit / "modkit"), "build", str(mod)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if done.returncode:
        sys.exit(f"{mod.name} cannot be built:\n{done.stdout.decode('utf-8', 'replace')}")


def first_list():
    """The port brings an order. Only the player can switch a mod on."""
    return {"format": 1, "mods": [{"id": name, "on": False} for name in PLAYER_MODS]}


def own_mods(kit, target):
    """The port's own mods, with their program code built by the kit in the folder `kit`. The small examples stay in the kit.
    The folder can be one that somebody plays from: other mods in it stay, and so does the list with the choices of the player."""
    target.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as folder:
        for name in PLAYER_MODS:
            ours, mod = ROOT / "mods" / name, pathlib.Path(folder, name)
            # Without what somebody has built there
            shutil.copytree(ours, mod, ignore=lambda inside, names, top=str(ours): {"code"} & set(names) if inside == top else ())
            if (mod / "source").is_dir():
                build(kit, mod)
        for name in PLAYER_MODS:  # Every one is built. Only now the old ones go
            if (target / name).exists():
                shutil.rmtree(target / name)
            pathlib.Path(folder, name).rename(target / name)
    if not (target / "list.json").exists():
        (target / "list.json").write_text(json.dumps(first_list(), indent=2) + "\n", encoding="utf-8", newline="\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--image", type=pathlib.Path, required=True,
                        help="folder with a folder for each disc, or the work folder of gamebuild with image, image-SCES_536.42 and image-SCPS_150.96")
    parser.add_argument("--decomp", type=pathlib.Path, required=True)
    parser.add_argument("--out", type=pathlib.Path, required=True)
    parser.add_argument("--mods", type=pathlib.Path, help="folder for the port's own mods. Other mods in it stay, and so does a list.json")
    options = parser.parse_args()
    images = {disc: next((folder for folder in (options.image / disc, options.image / f"image-{disc}", options.image / "image")
                          if (folder / "facts.json.xz").is_file()), None) for disc in DISCS}
    if missing := [disc for disc, folder in images.items() if folder is None]:
        sys.exit(f"No facts.json.xz for {', '.join(missing)} below {options.image}: build the compiled games with tools/gamebuild first")
    contents = files(images, options.decomp, (ROOT / "version.txt").read_text(encoding="utf-8").strip())
    write(options.out, contents)
    print(f"{len(contents)} files, {sum(map(len, contents.values())):,} bytes: {options.out}")
    if options.mods:
        own_mods(options.out.resolve(), options.mods.resolve())
        print(f"The port's own mods, {', '.join(PLAYER_MODS)}: {options.mods}")


if __name__ == "__main__":
    main()
