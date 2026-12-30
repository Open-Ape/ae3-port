"""The command zip: a mod as one file that others can put into their launcher (docs/mods/FORMATS.md, section 1).

No file of the game goes into it. Each file of the mod is compared with the discs: whole files by their sums with all three of them, and pieces with those
that the maker has. The same mod gives the same bytes every time, as long as Python packs in the same way: that of 3.14 does it in another one than 3.13.
"""
import contextlib
import hashlib
import os
import struct
import zipfile
import zlib

from . import disc as discs
from .checking import LANGUAGES
from .kit import RELEASES, Trouble, in_one_step, say, shown

# What Windows starts by a double click. The launcher takes no zip with one, and no mod needs one. FORMATS.md has the same list.
PROGRAMS = (".exe", ".dll", ".com", ".scr", ".sys", ".cpl", ".ocx", ".msi", ".msp", ".msix", ".pif", ".lnk")
# Below source\ a script is a text like any other: nobody starts it there.
SCRIPTS = (".bat", ".cmd", ".ps1", ".psm1", ".psd1", ".vbs", ".vbe", ".js", ".jse", ".ws", ".wsf", ".wsh", ".hta", ".sct", ".scf", ".reg", ".url", ".appref-ms")
OF_NOBODY = ("thumbs.db", "desktop.ini", ".ds_store")  # Windows and macOS put these into folders by themselves
RUNTIME_FOLDERS = {*LANGUAGES, "code", "data", "textures", "scripts", "texts"}
PIECE = 32      # bytes that are compared at once
SMALL = 64      # a file with fewer bytes can be the same by chance
LARGE = 4 << 20  # the films and the sound of the game begin here. To compare every byte of them would take minutes
A_FEW = 0.02    # shares of a file that are the game's: from here on the maker hears of it
MOST_OF_IT = 0.5  # from here on it is a file of the game
DATE = (1980, 1, 1, 0, 0, 0)  # the first one that a zip knows


def files_in(mod):
    """Files to share and metadata to leave out. Never quietly lose something the running mod could need."""
    files, skipped = {}, {}
    for path in mod.folder.rglob("*"):
        if not path.is_file():
            continue
        name = path.relative_to(mod.folder)
        hidden = any(part.startswith(".") for part in name.parts) or "__pycache__" in name.parts
        metadata = path.name.lower() in OF_NOBODY
        if metadata or hidden:
            if not metadata and name.parts[0].lower() in RUNTIME_FOLDERS:
                raise Trouble(f"The zip would leave out {shown(name)}, which the mod may need. "
                              "Rename the hidden file or folder and try again. For a built object, rename its source.")
            skipped[name.as_posix()] = path
        else:
            files[name.as_posix()] = path
    return dict(sorted(files.items())), skipped


def mod_sum(lines, skipped):
    """Match the port's sum (FORMATS.md, section 5). Even excluded metadata can count in the original folder."""
    for name, path in skipped.items():
        if not name.lower().startswith("source/"):
            with path.open("rb") as file:
                size = os.fstat(file.fileno()).st_size
                digest = hashlib.file_digest(file, "sha256").hexdigest()
            lines[name] = f"{name}|{size}|{digest}\n"
    return hashlib.sha256("".join(lines[name] for name in sorted(lines)).encode()).hexdigest()


def is_for_windows(name):
    """Would Windows start this file of a mod if somebody clicked on it? name: its path in the mod with /"""
    name = name.lower()
    return name.endswith(PROGRAMS) or name.endswith(SCRIPTS) and not name.startswith("source/")


