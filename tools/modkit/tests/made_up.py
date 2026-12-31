"""A made-up game for the tests of the kit: what tools/gamebuild would know about it, its header files, its three discs, and a port that says what a test wants.
Nothing in here comes from the real one, only a few names of files do.

    Case                       a test that has a kit of its own: .kit, .discs, .run_kit("build", ...), .make_mod(id, {path: contents}, ...)
    make_kit(folder)           the same kit alone, as make_modkit.py would have made it for the made-up game
    make_disc(folder, name)    the image of a disc
    Port(...)                  in place of the program: answers --check-mods, and starts no game
"""
import contextlib
import hashlib
import io
import json
import lzma
import pathlib
import shutil
import struct
import tempfile
import unittest
import zlib
from unittest import mock

from gamebuild import kit_facts, toolchain
from modkit import commands, disc as discs, port
from modkit.kit import HERE, RELEASES, Kit, Trouble

CLANG = toolchain.find("clang")
US, EU, JP = (release.name for release in RELEASES)
CODE, DATA = 0x00100000, 0x00700000  # where the American program and its data begin
AWAY = {US: 0, EU: 0x40, JP: -0x20}  # so much further on everything lies in the other versions

# American address: (first line in its source, how it is called (gamebuild/signatures.py), the same in the words of LLVM)
FUNCTIONS = {
    0x00100100: ("void Player_jump(Player *player, f32 power)", "pf>v", "void (ptr, float)"),
    0x00100200: ("f32 Player_speed(Player *player)", "p>f", "float (ptr)"),
    0x00100300: ("s32 addChips(s32 count)", "w>w", "i32 (i32)"),                      # the European one has an argument more
    0x00100400: ("void drawRadar(void)", ">v", "void ()"),                            # not in the Japanese version
    0x00100500: ("Vector Player_place(Player *player)", "hp>h", "void (ptr, ptr)"),
    0x00100600: ("f64 Player_weight(f64 more)", "l>l", "double (double)"),
    0x00100700: ("void say(const char *format, ...)", "p.>v", "void (ptr, ...)"),
    0x00100800: ("void Matrix_setRow(void *matrix, s128 row)", "pq>v", "void (ptr, i128)"),
    0x00100900: ("void waitForPicture(void)", ">v", "void ()"),                       # closed
    0x00100A00: ("Monkey *func_00100A00(Monkey *self)", "p>w", "ptr (ptr)"),          # a constructor with a second form
    0x00100A80: ("Monkey *func_00100A80(Monkey *self)", "p>w", "ptr (ptr)"),
    0x00100B00: ("void func_00100B00(s32 door)", "w>v+w", "void (i32)"),              # some callers use what it leaves behind
    0x00100C00: ("u8 isOpen(s32 door)", "w>w8", "i8 (i32)"),
    0x00100D00: ("s32 sum9(s32 a, s32 b, s32 c, s32 d, s32 e, s32 f, s32 g, s32 h, s32 i)", "wwwwwwwww>w", "i32 (i32, i32, i32, i32, i32, i32, i32, i32, i32)"),
    0x00100E00: ("s64 later(s64 time)", "l>l", "i64 (i64)"),
    0x00100F00: ("s32 func_00100F00(s32 used, s32 unused)", "wW>w", "i32 (i32, i32)"),
    0x00101000: ("void func_00101000(void)", ">v+w", "void ()"),                      # hands on what it has called, and nobody looks at it
    0x00101100: ("s32 main(s32 argc, char **argv)", "wp>w", "i32 (i32, ptr)"),
    0x00101200: ("s32 printf(const char *format, ...)", "p.>w", "i32 (ptr, ...)"),
    0x00101300: ("s32 findRow(Bank *bank, Name name)", "pr>w", "i32 (ptr, ptr)"),   # the caller passes the address of a large structure
    0x00371424: ("void setNumber(const char *name, s32 value)", "pw>v", "void (ptr, i32)"),  # the address is the real one of such a function (agree.NAMED_VALUES)
}
IN_A_HEADER = {"Player_jump": "include/game/player.h", "Player_speed": "include/game/player.h", "isOpen": "include/game/player.h"}
MORE = {0x00100A00: {"other_forms": ["00100A80"]}, 0x00100A80: {"other_forms": ["00100A00"]}, 0x00100B00: {"left": 1}}
OTHERWISE = {EU: {0x00100300: ("s32 addChips(s32 count, s32 quiet)", "ww>w", "i32 (i32, i32)")}}
ONLY = {EU: {"func_PAL_00100F80": ("void func_PAL_00100F80(s32 language)", "w>v", "void (i32)")}, JP: {"func_JP_00100F60": ("void func_JP_00100F60(void)", ">v", "void ()")}}
MISSING = {JP: (0x00100400,)}
CLOSED = (0x00100900,)
VARIABLES = {"gravity": (0x00700010, "f32"), "chips": (0x00700014, "s32"), "stepLength": (0x00700018, "f32"), "players": (0x00700020, "Player *[2]"), "D_00700030": (0x00700030, "u8[4]")}
VALUES = {0x00700010: struct.pack("<f", 9.81), 0x00700014: struct.pack("<i", 3), 0x00700018: struct.pack("<f", 0.7), 0x00700030: b"\1\2\3\4",
          0x00700044: struct.pack("<ffff", 0, 100, 0.5, 42.5), 0x00700080: b"jump.power\0"}  # a table with a name for a number, and the name
