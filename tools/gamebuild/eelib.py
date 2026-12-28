"""Builds the PS2 instructions of game/ee/ for the image.

The asm statements that the sources use are written to <out>/ee/signatures.json, game/ee/asm2cpp.py turns them into C++,
and this is compiled together with the C++ files of the folder, game/fixes/ee_names.cpp, the movie library's assembly functions
(game/fixes/movies.cpp) and the programs of VU0 (game/vu/). What
asm2cpp.py cannot translate stays a missing piece; its report says why (reasons()). Without the folder all of them are missing
pieces.
"""
import hashlib
import json
import pathlib
import sys

from . import link, toolchain

FOLDER = pathlib.Path(__file__).resolve().parents[2] / "game" / "ee"
NAMES = FOLDER.parent / "fixes" / "ee_names.cpp"
VECTOR = FOLDER.parent / "vu"
PROGRAMS = [VECTOR / "vu0.cpp", FOLDER.parent / "fixes" / "vu0_program.cpp"]
MOVIES = FOLDER.parent / "fixes" / "movies.cpp"
HEADERS = FOLDER.parent / "shim" / "freestanding"
FLAGS = ["--target=x86_64-pc-linux-gnux32", "-msse4.1", "-O2", "-ffreestanding", "-fno-strict-aliasing", "-fwrapv",
         "-ffp-contract=off", "-mno-red-zone", "-fno-stack-protector", "-fno-pic", "-fno-asynchronous-unwind-tables", "-w", "-c"]
CPP = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics"]


def build(out, statements, exact, version):
    """statements: the descriptions from passes.asm_statements. Returns (objects, messages)."""
    if not (FOLDER / "asm2cpp.py").exists():
        return [], ["game/ee/ is not there: PS2 instructions are missing pieces"]
    folder = out / "ee"
    folder.mkdir(parents=True, exist_ok=True)
    signatures = json.dumps([statements[key] for key in sorted(statements)], indent=1) + "\n"
    # Everything that goes in: if it is the same as last time, so are the results.
    total = hashlib.sha256(repr((signatures, exact, FLAGS, CPP, toolchain.version(), version.name, version.table())).encode("utf-8"))
    for path in [pathlib.Path(__file__), NAMES, MOVIES, *PROGRAMS, *sorted(VECTOR.glob("*.h")),
                 *sorted(p for f in (FOLDER, HEADERS) for p in f.rglob("*") if p.is_file())]:
        if path.suffix != ".pyc":
            total.update(path.name.encode("utf-8") + path.read_bytes())
    done = folder / "done.json"
    if done.exists():
        last = json.loads(done.read_text(encoding="utf-8"))
        if last["key"] == total.hexdigest() and all(pathlib.Path(o).exists() for o in last["objects"]):
            return last["objects"], last["notes"]
    objects, notes = make(folder, signatures, exact, version)
    done.write_text(json.dumps({"key": total.hexdigest(), "objects": objects, "notes": notes}), encoding="utf-8")
    return objects, notes


def make(folder, signatures, exact, version):
    """Translates and compiles. Returns (objects, messages)."""
    (folder / "signatures.json").write_text(signatures, encoding="utf-8", newline="\n")
    translated = folder / "asm.cpp"
    code, text, messages = toolchain.run([sys.executable, str(FOLDER / "asm2cpp.py"), str(folder / "signatures.json"),
                                          "-o", str(translated), "-r", str(folder / "asm.json"), "--gp", f"0x{version.global_pointer:08X}"])
    if code:
        return [], [f"asm2cpp.py stopped with code {code}: {(messages or text).strip()[-300:]}"]
    objects, notes = [], [" ".join(line.split()) for line in text.splitlines()]
    files = [translated, *(link.helper(folder.parent, path, version) for path in (NAMES, MOVIES)), *PROGRAMS, *sorted(FOLDER.glob("*.cpp"))]
    for path in files:
        target = folder / (path.stem + ".o")
        language = CPP if path.suffix == ".cpp" else []
        code, _, messages = toolchain.run([toolchain.program("clang"), *FLAGS, *language, *(["-DEE_EXACT=1"] if exact else []),
                                           f"-I{FOLDER}", f"-I{VECTOR}", f"-I{HEADERS}", str(path), "-o", str(target)])
        if code:
            notes.append(f"{path.name} does not compile: {messages.strip()[:300]}")
        else:
            objects.append(str(target))
    return objects, notes


def reasons(out):
    """{key of an asm statement: why asm2cpp.py could not translate it}"""
    path = out / "ee" / "asm.json"
    if not path.exists() or not (FOLDER / "asm2cpp.py").exists():
        return {}
    return {row["id"]: row["why"] for row in json.loads(path.read_text(encoding="utf-8"))["not_possible"]}
