"""Names of the decompilation and their PS2 addresses.

func_XXXXXXXX, D_XXXXXXXX and jtbl_XXXXXXXX carry the address in the name, also with an offset behind it
("D_006C6D70+0x20"). So does the table of virtual functions of a class that is named after it: _ZTV10C_006B1298.
All other names come from config/symbol_addrs.txt and config/cpp_symbols*.txt, and a few from game/fixes/names.txt.
The addresses are those of the American version, SCUS_975.01.
"""
import pathlib
import re

from . import mangling

ENTRY = re.compile(r"^\s*([A-Za-z_]\w*)\s*=\s*(0x[0-9A-Fa-f]+)\s*;(.*)$")
ADDRESS_NAME = re.compile(r"^(func|D|jtbl)_([0-9A-F]+)(?:\s*\+\s*(0x[0-9A-Fa-f]+|\d+))?$")
TABLE_NAME = re.compile(r"^_ZTV10C_([0-9A-F]{8})$")
END_OF_CODE = 0x00628258  # behind the last function of the original
MORE_NAMES = pathlib.Path(__file__).resolve().parents[2] / "game" / "fixes" / "names.txt"


class Symbols:
    """All names with a known address."""

    def __init__(self, addresses, kinds):
        self.addresses = addresses  # name -> address
        self.kinds = kinds          # name -> "func" or "data", where config/ says so
        self.by_address = None      # address -> names, made when somebody asks

    @classmethod
    def load(cls, tree, more=MORE_NAMES):
        config = pathlib.Path(tree) / "config"
        addresses, kinds = {}, {}
        for path in [config / "symbol_addrs.txt", *sorted(config.glob("cpp_symbols*.txt")), more]:
            for line in path.read_text(encoding="utf-8").splitlines():
                match = ENTRY.match(line)
                if match and match[1] not in addresses:
                    addresses[match[1]] = int(match[2], 16)
                    kind = re.search(r"\btype:(func|data)\b", match[3])
                    if kind:
                        kinds[match[1]] = kind[1]
        return cls(addresses, kinds)

    def plain_name(self, address):
        """What the sources call the function or variable with this address: its name in config/symbol_addrs.txt, or the one made of
        the address."""
        if self.by_address is None:
            self.by_address = {}
            for name, place in self.addresses.items():
                self.by_address.setdefault(place, []).append(name)
        named = [name for name in self.by_address.get(address, ()) if not name.startswith("_Z")]
        return named[0] if named else f"{'func' if address < END_OF_CODE else 'D'}_{address:08X}"

    def spellings(self, address):
        """All ways in which a source may write the name of a function where it defines it: also "Thing::~Thing" for a C++ name."""
        first = self.plain_name(address)
        encoded = [name for name in self.by_address.get(address, ()) if name.startswith("_Z")]
        readable = [text.split("(")[0] for text in mangling.readable(encoded).values()] if encoded else []
        parts = [text.rsplit("::", 1)[1] for text in readable if "::" in text]
        return list(dict.fromkeys([first, f"func_{address:08X}", *readable, *parts]))

    def address(self, name):
        """The PS2 address of a name, or None."""
        match = ADDRESS_NAME.match(name)
        if match:
            return int(match[2], 16) + (int(match[3], 0) if match[3] else 0)
        if name in self.addresses:
            return self.addresses[name]
        match = TABLE_NAME.match(name)
        return int(match[1], 16) if match else None
