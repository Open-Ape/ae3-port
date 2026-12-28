"""What a release may have in common with the game's discs, and why. release.py stops at everything else.

Tables are calculated here or read from the source of the port, so it is visible that they do not come from a disc. A run may also have zeros
in front of it and behind it: what lies beside a table differs from build to build.
"""
import codecs
import re
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

LEAST = 16  # a run that can be packed into fewer bytes says nothing: zeros with something between them, one value many times, counting up
PADDING = 'numbers and padding, fewer than 16 nonzero bytes'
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


def folders_for_all_languages():
    """Parts of paths in the game's archive, from the source of the port: what the European disc has once for all languages."""
    source = (ROOT / 'runtime/mods/files.cpp').read_text(encoding='utf-8')
    code = source[source.index('bool is_for_all_languages('):]
    return re.findall(r'"(/[^"]+)"', code[:code.index('\n}\n')])


def zlib_pieces():
    """What zlib 1.2.1 in the game and zlib 1.3.2 in the program both hold: the tables, calculated by the rules of RFC 1951 in the form that zlib's source
    gives them, and its messages."""
    def series(first, codes):  # (extra bits, first value) for each code of lengths or distances: so many codes with no extra bit, so many with one ...
        result, value = [], first
        for extra, count in codes:
            for _ in range(count):
                result.append((extra, value))
                value += 1 << extra
        return result

    def backwards(code, length):
        return int(f'{code:0{length}b}'[::-1], 2)

    def quick_table(codes, bits):
        """inffixed.h: for each possible look at the next bits what it is (op), how many of them belong to it, and its value."""
        table = [b''] * (1 << bits)
        for code, length, op, value in codes:
            for rest in range(1 << bits - length):
                table[rest << length | backwards(code, length)] = struct.pack('<BBH', op, length, value)
        return b''.join(table)

    lengths = series(3, [(0, 8), (1, 4), (2, 4), (3, 4), (4, 4), (5, 4)]) + [(0, 258)]
    distances = series(1, [(0, 4), *((extra, 2) for extra in range(1, 14))])
    fixed = [(48 + n, 8) if n < 144 else (400 + n - 144, 9) if n < 256 else (n - 256, 7) if n < 280 else (192 + n - 280, 8) for n in range(288)]
    meaning = [(0, n) for n in range(256)] + [(96, 0)] + [(16 + extra, value) for extra, value in lengths] + [(64, 0)] * 2
    order = [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15]

    crc = []
    for value in range(256):
        for _ in range(8):
            value = value >> 1 ^ (0xEDB88320 if value & 1 else 0)
        crc.append(value)

    def code_of(value, table):
        return max(n for n, (_, first) in enumerate(table) if first <= value)

    def numbers(form, values):
        return struct.pack(f'<{len(values)}{form}', *values)

    tables = [
        numbers('I', crc),
        numbers('H', order), numbers('B', order),
        numbers('H', [value for _, value in lengths]), numbers('H', [16 + extra for extra, _ in lengths]),
        numbers('H', [value for _, value in distances]), numbers('H', [16 + extra for extra, _ in distances] + [64, 64]),
        quick_table([(*code, *what) for code, what in zip(fixed, meaning)], 9),
        quick_table([(n, 5, 16 + extra, value) for n, (extra, value) in enumerate(distances)] + [(30, 5, 64, 0), (31, 5, 64, 0)], 5),
        b''.join(struct.pack('<2H', backwards(*code), code[1]) for code in fixed),
        b''.join(struct.pack('<2H', backwards(n, 5), 5) for n in range(30)),
        numbers('B', [code_of(d + 1, distances) for d in range(256)] + [0, 0] + [code_of((d << 7) + 1, distances) for d in range(2, 256)]),
        numbers('B', [code_of(n + 3, lengths) for n in range(256)]),
        numbers('I', [value - 3 for _, value in lengths[:-1]]), numbers('I', [value - 1 for _, value in distances]),
        numbers('I', [extra for extra, _ in lengths]), numbers('I', [extra for extra, _ in distances]), numbers('I', [0] * 16 + [2, 3, 7]),
    ]
    messages = ['need dictionary', 'stream end', 'file error', 'stream error', 'data error', 'insufficient memory', 'buffer error', 'incompatible version',
                'incorrect header check', 'unknown compression method', 'invalid window size', 'unknown header flags set', 'header crc mismatch', 'invalid block type',
                'invalid stored block lengths', 'too many length or distance symbols', 'invalid code lengths set', 'invalid bit length repeat',
                'invalid literal/lengths set', 'invalid distances set', 'invalid literal/length code', 'invalid distance code', 'invalid distance too far back',
                'incorrect data check', 'incorrect length check']
    authors = [' deflate 1.2.1 Copyright 1995-2003 Jean-loup Gailly ', ' inflate 1.2.1 Copyright 1995-2003 Mark Adler ',
               ' deflate 1.3.2 Copyright 1995-2026 Jean-loup Gailly and Mark Adler ', ' inflate 1.3.2 Copyright 1995-2026 Mark Adler ']
    return [piece.strip(b'\0') for piece in tables + [text.encode() for text in messages + authors]]


