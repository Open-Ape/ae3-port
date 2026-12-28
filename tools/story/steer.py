"""Starts ae3-port without a window and steers it, one field at a time (runtime/program/steering.h). A script is a generator: each yield gives the buttons of one field."""

import ctypes, json, struct, subprocess, os, sys, time, math, random, shutil, traceback
from ctypes import wintypes as w
from ape import Ape, where

OPTIONS = dict(x.split('=', 1) for x in sys.argv[1:] if '=' in x)


def setting(name, what):
    """a path of this machine: from the command line (name=...), or from the environment (AE3_NAME)"""
    r = OPTIONS.get(name) or os.environ.get('AE3_' + name.upper())
    if not r:
        sys.exit(name + '= is missing: ' + what + ' (or set AE3_' + name.upper() + ')')
    return os.path.abspath(r).replace(chr(92), '/')


EXE = setting('exe', 'ae3-port.exe as it was built')
DISC = setting('disc', 'the image of your own disc')
IMAGE = setting('image', 'the folder with the game that tools/gamebuild has made for this disc')
GAME = json.load(open(IMAGE + '/game.json', encoding='utf-8'))
where.read(GAME)
OUT = setting('out', 'the folder for the runs; pictures and recordings of the game land there')
k = ctypes.WinDLL('kernel32', use_last_error=True)
ps = ctypes.WinDLL('psapi')
k.OpenProcess.restype = w.HANDLE
k.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]
k.ReadProcessMemory.argtypes = [w.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
BITS = {
    'select': 0,
    'l3': 1,
    'r3': 2,
    'start': 3,
    'up': 4,
    'right': 5,
    'down': 6,
    'left': 7,
    'l2': 8,
    'r2': 9,
    'l1': 10,
    'r1': 11,
    'triangle': 12,
    'circle': 13,
    'cross': 14,
    'square': 15,
}


def pad(*keys, l=(128, 128), r=(128, 128)):
    b = 0xFFFF
    for x in keys:
        b &= ~(1 << BITS[x])
    c = lambda v: max(0, min(255, int(v))) if v == v else 128
    return '%02x%02x%02x%02x%02x%02x' % (b & 255, b >> 8, c(r[0]), c(r[1]), c(l[0]), c(l[1]))


NONE = pad()


class Process:
    def __init__(s, pid):
        s.h = k.OpenProcess(0x1F0FFF & (0x10 | 0x400 | 0x8 | 0x20), False, pid)
        s.pid = pid
        s.n = ctypes.c_size_t()

    def read(s, a, n):
        b = ctypes.create_string_buffer(n)
        a &= 0x1FFFFFFF
        if not k.ReadProcessMemory(s.h, a, b, n, ctypes.byref(s.n)):
            return b'\0' * n
        return b.raw

    def usage(s):
        class C(ctypes.Structure):
            _fields_ = [('cb', w.DWORD), ('faults', w.DWORD)] + [
                (x, ctypes.c_size_t) for x in ('peak', 'working', 'qpp', 'qp', 'qnp', 'qn', 'page', 'peakpage', 'private')
            ]

        c = C()
        c.cb = ctypes.sizeof(C)
        ps.GetProcessMemoryInfo(w.HANDLE(s.h), ctypes.byref(c), c.cb)
        hs = w.DWORD()
        k.GetProcessHandleCount(w.HANDLE(s.h), ctypes.byref(hs))
        return c.private >> 20, hs.value


class Stop(Exception):
    pass


SCENES = {where(0x6ADE10): 'field', where(0x6ADE30): 'gameover', where(0x6ADFA8): 'film', where(0x6AE5D0): 'loads a demo', where(0x6AE580): 'after the clear'}


class Game(Ape):
    def __init__(s, name, cards=None, date='2026-12-23 09:00:00', pictures=300, options=(), exe=None, seed=1, skip=False, image=IMAGE):
        s.name = name
        s.classes = {}
        s.run = OUT + '/' + name
        s.f = 0
        s.out = []
        s.ended = False
        s.skip = skip
        s.random = random.Random(seed)
        s.cam = 0.0
        s.seen = {}
        s.events = []
        s.t0 = time.time()
        for _ in range(40):
            shutil.rmtree(s.run, ignore_errors=True)
            if not os.path.exists(s.run):
                break
            time.sleep(0.5)
        os.makedirs(s.run)
        src = exe or EXE
        shutil.copy(src, s.run + '/ae3-port.exe')
        if os.path.exists(src[:-3] + 'pdb'):
            shutil.copy(src[:-3] + 'pdb', s.run + '/ae3-port.pdb')
        s.cards = s.run + '/cards'
        shutil.copytree(cards, s.cards) if cards else os.makedirs(s.cards)
        shutil.copytree(s.cards, s.run + '/cards-at-start')
        c = [
            './ae3-port.exe',
            '--disc',
            DISC,
            '--image',
            image,
            '--log',
            'run.log',
            '--date',
            date,
            '--input',
            '-',
            '--record',
            'buttons.txt',
            '--cards',
            'cards',
            '--draw',
            'hidden' if pictures else 'none',
            '--coverage',
            'coverage.txt',
        ]
        if pictures:
            c += ['--pictures', 'pics', '--every', str(pictures)]
        if 'mods' in OPTIONS:  # a folder with mods and their list.json. Mods that are about progress keep their saves beside the normal ones
            shutil.copytree(s.cards, s.run + '/cards with mods')
            c += ['--mods', os.path.abspath(OPTIONS['mods'])]
        s.log = open(s.run + '/story.txt', 'w', encoding='utf-8', buffering=1)
        env = dict(os.environ)
        s.p = subprocess.Popen(
            c + list(options),
            cwd=s.run,
            executable=s.run + '/ae3-port.exe',
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=open(s.run + '/err.txt', 'w'),
            creationflags=0x40,
            env=env,
        )
        s.say('starts', ' '.join(c))

    def card_folder(s):
        """where this start saves: mods that are about progress have a folder of their own (docs/mods/FORMATS.md, "Saves")"""
        with open(s.run + '/run.log', encoding='utf-8', errors='replace') as log:
            apart = next((line.split('saves in "')[1].split('"')[0] for line in log if 'saves in "' in line), '')
        return s.run + '/' + apart if apart else s.cards

    def say(s, *x):
        t = '%7d %s' % (s.f, ' '.join(str(v) for v in x))
        s.log.write(t + '\n')
        s.events.append((s.f, t))
        print(s.name, t.encode('ascii', 'replace').decode(), flush=True)

    def wr(s, a, b):
        if not 0x100000 <= a <= 0x2000000 - len(b):  # the object has just gone, and what was read as its place is something else
            return s.say('leaves out a write to %08X:' % (a & 0xFFFFFFFF), ' '.join(f.name for f in traceback.extract_stack()[-4:-1]))
        s.out.append('bytes %08X %s' % (a, b.hex()))

    def wu32(s, a, *v):
        s.wr(a, struct.pack('<%dI' % len(v), *[x & 0xFFFFFFFF for x in v]))

    def wf32(s, a, *v):
        s.wr(a, struct.pack('<%df' % len(v), *v))

    def play(s, script):
        gen = script
        result = 'ended by the script'
        try:
            while True:
                line = s.p.stdout.readline()
                if not line:
                    result = 'the program has ended'
                    break
                line = line.decode('utf-8', 'replace')
                if 'Speed' in line:
                    open(s.run + '/speed.txt', 'a').write(line.rstrip() + '\n')
                line = line.split()
                if line[:2] == ['steered', 'by']:
                    s.m = Process(int(line[2]))
                    s.pid = int(line[2])
                    open(s.run + '/pid', 'w').write(line[2])
                    continue
                if not line or line[0] != 'field':
                    continue
                s.f = int(line[1])
                if s.ended:
                    s.answer(NONE)
                    continue
                if s.f % 120 == 0 and os.path.exists(s.run + '/reload'):  # the script was changed: it goes on from here with the new one
                    os.remove(s.run + '/reload')
                    import importlib, story

                    importlib.reload(story)
                    s.__class__ = story.Story
                    gen = story.story(s)
                    s.say('goes on with the new script')
                try:
                    s.watch()
                    p = next(gen)
                except StopIteration:
                    s.ended = True
                    s.out.append('end')
                    p = NONE
                except Exception as e:
                    s.say('the script fails:', traceback.format_exc())
                    s.fails = getattr(s, 'fails', 0) + 1
                    p = NONE
                    result = 'the script fails'
                    if s.fails < 15:
                        import importlib, story

                        importlib.reload(story)
                        s.__class__ = story.Story
                        gen = s.again() if getattr(s, 'again', None) else story.story(s)  # from here once more
                    else:
                        s.ended = True
                        s.out.append('end')
                s.answer(p)
        except (BrokenPipeError, OSError) as e:
            result = 'the program has ended (%s)' % e
        try:
            s.p.stdin.close()
        except OSError:
            pass
        code = s.p.wait()
        last = [l for l in open(s.run + '/run.log', encoding='utf-8', errors='replace').read().split('\n') if l.strip()]
        why = [l for l in last if 'has stopped' in l]
        s.say('exit', code, result, '|', (why[-1] if why else last[-1] if last else '')[:400], '| %.0f s' % (time.time() - s.t0))
        s.log.close()
        return code

    def answer(s, p):
        s.out.append('pads ' + p)
        s.p.stdin.write(('\n'.join(s.out) + '\n').encode())
        s.p.stdin.flush()
        s.out = []

    # --- what changes, for the log
    def watch(s):
        sc = s.scene()
        a = s.area()
        st = s.u32(s.u32(where(0x6478E0))) if s.ok(s.u32(where(0x6478E0))) else 0
        q = s.request()
        now = (sc, a)
        if now != s.seen.get('scene'):
            s.seen['scene'] = now
            o = s.scene_object()
            more = ''
            if s.ok(o):
                more = s.text(o + 0x10)
            s.say('scene %08X %s' % (sc, SCENES.get(sc, '')), 'area', a, repr(more) if more.isprintable() else '')
        if q != s.seen.get('request'):
            s.seen['request'] = q
            if q:
                s.say('request', q, s.text(where(0x772050)), s.text(where(0x772070)))
        if s.f % 30 == 0:
            for t in ('saved', 'stage', 'system'):
                for n in (False, True):
                    v = {x: y[1] for x, y in s.values(t, n).items()}
                    b = s.seen.get((t, n), {})
                    d = ['%s=%s' % (x, y) for x, y in v.items() if b.get(x) != y and x not in ('total_play_time', 'unsave_clear_count')]
                    if d:
                        s.say(t, '  '.join(d)[:900])
                    s.seen[(t, n)] = v
            c = len(s.caught())
            if c != s.seen.get('caught'):
                s.seen['caught'] = c
                s.say('caught', c, 'monkeys; lives', s.lives(), 'energy %.0f' % s.life(), 'chips', s.chips())

    # --- the sticks: a direction in the world as a position of the stick. Up is away from the camera
    def towards(s, dx, dz, much=1.0):
        c = s.u32(s.u32(where(0x64943C)))
        e = s.vec(c + 0xC0)
        t = s.vec(c + 0xD0)
        a = math.atan2(dx, dz) - math.atan2(t[0] - e[0], t[2] - e[2]) + math.pi
        return (128 + 127 * much * math.sin(a), 128 + 127 * much * math.cos(a))

    # --- the player
    def move(s, x, y, z, b=None):
        """puts the player there: the start and the end of his glides too, so that nothing pulls him back"""
        b = b or s.body()
        v = struct.pack('<4f', x, 0, z, 1)
        s.wf32(b + 0x10, 0, 0)
        s.wr(b + 0x20, v * 3)
        s.wf32(b + 0x50, 0, 0)
        s.wf32(b + 0x5C, y, y, y)
        p = struct.pack('<4f', x, y, z, 1)
        s.wr(b + 0x7B0, p)
        s.wr(b + 0x310, p)
        s.wr(b + 0x860, p)
        s.wr(b + 0x880, p)

    def face(s, dx, dz, b=None):
        b = b or s.body()
        n = math.hypot(dx, dz) or 1
        s.wf32(b + 0x10 + 0xD0, dx / n, 0, dz / n, 0)
        a = math.atan2(dx, dz)
        s.wf32(b + 0x10 + 0xE0 + 0x10, a, a, a)

    def controlled(s, b):
        return s.u8(b + 0x47D)


def wait(g, n, p=NONE):
    for _ in range(n):
        yield p


def press(g, *keys, hold=4, after=12):
    for _ in range(hold):
        yield pad(*keys)
    for _ in range(after):
        yield NONE
