"""Finds everything that a file has in common with the game's disc: every run of 32 or more equal bytes.

    python tools/disc_compare.py <image of the disc> <file>...

Any of the three discs will do: American, European or Japanese. It counts twice: as it lies in the image, and with each packed file of the game's
archive unpacked. Used by release.py, which makes no archive while there is a run that nobody has explained. Needs numpy.

How it works: a common run of 32 bytes has 16 bytes in it that begin at a multiple of 16 on the disc. So the sums of all such pieces of the disc
are looked up among the sums of all pieces of the files, wherever these begin, and what is found is compared byte by byte and made longer in
both directions. A piece that only repeats up to eight bytes would be found everywhere; instead of it, the two pieces are looked up that end
such a repetition. So nothing is missed but runs that consist of nothing else, and those are counted as `repeats`.
"""
import struct
import sys
import zlib

import numpy

SHORTEST = 32
PIECE = 16
SECTOR = 2048
AT_ONCE = 64 << 20
AROUND = 512  # bytes on each side that are compared at first; a longer run is followed to its end


class Run:
    """A run of a file that is on the disc as well: where it begins, its bytes, and one place on the disc."""

    def __init__(self, start, data, place):
        self.start, self.data, self.place = start, data, place

    @property
    def end(self):
        return self.start + len(self.data)

    @property
    def period(self):
        """After so many bytes it repeats itself, 0 if it does not within 16."""
        return next((p for p in (1, 2, 4, 8, 16) if self.data[p:] == self.data[:-p]), 0)


def _mix(low, high):
    with numpy.errstate(over='ignore'):
        key = low * numpy.uint64(0x9E3779B97F4A7C15) ^ (high + numpy.uint64(0x7F4A7C15F39CC060)) * numpy.uint64(0xC2B2AE3D27D4EB4F)
        return key ^ key >> numpy.uint64(31)


def _pieces_at(data, places):
    """The sums of the 16 bytes at these places, and which of them do not repeat themselves after eight."""
    view = numpy.lib.stride_tricks.sliding_window_view(data, PIECE)[places]
    words = numpy.ascontiguousarray(view).view('<u8')
    return _mix(words[:, 0], words[:, 1]), words[:, 0] != words[:, 1]


class Files:
    """The files to be checked, prepared for looking pieces up."""

    BITS = 30

    def __init__(self, files):
        self.names, self.starts, parts, at = [], [], [], 0
        for name, data in files:
            self.names.append(name)
            self.starts.append(at)
            parts += [data, b'\0' * PIECE]
            at += len(data) + PIECE
        self.data = b''.join(parts)
        self.ends = [start + len(data) for start, (_, data) in zip(self.starts, files)]
        array = numpy.frombuffer(self.data, numpy.uint8)
        keys, places = [], []
        for start in range(0, len(array) - PIECE + 1, 1 << 22):
            here = numpy.arange(start, min(start + (1 << 22), len(array) - PIECE + 1))
            key, useful = _pieces_at(array, here)
            keys.append(key[useful])
            places.append(here[useful].astype(numpy.uint32))
        keys, places = numpy.concatenate(keys), numpy.concatenate(places)
        order = numpy.argsort(keys, kind='stable')
        self.keys, self.places = keys[order], places[order]
        self.marks = numpy.zeros(1 << self.BITS - 3, numpy.uint8)
        bit = self.keys >> numpy.uint64(64 - self.BITS)
        numpy.bitwise_or.at(self.marks, bit >> numpy.uint64(3), (1 << (bit & numpy.uint64(7))).astype(numpy.uint8))

    def known(self, keys):
        """Which of these sums some piece of the files has."""
        bit = keys >> numpy.uint64(64 - self.BITS)
        maybe = numpy.flatnonzero(self.marks[bit >> numpy.uint64(3)] >> (bit & numpy.uint64(7)).astype(numpy.uint8) & 1)
        at = numpy.searchsorted(self.keys, keys[maybe])
        at[at == len(self.keys)] = 0
        return maybe[self.keys[at] == keys[maybe]]

    def places_of(self, key):
        return self.places[numpy.searchsorted(self.keys, key):numpy.searchsorted(self.keys, key, 'right')]


