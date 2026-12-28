"""From the objects to game.elf: decides what every open name means, makes the missing pieces, runs the linker.

    ps2             0: the memory of the game, at its PS2 addresses
    c_XXXXXXXX      where calls to the function with PS2 address X go: to f_XXXXXXXX (--link game), or to X itself, where
                    the loader has put a jump (--link board)
    missing code    a few instructions that hand its name to the runtime, which stops the program
    missing data    an address in a range that is never mapped, 64 KB for each name; game.json lists them
"""
import hashlib
import pathlib
import re
import struct

from . import toolchain, versions

IMAGE_BASE = 0x03000000
RUNTIME_MISSING = 0x06000000  # entry of the runtime: void missing(const char *name), does not return
MISSING_DATA = 0x0F000000
CALL_NAME = re.compile(r"^c_([0-9A-F]{8})$")
NEVER_REACHED = {"__cxa_bad_typeid", "__ee_init_dwarf_reg_size_table"}  # belong to what happens when something throws
TARGET = "--target=x86_64-pc-linux-gnux32"
HELPER_FLAGS = [TARGET, "-c", "-O2", "-ffreestanding", "-fno-builtin", "-mno-red-zone", "-fno-stack-protector", "-fno-pic",
                "-fno-asynchronous-unwind-tables", "-mgeneral-regs-only", "-Wno-unused-command-line-argument"]


def helper(out, source, version):
    """A file of game/fixes/ with the addresses of the version that is built: itself, or a copy in <out>/link/."""
    if version.is_base:
        return source
    copy = out / "link" / source.name
    copy.parent.mkdir(parents=True, exist_ok=True)
    copy.write_text(version.text_here(source.read_text(encoding="utf-8")), encoding="utf-8", newline="\n")
    return copy


def compile_helpers(out, sources):
    """The functions that the compiler itself calls (game/fixes/support.c), and PC versions of the original's assembly
    (game/fixes/assembly.s). Returns the objects."""
    (out / "link").mkdir(parents=True, exist_ok=True)
    targets = []
    for source in sources:
        target = out / "link" / (source.stem + ".o")
        code, _, messages = toolchain.run([toolchain.program("clang"), *HELPER_FLAGS, str(source), "-o", str(target)])
        if code:
            raise SystemExit(f"game/fixes/{source.name} does not compile:\n" + messages[:2000])
        targets.append(target)
    return targets


DESCRIPTION = re.compile(r"^(?:#|//)@ ([0-9A-F]{8}) (\w+); ([^;]*); ?([^;]*);(.*)$", re.M)


def pc_versions(source, version=versions.Version()):
    """How the functions of a file in game/fixes/ are called that take the place of assembly, as they say it themselves: {address:
    entry of game.json}."""
    return {int(address, 16): {"name": name, "type": kind, "in": places.split(), "out": result.strip(),
                               "source": "game/fixes/" + source.name}
            for address, name, kind, places, result in DESCRIPTION.findall(version.text_here(source.read_text(encoding="utf-8")))}


def missing_code(names):
    """Assembly for the missing pieces of code. Each has its real name, so callers need no change."""
    lines, texts = [".text"], [".section .rodata"]
    for i, name in enumerate(names):
        lines += [".p2align 4", f'.globl "{name}"', f'.type "{name}", @function', f'"{name}":',
                  f"movl $gb_name_{i}, %edi", "jmp runtime_missing", f'.size "{name}", . - "{name}"']
        texts += [f"gb_name_{i}:", f'.asciz "{name}"']
    return "\n".join(lines + texts + ['.section .note.GNU-stack,"",@progbits', ""])


