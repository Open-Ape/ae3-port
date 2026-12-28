"""The way through the story as the game itself goes it, from an empty card or from a save. Where a person needs skill it helps with writes into the memory. See README.md."""

import sys, math, struct, os, glob
from steer import *

ORDER = 'zero seaside woods castle boss1 ciscocity studio halloween western boss2 onsen snowfesta edotown boss3 heaven toyhouse iceland arabian boss4 asia plane hong boss5 bay tomo boss6 space specter1 specter2'.split()
CIRCLE, CROSS, SQUARE, TRIANGLE = 'circle', 'cross', 'square', 'triangle'
KEYS = (CIRCLE, CROSS, SQUARE, TRIANGLE)  # the order of the gadget buttons
NET = 2


class Story(Game):
    saves = ''
    hard = frozenset()
    fighters = ()  # runs that also strike at the enemies
    play_fields = 420  # random play in each part
    last_stage = ''

    def stage(s):  # between two parts there is no name for some fields
        a = s.area()
        if a:
            s.last_stage = a.rsplit('_', 1)[0] if '_' in a else a
        elif not s.in_field():
            return ''
        return s.last_stage

    def progress(s):
        return s.value('saved', 'stage_progress', True) or ''

    def in_field(s):
        return s.scene() == where(0x6ADE10)

    def doors(s):
        r = []
        for e in s.find('ChangeArea'):
            p = e['at']
            r.append(
                {
                    'at': p,
                    'name': e['name'],
                    'box': s.vec(p + 0xB0),
                    'size': s.vec(p + 0xD0),
                    'to': s.text(p + 0x110),
                    'until': s.text(p + 0x1B0),
                    'clear': s.u8(p + 0x1DC),
                }
            )
        return r

    def free(s):
        """the player stands in a stage and has the controls"""
        if not s.in_field():
            return 0
        b = s.body()
        if not b or s.controlled(b) or s.action(b) == 43 or s.paused():
            return 0  # 43: the choice of a costume is open
        return b

    def paused(s):  # a menu lies over the stage: the player and all others stand still
        t = s.u32(where(0x647A5C))
        return s.ok(t) and not s.u32(t + 0x408) & 4


