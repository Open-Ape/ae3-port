"""Makes a release of the port: the archive for players and the two JSON files that the launcher reads. Or it says why not.

    python tools/release.py --image <the compiled game> --decomp <tree of ae3-decomp> --disc <image of the disc> --out <folder> --keep <private folder>

Run it where the program can be built ("Developer PowerShell for VS", with LLVM in the path). It builds the program anew in <out>/build; with --build
<folder> it takes one that is there. The number of the version stands in version.txt.

An archive that was made where no disc is, for example by GitHub (--not-compared instead of --disc), is checked later, before anybody gets it:

    python tools/release.py --check <archive> --disc <image of the disc>

What it makes sure of:
  - the source is a commit, so that everybody can find what the release was made from (--trial: not for a trial);
  - the program needs nothing but parts of Windows 10, version 1909;
  - no file names the folders, the user or the computer where it was made;
  - no file has 32 bytes in a row that are on the game's disc as well, except those that known_runs.py explains. The list goes into the private folder.

The private folder (--keep) gets, for each release, what is needed to read the log of a stranger: the program with its symbols and the image. tools/read_log.py
uses it. The same files give the same archive, byte by byte. Needs numpy.
"""
import argparse
import datetime
import hashlib
import json
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import textwrap
import zipfile
from pathlib import Path

import known_runs

ROOT = Path(__file__).resolve().parent.parent
NAME = 'ae3-port'
PAGE = 'https://github.com/Open-Ape/ae3-port'
PROGRAM_ON_DISC = '475f5225b1be4890e114063ece0578baa3dce89d'  # SHA-1 of SCUS_975.01, the American version

# Parts of every Windows 10 from version 1909 on, and what is used of them. A name that is not here stops the release: look it up at learn.microsoft.com first.
WINDOWS = {
    'avrt.dll', 'bcrypt.dll', 'cfgmgr32.dll', 'comdlg32.dll', 'd3d11.dll', 'dbghelp.dll', 'dxgi.dll', 'gdi32.dll', 'hid.dll', 'kernel32.dll', 'ole32.dll', 'oleaut32.dll', 'shell32.dll', 'user32.dll',
    'winusb.dll', 'xinput1_4.dll', 'api-ms-win-core-winrt-error-l1-1-1.dll', 'api-ms-win-core-winrt-l1-1-0.dll',
}

# Licences and notices of what is compiled into the image or the program: (name, the file with the text, in the port or in ae3-decomp, or the text)
LICENCES = [
    ('ps2float, from PCSX2 and parallel-ps2 (GNU Lesser General Public License, version 3 or later)', 'port:game/ee/ps2float/COPYING.LESSER'),
    ('Lua 5.0', 'decomp:src/lib/lua-5.0/COPYRIGHT'),
    ('expat 1.95.8', 'decomp:src/lib/expat-1.95.8/COPYING'),
    ('C++/WinRT, a part of the Windows SDK', 'text:Copyright (c) Microsoft Corporation. MIT License: the same terms as those of expat above.'),
    ('zlib 1.2.1', 'decomp:src/lib/zlib-1.2.1/zlib.h'),
    ('newlib', 'decomp:src/lib/newlib-2002-04/COPYING.NEWLIB'),
    ('PS2SDK (Academic Free License 2.0)', 'decomp:src/lib/sdk/ps2sdk/LICENSE'),
    ('libgcc, libsupc++ and libstdc++ of GCC 3.2 (GNU General Public License, version 2 or later, most files with this exception)', 'decomp:src/lib/libgcc-3.2/fp-bit.c'),
]


class Refused(Exception):
    pass


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def say(text):
    print(text, flush=True)


# ---- The program

def sections_of(data):
    head = struct.unpack_from('<I', data, 60)[0]
    count, optional = struct.unpack_from('<H', data, head + 6)[0], struct.unpack_from('<H', data, head + 20)[0]
    tables = head + 24 + 112
    sections = [struct.unpack_from('<4I', data, head + 24 + optional + 40 * i + 8) for i in range(count)]

    def at(address):
        for _, start, size, place in sections:
            if start <= address < start + size:
                return address - start + place
        raise Refused(f'the program has nothing at {address:X}')
    return at, lambda index: struct.unpack_from('<2I', data, tables + 8 * index)


