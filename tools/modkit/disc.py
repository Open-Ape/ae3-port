"""The maker's own disc: the files in its image, those in the game's archive DATA.BIN, and how they are packed.

Everything is only read. How the archive is laid out is known from aluigi's script for QuickBMS and from those whom host/CREDITS.md names.
An image comes from somebody's PC and can be cut off or damaged: then Damaged, a ValueError, says so in a sentence.

    Disc(path)          .release, .files {name on the disc: (first byte, size)}, .archive {path in DATA.BIN: (first byte in the image, size)}, .read(place),
                        .contents(path in DATA.BIN), .program(): a Program, which says what stands at an address when the game starts
    unpacked(data)      the contents of a file whose name ends in .sz
    package(data)       what lies in a .pck: [(name, contents)]
"""
import pathlib
import struct
import zlib

SECTOR = 2048
LARGEST = 32 << 20  # bytes of an unpacked file, as the port and the game take them. The largest one on the three discs has 7 MB
PROGRAMS = ("SCUS_975.01", "SCES_536.42", "SCPS_150.96")


class Damaged(ValueError):
    """An image, or a file in it, that is not as it has to be."""


def _number(data, at, size=4):
    if not 0 <= at <= len(data) - size:
        raise Damaged("it is cut off")
    return int.from_bytes(data[at:at + size], "little")


def _text(data, at):
    end = data.find(b"\0", at)
    if not 0 <= at <= end:
        raise Damaged("it is cut off")
    return data[at:end].decode("latin1")