ADDRESSES = {0x00700020: 0x00100100, 0x00700024: 0x00700014, 0x00700040: 0x00700080}  # what stands at these places is an address, and another one in each version
IN_A_CALCULATION = {0x00700018: (0x00100100,)}

HEADERS = {
    "common.h": "#ifndef COMMON_H\n#define COMMON_H\ntypedef signed char s8;\ntypedef unsigned char u8;\ntypedef short s16;\ntypedef unsigned short u16;\ntypedef int s32;\n"
                "typedef unsigned int u32;\ntypedef long long s64;\ntypedef unsigned long long u64;\ntypedef float f32;\ntypedef double f64;\n"
                "typedef int s128 __attribute__((mode(TI)));\n#define NULL 0\n#endif\n",
    "game/player.h": "#ifndef PLAYER_H\n#define PLAYER_H\n#include \"common.h\"\ntypedef struct Player {\n    f32 height;\n    s32 chips;\n} Player;\n"
                     "typedef struct Vector {\n    f32 x, y, z, w;\n} Vector;\n#ifdef __cplusplus\nextern \"C\" {\n#endif\nvoid Player_jump(Player *player, f32 power);\n"
                     "f32 Player_speed(Player *player);\nu8 isOpen(s32 door);\n#ifdef __cplusplus\n}\n#endif\n#endif\n",
    "game/registers.h": "#ifndef REGISTERS_H\n#define REGISTERS_H\n#include \"common.h\"\ntypedef struct Light {\n    f32 power;\n} Light;\nstatic inline s32 lights(void) {\n"
                        "    register s32 number __asm__(\"$16\");\n    register s32 more __asm__(\"$17\");\n    return number + more;\n}\n#endif\n",
    "game/monkey.h": "#ifndef MONKEY_H\n#define MONKEY_H\n#include \"common.h\"\nclass Monkey {\npublic:\n    s32 color;\n};\n#endif\n",
}
# What lies in the archive of every made-up disc, for each language of it
FILES = {"stage/seaside_a/start.luc": b'set_scene_eff("rain")\n' * 40, "system/ui.pck.sz": None, "sound/stream/hello.vag": b"spoken" * 50, "system/open.str": b"film" * 90}
LANGUAGES = {US: ("us",), EU: ("uk", "fr", "de", "es", "it"), JP: ("jp",)}


# --- what the kit knows ---------------------------------------------------------------------------------------------

def here(version, address):
    """Where an American address lies in a version."""
    return address + AWAY[version]


def facts(version):
    """facts.json.xz of the made-up game."""
    functions = {}
    for address, usual in FUNCTIONS.items():
        if address not in MISSING.get(version, ()):
            functions[f"{address:08X}"] = function(OTHERWISE.get(version, {}).get(address, usual), here(version, address), MORE.get(address, {}))
    for name, entry in ONLY.get(version, {}).items():
        functions[name] = function(entry, int(name[-8:], 16), {})
    text = [[f"{CODE:08X}", AWAY[version]]]
    for address in MISSING.get(version, ()):
        text += [[f"{address:08X}", None], [f"{address + 0x10:08X}", AWAY[version]]]
    places = {"text": [], "data": [], "single": {}} if version == US else {"text": text, "data": [["00628400", AWAY[version]]], "single": {}}
    return {"format": kit_facts.FORMAT, "version": version, "commit": "c0" * 20, "image": "0123456789abcdef", "places": places, "functions": functions,
            "variables": {name: {"here": f"{here(version, address):08X}", "type": type_} for name, (address, type_) in VARIABLES.items()},
            "numbers": {f"{address:08X}": [f"{function:08X}" for function in functions] for address, functions in IN_A_CALCULATION.items()} if version == US else {},
            "helpers": ["ee_add_s", "ee_mul_s", "ee_sqrt_s", "ee_cvt_d_s", "ee_cvt_s_uw", "memcpy"], "spelled": {}}


