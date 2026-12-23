"""What a release may have in common with the game's disc, and why. release.py stops at everything else.

Tables are calculated here or read from the source of the port, so it is visible that they do not come from the disc. A run may also have zeros
in front of it and behind it: what lies beside a table differs from build to build.
"""
import re
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

LEAST = 16  # a run that can be packed into fewer bytes says nothing: zeros with something between them, one value many times, counting up
NOTHING = f'nothing in it: it can be packed into fewer than {LEAST} bytes'


def packed(data):
    """In how many bytes this can be said: zlib's packing, of the bytes or of the steps from one to the next."""
    def size(of):
        pack = zlib.compressobj(9, zlib.DEFLATED, -15)
        return len(pack.compress(of) + pack.flush())
    return min(size(data), size(bytes((b - a) & 255 for a, b in zip(b'\0' + data, data))))


def crc16_table():
    values = []
    for value in range(256):
        for _ in range(8):
            value = value >> 1 ^ (0x8408 if value & 1 else 0)
        values.append(value)
    return struct.pack('<256H', *values)


def days_of_year():
    total, sums = 0, []
    for days in (0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31):
        total += days
        sums.append(total)
    return struct.pack('<13I', *sums)


def room_effects():
    """The ten settings of the sound chip's echo, from the source of the port."""
    source = (ROOT / 'sound/libsd.cpp').read_text(encoding='utf-8')
    table = source[source.index('constexpr Preset presets[10] = {'):]
    rows = re.findall(r'\{([^{}]*)\}', table[:table.index('};')])
    return b''.join(struct.pack(f'<{len(n)}H', *n) for n in ([int(x, 16) for x in re.findall(r'0x[0-9A-Fa-f]+', row)] for row in rows) if n)


TABLES = [  # (what it is and where it comes from, the bytes)
    ('table for the check sum CRC-16, the same in every program that uses it (calculated)', crc16_table()),
    ('days of a year before each month, from the C library (calculated)', days_of_year()),
    ('the numbers 0, 1, 2, 3 ... (calculated)', struct.pack('<64I', *range(64))),
    ("the ten room effects of the PlayStation's sound library, as published in psx-spx (sound/libsd.cpp)", room_effects()),
]

TEXTS = [  # (what it is and where it comes from, the texts). A run is explained if it has nothing but them; the first and the last may be cut off
    ('days and months in English, from the C library', 'Sunday Monday Tuesday Wednesday Thursday Friday Saturday January February March April May June July August '
                                                       'September October November December Sun Mon Tue Wed Thu Fri Sat Jan Feb Mar Apr Jun Jul Aug Sep Oct Nov Dec'.split()),
    ('first line of an XML file', ['<?xml version="1.0" encoding="UTF-8" standalone="yes"?>', '<?xml version="1.0" encoding="UTF-8"?>']),
    ('the notice of Lua 5.0 in its source', ['$Lua: Lua 5.0 Copyright (C) 1994-2003 Tecgraf, PUC-Rio $', '$Authors: R. Ierusalimschy, L. H. de Figueiredo & W. Celes $', '$URL: www.lua.org $']),
    ('the notices of zlib 1.2.1 in its source', [' deflate 1.2.1 Copyright 1995-2003 Jean-loup Gailly ', ' inflate 1.2.1 Copyright 1995-2003 Mark Adler ']),
    ('names of classes of the standard C++ library, as every compiler writes them', [
        f'N10__cxxabiv1{len(name)}{name}E' for name in ('__class_type_info', '__si_class_type_info', '__vmi_class_type_info')] + [
        f'St{len(name)}{name}Ic{more}EE' for name, more in [(n, 'St11char_traitsIcE') for n in ('basic_streambuf', 'basic_filebuf', 'istreambuf_iterator', 'ostreambuf_iterator')]
        + [('basic_stringbuf', 'St11char_traitsIcESaIcE')]
        + [(n, f'St19{way}buf_iteratorIcSt11char_traitsIcEE') for n in ('num_get', 'num_put', 'time_get', 'time_put', 'money_get', 'money_put') for way in ('istream', 'ostream')]]),
    ("names of two functions of the PlayStation's movie library, as the source of ae3-decomp has them", ['_pictureSpatialScalableExtension', '_pictureTemporalScalableExtension']),
    ('names of two pictures of the fortune teller, as the source of ae3-decomp has them', ['fortune_12signs', 'fortune_synastry']),
]


def explanation(data):
    """Why this run is no reason to worry; None if nobody has said so."""
    if packed(data) < LEAST:
        return NOTHING
    core = data.strip(b'\0')
    for name, table in TABLES:
        if core in table or data in table:
            return name
    words = [word for word in re.split(rb'[\0\n]+', data) if word]
    for name, texts in TEXTS:
        texts = [text.encode() for text in texts]
        if len(words) == 1:
            known = any(words[0] in text for text in texts)
        else:
            known = any(t.endswith(words[0]) for t in texts) and all(word in texts for word in words[1:-1]) and any(t.startswith(words[-1]) for t in texts)
        if known:
            return name
    return None
