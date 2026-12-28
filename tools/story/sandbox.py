"""Gadgets, costumes, vehicles and enemies in the stages, with everything unlocked. See README.md."""

from story import *

GADGETS = [1, 2, 3, 4, 5, 6, 7]
COSTUMES = [1, 2, 3, 4, 5, 6, 7]


def own_all(g):
    g.wu32(g.STATUS + 0x1C, *([2] * 8))
    g.wu32(g.STATUS + 0x3C, 1, *([2] * 11))
    g.wu32(g.STATUS + 0x84, 9, 9, 9)
    g.wu32(g.STATUS + 0xA0, *([2] * 4))
    g.wu32(g.STATUS + 0xB4, *([2] * 4))


def value(g, which, key, v, names=False):
    x = g.values(which, names).get(key)
    if not x:
        return False
    if names:
        b = v.encode().ljust(32, b'\0')
        g.wr(x[0], b)
    else:
        g.wu32(x[0], v)
    return True


def near(g, kinds=('Monkey', 'Enemy'), d=25):
    """to something that lives"""
    b = g.free()
    es = [e for e in g.entities() if e['class'] in kinds and e['state'] < 2 and abs(e['pos'][0]) < 20000 and any(e['pos'])]
    if b and es:
        x, y, z = g.random.choice(es)['pos']
        a = g.random.random() * 6.28
        g.move(x + d * math.sin(a), y + 2, z + d * math.cos(a), b)


def swing(g, n, button=None):
    """moves, jumps, and the right stick in all ways: held, turned, flicked"""
    r = g.random
    end = g.f + n
    area = g.area()
    t = 0
    while g.f < end and g.in_field() and g.area() == area:
        way = r.choice(('hold', 'turn', 'flick', 'aim', 'none'))
        l = (r.choice((0, 64, 128, 200, 255)), r.choice((0, 64, 128, 200, 255))) if r.random() < 0.7 else (128, 128)
        a = r.random() * 6.28
        kk = [x for x in ('r1', 'r2', 'l1', 'l3', 'r3') if r.random() < 0.15]
        if button and r.random() < 0.3:
            kk.append(button)
        for i in range(r.choice((20, 40, 60))):
            t += 1
            care(g)
            c = a + (i * 0.5 if way == 'turn' else i * 0.05 if way == 'aim' else 0)
            on = way in ('hold', 'turn', 'aim') or (way == 'flick' and i % 12 < 4)
            yield pad(*(kk if i < 5 else ()), l=l, r=(128 + 127 * math.sin(c), 128 + 127 * math.cos(c)) if on else (128, 128))


ANGLE = {1: 0, 2: 45, 3: 90, 4: 135, 5: 225, 6: 270, 7: 315}  # where the choice shows it, from the top to the right


def costume(g, c, quick=False):
    """L2 and the choice, or L2 alone for the one that is set as the quick one"""
    for t in range(3):
        own_all(g)
        value(g, 'saved', 'quick_costume_flag', 1 if quick else 0)
        value(g, 'saved', 'quick_costume_type', c)
        g.wu32(g.STATUS + 0x10, 0)
        g.wf32(g.STATUS + 0x14, 100.0, 100.0)
        yield from wait(g, 40)
        b = g.free()
        if not b:
            yield from go_on(g, 2000, 'before a costume')
            continue
        yield from press(g, 'r1', 'r2', hold=5, after=0)
        if (yield from until(g, lambda: g.action(g.body()) == 43, 60)):
            yield from wait(g, 50)
            a = math.radians(ANGLE[c])
            l = (128 + 127 * math.sin(a), 128 - 127 * math.cos(a))
            for i in range(30):
                yield pad(l=l)
            for i in range(4):
                yield pad(CROSS, l=l)
        if (yield from until(g, lambda: g.i32(g.STATUS + 0xC) == c, 300)):
            break
        if g.action(g.body()) == 43:
            yield from press(g, TRIANGLE, after=60)
    yield from until(g, lambda: g.free() and g.action(g.body()) != 43, 600)
    return g.i32(g.STATUS + 0xC) == c