def function(entry, address, more):
    declared, signature, type_ = entry
    name = declared.split("(")[0].split()[-1].lstrip("*")
    found = {"here": f"{address:08X}", "name": name, "signature": signature, "type": type_, "declared": declared, "source": "src/game/player.c", **more}
    return {**found, "where": IN_A_HEADER[name]} if name in IN_A_HEADER else found


def files_of_discs(contents):
    """files-of-discs.json: {path: {"us uk": [size, size of the contents, sum of the contents]}}. contents: {language: {path: bytes on the disc}}"""
    found = {}
    for language, files in contents.items():
        for path, data in files.items():
            whole = discs.unpacked(data) if path.endswith(".sz") else data
            found.setdefault(path, {}).setdefault((len(data), len(whole), f"{zlib.crc32(whole):08x}"), []).append(language)
    return {path: {" ".join(languages): list(numbers) for numbers, languages in kinds.items()} for path, kinds in found.items()}


def make_kit(folder):
    """The kit of the made-up game, in a folder with letters that make trouble. Its programs are those of tools/modkit."""
    top = pathlib.Path(folder).resolve() / "a kit für mich"  # the kit prints whole paths, and Windows can name the temporary folder in its short form
    inside, config = top / "modkit", top / "modkit/decompilation/config"
    for path in ("include", "facts", "decompilation/include", "decompilation/config"):
        (inside / path).mkdir(parents=True)
    shutil.copy(HERE / "include/ae3_mod.h", inside / "include")
    shutil.copytree(HERE / "file-example", inside / "file-example")
    shutil.copytree(HERE / "what-scripts-say", inside / "what-scripts-say")
    (inside / "what-scripts-say/code").mkdir()
    (inside / "what-scripts-say/code/a.o").write_bytes(b"abc")  # section 5 of docs/mods/FORMATS.md has the sum of this one
    shutil.copytree(HERE.parent.parent / "mods", top / "examples", ignore=lambda folder, names: {"code"} & set(names))
    (inside / "version.txt").write_text("9.8.7\n", encoding="utf-8")
    (inside / "closed.txt").write_text("# made up\n" + "".join(f"{address:08X} {FUNCTIONS[address][0]}\n" for address in CLOSED), encoding="utf-8")
    for name, text in HEADERS.items():
        path = inside / "decompilation/include" / name
        path.parent.mkdir(exist_ok=True)
        path.write_text(text, encoding="utf-8")
    names = {function(entry, 0, {})["name"]: address for address, entry in FUNCTIONS.items()}
    names.update({name: address for name, (address, _) in VARIABLES.items()})
    (config / "symbol_addrs.txt").write_text("".join(f"{name} = 0x{address:08X};\n" for name, address in names.items() if not name.startswith(("func_", "D_"))), encoding="utf-8")
    for version in (EU, JP):
        table = facts(version)["places"]
        lines = [f"{kind} 0x{start} {'none' if distance is None else f'{distance:+#x}'}" for kind in ("text", "data") for start, distance in table[kind]]
        (config / f"{version}.map.txt").write_text("gp 0x00734070\n" + "\n".join(lines) + "\n", encoding="utf-8")
        (config / f"{version}.symbol_addrs.txt").write_text("", encoding="utf-8")
    for version in (US, EU, JP):
        (inside / "facts" / f"{version}.json.xz").write_bytes(lzma.compress(json.dumps(facts(version)).encode()))
    contents = {language: files_for(language) for version in (US, EU, JP) for language in LANGUAGES[version]}
    (inside / "files-of-discs.json.xz").write_bytes(lzma.compress(json.dumps(files_of_discs(contents)).encode()))
    return Kit(inside)


# --- the discs ------------------------------------------------------------------------------------------------------

def packed(data):
    """The contents of a file whose name ends in .sz: the other way round of discs.unpacked()."""
    work = zlib.compressobj(9, zlib.DEFLATED, -15)
    return struct.pack("<I", len(data)) + work.compress(data) + work.flush() + struct.pack(">I", zlib.adler32(data))


def package(entries):
    """A .pck: [(name, contents)] the way discs.package reads it."""
    table, texts, data = 16, b"", b""
    behind = table + 16 * len(entries)
    names = []
    for name, _ in entries:
        for part in name.rsplit(".", 1):
            names.append(behind + len(texts))
            texts += part.encode("latin1") + b"\0"
    rows = b""
    for number, (_, contents) in enumerate(entries):
        rows += struct.pack("<4I", names[2 * number], names[2 * number + 1], behind + len(texts) + len(data), len(contents))
        data += contents
    return b"PCK\0" + struct.pack("<3I", table, len(entries), 0) + rows + texts + data