def onward(g):
    """what helps while he is not free: X for a talk, triangle for the choice of a costume"""
    b = g.body() if g.in_field() else 0
    if b and g.action(b) == 43:
        return pad(TRIANGLE) if g.f % 60 < 4 else NONE
    if b and g.paused():
        return pad((CROSS, CROSS, TRIANGLE, CROSS, TRIANGLE, 'start', 'select', CROSS)[g.f // 50 % 8]) if g.f % 50 < 4 else NONE
    return pad(CROSS) if g.f % 50 < 4 else NONE


def care(g):  # the player must not die by chance
    if g.life() < 60:
        g.wf32(g.STATUS + 8, 100.0)
    if g.lives() < 3:
        g.wu32(g.STATUS + 4, 3)


def until(g, cond, most, p=None, every=0, keys=(CROSS,)):
    """waits; with every=n it presses the keys every n fields"""
    f = g.f
    while not cond():
        if g.f - f > most:
            return False
        yield (pad(*keys) if every and (g.f - f) % every < 4 else p or NONE)
    return True


def save_query(g):
    """the game asks by itself whether to save (before the last stages): Save, the file that is shown, Yes, and on"""
    s = g.scene()
    before = card_state(g)
    f = g.f
    ok = False
    yield from wait(g, 60)
    yield from press(g, CROSS, after=150)
    yield from press(g, CROSS, after=120)
    for _ in range(5):
        if g.scene() != s:
            break
        yield from press(g, 'left', after=36)
        yield from press(g, CROSS, after=160)
        if card_state(g) != before:
            ok = True
            break
    yield from wait(g, 260)
    yield from press(g, CROSS, after=120)
    n = 0
    while g.scene() == s and g.f - f < 5000:  # out: triangle, or Return on the left and X, or No to one more question
        n += 1
        if n % 4 == 1:
            yield from press(g, TRIANGLE, after=110)
        elif n % 4 == 2:
            yield from press(g, 'left', after=40)
            yield from press(g, 'left', after=40)
            yield from press(g, CROSS, after=110)
        elif n % 4 == 3:
            yield from press(g, 'right', after=40)
            yield from press(g, CROSS, after=110)
        else:
            yield from press(g, CROSS, after=110)
    g.say('the question about saving:', 'saved' if ok else 'NOT saved', 'after', g.f - f, 'fields, on to scene %08X' % g.scene())


def game_over(g):
    """the player has lost all lives: Return is on the left of the menu that follows"""
    s = g.scene()
    f = g.f
    g.say('=== game over')
    yield from wait(g, 900)
    while g.scene() == s and g.f - f < 9000:
        yield from press(g, 'left', after=40)
        yield from press(g, CROSS, after=200)
        if g.scene() == s:
            yield from press(g, TRIANGLE, after=200)
    g.say('after the game over: scene %08X' % g.scene(), 'after', g.f - f, 'fields')


TITLE = where(0x6AE6E0)


def survival(g):
    """the mode that the title offers after the second end: all stages in a row without a save"""
    g.survived = 9
    g.say('=== title: the survival mode')
    yield from wait(g, 150)
    yield from press(g, 'start', after=120)
    yield from press(g, 'down', after=40)
    yield from press(g, 'down', after=40)
    yield from press(g, CROSS, after=200)  # Start, Continue, Option, Survival; the hand is on Continue
    yield from press(g, 'up', after=40)
    yield from press(g, CROSS, after=200)  # Challenge is above Return
    for i in range(80):  # a name, whether it is right, the character
        if g.in_field():
            break
        yield from press(g, ('start', 'left', CROSS, CROSS)[i % 4], hold=8, after=82)
    g.say('after the title: scene %08X' % g.scene(), g.area(), 'progress', g.progress(), 'game mode', g.value('stage', 'game_mode'))


def load_newest(g):
    """the title after the end of the story: Continue, and the newest save"""
    g.say('=== title: goes on with the newest save')
    f = g.f
    yield from wait(g, 150)
    yield from press(g, 'start', after=120)
    yield from press(g, CROSS, after=130)
    yield from press(g, CROSS, after=350)
    yield from press(g, CROSS, after=110)
    yield from press(g, CROSS, after=66)
    yield from press(g, 'left', after=46)
    yield from press(g, CROSS, after=400)
    yield from until(g, lambda: g.in_field() or g.scene() == TITLE, 3000)
    g.say('after the title: scene %08X' % g.scene(), g.area(), 'after', g.f - f, 'fields')


def go_on(g, most=9000, why=''):
    """films, talks, results: lets them run and presses X now and then, until the player is free in a stage"""
    f = g.f
    calm = 0
    last = f
    while g.f - f < most:
        if g.scene() == where(0x6B0130):
            yield from save_query(g)
            continue
        if g.scene() == where(0x6ADE30):
            yield from game_over(g)
            continue
        if g.scene() == TITLE and g.f > 5000 and g.value('system', 'show_survival') == 1 and getattr(g, 'survived', 0) < 4:
            yield from survival(g)
            continue
        if g.scene() == TITLE and g.f > 5000:
            yield from load_newest(g)
            continue
        b = g.free()
        a = g.action(b) if b else 0
        calm = calm + 1 if b and a in (14, 20, 21, 22, 17, 8, 11) else 0
        if calm > 40:
            return True
        film = g.scene() == where(0x6ADFA8)
        if (
            not b and g.in_field() and g.stage() == 'travel' and g.f - f > 900 and (g.f - f) % 1200 < 700
        ):  # a desk in the hub is still open: out with triangle, or with Return on the left
            for k in (TRIANGLE, TRIANGLE, TRIANGLE, 'left', 'left', CROSS, TRIANGLE):
                if g.free():
                    break
                yield from press(g, k, after=80)
            continue
        if g.in_field() and g.body() and (g.action(g.body()) == 43 or g.paused() and (g.f - f) > 600):
            yield onward(g)
        elif g.skip and film:
            yield pad('start') if (g.f - f) % 60 < 4 else NONE
        elif b or film:
            yield NONE
        else:
            yield pad(CROSS if (g.f - f) < 2400 or (g.f - f) // 50 % 3 else TRIANGLE) if (g.f - f) % 50 < 4 else NONE
    g.say('no end of', why or 'this', 'after', most, 'fields')
    return False


def random_play(g, n):
    r = g.random
    end = g.f + n
    area = g.area()
    while g.f < end and g.in_field() and g.area() == area:
        d = r.choice((10, 20, 30, 45))
        l = (r.choice((0, 64, 128, 200, 255)), r.choice((0, 64, 128, 200, 255))) if r.random() < 0.8 else (128, 128)
        q = (r.choice((0, 128, 255)), r.choice((0, 128, 255))) if r.random() < 0.35 else (128, 128)
        kk = [x for x in ('r1', 'r2', 'l1', 'l3', 'r3', 'l2', 'circle', 'cross', 'square', 'triangle') if r.random() < 0.12]
        for i in range(d):
            care(g)
            yield pad(*(kk if i < 6 else ()), l=l, r=q if 2 < i < 14 else (128, 128))


def fight(g, most=3, each=260):
    """enemies of this part: first they may strike, then the club comes"""
    a = g.area()
    seen = set()
    n = 0
    for _ in range(most):
        b = g.free()
        if not b or g.area() != a:
            return
        x, y, z = g.place(b)
        es = [e for e in g.find('Enemy') if e['at'] not in seen and abs(e['pos'][1] - y) < 400 and abs(e['pos'][0]) < 20000]
        if not es:
            break
        e = g.random.choice(es) if n else min(es, key=lambda e: abs(e['pos'][0] - x) + abs(e['pos'][2] - z))
        seen.add(e['at'])
        n += 1
        f = g.f
        gone = False
        if not (yield from take(g, CLUB)):
            continue
        while g.f - f < each and g.free() and g.area() == a:
            b = g.free()
            q = next((v for v in g.find('Enemy') if v['at'] == e['at']), None)
            if not q:
                gone = True
                break
            ex, ey, ez = q['pos']
            t = g.f * 0.37
            d = 16 if g.f - f > 70 else 30
            g.move(ex + d * math.sin(t), ey + 1, ez + d * math.cos(t), b)
            g.face(-math.sin(t), -math.cos(t), b)
            yield NONE
            for i in range(30 if g.f - f <= 70 else 18):
                b = g.free()
                if not b:
                    break
                x, y, z = g.place(b)
                q = next((v for v in g.find('Enemy') if v['at'] == e['at']), None)
                if not q:
                    break
                care(g)
                yield pad(r=g.towards(q['pos'][0] - x, q['pos'][2] - z)) if g.f - f > 70 and i < 8 else NONE
        g.fought = getattr(g, 'fought', {})
        k = (e['name'], gone)
        g.fought[k] = g.fought.get(k, 0) + 1
    if n:
        g.say('fought with', n, 'enemies', {k: v for k, v in getattr(g, 'fought', {}).items()} if g.random.random() < 0.1 else '')


def held(g):
    b = g.body()
    c = g.u32(b + 4) if b else 0
    return g.i32(c + 0x10) if g.ok(c) else 0


def take(g, gadget, button=1):
    """takes this gadget into the hand; it gets a button if it has none"""
    for t in range(3):
        a = list(g.assigned())
        if gadget not in a:
            g.wu32(g.STATUS + 0x6C + 4 * button, gadget)
            a[button] = gadget
        if g.gadgets()[gadget] != 2:
            g.wu32(g.STATUS + 0x3C + 4 * gadget, 2)
        k = a.index(gadget)
        if held(g) == gadget and g.current() == k:
            return True
        if g.current() == k:  # the button is right and the hand is not: over another one
            o = next((i for i in (0, 2, 3, 1) if i != k and a[i]), None)
            if o is None:
                o = 0 if k else 2
                g.wu32(g.STATUS + 0x6C + 4 * o, 1 if gadget != 1 else 2)
                g.wu32(g.STATUS + 0x3C + 4, 2)
            yield from press(g, KEYS[o], hold=4, after=16)
        yield from press(g, KEYS[k], hold=4, after=16)
        if not g.free():
            return False
    return held(g) == gadget


def take_net(g):
    return (yield from take(g, NET))


def win_back(g, most=12):
    """A blow can cost him the net, and a monkey takes it (carry_gadget.cpp in ae3-decomp). The club makes the monkey let it go; then it is his who walks up to it."""
    for n in range(most):
        b = g.free()
        ms = [m for m in g.find('Monkey') if g.ok(g.u32(m['at'] + 0x60))]
        if not b or not ms:
            return False
        thief = g.value('stage', 'drop_net_monkey')
        if thief is None or thief < 0:
            v = g.values('stage', True).get('drop_net_position')
            if v:
                x, y, z = g.vec(v[0])
                g.move(x, y + 1, z, b)
                yield from wait(g, 90)  # in its first second nobody can take it
            if (yield from take_net(g)):
                g.say('has the net again, after', n, 'tries')
                return True
            continue
        m = ms[n % len(ms)]
        if not (yield from take(g, CLUB)):
            continue
        b = g.free()
        if not b:
            continue
        x, y, z = m['pos']
        g.move(x + 14 * math.sin(n), y + 1, z + 14 * math.cos(n), b)
        g.face(-math.sin(n), -math.cos(n), b)
        yield NONE
        for i in range(30):
            b = g.free()
            q = next((e for e in g.find('Monkey') if e['at'] == m['at']), None)
            if not b or not q:
                break
            x, y, z = g.place(b)
            care(g)
            yield pad(r=g.towards(q['pos'][0] - x, q['pos'][2] - z)) if i < 8 else NONE
    g.say('does not get the net back from monkey', g.value('stage', 'drop_net_monkey'))
    return False


def left(g):
    """monkeys that are still to be caught here for the end of the stage"""
    st = g.stage()
    for n, _, norma, trial in g.stages():
        if n == st:
            total = g.members(st)
            c = len([i for i in total if i in g.caught_set()])
            return (norma if st == g.progress() else len(total)) - c
    return 0


def monkey_map(g):
    """the game's own list: {stage: {part: [(number of the monkey, kind)]}}; kind 1: from the beginning, 2: from the second round on, s: secret"""
    r = getattr(g, '_map', None)
    if r:
        return r
    r = {}
    t = g.u32(where(0x72D458))
    if not g.ok(t):
        return r
    for b in struct.unpack('<128I', g.rd(t, 512)):
        while g.ok(b):
            l = g.u32(b + 32)
            at, n = g.u32(l), g.u32(l + 4)
            q = r.setdefault(g.text(b), {})
            for i in range(n):
                e = at + 48 * i
                k = g.u32(e + 40)
                q.setdefault(g.text(e), []).append((g.i32(e + 32), '12'[k] if k < 2 else 's'))
            b = g.u32(b + 36)
    if len(r) > 20:
        g._map = r
    return r


Story.map = monkey_map
Story.counts = lambda s, k: k == '1' or k == '2' and s.progress() in ('round2', 'survival')  # the second round has more monkeys
Story.members = lambda s, st: [i for a in s.map().get(st, {}).values() for i, k in a if s.counts(k)]
Story.caught_set = lambda s: set(s.caught())


def catch(g, most=24):
    """the net, as a player does it, only that he stands beside the monkey at once"""
    start = len(g.caught())
    tries = 0
    while tries < most:
        if not g.in_field():
            return len(g.caught()) > start
        ms = [m for m in g.find('Monkey') if g.ok(g.u32(m['at'] + 0x60))]
        b = g.free()
        if not b:
            yield onward(g)
            tries += 0.02
            continue
        if not ms:
            return False
        if not (yield from take_net(g)) and g.values('stage', True).get('drop_net_area', (0, ''))[1] == g.area():
            tries += 1
            yield from win_back(g)
            continue
        if int(tries) % 4 == 3:
            yield from press(g, 'l2', hold=4, after=12)  # out of the view through his own eyes, where the right stick only turns the view
        b = g.free()
        if not b:
            continue
        x, y, z = g.place(b)
        ms = [m for m in ms if m['name'] not in g.hard] or ms
        m = min(ms, key=lambda e: abs(e['pos'][0] - x) + abs(e['pos'][2] - z))
        mx, my, mz = m['pos']
        body = g.u32(m['at'] + 0x60)
        a = tries * 1.1 + (math.atan2(x - mx, z - mz) if tries < 3 else 0)
        d = 11 if tries % 3 else 14
        if abs(mx) > 20000:
            return False
        g.wf32(body + 0x44, 0.0)
        g.move(mx + d * math.sin(a), my + 0.5, mz + d * math.cos(a), b)
        g.face(-math.sin(a), -math.cos(a), b)
        yield NONE
        yield NONE
        for i in range(26):
            b = g.free()
            if not b:
                break
            x, y, z = g.place(b)
            e = next((q for q in g.find('Monkey') if q['at'] == m['at']), None)
            if not e:
                break
            dx, dz = e['pos'][0] - x, e['pos'][2] - z
            care(g)
            yield pad(r=g.towards(dx, dz)) if i < 7 else NONE
        tries += 1
        if len(g.caught()) > start:
            g.say('caught', m['name'], 'after', int(tries), 'tries')
            return True
        q = g.request()
        if q in ('beginGetyou', 'endGetyou', 'clearStage'):
            yield from until(g, lambda: len(g.caught()) > start, 400)
            return True
    g.say('does not get', m['name'] if ms else 'any monkey', 'holds', held(g))
    g.hard = g.hard | {m['name']} if ms else set()
    return False


def mark(g, ids):
    for i in ids:
        g.wr(g.STATUS + 0xCC + i, b'\1')


def through(g, door, most=900):
    """into the box of a door"""
    a = g.area()
    f = g.f
    while g.f - f < most and g.area() == a and g.in_field():
        b = g.free()
        if door['until'] and (g.f - f) % 8 == 0:
            trigger(g, door['until'])
        if b and (g.f - f) % 120 == (20 if door['until'] else 0):
            x, y, z = door['box']
            g.move(x, y, z, b)
        yield NONE
    yield from until(g, lambda: g.free() and g.area() != a, 1500, every=60)
    return g.area() != a


def look(g, ways):
    ways[g.area()] = [d['to'] for d in g.doors() if d['to'] != g.area()]


def way_to(ways, a, goal, bad={}):
    q = [[a]]
    done = {a}
    while q:
        p = q.pop(0)
        for t in ways.get(p[-1], []):
            if t in done or bad.get((p[-1], t), 0) > 1:
                continue
            if goal(t):
                return p + [t]
            done.add(t)
            q.append(p + [t])


def step(g, ways, p, bad):
    """through the first door of the way p"""
    a = g.area()
    d = next((d for d in g.doors() if d['to'] == p[1]), None)
    if not d:
        bad[(a, p[1])] = 9
        return False
    if d['until']:
        g.say('the door to', d['to'], 'waits for', d['until'])
        trigger(g, d['until'])
    ok = yield from through(g, d)
    if not ok:
        bad[(a, p[1])] = bad.get((a, p[1]), 0) + 1
        g.say('door', d['name'], 'from', a, 'to', d['to'], 'does not open')
    return ok


def stage(g):
    """every part of a stage, then the number of monkeys that is needed, and the last one with the net"""
    st = g.stage()
    f = g.f
    seen = set()
    ways = {}
    g.say('=== stage', st, 'progress', g.progress(), 'left', left(g))
    parts = set(g.map().get(st, {}))
    bad = {}
    for _ in range(120):
        if g.stage() != st:
            break
        if not g.free():
            if not (yield from go_on(g, 6000, 'the scene in ' + g.area())):
                break
            continue
        a = g.area()
        if a not in seen:
            seen.add(a)
            g.say(
                'part', a, 'monkeys', [m['name'] for m in g.find('Monkey')], 'doors', [(d['to'], d['until'], d['clear']) for d in g.doors()]
            )
            yield from random_play(g, g.play_fields)
            if not g.in_field() or g.area() != a:
                continue
            if g.name in Story.fighters:
                yield from fight(g)
            if not g.in_field() or g.area() != a:
                continue
            if g.find('Vehicle') and g.free() and (yield from ride(g)):
                yield from drive(g, 900)
                yield from leave_vehicle(g)
        look(g, ways)
        p = way_to(ways, a, lambda t: t not in seen and t.startswith(st + '_'), bad)
        if not p:
            break
        yield from step(g, ways, p, bad)
    g.say('parts seen', ' '.join(sorted(seen)), '| never', ' '.join(sorted(parts - seen)))
    yield from finish(g, st, ways, bad)


SWITCH = {
    'AlertTrigger': 0x80,
    'AttrVolSwitch': 0x58,
    'Breakable': 0x84,
    'Breath': 0x58,
    'Button': 0x250,
    'Car': 0x5C,
    'Controller': 0x58,
    'DebugEntity': 0x58,
    'Draggable': 0x5C,
    'Dropable': 0x58,
    'FogHandler': 0x58,
    'Generator': 0x5C,
    'Hanger': 0x1A0,
    'HeroSwitch': 0xF4,
    'Icicle': 0x1B8,
    'InfraredRays': 0x190,
    'KeepWatchOn': 0xA0,
    'MatTrigger': 0x58,
    'Platform': 0x58,
    'RangeCamera': 0xF74,
    'RangeSwitch': 0x5F0,
    'RollerHandle': 0x5C,
    'Rope': 0x284,
    'RoundCamera': 0x110,
    'Scales': 0x218,
    'ScreenLauncher': 0xFC,
    'Stone': 0x168,
    'SubCamera': 0xC8,
    'Tie': 0x1B4,
}


def trigger(g, name):
    """an object that a door waits for: its switch is on, as if somebody had stepped on it, pulled it or opened it"""
    for e in g.entities():
        if e['name'] == name and e['class'] in SWITCH:
            o = e['at'] + SWITCH[e['class']]
            g.wr(o + 4, b'\1')
            g.wr(o + 0x14, b'\1')
    for t in ('saved', 'stage'):
        v = g.values(t).get(name)
        if v:
            g.wu32(v[0], 1)


ENDS = {'tomo': 'tomo_h', 'space': 'space_j'}  # these end with a door behind their last part, not with the last monkey


def finish(g, st, ways, bad):
    here = g.map().get(st, {})
    if g.progress() == 'round2':
        mark(g, [i for t in ORDER if t not in (st, 'specter2') for i in g.members(t)])
        yield NONE
    for _ in range(20):
        if g.stage() != st or not g.in_field():
            return
        n = left(g)
        if n <= 0:
            break
        if not g.free():
            yield from go_on(g, 4000, 'a scene before the end')
            continue
        c = g.caught_set()
        a = g.area()
        look(g, ways)
        open_here = [i for i, k in here.get(a, []) if g.counts(k) and i not in c]
        alive = [m for m in g.find('Monkey') if g.ok(g.u32(m['at'] + 0x60))]
        if not alive or not open_here:
            p = way_to(ways, a, lambda t: [i for i, k in here.get(t, []) if g.counts(k) and i not in c], bad)
            if not p:
                g.say('no monkey here and no way to one')
                break
            yield from step(g, ways, p, bad)
            continue
        others = [i for t in here if t != a for i, k in here[t] if g.counts(k) and i not in c] + open_here
        if n > 1:
            mark(g, others[: n - 1])
            g.say('counts', n - 1, 'monkeys as caught:', others[: n - 1])
            yield NONE
            yield NONE
        yield from catch(g)
    for _ in range(30):  # stages that end with a door
        if g.stage() != st or not g.in_field() or st not in ENDS:
            break
        if not g.free():
            yield from go_on(g, 4000, 'a scene before the end')
            continue
        look(g, ways)
        d = next((d for d in g.doors() if d['clear']), None)
        if d:
            g.say('the door that ends the stage:', d['name'], d['until'])
            trigger(g, d['until'])
            yield from through(g, d, 900)
            continue
        p = way_to(ways, g.area(), lambda t: t == ENDS[st], bad)
        if not p:
            p = way_to(ways, g.area(), lambda t: t not in ways, bad)  # into parts that are not known yet
        if not p:
            g.say('no way to', ENDS[st], ways)
            break
        yield from step(g, ways, p, bad)


FUNCTIONS = GAME['functions']
GAUGE = {
    'Blue': 0x1C74,
    'BlueInJapan': 0x1C54,  # the Japanese version keeps him in another order, with two vectors less
    'Blue2': 0xB04,
    'Pink': 0x29C4,
    'Yellow': 0x2674,
    'Red': 0x684,
    'Specter': 0x2024,
    'Dragon': 0x2390,
    'TomoukiTestRobo': 0x1AC4,
}  # energy now, energy of this part of the fight (, all)
CLUB = 1
BLUE = {
    'func_00445410': 'boss_Blue_onHit',
    'boss_Blue_onHit_thunk': 'boss_Blue_onHit',
    'func_0044517C': 'boss_BlueInJapan_onHit',
    'boss_Blue_onHit': 'boss_BlueInJapan_onHit',
}  # the function that stands in his table, by its old and its new name: only the Japanese version calls it without a detour


def bosses(g):
    """what can be hit in this fight, by the class that answers a hit"""
    r = []
    for e in g.entities():
        if e['kind'] != 6 or e['state'] > 1:
            continue
        n = FUNCTIONS.get('%08X' % g.u32(g.u32(e['at']) + 0x18), {}).get('name', '')
        n = BLUE.get(n, n)
        if n.startswith('boss_') and n.endswith('_onHit'):
            e['is'] = n[5:-6]
            e['pos'] = g.vec(e['at'] + 0xF0)
            r.append(e)
    return r


RIDE = 41


def ride(g, most=16):
    """jumps into a vehicle that stands there: it takes whoever falls onto it out of a jump"""
    for t in range(most):
        b = g.free()
        v = next(iter(g.find('Vehicle')), None)
        if not v:
            return False
        if not b:
            yield onward(g)
            continue
        if g.action(b) == RIDE:
            return True
        for i in range(4):
            care(g)
            yield pad('r1')
        for i in range(60):
            b = g.free()
            care(g)
            yield NONE
            if b and g.f32(b + 0x24C) < -5 and g.i32(b + 0x84C) in (2, 3):
                break
        b = g.free()
        v = next(iter(g.find('Vehicle')), None)
        if not b or not v:
            continue
        x, y, z = v['pos']
        w_ = 0 if t < 2 else 14
        g.move(x + (g.random.random() - 0.5) * 2 * w_, y + (45, 30, 60, 20)[t % 4], z + (g.random.random() - 0.5) * 2 * w_, b)
        for i in range(70):
            care(g)
            yield NONE
            b = g.body()
            if b and g.action(b) == RIDE:
                g.say('rides after', t + 1, 'tries')
                yield from wait(g, 60)
                return True
    g.say('does not get into the vehicle')
    return False


def drive(g, n, e=None):
    """in a vehicle: moves, shoots, turns to the target"""
    r = g.random
    end = g.f + n
    energy = e['at'] + GAUGE[e['is']] if e and e['is'] in GAUGE else 0
    while g.f < end and g.in_field():
        if energy and g.f32(energy) < 0:
            g.say('energy', g.f32(energy))
            yield from wait(g, 420)
            return  # beaten: the end needs four seconds
        l = (r.choice((0, 64, 128, 200, 255)), r.choice((0, 0, 64, 128, 255)))
        kk = [x for x in ('r1', 'r2', 'l1', 'l2', 'circle', 'cross', 'square', 'triangle', 'l3', 'r3') if r.random() < 0.2]
        for i in range(r.choice((16, 30, 50))):
            care(g)
            b = g.body()
            q = (128, 128)
            to = l
            far = 0
            if b and e:
                x, y, z = g.place(b)
                p = g.vec(e['at'] + 0xF0)
                to = g.towards(p[0] - x, p[2] - z)
                far = math.hypot(p[0] - x, p[2] - z)
                if far > 90 and i == 0:
                    g.wf32(e['at'] + 0xF0, x + 45 * (p[0] - x) / far)
                    g.wf32(e['at'] + 0xF8, z + 45 * (p[2] - z) / far)  # the other one comes to him
            if b and e and r.random() < 0.9:
                q = to
            elif i % 20 < 12:
                q = (r.choice((0, 255, 128)), r.choice((0, 255, 128)))
            if energy and g.f32(energy) < 0:
                break
            if energy:
                yield pad(
                    *((('l3',) if i // 9 % 2 else ('r3',)) if i % 9 < 3 else ('r1',) if i % 40 in (20, 21, 22) and far > 60 else ()),
                    l=to if far > 25 else (128, 128),
                    r=to if i % 18 < 9 else (128, 128)
                )
                continue  # both fists of the robot
            yield pad(*(kk if i % 12 < 6 else ()), l=to if i % 30 < 20 else l, r=q)


def leave_vehicle(g):
    """out of a vehicle leads only a button that jumps (Riding::getOut)"""
    for t in range(12):
        b = g.body() if g.in_field() else 0
        if not b or g.action(b) != RIDE:
            return
        yield from press(g, ('r1', 'r2', 'cross', 'triangle', 'l3', 'r3')[t % 6], after=50)


def boss(g):
    st = g.stage()
    start = g.f
    g.say('=== boss', st)
    yield from until(g, lambda: g.free(), 5000)
    fight = g.f
    told = {}
    quick = False
    n = 0
    while g.stage() == st and g.in_field() and g.f - fight < 30000:
        care(g)
        b = g.free()
        if not b:
            yield onward(g)
            continue
        n += 1
        if n < 6:
            yield from random_play(g, 120)
            continue
        if g.find('Vehicle'):  # the sixth boss only feels what comes from a vehicle
            if g.action(b) != RIDE and not (yield from ride(g)):
                continue
            q = next((e for e in bosses(g) if e['is'] in GAUGE), None)
            if q:
                o = q['at'] + GAUGE[q['is']]
                v = (g.f32(o), g.f32(o + 4))
                if told.get(q['is']) != v:
                    told[q['is']] = v
                    g.say('energy of', q['is'], '%.1f of %.1f' % v)
                if (g.f - fight > 3000 and v[1] > 1) or v[1] <= 0:
                    g.wf32(o, 1.0, 1.0)  # the last hit does not always end it: once more
            yield from drive(g, 200, q)
            continue
        ts = bosses(g)
        main = [e for e in ts if e['is'] in GAUGE]
        beaten = [e for e in main if g.f32(e['at'] + GAUGE[e['is']]) < 0]
        for e in main:
            q = e['at'] + GAUGE[e['is']]
            v = (g.f32(q), g.f32(q + 4))
            if told.get(e['is']) != v:
                told[e['is']] = v
                g.say('energy of', e['is'], '%.1f of %.1f' % v)
            if g.f - fight > 2400 and v[1] > 1:
                quick = True
                g.wf32(q, 1.0, 1.0)
        d = next((d for d in g.doors() if d['to'] != g.area()), None)
        if beaten and d and n % 3 == 0:  # the fight goes on in the next part: up a pole, or else straight into the door
            a = g.area()
            g.say('beaten here, on to', d['to'])
            bar = next(iter(g.find('Bar')), None)
            f = g.f
            while bar and g.f - f < 500 and g.area() == a and g.free():
                b = g.free()
                x, y, z = bar['pos']
                if (g.f - f) % 170 == 0:
                    g.move(x, g.place(b)[1] + 1, z + 9, b)
                    g.face(0, -1, b)
                care(g)
                yield pad(*(('r1',) if (g.f - f) % 170 in range(12, 18) else ()), l=g.towards(0, -1) if (g.f - f) % 170 < 30 else (128, 0))
            if g.area() == a and g.free():
                yield from through(g, d, 400)
            continue
        stand = False
        weak = [e for e in ts if e['is'] in ('WeakPointGoli2',) and g.f32(e['at'] + 0x130) < 50]  # the last robot: 50 of damage break one
        for e in weak:
            if g.f - fight > 1500 and g.f32(e['at'] + 0x130) < 45:
                g.wf32(e['at'] + 0x130, 45.0)
            if g.f - fight > 4000 and n % 3 == 0:
                g.wf32(e['at'] + 0x130, 50.0)
                g.say('one weak point is broken by hand')
                break
        for e in ts:
            if e['is'] == 'Goliac2':
                s_ = g.i32(e['at'] + 0x58)
                if told.get('state') != s_:
                    told['state'] = s_
                    g.say('the last robot is in state', s_)
                if s_ not in (2, 4, 6, 8) or (s_ != 2 and not weak and g.f - fight > 1500):
                    stand = True  # it carries him on: he only stands there
                if s_ == 2 and g.f - fight > 2500:
                    g.wr(e['at'] + 0x2E30, b'\1\1\1')
                    g.wf32(e['at'] + 0x2E34, 40.0, 40.0, 40.0)  # its three fingers are beaten
        if any(e['is'] == 'GoliacHead' and (g.i32(e['at'] + 0x58) == 1 or e['pos'][1] > 20000) for e in ts):
            stand = True  # it opens, and the second robot comes
        head = next((e for e in ts if e['is'] == 'GoliacHead' and e['pos'][1] > 20000), None)
        if head:  # the scene is over; the friend waits in a flying car beside the robot, and the player jumps in
            ft = next((e for e in g.entities() if e['name'] == 'FTDEMO'), None)
            t_ = g.u32(ft['at'] + 0x194) if ft else 0
            if g.ok(t_):
                x, y, z = g.vec(t_ + 0x80)
                k = ((-60, 0), (-60, -25), (-50, 20), (-80, 0), (-40, -30), (-75, -40), (-30, -60), (0, -60), (0, 60), (-60, 60))[n % 10]
                g.say('jumps to the flying car', '%.0f %.0f %.0f' % (x, y, z), 'at', k)
                g.move(x + k[0], y + (45, 60)[n % 2], z + k[1], b)
            for i in range(70):
                if not g.free():
                    break
                care(g)
                yield NONE
            continue
        if stand:
            for i in range(40):
                care(g)
                yield NONE
            continue
        if told.get('weak') != len(weak):
            told['weak'] = len(weak)
            g.say('weak points left', len(weak))
        open_ = [e for e in ts if e['is'] == 'Weak' and g.i32(e['at'] + 0x58) != 2]
        t = [e for e in ts if e['is'] == 'White'] or beaten or weak or open_ or (main if main and g.random.random() < 0.7 else ts or main)
        if not t:
            yield from random_play(g, 120)
            continue
        e = g.random.choice(t)
        x, y, z = g.place(b)
        ex, ey, ez = e['pos']
        a = math.atan2(x - ex, z - ez) + (g.random.random() - 0.5) * 1.5
        d = g.random.choice((12, 18, 26))
        yield from take(g, NET if beaten and n % 4 else CLUB)
        b = g.free()
        if not b:
            continue
        if e in weak or st == 'specter1':  # in the air: he is held in front of it while he strikes
            if n % 10 == 0:
                g.say(
                    'strikes at',
                    e['is'],
                    '%.0f %.0f %.0f' % e['pos'],
                    'state',
                    g.i32(e['at'] + 0x58),
                    [(q['is'], g.i32(q['at'] + 0x58)) for q in ts],
                )
            for i in range(64):
                care(g)
                b = g.free()
                if not b or not g.in_field():
                    break
                p = g.vec(e['at'] + 0xF0)
                if e['is'] == 'GoliacHead':
                    v = g.vec(e['at'] + 0x100)
                    far_ = (40, 60, 80, 100, 120)[n % 5]
                    p = (p[0] + v[0] * far_, (52, 44, 36, 60)[n // 5 % 4], p[2] + v[2] * far_)
                    a = (
                        math.atan2(v[0], v[2]) + (g.random.random() - 0.5) * 0.6
                    )  # its mouth is in front of it: there a hit opens it when both others are broken
                if i % 2 == 0:
                    g.move(p[0] + d * math.sin(a), p[1] - (i % 16) * 0.8, p[2] + d * math.cos(a), b)
                    g.face(-math.sin(a), -math.cos(a), b)
                yield pad(r=g.towards(p[0] - (p[0] + d * math.sin(a)), p[2] - (p[2] + d * math.cos(a)))) if i % 16 < 5 else NONE
            continue
        if (
            st == 'specter2' and e['is'] == 'Specter' and math.hypot(ex, ez) > 60 and n % 2
        ):  # he hovers over the edge: held in the air on the inner side
            a = math.atan2(-ex, -ez) + (g.random.random() - 0.5) * 0.8
            for i in range(48):
                care(g)
                b = g.free()
                if not b or not g.in_field():
                    break
                p = g.vec(e['at'] + 0xF0)
                if i % 2 == 0:
                    g.move(p[0] + d * math.sin(a), p[1] - (i % 16) * 0.8 + (4, -4, 0)[n % 3], p[2] + d * math.cos(a), b)
                    g.face(-math.sin(a), -math.cos(a), b)
                yield pad(r=g.towards(-math.sin(a), -math.cos(a))) if i % 16 < 5 else NONE
            continue
        g.move(ex + d * math.sin(a), max(ey, min(y, ey + 30)) + 1, ez + d * math.cos(a), b)
        g.face(-math.sin(a), -math.cos(a), b)
        yield NONE
        for i in range(48):
            care(g)
            b = g.free()
            if not b or not g.in_field():
                break
            x, y, z = g.place(b)
            p = g.vec(e['at'] + 0xF0)
            yield pad(*(('r1',) if i in (24, 25, 26) and n % 3 == 0 else ()), r=g.towards(p[0] - x, p[2] - z)) if i % 16 < 5 else NONE
        if n % 10 == 0 and g.f - fight > 5000:  # the developers' button: hits everything but the player
            g.wr(where(0x6354EA), b'\1')
            for i in range(4):
                care(g)
                yield pad('r1')
            for i in range(3):
                yield pad('r1', SQUARE)
            g.wr(where(0x6354EA), b'\0')
            yield NONE
        if n % 40 == 0:
            g.say('fights with', [e['is'] for e in ts], told)
    g.say('the fight has ended after', g.f - fight, 'fields')


def warp(g, target):
    """the warp pad, and the stage with the arrow buttons"""
    r = g.find('RangeSwitch', 'range_warp')
    if not r:
        g.say('no warp pad here')
        return False
    for t in range(4):
        b = g.free()
        if not b:
            yield from go_on(g, 3000, 'before the warp')
            continue
        x, y, z = r[0]['pos']
        g.move(x, y + 1, z, b)
        opened = yield from until(g, lambda: not g.free() and g.u32(where(0x6926F8)) != 0, 400)
        yield from wait(g, 150)
        names = [g.text(where(0x73FF50) + i * 0x40) for i in range(28)]
        if target not in names:
            g.say('the pad does not know', target, names)
            return False
        w = names.index(target)
        f = g.f
        while g.f - f < 2400 and g.in_field() and g.stage() == 'travel':
            i = g.i32(where(0x73FF28))
            if i < w:
                yield from press(g, 'right', after=20)
            elif i > w:
                yield from press(g, 'left', after=20)
            else:
                yield from press(g, getattr(g, 'warp_key', CROSS), after=90)
        if g.stage() != 'travel':
            break
    yield from until(g, lambda: g.stage() != 'travel', 2000)
    return g.stage() != 'travel'


def card_state(g):
    r = []
    for d, _, fs in os.walk(g.card_folder()):
        r += [
            (os.path.join(d, x), os.path.getmtime(os.path.join(d, x)), os.path.getsize(os.path.join(d, x)))
            for x in fs
            if not x.endswith('~')
        ]
    return sorted(r)


def save(g):
    """the desk for saving, and there Save, the file that is shown first, Yes"""
    r = g.find('RangeSwitch', 'range_mcard')
    b = g.free()
    if not r or not b:
        g.say('no desk for saving')
        return False
    before = card_state(g)
    x, y, z = r[0]['pos']
    g.move(x, y + 1, z, b)
    yield NONE
    yield from until(g, lambda: not g.free(), 300)
    yield from wait(g, 150)
    yield from press(g, 'right', after=40)
    yield from press(g, CROSS, after=130)
    yield from press(g, CROSS, after=110)
    ok = False
    for _ in range(6):
        yield from press(g, 'left', after=36)
        yield from press(g, CROSS, after=150)
        if card_state(g) != before:
            ok = True
            break
    yield from wait(g, 260)
    for i in range(12):
        if g.free():
            break
        yield from press(g, CROSS if i == 0 else TRIANGLE, after=110)
    g.say('saved' if ok else 'NOT saved')
    return ok


def training(g):
    """a room where a new gadget or costume is tried: some play, then its own way out"""
    a = g.area()
    f = g.f
    g.say('=== training', a, 'monkeys', [m['name'] for m in g.find('Monkey')])
    yield from until(g, lambda: g.free() or g.area() != a, 2000, every=50)
    yield from random_play(g, g.play_fields * 2)
    for i in range(30):
        if g.area() != a or not g.in_field():
            return
        if not g.free():
            yield from go_on(g, 3000, 'the training')
            continue
        if [m for m in g.find('Monkey') if g.ok(g.u32(m['at'] + 0x60))] and i < 12:
            if (yield from catch(g, 12)):
                continue
        d = [d for d in g.doors() if d['clear']]
        if not d:
            yield from random_play(g, 300)
            continue
        if d[0]['until']:
            trigger(g, d[0]['until'])
        x, y, z = d[0]['box']
        b = g.free()
        g.move(x, y, z, b)
        yield from until(g, lambda: g.area() != a or not g.in_field() or g.request().startswith('clear'), 200)
        yield from until(g, lambda: g.area() != a or not g.in_field(), 900, every=60)


def hub(g):
    g.say('=== hub, progress', g.progress(), 'memory %d MB, %d handles' % g.m.usage())
    yield from wait(g, 120)
    if not g.free():
        yield from go_on(g, 6000, 'the talk in the hub')
    if g.stage() != 'travel':
        return
    if g.area() != 'travel_a':
        d = next((d for d in g.doors() if d['to'] == 'travel_a'), None)
        if d:
            yield from through(g, d)
    if not g.free():
        yield from go_on(g, 6000, 'the hub')
    if g.saves != g.progress():
        g.saves = g.progress()
        yield from save(g)
    if not g.free():
        yield from go_on(g, 6000, 'the hub after the save')
    target = g.progress()
    if target == 'zero':
        target = 'seaside'
    if target == 'round2' and (g.value('saved', 'next_stage_choice', True) == 'specter2' or g.value('saved', 'demo_s015a_c') == 1):
        target = 'specter2'
        g.say('all monkeys are caught: the last fight is open')
        for i in g.members('specter2'):
            g.wr(g.STATUS + 0xCC + i, b'\0')
        yield from wait(g, 30)
    if target == 'round2':  # the last fight comes when all monkeys are caught: all stages but one are done by hand
        target = 'seaside'
        ids = [i for st in ORDER if st not in (target, 'specter2') for i in g.members(st)]
        g.say('the second round:', len(ids), 'monkeys of the other stages count as caught')
        mark(g, ids)
        yield from wait(g, 60)
    yield from warp(g, target)


def new_game(g, kei=False):
    """from power-on with an empty card to the first stage; at the choice Yumi stands on the left and Kei on the right"""
    n = 0
    yield from wait(g, 300)
    while not (g.area() == 'zero_a' and g.in_field()):
        key = ('start', 'left', CROSS, CROSS)[n % 4]
        n += 1
        if key == 'left' and kei and g.scene() == where(0x6AD8E8):
            key = 'right'
        yield from press(g, key, hold=8, after=82)


def from_save(g, n):
    """title, Continue, and the file that is n places to the right of the newest one"""
    keys = 0
    while g.scene() != TITLE:  # the European version asks for the language first, so its title comes later
        yield from press(g, ('start', CROSS)[keys % 2], hold=8, after=142) if g.f > 590 else wait(g, 1)
        keys += g.f > 600
    title = g.f
    at = {130: 'cross', 280: 'start', 400: 'cross', 530: 'cross', 880: 'cross'}
    f = 990
    for _ in range(abs(n)):
        at[f] = 'right' if n > 0 else 'left'
        f += 50
    at[f] = 'cross'
    at[f + 70] = 'left'
    at[f + 120] = 'cross'
    while g.f < title + f + 400:
        k = next((k for x, k in at.items() if x <= g.f - title < x + 8), None)
        yield pad(k) if k else NONE


def story(g, last='specter2', start=None):
    if start:
        yield from start
    stuck = 0
    t = {}
    while True:
        if not (yield from go_on(g, 12000, 'the way to the next stage')):
            stuck += 1
            if stuck > 2:
                g.say('STUCK')
                return
            continue
        st = g.stage()
        f = g.f
        if st == 'travel':
            yield from hub(g)
            stuck = stuck + 1 if g.stage() == 'travel' else 0
            if stuck > 4:
                g.say('STUCK in the hub')
                return
            continue
        if st in ('tg', 'tb'):
            yield from training(g)
            stuck = 0
            continue
        if st.startswith('boss') or st.startswith('specter'):
            yield from boss(g)
        else:
            yield from stage(g)
        # the end: clear, result, films
        here = lambda: g.in_field() and g.stage() == st
        if (
            g.progress() == 'round2' and here() and not st.startswith(('boss', 'specter')) and left(g) <= 0
        ):  # nothing is left here that could end it: out through the pause menu
            yield from wait(g, 600)
            if here():
                g.wr(where(0x772030), b'quitStage'.ljust(32, b'\0'))
                g.say('leaves the stage as the pause menu does')
        ok = yield from until(g, lambda: not here(), 6000, every=60)
        if not ok:
            g.say('stage', st, 'does not end')
            stuck += 1
        else:
            stuck = 0
            g.say('--- stage', st, 'has ended after', g.f - f, 'fields')
        if stuck > 3:
            g.say('STUCK')
            return
        if st == last and ok:
            yield from go_on(g, 40000, 'the end')
            g.say('after the end: progress', g.progress())
            yield from wait(g, 1200)
            return


if __name__ == '__main__':
    name = sys.argv[1]
    o = dict(a.split('=', 1) for a in sys.argv[2:])
    g = Story(
        name,
        cards=o.get('cards'),
        date=o.get('date', '2026-12-23 09:00:00').replace('_', ' '),
        skip=o.get('skip') == '1',
        seed=int(o.get('seed', '1')),
        pictures=int(o.get('pictures', '300')),
    )
    if 'play' in o:
        Story.play_fields = int(o['play'])
    if o.get('fight') == '1':
        Story.fighters = (name,)
    g.play(story(g, o.get('last', 'specter2'), from_save(g, int(o['file'])) if 'file' in o else new_game(g, o.get('kei') == '1')))
