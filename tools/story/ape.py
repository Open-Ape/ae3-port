"""What the game keeps in its memory, by the addresses of the console: scene, part of the stage, named values, objects, the player."""

import bisect, json, math, struct


class Places:
    """All addresses in these scripts are those of the American version. where(address) is the same place in the version that runs. The game image knows it (runtime/image.h)."""

    def __init__(s):
        s.single, s.parts = {}, {'text': [], 'data': []}

    def read(s, game):  # the content of game.json
        places = game.get('places', {})
        s.single = {int(k, 16): int(v, 16) for k, v in places.get('single', {}).items()}
        s.parts = {k: [(int(a, 16), d) for a, d in places.get(k, [])] for k in ('text', 'data')}

    def __call__(s, address):
        if address in s.single:
            return s.single[address]
        parts = s.parts['data'] if s.parts['data'] and address >= s.parts['data'][0][0] else s.parts['text']
        if not parts:
            return address
        distance = parts[max(0, bisect.bisect_right(parts, address, key=lambda p: p[0]) - 1)][1]
        if distance is None:
            raise ValueError('this version of the game has nothing like %08X' % address)
        return address + distance


where = Places()


class Memory:  # a memory image
    def __init__(s, file=None):
        s.b = open(file, 'rb').read() if file else b''

    def read(s, a, n):
        a &= 0x1FFFFFFF
        return s.b[a : a + n]


class Ape:
    def __init__(s, mem):
        s.m = mem
        s.classes = {}

    def rd(s, a, n):
        return s.m.read(a, n)

    def u8(s, a):
        return s.rd(a, 1)[0]

    def u32(s, a):
        return struct.unpack('<I', s.rd(a, 4))[0]

    def i32(s, a):
        return struct.unpack('<i', s.rd(a, 4))[0]

    def f32(s, a):
        return struct.unpack('<f', s.rd(a, 4))[0]

    def vec(s, a):
        return struct.unpack('<3f', s.rd(a, 12))

    def text(s, a, n=32):
        return s.rd(a, n).split(b'\0')[0].decode('latin1')

    def ok(s, a):
        return 0x100000 <= (a & 0x1FFFFFFF) < 0x2000000 and not a & 3

    # --- scene and area
    def scene(s):
        p = s.u32(where(0x635530))
        return s.u32(p) if s.ok(p) else 0

    def scene_object(s):
        return s.u32(where(0x635530))

    def area(s):
        return s.text(where(0x6478F0))

    def request(s):
        return s.text(where(0x772030))

    # --- named values: 'saved' lie in the save file, 'stage' only as long as a stage, 'system' as long as the program runs
    TABLES = {'system': 0x73F800, 'saved': 0x73F810, 'stage': 0x73F820}

    def values(s, which, names=False):
        o = s.u32(where(s.TABLES[which]))
        r = {}
        if not s.ok(o):
            return r
        t = s.u32(o + (4 if names else 0))
        if not s.ok(t):
            return r
        for b in struct.unpack('<128I', s.rd(t, 512)):
            for _ in range(500):
                if not s.ok(b):
                    break
                n = s.rd(b, 0x28)
                key = n[:32].split(b'\0')[0].decode('latin1')
                v, b = struct.unpack('<II', n[32:40])
                if s.ok(v):
                    r[key] = (v, s.text(v) if names else s.i32(v))
        return r

    def value(s, which, key, names=False):
        v = s.values(which, names).get(key)
        return v[1] if v else None

    # --- the player's things (0x00649910): PlayerStatus in game/player/settings.h
    STATUS = property(lambda s: where(0x649910))

    def character(s):
        return s.i32(s.STATUS)

    def lives(s):
        return s.i32(s.STATUS + 4)

    def life(s):
        return s.f32(s.STATUS + 8)

    def chips(s):
        return s.i32(s.STATUS + 0xC4)

    def gadgets(s):
        return struct.unpack('<12i', s.rd(s.STATUS + 0x3C, 48))

    def assigned(s):
        return struct.unpack('<4i', s.rd(s.STATUS + 0x6C, 16))

    def current(s):
        return s.i32(s.STATUS + 0x7C)

    def caught(s):
        b = s.rd(s.STATUS + 0xCC, 0x23A)
        return [i for i, v in enumerate(b) if v]

    # --- objects of the stage
    def entities(s):
        t = s.u32(where(0x647A5C))
        r = []
        if not s.ok(t):
            return r
        for p in struct.unpack('<256I', s.rd(t + 8, 1024)):
            if s.ok(p):
                h = s.rd(p, 0x58)
                if len(h) < 0x58:
                    continue
                name = h[0x10:0x30].split(b'\0')[0].decode('latin1')
                x, y, z = struct.unpack('<3f', h[0x30:0x3C])
                c, size, kind, state = struct.unpack('<IIii', h[0x40:0x50])
                if c not in s.classes:
                    s.classes[c] = s.text(c) if s.ok(c & ~3) else '?'
                r.append({'at': p, 'name': name, 'class': s.classes[c], 'pos': (x, y, z), 'kind': kind, 'state': state})
        return r

    def find(s, cls=None, name=None):
        return [e for e in s.entities() if (cls is None or e['class'] == cls) and (name is None or e['name'] == name) and e['state'] < 2]

    def body(s, e=None):  # PlayerBody
        e = e or next(iter(s.find('Player')), None)
        if not e:
            return 0
        p = s.u32(e['at'] + 0x58)
        return s.u32(p + 0x40) if s.ok(p) else 0

    def place(s, b):
        x, _, z = s.vec(b + 0x20)
        return (x, s.f32(b + 0x5C), z)

    def action(s, b):
        return s.i32(b + 0x840)

    def stages(s):
        n = s.i32(where(0x691FDC))
        a = s.u32(where(0x691FD8))
        r = []
        if not s.ok(a) or not 0 < n < 100:
            return r
        for i in range(n):
            q = a + i * 0x40
            first = s.u32(q + 0x20)
            r.append((s.text(q), s.text(first) if s.ok(first) else '', s.i32(q + 0x28), s.i32(q + 0x2C)))
        return r


if __name__ == '__main__':
    import sys

    a = Ape(Memory(sys.argv[1]))
    print('scene %08X' % a.scene(), 'area', a.area(), 'request', repr(a.request()))
    print(
        'character',
        a.character(),
        'lives',
        a.lives(),
        'life',
        a.life(),
        'chips',
        a.chips(),
        'gadgets',
        a.gadgets(),
        'assigned',
        a.assigned(),
        'current',
        a.current(),
    )
    print('caught', a.caught())
    for w in a.TABLES:
        print(w, {k: v[1] for k, v in a.values(w).items()})
        print(w, {k: v[1] for k, v in a.values(w, True).items()})
    for e in a.entities():
        print(
            '%08X %-20s %-26s kind %d state %d  %s' % (e['at'], e['class'], e['name'], e['kind'], e['state'], '%.1f %.1f %.1f' % e['pos'])
        )
    b = a.body()
    print('body %08X' % b, a.place(b) if b else '', a.action(b) if b else '')
    print(a.stages()[:40])
