"""The hub and all that hangs on it: desks, shops, gallery, theater, mini games, film studio. See README.md."""

from sandbox import *

DESKS = {
    'data': 'range_mcard',
    'fortune': 'range_uranai',
    'training': 'range_tutorial',
    'gallery': 'into_gallery',
    'theater': 'into_theater',
    'games': 'into_hgame',
}
SHOPS = {'super': 'into_super', 'hobby': 'into_hobby', 'book': 'into_book', 'record': 'into_record', 'cinema': 'into_cinema'}
QUIET = ('fortune', 'book', 'record', 'super', 'hobby', 'cinema')  # without START and SELECT, which lead out to the pause menu


def unlock(g):
    own_all(g)
    g.wr(g.STATUS + 0x306, b'\1' * 0x103)
    g.wu32(g.STATUS + 0xC4, 9000, 9000)


def press_any(g, n, two=False, quiet=False, stop=lambda: False, start=0):
    """what somebody presses in menus: mostly directions and X, now and then back"""
    r = g.random
    end = g.f + n
    while g.f < end and not stop():
        k = r.choices(
            (
                'up',
                'down',
                'left',
                'right',
                'cross',
                'triangle',
                'circle',
                'square',
                'start',
                'l1',
                'r1',
                'l2',
                'r2',
                'select',
                'stick',
                'none',
            ),
            (
                14,
                14,
                14,
                14,
                30 if quiet else 26,
                2 if quiet else 5,
                3,
                3,
                start or (0 if quiet else 2),
                2,
                2,
                1,
                1,
                0 if quiet else 0.3,
                2 if quiet else 10,
                6,
            ),
        )[0]
        l = (r.choice((0, 128, 255)), r.choice((0, 128, 255))) if k == 'stick' else (128, 128)
        q = (r.choice((0, 128, 255)), r.choice((0, 128, 255))) if r.random() < 0.15 else (128, 128)
        k2 = r.choice(('up', 'down', 'left', 'right', 'cross', 'cross', 'circle', 'square', 'triangle'))
        h = r.choice((2, 3, 5, 9)) if k != 'stick' else r.choice((10, 30))
        for i in range(h):
            care(g)
            yield pad(*(() if k in ('stick', 'none') else (k,)), l=l, r=q) + (
                ' ' + pad(k2, l=(r.choice((0, 128, 255)), 128)) if two else ''
            )
        for i in range(r.choice((3, 8, 14, 30))):
            yield NONE + (' ' + NONE if two else '')


