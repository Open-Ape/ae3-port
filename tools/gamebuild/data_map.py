"""Where the strings, tables and variables that a source spells out lie in the game's data.

The original has one copy of each. Its address is visible while the game runs: it is stored in objects and compared. So the
image must not bring a copy of its own. The file game/data-map.json.gz says for each source which item lies where, and there is
one more for each other version of the game (file_of()). It holds addresses and hashes, no contents:

    {"commit": ..., "sources": {PS2 address of the first function that a source defines: {key of an item: address}}}

There is no name in it, so it still fits when the decompilation renames files, functions, variables and classes, or puts two files
together. data.py explains the keys. What a later commit changes in the data itself gets no address; the build counts and lists it
(reports/data-map.txt), and then the map has to be made again.

This module reads the file for the build, and makes it. For that it needs a compiled tree of the decompilation (tools/build.sh
there) with the player's executable, and a build of the same commit:

    python -m gamebuild.data_map <folder of a build> <compiled tree>

The build knows which version of the game it is for; the tree has to hold the objects and the executable of the same one.

An object of the original compiler has the same instructions as the executable. So where an instruction of the object names
an item of its own, the one in the executable holds the address of that item. Then the contents have to agree: the source's
item as clang sees it, byte for byte, with what lies there. Items that only a table leads to are found by following its
pointers. What cannot be proven gets no entry and stays in the image.
"""
import collections
import gzip
import json
import multiprocessing
import os
import pathlib
import re
import sys
import zlib

from . import versions

GAME = pathlib.Path(__file__).resolve().parents[2] / "game"
LOCAL = re.compile(r"^(?:.*\.)?([A-Za-z_$][\w$]*?)(?:\.\d+)?$")  # "function.table" here, "table.3" there
STATIC = re.compile(r"^_ZL\d+")                                    # "_ZL5table" here, "table" there


def file_of(version):
    """The map for a version of the game."""
    return GAME / ("data-map.json.gz" if version == versions.BASE else f"data-map.{version}.json.gz")


def plain(name):
    """The name of a variable without what only one of the two compilers writes."""
    if name.startswith("__PRETTY_FUNCTION__._Z"):
        return f"_ZZ{name[22:]}E19__PRETTY_FUNCTION__"
    match = LOCAL.match(name)
    return STATIC.sub("", match[1] if match else name)


class DataMap:
    """The addresses for the build."""

    def __init__(self, path=file_of(versions.BASE)):
        self.commit, self.sources = None, {}
        if path and pathlib.Path(path).exists():
            text = json.loads(gzip.decompress(pathlib.Path(path).read_bytes()))
            self.commit = text["commit"]
            self.sources = {int(first, 16): {key: int(address, 16) for key, address in items.items()}
                            for first, items in text["sources"].items()}

    def places(self, functions):
        """{key: address} for a source that defines the functions with these PS2 addresses. If it was more than one when the map was
        made, their items come together; what they say in different ways is left out."""
        found = {}
        for items in (self.sources[address] for address in sorted(functions) if address in self.sources):
            for key, address in items.items():
                found[key] = address if found.get(key, address) == address else None
        return {key: address for key, address in found.items() if address is not None}


class Places:
    """The items of one object of the original compiler, and the addresses that the executable's instructions give them."""

    def __init__(self, checker, path, retail):
        self.checker, self.retail = checker, retail
        self.object = checker.Object(path.read_bytes())
        self.found = collections.defaultdict(set)    # (section, offset) -> addresses
        self.outside = collections.defaultdict(set)  # name of something that the object does not define -> addresses
        for index in self.object.functions:
            self.references(index)
        self.symbols = collections.defaultdict(list)  # name without the number of a local variable -> [(section, start, size)]
        self.starts = collections.defaultdict(set)    # section -> where items begin
        for name, value, kind, section, size, _ in self.object.symbols:
            if name and kind in (checker.STT_NOTYPE, checker.STT_OBJECT) and self.object.has_data(section):
                for spelling in {name, plain(name)}:
                    self.symbols[spelling].append((section, value, size))
                self.starts[section].add(value)
        for section, offset in self.found:
            self.starts[section].add(offset)

    def references(self, index):
        """Collects what the instructions of one section of code name."""
        c, obj = self.checker, self.object
        code, upper = obj.contents(index), {}

        def field(offset):
            address = obj.code_address(index, offset)
            word = None if address is None else self.retail.word(address)
            return None if word is None else word & 0xFFFF

        for offset, kind, sym in obj.relocations.get(index, ()):
            word = int.from_bytes(code[offset:offset + 4], "little")
            name, value, _, section, _, local = obj.symbols[sym]
            if kind == c.R_MIPS_HI16:
                upper[sym] = offset
            elif kind in (c.R_MIPS_LO16, c.R_MIPS_GPREL16):
                low = field(offset)
                if kind == c.R_MIPS_GPREL16:
                    place = value + c.sext16(word) + (obj.gp0 if local else 0)
                    address = None if low is None else self.retail.gp + c.sext16(low)
                else:
                    high = upper.get(sym)
                    if high is None or low is None or field(high) is None:
                        continue
                    place = value + (int.from_bytes(code[high:high + 2], "little") << 16) + c.sext16(word)
                    address = (field(high) << 16) + c.sext16(low)
                if address is None:
                    continue
                if obj.has_data(section):
                    self.found[section, place].add(address)
                elif section == 0 and name and c.address_of(name) is None:
                    self.outside[name].add(address - place)

    def of_symbol(self, section, start, size):
        """The address of a named item, from any instruction that names a place in it."""
        found = {address - (place - start) for (index, place), addresses in self.found.items()
                 if index == section and start <= place < start + max(size, 1) for address in addresses}
        return found.pop() if len(found) == 1 else None

    def of_content(self, size, data, pointers):
        """The addresses of items with this content in the object. All items begin at a multiple of 4; an instruction that names
        another place reads the end of one (ldl)."""
        found = set()
        for (section, place), addresses in self.found.items():
            contents = self.object.contents(section)
            if place < 0 or place % 4 or len(contents) < place + size or len(addresses) != 1:
                continue
            following = min((s for s in self.starts[section] if s > place), default=len(contents))
            if following - place >= size and any(contents[place + size:following]):
                continue  # a longer item that begins in the same way
            if all(contents[place + i] == data[i] for i in range(size) if i not in pointers):
                found |= addresses
        return found