def picture(language):
    """In place of a texture: bytes that are nowhere else."""
    return bytes((number * 7 + len(language) + ord(language[0])) % 251 for number in range(900))


def files_for(language):
    files = {f"{path}": data for path, data in FILES.items() if data is not None}
    files["system/ui.pck.sz"] = packed(package([("arrow.tm2", picture(language)), ("arrow.clut", b"\1\2\3\4" * 60)]))
    if language == "jp":
        files["stage/only_japan/start.luc"] = b"print(1)\n" * 30
    return files


def archive(files):
    """DATA.BIN: {path: contents}, as discs.files_of_archive describes it."""
    folders = {""} | {"/".join(path.split("/")[:n]) for path in files for n in range(1, path.count("/") + 1)}
    places, table = {}, b""
    for folder in sorted(folders):
        above, _, name = folder.rpartition("/")
        entry = struct.pack("<3HH", 0, 0, places.get(above, 0), 0) + name.encode("latin1") + b"\0"
        entry += bytes(-len(entry) % 4)
        places[folder] = len(table)
        table += struct.pack("<H", len(entry)) + entry[2:]
    size = 32 + len(table) + sum(16 + len(path.rsplit("/", 1)[-1]) for path in files)
    sectors = size // discs.SECTOR + 1
    at, rows, contents = sectors, b"", b""
    for path, data in files.items():
        folder, _, name = path.rpartition("/")
        entry = struct.pack("<HII", places[folder], at, len(data)) + name.encode("latin1") + b"\0"
        entry += bytes((-len(entry) - 2) % 4)
        rows += struct.pack("<H", len(entry) + 2) + entry
        contents += data.ljust(-(-len(data) // discs.SECTOR) * discs.SECTOR, b"\0")
        at += -(-len(data) // discs.SECTOR)
    head = struct.pack("<4sIIIHHIII", b"VFI\0", 0, sectors, 0, len(files), len(folders), 32 + len(table), 32, 0)
    return (head + table + rows).ljust(sectors * discs.SECTOR, b"\0") + contents


def program(version):
    """The program on the disc, an ELF file whose only part holds the VALUES."""
    size = max(VALUES) + 64 - DATA
    memory = bytearray(size)
    for address, data in [*VALUES.items(), *((place, struct.pack("<I", here(version, there))) for place, there in ADDRESSES.items())]:
        memory[address - DATA:address - DATA + len(data)] = data
    head = bytearray(52)
    head[:4], head[28:32], head[44:46] = b"\x7fELF", struct.pack("<I", 52), struct.pack("<H", 1)
    return bytes(head) + struct.pack("<8I", 1, 84, here(version, DATA), 0, size, size, 6, 16) + bytes(memory)


def image(files):
    """The image of a disc: {name in its first folder: contents}."""
    folder, at, contents = b"", 20, b""
    for name, data in files.items():
        name = name.encode() + b";1"
        length = 33 + len(name) + (len(name) + 1) % 2
        entry = struct.pack("<BBI4xI4x7xBBB4xB", length, 0, at, len(data), 0, 0, 0, len(name)) + name
        folder += entry.ljust(length, b"\0")
        contents += data.ljust(-(-len(data) // 2048) * 2048, b"\0")
        at += -(-len(data) // 2048)
    first = bytearray(b"\1CD001".ljust(2048, b"\0"))
    first[158:162], first[166:170] = struct.pack("<I", 18), struct.pack("<I", 2048)
    return bytes(16 * 2048) + bytes(first) + bytes(2048) + folder.ljust(4096, b"\0") + contents


def make_disc(folder, version, more=()):
    """Writes the image of one of the three discs and returns its path. more: {path below the folder of a language: contents}"""
    files = {f"debug/{language}/{path}": data for language in LANGUAGES[version] for path, data in {**files_for(language), **dict(more)}.items()}
    files["irx/sound.irx"] = b"a program for the other processor"
    path = pathlib.Path(folder) / f"{version} ö.iso"
    path.write_bytes(image({"SYSTEM.CNF": b"BOOT2", version: program(version), "DATA.BIN": archive(files)}))
    return path


# --- the port -------------------------------------------------------------------------------------------------------

def mod_sum(folder):
    """The checksum the stand-in reports, including metadata but excluding files for people."""
    lines = []
    for path in folder.rglob("*"):
        name = path.relative_to(folder).as_posix()
        if path.is_file() and name.lower() not in ("picture.png", "readme.txt", "license.txt") and not name.lower().startswith("source/"):
            data = path.read_bytes()
            lines.append((name, len(data), hashlib.sha256(data).hexdigest()))
    text = "".join(f"{name}|{size}|{digest}\n" for name, size, digest in sorted(lines))
    return hashlib.sha256(text.encode()).hexdigest()


class Port:
    """In place of ae3-port.exe. says: {version: (state, [sentences])} for --check-mods, "fits" without a word if a version is not in it. for_maker: its remarks.
    log: the lines of a start; code: how it ends; why: the word for why a mod is left out; version: its own."""

    def __init__(self, says=None, for_maker=(), log=(), code=0, why="broken", version="9.8.7"):
        self.answers, self.for_maker, self.log, self.code, self.why, self.version = says or {}, for_maker, log, code, why, version
        self.starts, self.folders, self.discs = [], [], []  # of every start: its options, the folder with its settings, and its disc
        self.asked = []  # the options of every --check-mods

    def says(self, disc, options):
        self.asked.append([str(option) for option in options])
        with discs.Disc(disc) as opened:
            state, sentences = self.answers.get(opened.release, ("fits", []))
        if options[-1] == "json":
            short = next(release.short for release in RELEASES if release.name == opened.release)
            header = {"format": 1, "port": self.version, "interface": 0, "disc": short, "compared": True, "cards": "cards", "says": []}
            folder = pathlib.Path(options[options.index("--mod") + 1])
            entry = {"id": "x", "state": state, "why": self.why, "says": sentences, "sum": mod_sum(folder)}
            return "\n".join(map(json.dumps, (header, entry)))
        return "\n".join([f"x: {state}", *(f"  For its maker: {remark}" for remark in self.for_maker)])

    def start(self, program, disc, folder, options):
        self.starts.append([str(option) for option in options])
        self.folders.append(folder)
        self.discs.append(disc)
        for line in self.log:
            print("  " + line)
        return self.code == 0


class Case(unittest.TestCase):
    """A test that has a kit of its own, all three discs, and a file with the name of the port."""

    @classmethod
    def setUpClass(cls):
        cls.kit = make_kit(cls.enterClassContext(tempfile.TemporaryDirectory(ignore_cleanup_errors=True)))
        cls.discs = {release.short: make_disc(cls.kit.top, release.name) for release in RELEASES}
        cls.port = cls.kit.top / "port"
        cls.port.mkdir()
        (cls.port / port.PROGRAM).write_bytes(b"")
        cls.enterClassContext(mock.patch.dict("os.environ", {"OPEN_APE_HOME": str(cls.kit.top / "no launcher")}))

    @classmethod
    def tell_the_kit(cls):
        """Where the port and the discs are, as a maker does it once."""
        cls.kit.remember("port", cls.port)
        for short, path in cls.discs.items():
            cls.kit.remember(f"disc {short}", path)

    def make_mod(self, id_, files=(), **entries):
        """A folder in mods\\ of the kit. files: {path: text or bytes}; entries: of mod.json, beside those that it needs"""
        folder = self.kit.top / "mods" / id_
        text = {"format": 1, "id": id_, "name": id_, "version": "1.0.0", "game": "ape-escape-3", **entries}
        for path, content in {"mod.json": json.dumps(text), **dict(files)}.items():
            path = folder / path
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content if isinstance(content, bytes) else content.encode("utf-8"))
        return folder

    def says(self, source, expected, name="main.cpp", head='#include "ae3_mod.h"\n'):
        """Builds a mod with this source, or with {path: source}, and compares all that is printed, however its lines are broken. Returns the last line."""
        files = {f"source/{name}": head + source} if isinstance(source, str) else {f"source/{path}": head + text for path, text in source.items()}
        folder = self.make_mod("trial", files)
        printed, code = self.run_kit("build", "trial")
        shutil.rmtree(folder)
        printed, _, end = printed.rpartition("\n")
        self.assertEqual(code, 1 if "is not built" in end else 0)
        self.assertEqual("\n".join(printed.split()), "\n".join(expected.split()), printed)
        return end

    def run_kit(self, *words, program=None):
        """(what a command prints, with / between folders on every PC, its exit code). program: a Port of this file."""
        program, printed = program or Port(), io.StringIO()
        with mock.patch.object(commands, "Kit", lambda: Kit(self.kit.folder)), mock.patch.object(port.Port, "says", program.says), \
                mock.patch.object(port, "start", program.start), contextlib.redirect_stdout(printed):
            try:
                code = commands.run(list(map(str, words)), "about")
            except Trouble as trouble:
                print(trouble)
                code = 1
        return printed.getvalue().replace("\\", "/").rstrip("\n"), code