def out(g, most=6000, two=False):
    """back to the hub, whatever is open: triangle, and now and then X or start"""
    f = g.f
    while g.f - f < most:
        if g.stage() == 'travel' and g.free() and g.action(g.body()) != 43:
            yield from wait(g, 30)
            if g.free():
                return True
        ways = ('triangle', 'triangle', 'cross', 'triangle', 'start', 'triangle', 'cross', 'down', 'cross'), ('triangle', 'left', 'cross')  # some questions begin at "No"
        way = ways[(g.f - f) // 1500 % 2]
        k = way[(g.f - f) // 45 % len(way)]
        for i in range(4):
            yield pad(k)
        for i in range(41):
            yield NONE
    g.say('does not get out of', "%08X" % g.scene(), g.area())
    return False


def goto_part(g, a):
    for _ in range(3):
        if g.area() == a:
            return True
        d = next((d for d in g.doors() if d['to'] == a), None)
        if d:
            yield from through(g, d)
        else:
            yield from go_on(g, 1500, 'the hub')
    return g.area() == a


def place(g, name, each, two):
    part, sw = ('travel_a', DESKS[name]) if name in DESKS else ('travel_b', SHOPS[name])
    if not (yield from goto_part(g, part)):
        g.say('does not get to', part)
        return
    r = g.find('RangeSwitch', sw)
    b = g.free()
    if not r or not b:
        g.say('no', sw)
        return
    g.say('>>> ', name)
    x, y, z = r[0]['pos']
    g.move(x, y + 1, z, b)
    yield NONE
    ok = yield from until(g, lambda: not g.free(), 500)
    yield from wait(g, 100)
    if not ok:
        g.say('its switch is set by hand:', sw)
        trigger(g, sw)
        ok = yield from until(g, lambda: not g.free(), 500)
        yield from wait(g, 100)
    if not ok:
        g.say('nothing opens at', name, '%.0f %.0f %.0f' % (x, y, z))
        return
    f = g.f

    def yes():  # Yes is on the left, the hand on No
        if name == 'fortune':
            yield from press(g, 'left', after=40)
            yield from press(g, CROSS, after=150)

    yield from yes()
    while g.f - f < each:
        yield from press_any(
            g, 240, two, quiet=name in QUIET, start=5 if g.scene() == where(0x6A5A08) else 0
        )  # START ends the typing of a name in the film studio
        if g.stage() == 'travel' and g.free() and g.f - f < each - 300:  # it was left: in again
            r = g.find('RangeSwitch', sw)
            if r and g.area() == part:
                x, y, z = r[0]['pos']
                g.move(x + 40, y + 1, z, g.free())
                yield from wait(g, 60)
                g.free() and g.move(x, y + 1, z, g.free())
                yield from until(g, lambda: not g.free(), 400)
                yield from wait(g, 60)
                yield from yes()
    g.say('<<< ', name, 'scene %08X' % g.scene(), g.area())
    yield from out(g)


def game(g, which, each, two):
    """one of the mini games, from its desk, for a long time; when it was left, in again"""
    end = g.f + each
    while g.f < end:
        yield from goto_part(g, 'travel_a')
        unlock(g)
        r = g.find('RangeSwitch', 'into_hgame')
        b = g.free()
        if not r or not b:
            yield from out(g)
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
        for i in range(which):
            yield from press(g, 'right', after=50)
        yield from press(g, CROSS, after=80)
        yield from press(g, 'left', after=40)
        yield from press(g, CROSS, after=200)
        g.say('mini game', which, 'scene %08X' % g.scene(), g.area())
        while g.f < end:
            yield from press_any(g, 300, two)
            if g.stage() == 'travel' and g.free():
                break


def tour_all(g, places, each, two, rich):
    for n in places:
        for _ in range(3):
            if g.stage() == 'travel' and g.free():
                break
            yield from out(g)
        if rich and n in SHOPS and n != 'cinema':
            g.wu32(g.STATUS + 0xC4, 9000, 9000)
            g.wr(g.STATUS + 0x306, b'\0' * 0xE5)
            yield NONE  # much money and nothing bought yet
        elif rich:
            unlock(g)
            yield NONE
        if (
            n == 'studio'
        ):  # the studio opens with the first film that was found; the name of another value that the game stores by itself is changed into that one's
            g.wr(where(0x6E53C0), b'cinema_phase'.ljust(16, b'\0'))
            yield from place(g, 'record', 300, two)
            g.say('cinema_phase is', g.value('saved', 'cinema_phase'))
            unlock(g)
            yield NONE
            yield from place(g, 'cinema', each, two)
        elif n.startswith('game'):
            yield from game(g, int(n[4:]), each, two)
        else:
            yield from place(g, n, each, two)
    g.say('the tour is over')


if __name__ == '__main__':
    name = sys.argv[1]
    o = dict(a.split('=', 1) for a in sys.argv[2:])
    g = Story(
        name,
        cards=o['cards'],
        skip=o.get('skip', '1') == '1',
        seed=int(o.get('seed', '1')),
        pictures=int(o.get('pictures', '300')),
        date=o.get('date', '2026-12-29 09:00:00').replace('_', ' '),
    )

    def all_():
        yield from from_save(g, int(o['file']))
        yield from go_on(g, 6000, 'the hub')
        yield from tour_all(g, o['places'].split(','), int(o.get('each', '3000')), o.get('two') == '1', o.get('rich', '1') == '1')

    g.play(all_())