def pack(kit, mod, known, sums):
    """Writes <id>-<version>.zip beside the folder of the mod and returns its path. known: {short name: image} of the discs that the maker has."""
    files, skipped = files_in(mod)
    if refused := [name for name in files if is_for_windows(name)]:
        raise Trouble(f"{shown(refused[0])} is a program or a script for Windows. The launcher takes no mod with one, and no mod needs one."
                      + (" Only below source\\ a script may lie, for people to read." if refused[0].lower().endswith(SCRIPTS) else ""))
    target = mod.folder.parent / f"{mod.id}-{mod.version}.zip"
    lines = {}
    with in_one_step(target) as part, zipfile.ZipFile(part, "w") as archive:
        def add(name, data):
            if not name.lower().startswith("source/") and name.lower() not in ("picture.png", "readme.txt", "license.txt"):
                lines[name] = f"{name}|{len(data)}|{hashlib.sha256(data).hexdigest()}\n"
            entry = zipfile.ZipInfo(f"{mod.id}/{name}", DATE)
            entry.create_system = 0  # Windows, wherever this runs
            archive.writestr(entry, data, zipfile.ZIP_DEFLATED, 9)

        with contextlib.ExitStack() as opened_ones:
            its_discs = [opened_ones.enter_context(discs.Disc(known[release.short])) for release in RELEASES if release.short in known]
            refused, remarks = of_the_game(kit, files, its_discs, add)
        for remark in remarks:
            say("  For you: " + remark)
        if refused:
            raise Trouble("\n".join(["Files of the game must not be shared, so there is no zip:", *("  " + sentence for sentence in refused),
                                     "Put work of your own in their place, or change the game with program code while it runs."]))
        actual = mod_sum(lines, skipped)
        if not sums or any(value != actual for value in sums):
            raise Trouble("The mod changed during the check or the port did not confirm its contents. Check the files and try again.")
    return target


# --- is it from the game? -------------------------------------------------------------------------------------------

def sum_of(data):
    return len(data), zlib.crc32(data)


def of_the_game(kit, files, its_discs, add):
    """Check each file against the open discs, passing the checked bytes to add. Return refusals and remarks."""
    whole = {(size, int(sum_, 16)): path for path, places in kit.files.items() for _, size, sum_ in places.values() if size >= SMALL}
    pieces, there = entries_on(its_discs), {}  # there: the files on the discs by the names that a mod has for them
    for disc in its_discs:
        for path in disc.archive:
            there.setdefault(plain_name(path.split("/", 2)[-1]), []).append((disc, path))
    refused, remarks = [], []
    for name, path in files.items():
        top, _, behind = name.partition("/")
        same_name = there.get(plain_name(behind)) if top.lower() in LANGUAGES else None
        its = path.read_bytes()
        data = opened(its)
        parts = [(entry, part) for entry, part in package(data) if len(part) >= SMALL] if data[:4] == b"PCK\0" else []
        if theirs := whole.get(sum_of(data)):
            refused.append(f"{shown(name)} is {shown(theirs.removesuffix('.sz'))} as it is on the disc.")
        elif theirs := pieces.get(sum_of(data)):
            refused.append(f"{shown(name)} is a part of {shown(theirs)} on the disc.")
        elif name.lower().endswith(".png") and nobody_has_painted_on(its):
            refused.append(f"{shown(name)} is the picture of the game as the command textures has written it, and nobody has painted on it yet.")
        elif same := [entry for entry, part in parts if sum_of(part) in pieces]:
            refused.append(f"{shown(name)} has {len(same)} of its {len(parts)} parts from the disc, for example {same[0]}.")
        # Of a pack only the parts are compared: everybody's pack of this name has the same table.
        elif same_name and (share := share_of_the_disc(b"".join(part for _, part in parts) or data, same_name)) >= A_FEW:
            sentence = f"{share:.0%} of {shown(name)} stands in the file of the same name on the disc."
            (refused if share >= MOST_OF_IT else remarks).append(sentence if share >= MOST_OF_IT else sentence + " Only work of your own may be shared.")
        if not refused:
            add(name, its)  # These exact bytes passed the disc checks. Do not reopen a file that may have changed.
    return refused, remarks


def share_of_the_disc(data, files):
    return max(share_of(data, contents) for _, contents in different_ones(files))


def plain_name(path):
    return path.lower().removesuffix(".sz")


def opened(data):
    """The contents of a packed file, whatever its name says, and any other one as it is."""
    try:
        return discs.unpacked(data)
    except ValueError:
        return data


def package(data):
    try:
        return discs.package(data)
    except ValueError:
        return []


