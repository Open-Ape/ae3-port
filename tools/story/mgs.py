"""Mesal Gear Solid, from one of its parts (area=mgs2_a) through its doors. See README.md."""

from tour import *


def snake(g):
    return next(iter(g.find('MGSPlayer')), None) if g.in_field() else None


def put(g, x, y, z):
    p = snake(g)
    if p:
        g.wf32(p['at'] + 0x30, x, y, z)


def play(g, n):
    r = g.random
    end = g.f + n
    a = g.area()
    while g.f < end and g.in_field() and g.area() == a:
        l = (r.choice((0, 64, 128, 200, 255)), r.choice((0, 64, 128, 200, 255))) if r.random() < 0.8 else (128, 128)
        kk = [x for x in ('r1', 'r2', 'l1', 'l2', 'l3', 'r3', 'circle', 'cross', 'square', 'triangle') if r.random() < 0.13]
        for i in range(r.choice((10, 20, 30, 45))):
            if g.life() < 60:
                g.wf32(g.STATUS + 8, 100.0)
            yield pad(*(kk if i < 6 else ()), l=l)


def walk(g, each):
    seen = []
    tried = {}
    for _ in range(200):
        if not snake(g):
            yield from press(g, CROSS, after=56)
            continue
        a = g.area()
        if a not in seen:
            seen.append(a)
            yield from wait(g, 200)
            ds = g.doors()
            p = snake(g)
            g.say(
                'part',
                a,
                'at',
                p and p['pos'],
                'others',
                sorted({e['class'] for e in g.entities()})[:30],
                'doors',
                [(d['name'], d['to'], d['until'], d['clear']) for d in ds],
            )
            yield from play(g, each)
            for i in range(8):
                es = [e for e in g.entities() if e['kind'] in (3, 4, 6) and abs(e['pos'][0]) < 20000 and any(e['pos'])]
                if not es or not snake(g):
                    break
                e = g.random.choice(es)
                x, y, z = e['pos']
                t = g.random.random() * 6.28
                put(g, x + 25 * math.sin(t), y + 2, z + 25 * math.cos(t))
                yield from play(g, 160)
            continue
        ds = [d for d in g.doors() if d['to'] != a] or g.doors()
        ds.sort(key=lambda d: (d['to'] in seen, tried.get((a, d['name']), 0)))
        if not ds:
            yield from play(g, 600)
            continue
        d = ds[0]
        tried[(a, d['name'])] = tried.get((a, d['name']), 0) + 1
        f = g.f
        if tried[(a, d['name'])] > 2:
            g.say('no way on from', a, 'through', d['name'], d['to'], d['until'])
            yield from play(g, 600)
        if tried[(a, d['name'])] > 3:
            break
        if d['until']:
            trigger(g, d['until'])
        x, y, z = d['box']
        put(g, x, y, z)
        yield from until(g, lambda: g.area() != a, 240)
        if g.area() == a:
            yield from play(g, 200)
    g.say('parts seen', ' '.join(seen))


if __name__ == '__main__':
    name = sys.argv[1]
    o = dict(a.split('=', 1) for a in sys.argv[2:])
    g = Story(
        name,
        cards=o['cards'],
        skip=True,
        seed=int(o.get('seed', '1')),
        pictures=int(o.get('pictures', '300')),
        date=o.get('date', '2026-12-29 09:00:00').replace('_', ' '),
    )

    def all_():
        yield from from_save(g, int(o['file']))
        yield from go_on(g, 6000, 'the hub')
        unlock(g)
        for t in range(10):
            if g.scene() != where(0x6ADE10):
                break
            if not g.free():
                yield from go_on(g, 1500, 'the talk at the desk')
            r = g.find('RangeSwitch', 'into_hgame')
            b = g.free()
            if not r or not b:
                continue
            x, y, z = r[0]['pos']
            g.move(x + 40, y + 1, z, b)
            yield from wait(g, 50)
            b = g.free()
            if not b:
                continue
            g.move(x, y + 1, z, b)
            yield from until(g, lambda: not g.free(), 500)
            yield from wait(g, 140)
            yield from press(g, CROSS, after=80)
            yield from press(g, 'left', after=40)
            yield from press(g, CROSS, after=200)
        g.say('left the hub: scene %08X' % g.scene())
        named = []
        if 'area' in o:  # begins in another part: the table of the stages names it
            for x in (where(0x6F9190), where(0x6F91F0), where(0x6FD8C0), where(0x701010), where(0x7012E0), g.u32(g.u32(where(0x691FD8)) + 0x40 + 0x20)):
                if g.ok(x) and g.text(x) == 'mgs1_a':
                    g.wr(x, o['area'].encode() + b'\0')
                    named.append(x)
                    g.say('writes', o['area'], 'at %08X' % x)
        f = g.f
        while not (g.in_field() and g.area().startswith('mgs')) and g.f - f < 16000:
            yield from press(g, ('start', CROSS, CROSS)[(g.f // 60) % 3], hold=4, after=56)
        for x in named:  # the game looks its first part up by this name when the way leads back into it
            g.wr(x, b'mgs1_a\0')
        g.say('in the game: scene %08X' % g.scene(), g.area())
        yield from walk(g, int(o.get('each', '300')))

    g.play(all_())