class Source:
    """The items of one source, and the search for them."""

    def __init__(self, rows, places):
        self.rows, self.places = {row[0]: row for row in rows}, places
        self.address = {row[0]: row[7] for row in rows if row[7] is not None}
        self.refused = {}  # name -> why it has no address

    def same(self, name, address, above=(), named=False):
        """Does the executable hold this item there? Returns the addresses of the items that it leads to, or None. named: the
        original's object has the same name for it, so a pointer to a function that only has a name here is no contradiction."""
        _, _, _, constant, size, data, pointers, _ = self.rows[name]
        if name.startswith("_ZTI"):
            return self.description(name, address) if named or above else None
        if data is None:
            return None
        if named and name.startswith("__PRETTY_FUNCTION__"):  # the two compilers write types in another way
            return {name: address}
        data, theirs = bytes.fromhex(data), self.places.retail.bytes(address, size)
        section = self.places.retail.section_of(address)
        if theirs is None:  # memory that the start code clears
            empty = section is not None and not any(data) and not pointers
            return {name: address} if empty else None
        found, inside = {name: address}, {place + i for place, *_ in pointers for i in range(4)}
        if any(theirs[i] != data[i] for i in range(size) if i not in inside):
            return None
        for place, target, distance, known in pointers:
            word = int.from_bytes(theirs[place:place + 4], "little")
            if target is None or known is not None:
                if word != ((known or 0) + distance) & 0xFFFFFFFF:
                    return None
            elif target in self.rows:
                if target in above or target == name:
                    continue
                more = self.same(target, word - distance, (*above, name))
                if more is None:
                    return None
                found.update(more)
            elif word and not (named and self.places.retail.section_of(word)["name"] == ".text"):
                return None
        return found

    def description(self, name, address):
        """What describes a class for dynamic_cast. The source's own may differ from the original's: names of classes are made up,
        and with several bases the distances have another size. But a table of virtual functions says which one is its class's, so
        only the form is checked: the table of one of the three kinds, and the text with the name."""
        word = self.places.retail.word
        kinds = [self.places.checker.address_of(f"_ZTVN10__cxxabiv1{kind}_type_infoE") for kind in ("17__class", "20__si_class", "21__vmi_class")]
        table, text = word(address), word(address + 4)
        if not table or table - 8 not in kinds or not text:
            return None
        found = {name: address}
        if "_ZTS" + name[4:] in self.rows:
            found["_ZTS" + name[4:]] = text
        # The descriptions of the base classes: one at 8, or several from 16 on, each with a distance of 64 bits behind it.
        for place, target, _, known in self.rows[name][6]:
            if known is None and target in self.rows and (place == 8 and table - 8 == kinds[1] or place >= 16 and table - 8 == kinds[2]):
                there = word(address + (place if place == 8 else 2 * place - 16))
                found.update(self.description(target, there) or {} if there else {})
        return found

    def take(self, name, address, named=False):
        """Gives an item its address, and the items that it leads to."""
        found = self.same(name, address, named=named) if address is not None else None
        if found is None:
            if address is not None:
                self.refused[name] = f"other content at {address:08X}"
            return False
        for item, place in found.items():
            if self.address.setdefault(item, place) != place:
                self.refused[item] = f"lies at {self.address[item]:08X} and at {place:08X}"
        return True

    def search(self):
        for name, row in self.rows.items():
            if name not in self.address and not name.startswith(".str"):
                self.by_name(name, row)
        for name, row in self.rows.items():
            if name not in self.address and row[3] and row[5] is not None and not name.startswith("_ZT"):
                skip = {place + i for place, *_ in row[6] for i in range(4)}
                found = {a for a in self.places.of_content(row[4], bytes.fromhex(row[5]), skip) if self.same(name, a)}
                if len(found) == 1 or found and name.startswith("__const."):  # nobody sees where a first value comes from
                    self.take(name, min(found))
                elif found:
                    self.refused[name] = "the same content at " + " and ".join(f"{a:08X}" for a in sorted(found))
        for name in list(self.address):
            self.follow(name)

    def by_name(self, name, row):
        """The object has something of this name: a variable of a function has a number behind it there."""
        for spelling in sorted({name, plain(name)}):
            for section, start, size in self.places.symbols.get(spelling, ()):
                if self.take(name, self.places.of_symbol(section, start, size or row[4]), True):
                    self.refused.pop(name, None)
                    return
            outside = self.places.outside.get(spelling, ())
            if len(outside) == 1 and self.take(name, *outside, True):
                return

    def follow(self, name):
        """An item with an address leads to others: they lie where its pointers in the executable say."""
        row = self.rows[name]
        for place, target, distance, known in row[6] if not name.startswith("_ZTI") else ():
            if known is None and target in self.rows and target not in self.address:
                word = self.places.retail.word(self.address[name] + place)
                if word and self.take(target, word - distance, True):
                    self.follow(target)