class Comparison:
    def __init__(self, files):
        self.files = Files(files)
        self.best = {}  # {(start, end) in the files put together: place on the disc}
        self.seen = set()  # surroundings on the disc that have been compared already
        self.compared = 0  # bytes of the disc

    def look_through(self, data, place):
        """`place` turns a distance in `data` into words."""
        if len(data) < SHORTEST:
            return
        self.compared += len(data)
        array = numpy.frombuffer(data, numpy.uint8)
        whole = len(array) // PIECE
        words = array[:whole * PIECE].view('<u8').reshape(-1, 2)
        repeats = words[:, 0] == words[:, 1]
        useful = numpy.flatnonzero(~repeats)
        found = useful[self.files.known(_mix(words[useful, 0], words[useful, 1]))] * PIECE
        # Where a repetition ends: the first byte that breaks it, with the 15 before it; and the same backwards.
        inside = numpy.flatnonzero(repeats)
        borders = []
        for step in (1, -1):
            beside = inside + step
            there = inside[(beside >= 0) & (beside < whole)]
            there = there[(words[there + step] != words[there]).any(axis=1)]
            differ = (array[:whole * PIECE].reshape(-1, PIECE)[there + step] != array[:whole * PIECE].reshape(-1, PIECE)[there])
            if step == 1:
                borders.append((there + 1) * PIECE + differ.argmax(axis=1) - (PIECE - 1))
            else:
                borders.append(there * PIECE - 1 - differ[:, ::-1].argmax(axis=1))
        borders = numpy.concatenate(borders)
        borders = borders[(borders >= 0) & (borders <= len(array) - PIECE)]
        if len(borders):
            key, useful = _pieces_at(array, borders)
            borders, key = borders[useful], key[useful]
            found = numpy.concatenate([found, borders[self.files.known(key)]])
        for at in found.tolist():
            self._compare(data, at, place)

    def _compare(self, data, at, place):
        around = data[max(0, at - SHORTEST):at + PIECE + SHORTEST]
        if around in self.seen and at >= SHORTEST:
            # The same surroundings again. A run that goes further than them is looked at again from its next piece.
            before, piece = SHORTEST, SHORTEST + PIECE
            if not self._goes_through(around, before, piece):
                return
        self.seen.add(around)
        array = numpy.frombuffer(data[at:at + PIECE], '<u8')
        key = _mix(array[:1], array[1:])[0]
        mine = self.files.data
        for there in self.files.places_of(key).tolist():
            if mine[there:there + PIECE] != data[at:at + PIECE]:
                continue
            back = 0
            while back < min(there, at) and mine[there - back - 1] == data[at - back - 1]:
                back += 1
            on = PIECE
            while there + on < len(mine) and at + on < len(data) and mine[there + on] == data[at + on]:
                on += 1
            if back + on >= SHORTEST and (there - back, there + on) not in self.best:
                self.best[there - back, there + on] = place(at - back)

    def _goes_through(self, around, before, piece):
        key, _ = _pieces_at(numpy.frombuffer(around, numpy.uint8), numpy.array([before]))
        return any(self.files.data[there - SHORTEST:there + PIECE + SHORTEST] == around for there in self.files.places_of(key[0]).tolist())

    def runs(self):
        """{name of a file: its runs in order}. A run that lies in a longer one is left out."""
        result = {name: [] for name in self.files.names}
        for name, start, end in zip(self.files.names, self.files.starts, self.files.ends):
            last = 0
            for (a, b), place in sorted(((r, p) for r, p in self.best.items() if start <= r[0] < end), key=lambda r: (r[0][0], -r[0][1])):
                b = min(b, end)
                if b > last and b - a >= SHORTEST:
                    result[name].append(Run(a - start, self.files.data[a:b], place))
                    last = b
        return result


# ---- The disc

def _number(data, at, size=4):
    return int.from_bytes(data[at:at + size], 'little')


