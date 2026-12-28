"""Which functions of the game have never run.

    python tools/coverage/coverage.py --image <folder with game.json> --files <docs/game/files.tsv of the decompilation> <coverage files...> [options]

Joins the files that ae3-port writes with --coverage (runtime/program/coverage.h) and prints a table by area of the game: how many functions have run, and how
many never did. A function of a library counts apart. The image can be that of any of the three discs, and the coverage files have to come from runs of the same one:
files.tsv has American addresses, and the image knows where its version has the same functions. Options:

    --never <file>     the functions that never ran, one per line: address, area, original file, name, size, source
    --first <file>     for each function the run and the field of its first call
    --area <text>      prints the functions of the areas or files whose name has this text in it
    --new <file...>    prints what these files have that the others do not: what a new test has reached
"""
import argparse, bisect, collections, glob, json, pathlib, sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from gamebuild.versions import Version  # noqa: E402


def read(files):
    """{address: (run, field)} of the first calls, and the addresses for which the program answers itself"""
    ran, answered = {}, set()
    for file in files:
        with open(file, encoding='ascii', errors='replace') as lines:
            if not next(lines, '').startswith('# ae3 coverage 1'): sys.exit(f'{file} is no coverage file')
            for line in lines:
                words = line.split()
                if len(words) != 2: continue            # the last line of a run that was ended by force
                if words[0] == 'answered': answered.add(int(words[1], 16))
                else: ran.setdefault(int(words[1], 16), (file, int(words[0])))
    return ran, answered


def american(version, addresses):
    """{address of a function in this version: its American address}. A function that only this version has gets that of the one before it, which is from the same
    original file nearly always."""
    if version.is_base: return {a: a for a in addresses}
    moved = {here: base for base, here in version.moved.items()}
    ranges = version.ranges['text']
    ends = [start for start, _ in ranges[1:]] + [1 << 32]
    equal = sorted((start + distance, end + distance, distance) for (start, distance), end in zip(ranges, ends) if distance is not None)
    result, last = {}, 0
    for a in sorted(addresses):
        start, end, distance = equal[max(bisect.bisect_right(equal, a, key=lambda e: e[0]) - 1, 0)]
        last = result[a] = moved.get(a) or (a - distance if start <= a < end else last)
    return result


def areas(files_tsv):
    """a function that says for an address: (area, original file). Each original file has one place for its functions and one for its inline ones."""
    starts = []
    with open(files_tsv, encoding='utf-8') as lines:
        head = next(lines).rstrip('\n').split('\t')
        for line in lines:
            row = dict(zip(head, line.rstrip('\n').split('\t')))
            for at in (row['first'], row['inline_first']):
                if at: starts.append((int(at, 16), row['area'], row['name']))
    starts.sort(); keys = [s[0] for s in starts]
    library, library_end, cxx_library = 0x003A6CF0, 0x00441F40, 0x00619D60    # Sony's libraries, Lua, expat, zlib; at the very end that of C++ (docs/game/files.md)

    def area(address):
        i = bisect.bisect_right(keys, address) - 1
        if i < 0: return 'system', 'start'
        if library <= address < library_end or address >= cxx_library: return 'library', 'library'
        return starts[i][1:]
    return area


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('coverage', nargs='*'); p.add_argument('--image', required=True); p.add_argument('--files', required=True)
    p.add_argument('--never'); p.add_argument('--first'); p.add_argument('--area'); p.add_argument('--new', nargs='+', default=[])
    a = p.parse_args()
    wide = lambda names: [f for n in names for f in (sorted(glob.glob(n)) or [n])]
    game = json.loads((pathlib.Path(a.image) / 'game.json').read_text(encoding='utf-8'))
    functions = {int(k, 16): v for k, v in game['functions'].items()}
    ran, answered = read(wide(a.coverage)); version = Version.of_image(game)
    unknown = (ran.keys() | answered) - functions.keys()
    if len(unknown) > 100: sys.exit(f'{len(unknown)} functions of these runs are not in the image for {version.name}: they are from another disc or an older image')
    base, area_of = american(version, functions.keys() | ran.keys()), areas(a.files); area = lambda address: area_of(base.get(address, address))
    if a.new:
        more, _ = read(wide(a.new)); more = {k: v for k, v in more.items() if k not in ran}
        for k in sorted(more): print(f'{k:08X} {"/".join(area(k)):32} {functions.get(k, {}).get("name", "?"):44} {more[k][1]}')
        print(len(more), 'functions that no other run had called'); ran.update(more)
    table = collections.defaultdict(lambda: [0, 0, 0, 0]); never = []
    for k, f in functions.items():
        where = area(k); row = table[where[0]]
        if k in ran: row[0] += 1; row[2] += f['size']
        elif k in answered: row[3] += 1
        else: row[1] += 1; never.append((k, where, f))
    never.sort(key=lambda n: n[0])
    total = [sum(r[i] for n, r in table.items() if n != 'library') for i in range(4)]
    print(f'{"area":14}{"have run":>10}{"never":>8}{"answered":>10}{"share":>8}')
    for name in sorted(table, key=lambda n: (n == 'library', -table[n][1])):
        r = table[name]; print(f'{name:14}{r[0]:10}{r[1]:8}{r[3]:10}{100 * r[0] / max(1, r[0] + r[1]):7.1f} %')
    print(f'{"the game":14}{total[0]:10}{total[1]:8}{total[3]:10}{100 * total[0] / max(1, total[0] + total[1]):7.1f} %   ({len(functions)} functions with the libraries)')
    if a.never:
        with open(a.never, 'w', encoding='utf-8', newline='\n') as out:
            for k, where, f in never: out.write(f'{k:08X}\t{where[0]}\t{where[1]}\t{f["name"]}\t{f["size"]}\t{f["source"]}\n')
    if a.first:
        with open(a.first, 'w', encoding='utf-8', newline='\n') as out:
            for k in sorted(ran): out.write(f'{k:08X}\t{ran[k][1]}\t{ran[k][0]}\t{functions.get(k, {}).get("name", "?")}\n')
    if a.area:
        files = collections.Counter('/'.join(w) for _, w, _ in never)
        for k, where, f in never:
            if a.area in '/'.join(where): print(f'{k:08X} {"/".join(where):32} {f["name"]:44} {f["size"]:6}  {f["source"]}')


if __name__ == '__main__': main()