def one(task):
    """The addresses for one source: (source, {name: address}, {name: why not})."""
    source, rows, path = task
    if not path.exists():
        return source, {}, {row[0]: "the tree has no object of this source" for row in rows}
    found = Source(rows, Places(one.checker, path, one.retail))
    found.search()
    open_ones = {name: found.refused.get(name, "the original does not name it here") for name in found.rows
                 if name not in found.address}
    return source, {n: a for n, a in found.address.items() if found.rows[n][7] is None}, open_ones


def prepare(tree, version):
    """Loads the decompilation's own checker, which knows the formats, in each worker process."""
    os.environ["VERSION"] = version  # the checker asks for it when it is loaded
    sys.path.insert(0, str(tree / "tools"))
    import compare_obj  # noqa: E402, from the tree
    one.checker, one.retail = compare_obj, compare_obj.Retail(compare_obj.BASEROM)


def make(build, tree):
    """Searches for all items of a build. Returns (the content of the file, lines about what has no address, the file)."""
    text = json.loads(zlib.decompress((build / "data" / "items.json.z").read_bytes()))
    first, version = text["first"], text["version"]
    objects = tree / "build" / ("obj" if version == versions.BASE else f"{version}/obj")
    tasks = [(source, rows, objects / (pathlib.PurePosixPath(source).stem + ".o")) for source, rows in sorted(text["sources"].items())]
    prepare(tree, version)  # reads the split once; the workers find the result in the tree
    with multiprocessing.Pool(16, prepare, (tree, version)) as pool:
        results = pool.map(one, tasks, chunksize=20)
    # Class tables and static members of templates are one item for all sources that have them.
    everywhere, sources, open_ones = collections.defaultdict(set), {}, []
    for (_, rows, _), (_, found, _) in zip(tasks, results):
        for name, _, outside, *_ in rows:
            if outside and name in found:
                everywhere[name].add(found[name])
    for (source, rows, _), (_, found, refused) in zip(tasks, results):
        for name, _, outside, *_, address in rows:
            if outside and address is None and name not in found and len(everywhere[name]) == 1:
                found[name], _ = min(everywhere[name]), refused.pop(name, None)
        own = {key: f"{found[name]:08X}" for name, key, *_ in rows if name in found}
        if own and source in first:
            sources[first[source]] = own
        elif own:
            refused = {**{name: "the source has no function with an address" for name in found}, **refused}
        open_ones += [f"{source}  {name}  {why}" for name, why in refused.items()]
    return {"commit": text["commit"], "sources": sources}, open_ones, file_of(version)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    build, tree = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    result, open_ones, file = make(build, tree)
    data = json.dumps(result, indent=0, sort_keys=True).encode("utf-8")
    file.write_bytes(gzip.compress(data, 9, mtime=0))
    (build / "data" / "without-address.txt").write_text("\n".join(open_ones) + "\n", encoding="utf-8")
    print(f"{sum(map(len, result['sources'].values()))} items of {len(result['sources'])} sources have an address, {len(open_ones)} have "
          "none (data/without-address.txt in the build)")


if __name__ == "__main__":
    main()