def files_of_disc(image):
    """[(name, first byte, size)] of the ISO file, for its first folder and those in it."""
    def read(at, size):
        image.seek(at)
        return image.read(size)

    def folder(sector, size, path):
        data, at = read(sector * SECTOR, size), 0
        while at + 33 < len(data):
            length = data[at]
            if not length:
                at = (at // SECTOR + 1) * SECTOR
                continue
            name = data[at + 33:at + 33 + data[at + 32]]
            where, long = _number(data, at + 2), _number(data, at + 10)
            if name not in (b'\0', b'\1'):
                name = path + name.split(b';')[0].decode('latin1')
                if data[at + 25] & 2:
                    folder(where, long, name + '/')
                else:
                    result.append((name, where * SECTOR, long))
            at += length

    result = []
    first = read(16 * SECTOR, SECTOR)
    if first[:6] != b'\1CD001':
        raise ValueError('this is not the image of a disc')
    folder(_number(first, 158), _number(first, 166), '')
    return sorted(result, key=lambda f: f[1])


def packed_files(image, archive):
    """[(name, first byte in the image, size)] of what lies packed in the game's archive (host/src/vfi.cpp explains it)."""
    image.seek(archive)
    head = image.read(32)
    if head[:4] != b'VFI\0':
        raise ValueError('DATA.BIN is not the archive that is known here')
    image.seek(archive)
    head = image.read(_number(head, 8) * SECTOR)
    count, table = _number(head, 16, 2), _number(head, 20)

    def text(at):
        return head[at:head.index(b'\0', at)].decode('latin1')

    entries = (table + 4 * _number(head, 34 + 4 * i, 2) for i in range(count))
    return sorted((text(e + 12), archive + _number(head, e + 4) * SECTOR, _number(head, e + 8)) for e in entries if text(e + 12).endswith('.sz'))


def unpacked(data):
    whole = zlib.decompress(data[4:], -15)
    if len(whole) != _number(data, 0):
        raise ValueError('a packed file of the disc is not as long as it says')
    return whole


def compare(disc, files, say=lambda text: None):
    """{name: runs} for [(name, bytes)], against the image of the disc, and how many bytes of the disc were looked through."""
    work = Comparison(files)
    with open(disc, 'rb') as image:
        contents = files_of_disc(image)

        def place(at):
            name, first, size = next((f for f in reversed(contents) if f[1] <= at), ('the directory', 0, 0))
            return f'{name}+{at - first:X}' if at < first + size else f'behind {name}'

        image.seek(0)
        start, rest = 0, b''
        while block := image.read(AT_ONCE):
            data, before = rest + block, start - len(rest)
            work.look_through(data, lambda at: place(before + at))
            rest, start = data[-(1 << 16):], start + len(block)
            say(f'{start >> 20} MB of the image')
        archive = next((f for f in contents if f[0] == 'DATA.BIN'), None)
        if archive:
            packed = packed_files(image, archive[1])
            for name, first, size in packed:
                image.seek(first)
                work.look_through(unpacked(image.read(size)), lambda at: f'{name} unpacked+{at:X}')
            say(f'{len(packed)} packed files')
    return work.runs(), work.compared


def shown(data, most=48):
    return ''.join(chr(c) if 32 <= c < 127 else '.' for c in data[:most]) + ('...' if len(data) > most else '')


def main():
    if len(sys.argv) < 3:
        return print(__doc__.split('\n\n')[1])
    files = []
    for name in sys.argv[2:]:
        with open(name, 'rb') as file:
            files.append((name, file.read()))
    runs, compared = compare(sys.argv[1], files, lambda text: print(f'\r{text}   ', end='', file=sys.stderr))
    print(file=sys.stderr)
    print(f'{compared:,} bytes of the disc looked through')
    for name, found in runs.items():
        repeats = [r for r in found if r.period]
        print(f'{name}: {len(found)} runs of {SHORTEST} bytes or more, {sum(len(r.data) for r in found):,} bytes; {len(repeats)} of them repeat themselves')
        for r in found:
            print(f'  {r.start:8X}  {len(r.data):6}  {"repeats " + str(r.period) if r.period else "":10}  {r.place:40}  {r.data[:24].hex(" ")}  {shown(r.data)}')


if __name__ == '__main__':
    main()