def made_of(data, pieces):
    """Whether these bytes are such pieces one after the other, with any number of zeros between them. The first and the last may be cut off."""
    whole = [piece for piece in pieces if len(piece) >= 8]
    if any(data.strip(b'\0') in piece for piece in pieces):
        return True
    open_places = {n for piece in pieces for n in range(1, min(len(piece), len(data)) + 1) if piece.endswith(data[:n])} | {0}
    done = set()
    while open_places:
        at = open_places.pop()
        done.add(at)
        while at < len(data) and not data[at]:
            at += 1
        rest = data[at:]
        if any(piece.startswith(rest) for piece in pieces):  # also if nothing is left
            return True
        open_places |= {at + len(piece) for piece in whole if rest.startswith(piece)} - done
    return False


ZLIB = 'tables (calculated) and messages of zlib: the game has version 1.2.1 in it, and the program around it version 1.3.2'
ZLIB_PIECES = zlib_pieces()

TABLES = [  # (what it is and where it comes from, the bytes)
    ('table for the check sum CRC-16, the same in every program that uses it (calculated)', crc16_table()),
    ('days of a year before each month, from the C library (calculated)', days_of_year()),
    ('the numbers 0, 1, 2, 3 ... (calculated)', struct.pack('<64I', *range(64))),
    ("the numbers 0, 1, 2, 3 ... as in the tables of the menu's font (calculated)", struct.pack('>512H', *range(512))),
    ("the ten room effects of the PlayStation's sound library, as published in psx-spx (sound/libsd.cpp)", room_effects()),
]

TEXTS = [  # (what it is and where it comes from, the texts). A run is explained if it has nothing but them; the first and the last may be cut off
    ('days and months in English, from the C library', 'Sunday Monday Tuesday Wednesday Thursday Friday Saturday January February March April May June July August '
                                                       'September October November December Sun Mon Tue Wed Thu Fri Sat Jan Feb Mar Apr Jun Jul Aug Sep Oct Nov Dec'.split()),
    ('first line of an XML file', ['<?xml version="1.0" encoding="UTF-8" standalone="yes"?>', '<?xml version="1.0" encoding="UTF-8"?>']),
    ('the notice of Lua 5.0 in its source', ['$Lua: Lua 5.0 Copyright (C) 1994-2003 Tecgraf, PUC-Rio $', '$Authors: R. Ierusalimschy, L. H. de Figueiredo & W. Celes $', '$URL: www.lua.org $']),
    ('names of classes of the standard C++ library, as every compiler writes them', [
        f'N10__cxxabiv1{len(name)}{name}E' for name in ('__class_type_info', '__si_class_type_info', '__vmi_class_type_info')] + [
        f'St{len(name)}{name}Ic{more}EE' for name, more in [(n, 'St11char_traitsIcE') for n in ('basic_streambuf', 'basic_filebuf', 'istreambuf_iterator', 'ostreambuf_iterator')]
        + [('basic_stringbuf', 'St11char_traitsIcESaIcE')]
        + [(n, f'St19{way}buf_iteratorIcSt11char_traitsIcEE') for n in ('num_get', 'num_put', 'time_get', 'time_put', 'money_get', 'money_put') for way in ('istream', 'ostream')]]),
    ("names of two functions of the PlayStation's movie library, as the source of ae3-decomp has them", ['_pictureSpatialScalableExtension', '_pictureTemporalScalableExtension']),
    ('the name of a file of the game that the port opens (runtime/program/regional_disc.cpp)', ['etc/monkeybook/monkeytext.bin.sz']),
    ('names of folders of the game, for which the port looks in the paths of mods (runtime/mods/files.cpp)', folders_for_all_languages()),
    ('what Windows says about a full drive, in a line of the log that docs/mods/FORMATS.md shows', ['There is not enough space on the disk']),
    ('names of two pictures of the fortune teller, as the source of ae3-decomp has them', ['fortune_12signs', 'fortune_synastry']),
]


FUNCTIONS = 'names of functions and classes of the game, as the source of ae3-decomp has them. The original program has them in its own messages'
FILES = 'names of files of the game'
CODE = re.compile(r'\w+|::|[*&~,()<>]| ')
BEFORE_A_NAME = {'static', 'virtual', 'const', 'unsigned', 'signed', 'struct'}
TYPES = {'void', 'bool', 'char', 'short', 'int', 'long', 'float', 'const', 'unsigned'}