def imports_of(data):
    """{name of a library: functions} that Windows has to find when the program starts, or later."""
    at, table = sections_of(data)

    def text(address):
        start = at(address)
        return data[start:data.index(b'\0', start)].decode('ascii')

    result = {}
    for index, size, name_place, list_place in ((1, 20, 12, 0), (13, 32, 4, 16)):  # at the start, and when they are used for the first time
        entry = table(index)[0] and at(table(index)[0])
        while entry and any(data[entry:entry + size]):
            library, names = struct.unpack_from('<I', data, entry + name_place)[0], struct.unpack_from('<I', data, entry + list_place)[0]
            found, place = [], at(names)
            while value := struct.unpack_from('<Q', data, place)[0]:
                found.append(f'number {value & 0xFFFF}' if value >> 63 else text((value & 0x7FFFFFFF) + 2))
                place += 8
            result[text(library)] = found
            entry += size
    return result


def symbols_of(data):
    """The number that belongs to the symbols, as version.cpp shows it, and the name of their file."""
    at, table = sections_of(data)
    start, size = table(6)
    for entry in range(at(start), at(start) + size, 28):
        kind, long, address = struct.unpack_from('<3I', data, entry + 12)
        if kind == 2:
            record = data[at(address):at(address) + long]
            return '%08X%04X%04X' % struct.unpack_from('<IHH', record, 4), record[24:record.index(b'\0', 24)].decode()
    raise Refused('the program does not name its symbols')


def look_at_imports(program):
    libraries = imports_of(program)
    if strangers := [name for name in libraries if name.lower() not in WINDOWS]:
        raise Refused('the program needs what not every Windows has: ' + ', '.join(strangers))
    return libraries