def link(build, objects, extra, needed, offered):
    """Links the image from the objects of the modules (named after their content) and the extra ones. needed and offered are
    the names of all of them together. Returns (names of missing functions, {name of missing data: address})."""
    data_names = {name for r in build.modules.values() for name in r["facts"]["uses_data"]}
    # Functions that exist, but only as assembly of the original or in a source that does not compile: their addresses
    # stand in the game's data, so each gets its piece of code, called or not.
    code = {f"f_{address:08X}" for address in build.known_functions() if f"f_{address:08X}" not in offered}
    data = set()
    script = ["ps2 = 0;", f"runtime_missing = 0x{RUNTIME_MISSING:08X};"]
    for name in sorted(needed - offered - {"ps2", "runtime_missing"}):
        match = CALL_NAME.match(name)
        if match and build.options.link == "board":
            script.append(f"{name} = 0x{match[1]};")
        elif match:
            script.append(f"{name} = f_{match[1]};")
            if f"f_{match[1]}" not in offered:
                code.add(f"f_{match[1]}")
        else:
            (data if name in data_names else code).add(name)
    code = sorted(code)
    # A name that one source defines and another one only uses: the data map has told where the first one's lies.
    placed = {name: address for r in build.objects.values() for name, address in r["placed"].items()}
    script += [f'"{name}" = 0x{placed[name]:08X};' for name in sorted(data) if name in placed]
    data = {name: MISSING_DATA + i * 0x10000 for i, name in enumerate(sorted(data - placed.keys()))}
    script += [f'"{name}" = 0x{address:08X};' for name, address in data.items()]
    folder = build.out / "link"
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "missing.s").write_text(missing_code(code), encoding="utf-8", newline="\n")
    status, _, messages = toolchain.run([toolchain.program("clang"), TARGET, "-c", str(folder / "missing.s"), "-o",
                                         str(folder / "missing.o")])
    if status:
        raise SystemExit("the missing pieces do not assemble:\n" + messages[:2000])
    (folder / "names.ld").write_text("\n".join(script) + "\n", encoding="utf-8", newline="\n")
    (folder / "objects.rsp").write_text("\n".join(f'"{pathlib.Path(o).as_posix()}"' for o in [*objects, *extra]) + "\n",
                                        encoding="utf-8", newline="\n")
    # The same objects, names and pieces give the same image: nothing to do.
    total = hashlib.sha256(repr((toolchain.version(), IMAGE_BASE)).encode("utf-8"))
    for path in [folder / "missing.o", folder / "names.ld", folder / "objects.rsp", *extra]:
        total.update(pathlib.Path(path).read_bytes())
    key, image = folder / "key.txt", build.out / "game.elf"
    if key.exists() and image.exists() and key.read_text(encoding="utf-8") == total.hexdigest():
        return code, data
    key.unlink(missing_ok=True)
    status, _, messages = toolchain.run([
        toolchain.program("ld.lld"), "-m", "elf32_x86_64", "--threads=8", f"--image-base=0x{IMAGE_BASE:08X}", "-e", "0",
        "--no-gc-sections", "--build-id=none", "-z", "noexecstack", "-o", str(image),
        str(folder / "names.ld"), str(folder / "missing.o"), "@" + str(folder / "objects.rsp")])
    if status:
        raise SystemExit("the image does not link:\n" + messages[:4000])
    key.write_text(total.hexdigest(), encoding="utf-8")
    return code, data


def loaded(image):
    """A hash of what the loader puts into memory of these bytes of an image: code and data, without the table of names. A commit of the decompilation
    that only gives other names to functions, files and variables gives the same number, and then nothing has to be tested again."""
    data, total = bytearray(image), hashlib.sha256()
    data[32:36] = bytes(4)  # the header of the file is loaded too, and says here where the table of names begins
    start, = struct.unpack_from("<I", data, 28)
    size, count = struct.unpack_from("<HH", data, 42)
    for i in range(count):
        kind, offset, address, _, length, memory, *_ = struct.unpack_from("<8I", data, start + i * size)
        if kind == 1:  # PT_LOAD
            total.update(struct.pack("<II", address, memory) + data[offset:offset + length])
    return total.hexdigest()[:16]