def nobody_has_painted_on(data):
    """Is it a PNG file that the command textures has written? The port puts the sum of its points into each one (docs/mods/FORMATS.md, section 7)."""
    says, packed, row, high, at = [], b"", 0, 0, 8
    while at + 8 <= len(data):
        size, kind = struct.unpack_from(">I4s", data, at)
        piece = data[at + 8:at + 8 + size]
        at += size + 12
        if kind == b"IHDR" and piece[8:10] == b"\x08\x06":  # 8 bits for each of red, green, blue and alpha
            wide, high = struct.unpack_from(">2I", piece)
            row = wide * 4 + 1
        elif kind == b"tEXt" and piece.startswith(b"ae3-port\0"):
            says = piece[9:].decode("latin1").split()
        elif kind == b"IDAT":
            packed += piece
    if len(says) < 2 or not 0 < row * high < 1 << 28:
        return False
    try:
        rows = zlib.decompressobj().decompress(packed, row * high)
    except zlib.error:
        return False
    if any(rows[::row]):  # the port writes each row as it is, behind a 0
        return False
    return texture_sum(b"".join(rows[begin + 1:begin + row] for begin in range(0, len(rows), row))) == says[1]


def texture_sum(data):
    """Texture sum 1, as docs/mods/FORMATS.md describes it."""
    kept, first, second = 2 ** 64 - 1, 0x87C37B91114253D5, 0x4CF5AD432745937F
    a, b = 0x9E3779B97F4A7C15, 0xC2B2AE3D27D4EB4F
    words = struct.unpack_from(f"<{len(data) // 8}Q", data)
    in_groups, in_steps = len(data) // 64 * 8, len(data) // 16 * 2  # so many of the words
    steps = []
    if in_groups:
        s = list(range(1, 9))
        for number, word in enumerate(words[:in_groups]):
            mixed = (s[number % 8] ^ word) * first & kept
            s[number % 8] = mixed ^ mixed >> 32
        steps += zip(s[::2], s[1::2])
    steps += zip(words[in_groups:in_steps:2], words[in_groups + 1:in_steps:2])
    steps += ((data[place], place) for place in range(in_steps * 8, len(data)))
    for x, y in steps:
        a, b = (a ^ x) * first & kept, (b ^ y) * second & kept
        a, b = a ^ a >> 32, b ^ b >> 29
        a = a + b & kept
    return f"{a:016x}{b:016x}"


def different_ones(files):
    """(path, contents) of files on the discs. files: [(disc, path in its archive)]. What several languages have in common comes once."""
    seen = set()
    for disc, path in files:
        if (sum_ := sum_of(data := disc.read(disc.archive[path]))) not in seen:
            seen.add(sum_)
            yield path, opened(data)


def entries_on(its_discs):
    """{sum: "ui.pck, arrow.tm2"} of everything that lies in the .pck files of these discs."""
    found = {}
    for path, contents in different_ones((disc, path) for disc in its_discs for path in disc.archive if path.endswith(".pck.sz")):
        for name, data in package(contents):
            if len(data) >= SMALL:
                found.setdefault(sum_of(data), f"{path.split('/', 2)[2].removesuffix('.sz')}, {name}")
    return found


def share_of(data, other):
    """How much of `data` stands somewhere in `other`, from 0 to 1, in pieces of 32 bytes. Pieces of one byte alone do not count: every file can have those.
    Of a large file one piece in 2,048 bytes is enough, and in a large one it is looked for at every 16th byte: films and sound consist of such blocks."""
    pieces = {}
    for at in range(0, len(data) - PIECE + 1, PIECE if len(data) < LARGE else 2048):
        piece = data[at:at + PIECE]
        if len(set(piece)) > 1:
            pieces[piece] = pieces.get(piece, 0) + 1
    same = pieces.keys() & (other[at:at + PIECE] for at in range(0, len(other) - PIECE + 1, 1 if len(other) < LARGE else 16))
    return sum(pieces[piece] for piece in same) / sum(pieces.values()) if pieces else 0