def files_of_disc(image):
    """[(name, first byte, size)] of an open image, for its first folder and those in it."""
    def read(at, size):
        image.seek(at)
        return image.read(size)

    def folder(sector, size, path, depth):
        if sector in seen:  # only a damaged image has a folder inside of itself, and would never come to an end
            return
        seen.add(sector)
        data, at = read(sector * SECTOR, min(size, 1 << 20)), 0
        while at + 33 < len(data):
            length = data[at]
            if not length:
                at = (at // SECTOR + 1) * SECTOR
                continue
            name = data[at + 33:at + 33 + data[at + 32]]
            where, long = _number(data, at + 2), _number(data, at + 10)
            if name not in (b"\0", b"\1"):
                name = path + name.split(b";")[0].decode("latin1")
                if not data[at + 25] & 2:
                    result.append((name, where * SECTOR, long))
                elif depth < 8:
                    folder(where, long, name + "/", depth + 1)
            at += length

    result, seen = [], set()
    first = read(16 * SECTOR, SECTOR)
    if first[:6] != b"\1CD001":
        raise Damaged("this is not the image of a disc")
    folder(_number(first, 158), _number(first, 166), "", 0)
    return sorted(result, key=lambda f: f[1])


def files_of_archive(image, archive):
    """{path: (first byte in the image, size)} of DATA.BIN, which begins at the byte `archive`.

    Its first sectors are a directory: "VFI", the size of the whole directory in sectors (at 8), how many files (16) and folders (18, both with 16 bits)
    there are, and where their two lists begin (20 and 24). A folder has the length of its entry, the length with everything below it, the folder above,
    its first file, and its name; a file the length of its entry, its folder, its first sector, its size, and its name. A folder is named by the place of
    its entry in the list."""
    image.seek(archive)
    head = image.read(32)
    if head[:4] != b"VFI\0":
        raise Damaged("DATA.BIN is not the archive that is known here")
    image.seek(archive)
    head = image.read(min(_number(head, 8) * SECTOR, 16 << 20))
    folders, at = {}, _number(head, 24)
    first = at
    for _ in range(_number(head, 18, 2)):
        above, name = _number(head, at + 4, 2), _text(head, at + 8)
        folders[at - first] = folders.get(above, "") + name + "/" if at > first and name else ""  # the first one holds all others and has no part in a path
        at += _number(head, at, 2)
    found, at = {}, _number(head, 20)
    for _ in range(_number(head, 16, 2)):
        path = folders.get(_number(head, at + 2, 2), "") + _text(head, at + 12)
        found[path] = archive + _number(head, at + 4) * SECTOR, _number(head, at + 8)
        at += _number(head, at, 2)
    return found


class Disc:
    def __init__(self, path):
        self.path = pathlib.Path(path)
        self.image = self.path.open("rb")
        try:
            self.files = {name: (first, size) for name, first, size in files_of_disc(self.image)}
            self.release = next((name for name in PROGRAMS if name in self.files), None)
            if not self.release:
                raise Damaged("this is the image of another disc: none of " + ", ".join(PROGRAMS) + " is on it")
            if "DATA.BIN" not in self.files:
                raise Damaged("it has no DATA.BIN")
            self.archive = files_of_archive(self.image, self.files["DATA.BIN"][0])
        except BaseException:
            self.image.close()
            raise

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.image.close()

    def read(self, place, most=None):
        """The bytes of a file, given as (first byte, size), or only so many of its first ones."""
        self.image.seek(place[0])
        size = place[1] if most is None else min(place[1], most)
        data = self.image.read(size)
        if len(data) != size:
            raise Damaged("the image ends in the middle of a file")
        return data

    def contents(self, path):
        """A file of the archive, unpacked if its name ends in .sz."""
        data = self.read(self.archive[path])
        return unpacked(data) if path.endswith(".sz") else data

    def program(self):
        return Program(self.read(self.files[self.release]))


class Program:
    """The game's program as it lies on the disc, an ELF file: the bytes and the texts at the addresses of the console."""

    def __init__(self, data):
        if data[:4] != b"\x7fELF":
            raise Damaged("the program on it is damaged")
        table, count = _number(data, 28), _number(data, 44, 2)
        headers = [[_number(data, at + 4 * i) for i in range(5)] for at in range(table, table + 32 * count, 32)]
        self.data = data
        self.parts = [(address, place, size) for kind, place, address, _, size in headers if kind == 1]  # those that are loaded

    def read(self, address, size):
        """The bytes there, or None if nothing stands there when the game starts."""
        for first, place, length in self.parts:
            if first <= address and address + size <= first + length:
                return self.data[place + address - first:place + address - first + size]
        return None

    def text(self, address):
        """The text there, if it is one that people have written: 1 to 80 signs of ASCII. Empty if it is none."""
        for first, place, length in self.parts:
            if first <= address < first + length:
                data = self.data[place + address - first:min(place + address - first + 81, place + length)]
                text, zero, _ = data.partition(b"\0")
                return text.decode("ascii") if zero and all(32 <= c < 127 for c in text) else ""
        return ""

    def places(self, data, step=1):
        """The addresses at which these bytes stand, as far as they are multiples of `step`."""
        for first, place, length in self.parts:
            at = self.data.find(data, place, place + length)
            while at >= 0:
                if not (address := first + at - place) % step:
                    yield address
                at = self.data.find(data, at + 1, place + length)


def unpacked(data):
    """Four bytes with the size, the contents packed as in RFC 1951, four bytes with their Adler-32 (the highest first)."""
    size = _number(data, 0)
    if size > LARGEST:
        raise Damaged("a packed file says that it is larger than any that the game has")
    work = zlib.decompressobj(-15)
    try:
        whole = work.decompress(data[4:], size + 1)
    except zlib.error:
        raise Damaged("a packed file is damaged") from None
    if len(whole) != size:
        raise Damaged("a packed file is not as long as it says")
    if work.unused_data[:4] != struct.pack(">I", zlib.adler32(whole)):
        raise Damaged("a packed file is damaged")
    return whole


def package(data):
    """[(name, contents)] of a .pck: "PCK", where its table begins, how many entries it has. An entry has the places of its name, its kind and its
    contents, and the size of these."""
    if data[:4] != b"PCK\0":
        raise Damaged("it is no .pck of the game")
    table, count, found, left = _number(data, 4), _number(data, 8), [], LARGEST
    for at in range(table, table + 16 * count, 16):
        name, kind, start, size = (_number(data, at + 4 * i) for i in range(4))
        if start + size > len(data):
            raise Damaged("an entry of a .pck goes beyond its end")
        found.append((f"{_text(data, name)}.{_text(data, kind)}", data[start:start + size]))
        left -= size + len(found[-1][0])
        if left < 0:  # many entries that all name the same bytes would fill the memory
            raise Damaged("a .pck has more in it than any that the game has")
    return found