def tour(g, each):
    own_all(g)
    yield NONE
    near(g)
    yield NONE
    for q in GADGETS:
        if not g.in_field():
            return
        own_all(g)
        g.wu32(g.STATUS + 0x6C, q, 2, 4, 1)
        yield NONE
        if not g.free():
            yield from go_on(g, 2000, 'before a gadget')
        yield from press(g, 'circle', after=10)
        if q == 5:
            for p in (0, 1, 2):
                g.wu32(g.STATUS + 0x80, p)
                g.wu32(g.STATUS + 0x84, 9, 9, 9)
                near(g)
                yield from swing(g, each // 3, 'l1')
        else:
            near(g, d=35 if q == 3 else 20)
            yield from swing(g, each)
    for c in COSTUMES:
        if not g.in_field():
            return
        if not g.free():
            yield from go_on(g, 2000, 'before a costume')
        ok = yield from costume(g, c, quick=c % 2 == 0 and g.random.random() < 0.5)
        g.say('costume', c, 'worn' if ok else 'NOT worn, wears %d' % g.i32(g.STATUS + 0xC))
        near(g)
        yield from swing(g, each, 'circle')
        near(g)
        for k in ('cross', 'square', 'triangle', 'circle'):
            yield from press(g, k, after=6)
            near(g)
            yield from swing(g, each // 4, k)
        g.wu32(g.STATUS + 0x10, 0)
        g.wf32(g.STATUS + 0x10, 1.0)
        yield from until(g, lambda: g.i32(g.STATUS + 0xC) == 0, 400)


def die(g):
    """no energy left; the second time no life left either"""
    b = g.free()
    if not b:
        return
    g.wf32(g.STATUS + 8, 0.0)
    g.say('energy 0, lives', g.lives())
    n = g.lives()
    yield from until(g, lambda: g.lives() < n or not g.in_field(), 1500)
    yield from go_on(g, 3000, 'the lost life')


def sandbox(g, stages, each, parts, who):
    first = True
    for st in stages:
        for _ in range(3):
            if g.stage() == 'travel' and g.free():
                break
            yield from go_on(g, 8000, 'the way to the hub')
        if who is not None:
            g.wu32(g.STATUS, who)
        own_all(g)
        names = [g.text(where(0x73FF50) + i * 0x40) for i in range(28)]
        if first:
            value(g, 'saved', 'stage_progress', 'space', True)
            first = False
            yield NONE
        if not (yield from warp(g, st)):
            g.say('does not get to', st)
            continue
        yield from go_on(g, 9000, 'the start of ' + st)
        own_all(g)
        ways = {}
        seen = set()
        bad = {}
        for _ in range(14):
            if not g.in_field() or g.stage() != st:
                break
            if not g.free():
                yield from go_on(g, 3000, 'a scene')
                continue
            a = g.area()
            if a not in seen:
                seen.add(a)
                g.say('part', a)
                yield from tour(g, each)
            if g.stage() != st or not g.free():
                continue
            look(g, ways)
            p = way_to(ways, a, lambda t: t not in seen and t.startswith(st + '_'), bad)
            if not p or (parts and len(seen) >= parts):
                break
            yield from step(g, ways, p, bad)
        yield from die(g)
        # out of the stage: the pause menu, and "back to the station"
        yield from leave(g)


def goals(g, areas, each):
    """to certain parts of stages, and there into the vehicle, or all gadgets and costumes"""
    first = True
    for goal in areas:
        st = goal.rsplit('_', 1)[0]
        for _ in range(3):
            if g.stage() == 'travel' and g.free():
                break
            if g.stage() != 'travel' and g.free():
                yield from leave(g)
                continue
            yield from go_on(g, 8000, 'the way to the hub')
        own_all(g)
        if first:
            value(g, 'saved', 'stage_progress', 'space', True)
            first = False
            yield NONE
        if not (yield from warp(g, st)):
            g.say('does not get to', st)
            continue
        yield from go_on(g, 9000, 'the start of ' + st)
        own_all(g)
        ways = {}
        bad = {}
        for _ in range(25):
            if g.stage() != st or g.area() == goal:
                break
            if not g.free():
                yield from go_on(g, 3000, 'a scene')
                continue
            look(g, ways)
            p = way_to(ways, g.area(), lambda t: t == goal, bad) or way_to(
                ways, g.area(), lambda t: t not in ways and t.startswith(st + '_'), bad
            )
            if not p:
                g.say('no way to', goal)
                break
            yield from step(g, ways, p, bad)
        if g.area() == goal:
            yield from go_on(g, 3000, 'a scene')
            g.say('part', goal, [v['name'] for v in g.find('Vehicle')])
            for i in range(3):
                if g.find('Vehicle') and (yield from ride(g)):
                    yield from drive(g, each)
                    yield from leave_vehicle(g)
                elif not g.find('Vehicle'):
                    break
            if not g.find('Vehicle'):
                yield from tour(g, 200)
        yield from leave(g)


def visit(g, stages, each, most=4):
    """every part of these stages as the second round has them: buttons at random, and the enemies"""
    for st in stages:
        for _ in range(4):
            if g.stage() == 'travel' and g.free():
                break
            if g.stage() != 'travel' and g.free():
                yield from leave(g)
                continue
            yield from go_on(g, 8000, 'the way to the hub')
        own_all(g)
        if not (yield from warp(g, st)):
            g.say('does not get to', st)
            continue
        yield from go_on(g, 9000, 'the start of ' + st)
        own_all(g)
        ways = {}
        seen = set()
        bad = {}
        g.last = st
        g.say('=== visit', st)
        for _ in range(60):
            if not g.in_field() or g.stage() != st:
                break
            if not g.free():
                yield from go_on(g, 3000, 'a scene')
                continue
            a = g.area()
            if a not in seen:
                seen.add(a)
                g.say('part', a, 'monkeys', [m['name'] for m in g.find('Monkey')], 'enemies', sorted({e['name'] for e in g.find('Enemy')}))
                yield from random_play(g, each)
                if g.free() and g.area() == a:
                    yield from fight(g, most, 320)
            if g.stage() != st or not g.free():
                continue
            look(g, ways)
            p = way_to(ways, a, lambda t: t not in seen and t.startswith(st + '_'), bad)
            if not p:
                break
            yield from step(g, ways, p, bad)
        g.say('parts seen', ' '.join(sorted(seen)), '| never', ' '.join(sorted(set(g.map().get(st, {})) - seen)))
        yield from leave(g)


def leave(g):
    if g.stage() == 'travel' or not g.in_field():
        return
    yield from leave_vehicle(g)
    if not g.free():
        yield from go_on(g, 2500, 'something before leaving')
    g.wr(where(0x772030), b'quitStage'.ljust(32, b'\0'))
    g.say('leaves the stage as the pause menu does')
    yield from until(g, lambda: g.stage() == 'travel', 3000, every=60)
    yield from go_on(g, 4000, 'the hub')


if __name__ == '__main__':
    name = sys.argv[1]
    o = dict(a.split('=', 1) for a in sys.argv[2:])
    g = Story(
        name,
        cards=o['cards'],
        skip=o.get('skip', '1') == '1',
        seed=int(o.get('seed', '1')),
        pictures=int(o.get('pictures', '600')),
        date=o.get('date', '2026-12-23 09:00:00').replace('_', ' '),
    )

    def all_():
        yield from from_save(g, int(o['file']))
        yield from go_on(g, 6000, 'the hub')
        yield from (
            visit(g, o['visit'].split(','), int(o.get('each', '300')), int(o.get('fights', '4')))
            if 'visit' in o
            else (
                goals(g, o['goals'].split(','), int(o.get('each', '900')))
                if 'goals' in o
                else sandbox(
                    g, o['stages'].split(','), int(o.get('each', '300')), int(o.get('parts', '2')), int(o['who']) if 'who' in o else None
                )
            )
        )

    rest = o.get('visit', '').split(',')

    def again():
        yield from visit(
            g,
            rest[rest.index(g.last) + 1 :] if getattr(g, 'last', '') in rest else rest,
            int(o.get('each', '300')),
            int(o.get('fights', '4')),
        )

    if 'visit' in o:
        g.again = again
    g.play(all_())