def is_declaration(text):
    """A piece of a declaration in C++, as "void Animator::reservePostureArray(int)" or only "*, unsigned int, MonkeyDB::ModeID)", or one long name. In a sentence two
    words follow each other that cannot do that in a declaration."""
    parts = CODE.findall(text)
    if ''.join(parts) != text:
        return False
    for first, blank, second, behind in zip(parts, parts[1:], parts[2:], [*parts[3:], '']):
        if blank == ' ' and first.isidentifier() and second.isidentifier() and first not in BEFORE_A_NAME and behind not in ('::', '('):
            return False
    return '::' in parts or '(' in parts and bool(TYPES & set(parts)) or len(parts) == 1 and len(text) >= 20


XML_ATTRIBUTES = 'attributes in a longer XML tag of this mod, each value at most 16 characters'
XML_NAME = r'[A-Za-z_:][\w:.-]*'
XML_KEY = rf' +{XML_NAME} *= *'
# A match may start at the previous value's closing quote and end inside the next value.
XML_TAG = re.compile(rf"""(?:<{XML_NAME}|["'])(?:{XML_KEY}(?:"[^"<>]{{0,16}}"|'[^'<>]{{0,16}}'))+"""
                     rf"""(?: */?>|{XML_KEY}(?:"[^"<>]{{0,16}}|'[^'<>]{{0,16}}))?""")


MOD_NAMES = 'names and scene lines used in the source of this mod'
MOD_FILE = re.compile(r'((?:mods|ae3-modkit/examples)/[^/]+)/(source/.*\.(?:c|cpp|h|hpp)|code/.*\.o)$')
NAME = rb'!?[A-Za-z0-9_./-]+'
ANIMATION = rb'anim_tex_(?:node|mat|layer|mod_[uv])_\d+=' + NAME
SCENE = re.compile(rb'i3c geom=' + NAME + rb' parent=' + NAME + rb'|(?:i3r prio=-?\d+ start=-?\d+ end=-?\d+|' + ANIMATION + rb')(?: ' + ANIMATION + rb')*')


def mod_names(files):
    """For each source or object, whole names and scene lines quoted by that mod in this archive."""
    by_mod, result = {}, {}
    for path, data in files.items():
        if match := MOD_FILE.fullmatch(path):
            names = by_mod.setdefault(match[1], set())
            result[path] = data, names, b'"' if match[2].startswith('source/') else b'\0'
            if match[2].startswith('source/'):
                for text in re.findall(rb'"([^"\\\r\n]+)"', data):
                    if re.fullmatch(NAME, text) or SCENE.fullmatch(text):
                        names.add(text)
    return result


SHORT_TEXT = 'a few words in a longer sentence of this mod, fewer than 16 letters and at most half of it'


def letters(data):
    """How many letters a text has. Of {word|how to read it} only the word counts, also if an end is cut off. None if this is no text."""
    # Drop leading continuation bytes and let the decoder keep an unfinished last character.
    data = re.sub(rb'^[\x80-\xbf]{1,3}', b'', data)
    try:
        text, _ = codecs.utf_8_decode(data, 'strict', False)
    except UnicodeDecodeError:
        return None
    if not all(c.isprintable() or c in '\r\n\t' for c in text):
        return None
    return len(''.join(re.sub(r'\{([^{}|\uff5c]*)(?:[|\uff5c][^{}]*)?\}?|[|\uff5c]?[^{}]*\}', r'\1', text).split()))


def explanation(data, mod=None, start=0):
    """Why this run is no reason to worry; None if nobody has said so."""
    if packed(data) < LEAST:
        return NOTHING
    if len(data) - data.count(0) < 16:
        return PADDING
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
    if made_of(data, ZLIB_PIECES):
        return ZLIB
    if mod is not None:
        file, names, separator = mod
        # Words and rows that this mod goes on with in its own way. A whole text or a whole row of a disc stays refused, however short it is.
        at = start + data.find(core)
        end = file.find(separator, at + len(core))
        string = file[file.rfind(separator, 0, at) + 1:len(file) if end < 0 else end]
        few = letters(core)
        if few and few < 16 and 2 * few <= (letters(string) or 0):
            return SHORT_TEXT
        if len(core) < len(string) and b'=' in core:
            text = core.decode('utf-8', 'surrogateescape')
            if text.isprintable() and XML_TAG.fullmatch(text):
                return XML_ATTRIBUTES
        # The comparison can start or end partway through a name. Check the whole string in the file, including both ends.
        first = file.rfind(separator, 0, start + 1) + 1
        last = file.find(separator, start + len(data) - 1)
        whole = file[first:len(file) if last < 0 else last]
        if separator == b'"':
            return MOD_NAMES if b'"' not in data and whole in names else None
        return MOD_NAMES if whole and all(word in names for word in whole.split(b'\0') if word) else None
    text = core.strip().decode('latin1')
    if is_declaration(text):
        return FUNCTIONS
    return FILES if re.fullmatch(r'[\w.]+(?:/[\w.]+)+', text) else None