def build(folder):
    say(f'Building the program in {folder}')
    if not (folder / 'build.ninja').exists():
        subprocess.run(['cmake', '-S', str(ROOT / 'runtime'), '-B', str(folder), '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=RelWithDebInfo', '-DCMAKE_C_COMPILER=clang', '-DCMAKE_CXX_COMPILER=clang++',
                        '-DBUILD_TESTING=OFF'], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(['cmake', '--build', str(folder), '--target', NAME, '-j', str(max(1, min(6, (os.cpu_count() or 2) // 2)))], check=True, stdout=subprocess.DEVNULL)


# ---- The texts

def plain(markdown, width=110):
    """A page of the repository as a text for Notepad."""
    def words(text):
        text = re.sub(r'!\[[^]]*\]\([^)]*\)|<[^>]*>', '', text)
        text = re.sub(r'\[([^]]*)\]\((https?:[^)]*)\)', lambda m: m[2] if m[1] in ('', m[2].split('//')[1].strip('/')) else f'{m[1]} ({m[2]})', text)
        text = re.sub(r'\[([^]]*)\]\([^)]*\)', r'\1', text)
        return re.sub(r'\*\*|`|(?<![\w*])\*(?=\S)|(?<=\S)\*(?![\w*])', '', text).strip()

    def fill(text, first='', rest=''):
        return textwrap.fill(words(text), width, initial_indent=first, subsequent_indent=rest, break_long_words=False, break_on_hyphens=False)

    out, lines = [], markdown.replace('\r', '').split('\n')
    while lines:
        line = lines.pop(0)
        if line.startswith('|'):
            rows = [line]
            while lines and lines[0].startswith('|'):
                rows.append(lines.pop(0))
            cells = [[words(cell) for cell in re.split(r'(?<!\\)\|', row.strip().strip('|'))] for row in rows]
            heads = cells[0]
            for row in cells[2:]:
                out.append(fill(row[0]))
                for head, cell in zip(heads[1:], row[1:]):
                    if cell:
                        out.append(fill((head + ': ' if head else '') + cell, '    ', '    '))
            out.append('')
        elif match := re.match(r'(#+)\s+(.*)', line):
            title = words(match[2])
            out += [title, ('=' if len(match[1]) == 1 else '-') * len(title)]
        elif line.startswith('```'):
            while lines and not lines[0].startswith('```'):
                out.append('    ' + lines.pop(0))
            lines and lines.pop(0)
        elif match := re.match(r'(\s*)([-*]|\d+\.)\s+(.*)', line):
            text = match[3]
            while lines and re.match(r'\s+\S', lines[0]) and not re.match(r'\s*([-*]|\d+\.)\s', lines[0]):
                text += ' ' + lines.pop(0).strip()
            out.append(fill(text, f'{match[1]}{match[2]} ', match[1] + ' ' * (len(match[2]) + 1)))
        elif line.strip():
            text = line.lstrip('> ')
            while lines and lines[0].strip() and not re.match(r'\s*([-*]|\d+\.)\s|[#|`]', lines[0]):
                text += ' ' + lines.pop(0).lstrip('> ').strip()
            out.append(fill(text))
        else:
            out.append('')
    return re.sub(r'\n{3,}', '\n\n', '\n'.join(out)).strip() + '\n'


def tested():
    width = 90  # the launcher shows this text as well, in a window of this width
    page = ROOT / 'docs/TESTED.md'
    if page.exists():
        return plain(page.read_text(encoding='utf-8'), width)
    text = (ROOT / 'README.md').read_text(encoding='utf-8')
    found = re.search(r'^#+ (Tried, and not tried yet)\n(.*?)(?=^#|\Z)', text, re.M | re.S)
    if not found:
        raise Refused('neither docs/TESTED.md nor the README says what was tested')
    return plain(f'# {found[1]}\n{found[2]}', width)


def licences(decomp):
    parts = ['The port is free software under the GNU General Public License, version 3 (LICENSE.txt). It contains work of others, who are named in CREDITS.txt.\n'
             'Their licences and notices follow.\n']
    for name, place in LICENCES:
        where, file = place.split(':', 1)
        text = file if where == 'text' else ((ROOT if where == 'port' else decomp) / file).read_text(encoding='utf-8', errors='replace').replace('\r', '')
        if file.endswith(('.h', '.c')):  # the notice at the top
            text = text[text.index('/*') + 2:text.index('*/')]
            text = '\n'.join(re.sub(r'^\s?\*?\s?', '', line) for line in text.split('\n'))
        parts.append('=' * 110 + f'\n{name}\n' + '=' * 110 + '\n\n' + text.strip('\n') + '\n')
    return '\n'.join(parts)


def look_at_recomplauncher(content, settings):
    """recomplauncher.json tells another launcher how to start the port and which settings it has. That has to be true for this version."""
    usual, part = {}, ''
    for line in settings.splitlines():
        if match := re.match(r'\[(\w+)\]', line):
            part = match[1]
        elif match := re.match(r'(\w+) =([^;]*)', line):
            usual[f'{part}/{match[1]}'] = match[2].strip()
    wrong, names = [] if content.get('start', {}).get('program') == [f'{NAME}.exe'] else ['it starts another program'], set()
    for config in content.get('config', []):
        names.update({config.get('game_path')} - {None}, *(config.get(kind, {}) for kind in ('new', 'ensure', 'always')))
    for entry in content.get('settings', []):
        defaults, slider = entry.get('defaults', {}), entry.get('slider', {})
        names.update(defaults, entry.get('when', {}), {slider['key']} if 'key' in slider else (), *(choice.get('set', {}) for choice in entry.get('choices', [])),
                     (action['key'] for action in entry.get('bindings', {}).get('actions', [])))
        wrong += [f'{name} is usually {usual[name]}, not {value}' for name, value in defaults.items() if usual.get(name, value) != value]
    wrong += [f'there is no setting {name}' for name in sorted(names - set(usual))]
    if wrong:
        raise Refused('recomplauncher.json does not fit the program: ' + ', '.join(wrong))


# ---- The release

def private_words(more):
    """What would tell where a release was made: folders, user, computer."""
    words = {str(ROOT), str(ROOT).replace('\\', '/'), str(Path.home()), str(Path.home()).replace('\\', '/'), 'C:\\Users\\', platform.node(), os.environ.get('USERNAME', ''), *more}
    return {word.lower() for word in words if len(word) > 3}


def look_for_private_words(files, more):
    found = []
    for name, data in files.items():
        low = data.lower()
        for word in private_words(more):
            if word.encode() in low or word.encode('utf-16-le') in low:
                found.append(f'{name} has "{word}" in it')
    if found:
        raise Refused('\n  '.join(['A file tells where it was made:'] + found))


def look_for_disc(files, disc, report):
    import disc_compare  # needs numpy
    say('Comparing every file with the disc (some minutes)')
    runs, compared = disc_compare.compare(disc, list(files.items()))
    summary = [f'{compared:,} bytes of the disc looked through: the image, and once more each packed file of it unpacked.', '']
    lines, open_ones = list(summary), 0
    for name, found in runs.items():
        reasons = {}
        for run in found:
            reasons.setdefault(known_runs.explanation(run.data), {}).setdefault(run.data, []).append(run)
        summary.append(f'{name}: {len(files[name]):,} bytes, {len(found)} runs of {disc_compare.SHORTEST} bytes or more in common with the disc')
        lines.append(summary[-1])
        for reason, those in sorted(reasons.items(), key=lambda r: (r[0] is not None, r[0])):
            count, size = sum(map(len, those.values())), sum(len(data) * len(places) for data, places in those.items())
            summary.append(f'  {count} runs, {size:,} bytes: {reason or "NOT EXPLAINED"}')
            lines.append(summary[-1])
            open_ones += count if reason is None else 0
            longest = sorted(those, key=len, reverse=True)
            for data in longest if reason != known_runs.NOTHING else longest[:3]:
                here = ', '.join(f'{r.start:X}' for r in those[data][:3]) + (f' and {len(those[data]) - 3} more places' if len(those[data]) > 3 else '')
                lines.append(f'    {len(data)} bytes at {here}, on the disc at {those[data][0].place}: {disc_compare.shown(data, 100)}')
    report.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    if open_ones:
        raise Refused(f'{open_ones} runs of bytes are on the disc as well, and nobody has explained them. See {report}, and known_runs.py if there is a good reason')
    return summary


def make(options):
    out, keep = options.out.resolve(), options.keep.resolve()
    version = (ROOT / 'version.txt').read_text().strip()
    out.mkdir(parents=True, exist_ok=True)
    git = lambda *words: subprocess.run(['git', '-C', str(ROOT), *words], capture_output=True, text=True, check=True).stdout.strip()
    commit, changes = git('rev-parse', 'HEAD'), git('status', '--porcelain')
    if changes and not options.trial:
        raise Refused('the source has changes that are in no commit:\n' + changes)
    if not options.build:
        build(out / 'build')
    built = options.build or out / 'build'

    program = (built / f'{NAME}.exe').read_bytes()
    build_number, symbols = symbols_of(program)
    libraries = look_at_imports(program)
    game = json.loads((options.image / 'game.json').read_text(encoding='utf-8'))
    if game['link'] != 'board' or game['failed']:
        raise Refused('this image of the game is not one for playing')
    source = f'{PAGE}/tree/v{version}'
    with tempfile.TemporaryDirectory() as folder:
        shutil.copy(built / f'{NAME}.exe', folder)
        about = subprocess.run([f'{folder}/{NAME}.exe', '--version'], capture_output=True, text=True, check=True).stdout.strip()
        if version not in about or build_number not in about or source not in about:
            raise Refused(f'the program says that it is another one: {about}')
        subprocess.run([f'{folder}/{NAME}.exe', '--write-settings', f'{folder}/settings'], check=True)
        settings = Path(folder, 'settings').read_text(encoding='utf-8')
    say(about)
    for_recomplauncher = (ROOT / 'recomplauncher.json').read_text(encoding='utf-8')
    look_at_recomplauncher(json.loads(for_recomplauncher), settings)

    def text(content):
        for name, value in {'VERSION': version, 'DATE': options.date.strftime('%d %B %Y').lstrip('0'), 'SOURCE': source}.items():
            content = content.replace(f'@{name}@', value)
        return content.replace('\n', '\r\n').encode('utf-8')

    files = {
        f'{NAME}.exe': program,
        f'{NAME}.ini': text(settings),
        'CREDITS.txt': text(plain((ROOT / 'CREDITS.md').read_text(encoding='utf-8'))),
        'LICENSE.txt': text((ROOT / 'LICENSE').read_text(encoding='utf-8')),
        'LICENSES-OF-OTHERS.txt': text(licences(options.decomp)),
        'README.txt': text((ROOT / 'docs/README-for-players.txt').read_text(encoding='utf-8')),
        'TESTED.txt': text(tested()),
        'image/game.elf': (options.image / 'game.elf').read_bytes(),
        'image/game.json': (options.image / 'game.json').read_bytes(),
        'recomplauncher.json': text(for_recomplauncher),
    }
    sums = [{'path': name, 'size': len(data), 'sha256': sha256(data)} for name, data in sorted(files.items())]
    about_release = {'format': 1, 'name': NAME, 'version': version, 'date': str(options.date), 'source': source, 'program': f'{NAME}.exe', 'discs': [PROGRAM_ON_DISC]}
    files['manifest.json'] = (json.dumps({**about_release, 'files': sums}, indent=2) + '\n').encode()
    look_for_private_words(files, options.private)
    report = out / 'compared-with-the-disc.txt'
    if options.disc:
        lines = look_for_disc(files, options.disc, report)
    else:
        lines = ['NOT COMPARED WITH THE DISC. Do that before anybody gets this archive: release.py --check']
        report.write_text(lines[0] + '\n', encoding='utf-8')

    archive = out / f'{NAME}-{version}-windows-x64.zip'
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as pack:
        for name, data in sorted(files.items()):
            entry = zipfile.ZipInfo(name, (options.date.year, options.date.month, options.date.day, 0, 0, 0))
            entry.compress_type, entry.create_system = zipfile.ZIP_DEFLATED, 0  # Windows, wherever this runs
            pack.writestr(entry, data)
    packed = archive.read_bytes()
    about_archive = {'name': archive.name, 'size': len(packed), 'sha256': sha256(packed)}
    archive.with_suffix('.json').write_bytes((json.dumps({**about_release, 'archive': about_archive, 'files': sums}, indent=2) + '\n').encode())

    kept = keep / f'{NAME}-{version}-{build_number}'
    (kept / 'image').mkdir(parents=True, exist_ok=True)
    shutil.copy(built / symbols, kept)
    for name in (f'{NAME}.exe', 'image/game.elf', 'image/game.json', 'manifest.json'):
        (kept / name).write_bytes(files[name])
    for name in (archive, archive.with_suffix('.json'), report):
        shutil.copy(name, kept)
    (kept / 'about.json').write_text(json.dumps({'version': version, 'build': build_number, 'commit': commit, 'changes_beside_it': changes.split('\n') if changes else [], 'decompilation': game['decompilation'],
                                                 'imports': libraries}, indent=2) + '\n', encoding='utf-8')
    say('\n'.join(lines))
    say('')
    for entry in sums:
        say(f'{entry["size"]:>12,}  {entry["path"]}')
    say(f'{len(packed):>12,}  {archive}, SHA-256 {about_archive["sha256"]}')
    say('Parts of Windows that the program needs: ' + ', '.join(sorted(libraries, key=str.lower)))
    say(f'Commit {commit}{" with changes" if changes else ""}, decompilation {game["decompilation"]}. Kept for reading logs: {kept}')


def check(options):
    """An archive that somebody else has made, against its lists, against Windows and against the disc."""
    archive = options.check.resolve()
    with zipfile.ZipFile(archive) as pack:
        files = {entry.filename: pack.read(entry) for entry in pack.infolist()}
    lists = [('manifest.json in it', json.loads(files['manifest.json']))]
    if (beside := archive.with_suffix('.json')).exists():
        lists.append((beside.name, json.loads(beside.read_text(encoding='utf-8'))))
        packed = archive.read_bytes()
        if (lists[-1][1]['archive']['size'], lists[-1][1]['archive']['sha256']) != (len(packed), sha256(packed)):
            raise Refused(f'{beside.name} is about another archive')
    for name, content in lists:
        wanted = {entry['path']: (entry['size'], entry['sha256']) for entry in content['files']}
        if wanted != {path: (len(data), sha256(data)) for path, data in files.items() if path != 'manifest.json'}:
            raise Refused(f'the files are not those that {name} lists')
    look_at_imports(files[f'{NAME}.exe'])
    look_for_private_words(files, options.private)
    say('\n'.join(look_for_disc(files, options.disc, archive.with_suffix('.compared-with-the-disc.txt'))))
    say(f'\nGood: {archive}, version {lists[0][1]["version"]}, SHA-256 {sha256(archive.read_bytes())}')


def main():
    sys.stdout.reconfigure(errors='backslashreplace')  # a folder can have letters that the console, or a file in its place, does not know
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--image', type=Path, help='folder with game.elf and game.json')
    parser.add_argument('--decomp', type=Path, help='tree of ae3-decomp, for the licences of the libraries in the game')
    parser.add_argument('--disc', type=Path, help='image of the American disc')
    parser.add_argument('--not-compared', action='store_true', help='there is no disc here')
    parser.add_argument('--out', type=Path, help='folder for the archive')
    parser.add_argument('--keep', type=Path, help='private folder for the symbols of all releases; <out>/symbols by default')
    parser.add_argument('--check', type=Path, metavar='ARCHIVE', help='make nothing, but check this one')
    parser.add_argument('--build', type=Path, help='a build of the program that is there already')
    parser.add_argument('--date', type=datetime.date.fromisoformat, default=datetime.date.today(), help='of the release, like 2026-12-23')
    parser.add_argument('--private', action='append', default=[], help='one more word that no file may contain')
    parser.add_argument('--trial', action='store_true', help='the source may have changes that are in no commit')
    options = parser.parse_args()
    if not options.check and not (options.image and options.decomp and options.out):
        parser.error('--image, --decomp and --out are needed')
    if not options.disc and (options.check or not options.not_compared):
        parser.error('--disc is needed: nothing goes to anybody that was not compared with the disc')
    options.keep = options.keep or (options.out and options.out / 'symbols')
    try:
        check(options) if options.check else make(options)
    except (Refused, OSError, ValueError, subprocess.CalledProcessError) as problem:
        sys.exit(f'No release: {problem}')


if __name__ == '__main__':
    main()
