"""Time attack (key=start) and free play (key=select) from the warp pad, or the controller pulled out for a while (key=pull). See README.md."""

from tour import *

if __name__ == '__main__':
    name = sys.argv[1]
    o = dict(a.split('=', 1) for a in sys.argv[2:])
    st = o.get('stage', 'seaside')
    g = Story(
        name,
        cards=o['cards'],
        skip=True,
        seed=int(o.get('seed', '1')),
        pictures=int(o.get('pictures', '100')),
        date=o.get('date', '2027-01-03_09:00:00').replace('_', ' '),
    )

    def all_():
        yield from from_save(g, 0)
        yield from go_on(g, 6000, 'the hub')
        if o['key'] == 'pull':
            for n in (200, 30, 600):
                g.say('--- the controller is out for', n, 'fields')
                for i in range(n):
                    yield '-'
                g.say('--- and in again')
                yield from random_play(g, 200)
            yield from warp(g, st)
            yield from go_on(g, 6000, 'the start')
            yield from random_play(g, 200)
            for i in range(300):
                yield '-'
            g.say('--- in again, paused', g.paused())
            yield from go_on(g, 3000, 'the pause')
            yield from random_play(g, 300)
            return
        g.warp_key = o['key']
        ok = False
        for t in range(5):  # a new costume is tried first
            ok = yield from warp(g, st)
            for u in range(4):
                if g.stage() == st:
                    break
                if g.stage() in ('tb', 'tg'):
                    yield from training(g)
                else:
                    yield from go_on(g, 3000, 'the way')
                if g.stage() == 'travel' and g.free():
                    break
            if g.stage() == st:
                break
        g.say('warp', ok, g.area(), 'game mode', g.value('stage', 'game_mode'))
        yield from go_on(g, 6000, 'the start')
        f = g.f
        g.say('in the stage: game mode', g.value('stage', 'game_mode'), 'caught', len(g.caught()))
        while g.f - f < int(o.get('each', '9000')) and g.in_field() and g.stage() == st:
            if not g.free():
                yield from go_on(g, 1500, 'something')
                continue
            yield from random_play(g, 120)
            if [m for m in g.find('Monkey') if g.ok(g.u32(m['at'] + 0x60))]:
                yield from catch(g, 10)
                continue
            look(g, g.__dict__.setdefault('ways', {}))
            d = [d for d in g.doors() if d['to'] != g.area()]
            if d:
                yield from through(g, g.random.choice(d))
        g.say('left the stage: scene %08X' % g.scene(), g.area(), 'game mode', g.value('stage', 'game_mode'))
        yield from go_on(g, 6000, 'the end')
        g.say('then: scene %08X' % g.scene(), g.area())

    g.play(all_())
