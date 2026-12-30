"""Makes a release of the port: the archive for players, the kit for makers of mods, and the two JSON files that the launcher reads. Or it says why not.

    python tools/release.py --image <the compiled games> --decomp <tree of ae3-decomp> --out <folder> --keep <private folder>
        --disc <image of the American disc> --disc <image of the European disc> --disc <image of the Japanese disc>

Run it where the program can be built ("Developer PowerShell for VS", with LLVM in the path). It builds the program anew in <out>/build; with --build
<folder> it takes one that is there. The number of the version stands in version.txt.

For an archive made with --not-compared, verify the signatures of both ZIPs first. From the matching release tag, run the check below before publishing.
It starts the program from the player archive after the other checks pass.

    python tools/release.py --check <archive> --disc <American> --disc <European> --disc <Japanese>

What it makes sure of:
  - the source is a commit, so that everybody can find what the release was made from (--trial: not for a trial);
  - the compiled game for each disc that the port promises to run is there, and it is the one for that disc;
  - the kit for makers of mods (ae3-modkit-<version>.zip) knows exactly these compiled games, and the port's own mods are built with it;
  - each of these mods fits on every disc that it is for;
  - the program needs nothing but parts of Windows 10, version 1909;
  - no file names the folders, the user or the computer where it was made;
  - no file has 32 bytes in a row that are on one of the game's discs as well, except those that known_runs.py explains. The list goes into the
    private folder.

The private folder (--keep) gets, for each release, what is needed to read the log of a stranger: the program with its symbols and the images. tools/read_log.py
uses it. The same files give the same archive, byte by byte, as long as the same Python packs them. Needs numpy.
"""
import argparse
import datetime
import hashlib
import json
import lzma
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

import for_wine
import known_runs
import make_modkit
from gamebuild import kit_facts, link
from modkit.kit import RELEASES

ROOT = Path(__file__).resolve().parent.parent
NAME = 'ae3-port'
KIT = 'ae3-modkit'
PAGE = 'https://github.com/Open-Ape/ae3-port'
# The discs that the port runs with: the name of the program on each, which is also the name of the folder with its compiled game, which disc that is,
# and the SHA-1 of the program. By this sum the launcher knows a disc that the port runs. runtime/program/which_disc.cpp has the same sums.
DISCS = {
    'SCUS_975.01': ('American', '475f5225b1be4890e114063ece0578baa3dce89d'),
    'SCES_536.42': ('European', '1820c036efc563dc05a69f142f99cbfa2a44d54d'),
    'SCPS_150.96': ('Japanese', '07a3711c8a7785b663c6094ffe32371ee659410e'),
}

REGIONS = {release.name: release.short for release in RELEASES}
GAME = ('game.elf', 'game.json', 'moments.o')  # what the program needs of each compiled game

# Parts of every Windows 10 from version 1909 on, and what is used of them. A name that is not here stops the release: look it up at learn.microsoft.com first.
WINDOWS = {
    'avrt.dll', 'bcrypt.dll', 'cfgmgr32.dll', 'comdlg32.dll', 'd2d1.dll', 'd3d11.dll', 'dbghelp.dll', 'dwrite.dll', 'dxgi.dll', 'gdi32.dll', 'hid.dll', 'imm32.dll', 'kernel32.dll', 'ole32.dll', 'oleaut32.dll',
    'shell32.dll', 'user32.dll', 'winusb.dll', 'xinput1_4.dll', 'api-ms-win-core-synch-l1-2-0.dll', 'api-ms-win-core-winrt-error-l1-1-1.dll', 'api-ms-win-core-winrt-l1-1-0.dll',
}

# The notice in zlib.h of version 1.3.2. The build loads its source (common/zlib.cmake), so the text is not in a folder of the port.
ZLIB_1_3_2 = '''Copyright (C) 1995-2026 Jean-loup Gailly and Mark Adler

This software is provided 'as-is', without any express or implied
warranty.  In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.

Jean-loup Gailly        Mark Adler
jloup@gzip.org          madler@alumni.caltech.edu'''

# Licences and notices of what is compiled into the image or the program: (name, the file with the text, in the port or in ae3-decomp, or the text)
LICENCES = [
    ('ps2float, from PCSX2 and parallel-ps2 (GNU Lesser General Public License, version 3 or later)', 'port:game/ee/ps2float/COPYING.LESSER'),
    ('Lua 5.0', 'decomp:src/lib/lua-5.0/COPYRIGHT'),
    ('expat 1.95.8', 'decomp:src/lib/expat-1.95.8/COPYING'),
    ('C++/WinRT, a part of the Windows SDK', 'text:Copyright (c) Microsoft Corporation. MIT License: the same terms as those of expat above.'),
    ('zlib 1.2.1, which the game uses', 'decomp:src/lib/zlib-1.2.1/zlib.h'),
    ('zlib 1.3.2, which the program around the game uses', 'text:' + ZLIB_1_3_2),
    ("Atkinson Hyperlegible Bold, the letters of the port's menu (SIL Open Font License, version 1.1)", 'port:renderer/window/AtkinsonHyperlegible-LICENSE.txt'),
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


def look_at_second_file(files):
    """The file for Proton has to be the program itself with another header, and nothing else."""
    if files.get(for_wine.NAME) != for_wine.for_wine(files[f'{NAME}.exe']):
        raise Refused(f'{for_wine.NAME} is not what tools/for_wine.py makes from {NAME}.exe')


def build(folder):
    say(f'Building the program in {folder}')
    if not (folder / 'build.ninja').exists():
        subprocess.run(['cmake', '-S', str(ROOT / 'runtime'), '-B', str(folder), '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=RelWithDebInfo', '-DCMAKE_C_COMPILER=clang', '-DCMAKE_CXX_COMPILER=clang++',
                        '-DBUILD_TESTING=OFF'], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(['cmake', '--build', str(folder), '--target', NAME, '-j', str(max(1, min(6, (os.cpu_count() or 2) // 2)))], check=True, stdout=subprocess.DEVNULL)


# ---- The compiled games

def image_files(folder):
    """{path in the archive: bytes} of the compiled game for every disc, as build.py puts them side by side."""
    files = {}
    for disc, (version, _) in DISCS.items():
        for name in GAME:
            if not (folder / disc / name).is_file():
                raise Refused(f'the compiled game for the {version} disc is missing: there is no {folder / disc / name}')
            files[f'image/{disc}/{name}'] = (folder / disc / name).read_bytes()
    return files


def look_at_images(files):
    """The compiled game for each disc has to be there, to be for playing, and to be the one for this disc. Returns the commit that all of them come from."""
    commits, seen = {}, {}
    for disc, (version, _) in DISCS.items():
        there = [files.get(f'image/{disc}/{name}') for name in GAME]
        if None in there:
            raise Refused(f'the compiled game for the {version} disc is missing: image/{disc} has to hold {", ".join(GAME)}')
        game = json.loads(there[1])
        if not isinstance(game, dict) or not isinstance(game.get('decompilation'), str) or not game['decompilation']:
            raise Refused(f'image/{disc}/game.json does not name a commit of the decompilation')
        if game.get('version') != disc:
            raise Refused(f'image/{disc} holds the compiled game for {game.get("version", "a disc that it does not name")}')
        if game.get('link') != 'board' or game.get('failed', True):
            raise Refused(f'image/{disc} is not a compiled game for playing')
        for data in there[:2]:  # moments.o is so small that it can be the same for two of them
            other = seen.setdefault(sha256(data), disc)
            if other != disc:
                raise Refused(f'image/{disc} and image/{other} hold the same file')
        commits.setdefault(game['decompilation'], []).append(disc)
    if len(commits) != 1:
        raise Refused('the compiled games come from different commits of the decompilation: ' + ', '.join(f'{" and ".join(discs)} from {commit}' for commit, discs in commits.items()))
    if strangers := sorted(name for name in files if name.startswith('image/') and name.split('/')[1] not in DISCS):
        raise Refused('nothing runs with these compiled games: ' + ', '.join(strangers))
    return next(iter(commits))


def locked_images(files):
    decompilation = look_at_images(files)
    if (wanted := json.loads((ROOT / 'decomp.lock').read_text(encoding='utf-8'))['commit']) != decompilation:
        raise Refused(f'the compiled games come from {decompilation}, and decomp.lock names {wanted}')
    return decompilation


def look_at_hashes(files, trial):
    """The tests in docs/TESTED.md were made with compiled games whose hashes stand in tools/gamebuild/README.md. A folder that an earlier state of the build has
    made comes from the same commit of the decompilation and can still be another game."""
    row, = (line for line in (ROOT / 'tools/gamebuild/README.md').read_text(encoding='utf-8').splitlines() if line.startswith('| Hash of the image |'))
    for (disc, (version, _)), known in zip(DISCS.items(), re.findall('`([0-9a-f]{16})`', row), strict=True):
        now = link.loaded(files[f'image/{disc}/game.elf'])
        if now == known:
            continue
        problem = f'the compiled game for the {version} disc has the hash {now}, and tools/gamebuild/README.md says {known}'
        if not trial:
            raise Refused(f'{problem}. Make the game again with build.py; if it is new on purpose, test it and correct that page')
        say(f'For a trial only: {problem}')


# ---- Mods

def look_for_ignored_files():
    """The kit and the mods are read from these folders, and `git status` says nothing about a file in them that .gitignore names."""
    said = subprocess.run(['git', '-C', str(ROOT), 'ls-files', '--others', '--ignored', '--exclude-standard', '-z', '--',
                           'mods', 'tools/modkit', 'tools/gamebuild', 'game/shim'], capture_output=True, check=True).stdout.decode('utf-8')
    def skipped(name):
        if name.startswith('mods/'):  # own_mods copies everything except code, even cache folders
            return re.match(r'^mods/[^/]+/code/', name)
        return set(Path(name).parts).intersection(make_modkit.SKIPPED)

    if strays := [name for name in said.split('\0') if name and not skipped(name)]:
        raise Refused('git ignores these files, so they are in no commit, and they would be packed: ' + ', '.join(strays))


def kit_files(folder, images, decomp, version):
    """{path: bytes} of the kit for makers of mods. What it knows about the game has to come from the same builds as `images`."""
    for disc in DISCS:
        path = folder / disc / kit_facts.FILE
        if not path.is_file():
            raise Refused(f'the kit for makers of mods needs {path}, and it is not there. build.py makes it')
        if kit_facts.read(path)['image'] != link.loaded(images[f'image/{disc}/game.elf']):
            raise Refused(f'{path} is about another compiled game than the one beside it')
    return make_modkit.files({disc: folder / disc for disc in DISCS}, decomp, version)


def mod_files(kit):
    """{path in the archive: bytes} of the port's own mods, with their program code built by this kit."""
    with tempfile.TemporaryDirectory() as folder:
        make_modkit.write(Path(folder, 'kit'), kit)
        make_modkit.own_mods(Path(folder, 'kit'), Path(folder, 'mods'))
        return {path.relative_to(folder).as_posix(): path.read_bytes() for path in sorted(Path(folder, 'mods').rglob('*')) if path.is_file()}


def mod_report(output, disc, version):
    """A known disc alone does not mean the program could load the game and compare the mods with it."""
    region = DISCS[disc][0]
    try:
        header, *entries = [json.loads(line.decode('utf-8')) for line in output.splitlines()]
    except ValueError:
        raise Refused(f'the program gave an unreadable mod report for the {region} disc') from None
    if (not isinstance(header, dict) or type(header.get('format')) is not int or header['format'] != 1
            or header.get('port') != version or type(header.get('interface')) is not int or header['interface'] < 0
            or not isinstance(header.get('cards'), str)):
        raise Refused(f'the mod report for the {region} disc has the wrong header or port version')
    if header.get('disc') != REGIONS[disc] or header.get('compared') is not True:
        raise Refused(f'the program did not confirm a comparison with the {region} disc')
    if header.get('says') != []:
        raise Refused(f'the program could not confirm the list of mods for the {region} disc')
    if any(not isinstance(entry, dict) or not isinstance(entry.get('id'), str) or entry.get('from') not in ('port', 'player')
           or not isinstance(entry.get('state'), str) or not isinstance(entry.get('says'), list)
           or any(not isinstance(sentence, str) for sentence in entry['says']) for entry in entries):
        raise Refused(f'the program gave an unreadable mod report for the {region} disc')
    return entries


def look_at_mods(files, discs):
    """The program of the archive says for each disc what it thinks of the mods beside it. Each of the port's own mods has to fit every disc."""
    mods = {name.split('/')[1] for name in files if name.startswith('mods/') and name != 'mods/list.json'}
    order = list(make_modkit.PLAYER_MODS)
    version = json.loads(files['manifest.json'])['version']
    if json.loads(files.get('mods/list.json', b'null')) != make_modkit.first_list():
        raise Refused('mods/list.json must have the mods of the port in their order, all off')
    if mods != set(order):
        raise Refused('the folders in mods do not agree with mods/list.json')
    with tempfile.TemporaryDirectory() as folder:
        for name, data in files.items():
            path = Path(folder, name)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        for disc, image in discs.items():
            command = [f'{folder}/{NAME}.exe', '--settings', f'{folder}/player/{NAME}.ini', '--disc', str(image), '--check-mods', 'json']
            output = subprocess.run(command, stdin=subprocess.DEVNULL, capture_output=True, check=True).stdout
            entries = mod_report(output, disc, version)
            seen = [entry['id'] for entry in entries if entry['from'] == 'port']
            if set(seen) != mods:
                raise Refused(f'the archive has the mods {", ".join(sorted(mods))}, and the program sees others')
            if seen != order:
                raise Refused(f'the order of the mods at the first start differs from mods/list.json: {seen}')
            for entry in entries:
                if entry['state'] != 'fits':  # also `disc`: the program says that too when the code for this disc is missing
                    raise Refused(f'the mod {entry["id"]} does not run with the {DISCS[disc][0]} disc: {" ".join(entry["says"])}')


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
    """What would tell where a release was made: folders, user, computer. A folder counts also as JSON has it, with each \\ twice."""
    folders = [folder.replace('\\', sign) for folder in (str(ROOT), str(Path.home()), 'C:\\Users\\') for sign in ('\\', '\\\\', '/')]
    words = {*folders, platform.node(), os.environ.get('USERNAME', ''), *more}
    return {word.lower() for word in words if len(word) > 3}


def opened(files):
    """The files, and what lies packed in them once more beside them: a comparison sees nothing in packed bytes."""
    return {**files, **{f'{name}, unpacked': lzma.decompress(data) for name, data in files.items() if name.endswith('.xz')}}


def look_for_private_words(files, more):
    words, found = private_words(more), []
    encoded = [word.encode(encoding) for word in words for encoding in ('utf-8', 'utf-16-le')]
    for name, data in files.items():
        lower_name = name.lower()
        if any(word in lower_name for word in words):
            found.append('a file name contains private text')
            continue
        low = data.lower()
        if any(word in low for word in encoded):
            found.append(f'{name} has private text in it')
    if found:
        raise Refused('\n  '.join(['A file tells where it was made:'] + found))


def release_contents(files, kit, version, decompilation, private):
    """Check the kit bytes that go into the archive, also when the archive was made elsewhere."""
    try:
        everything = opened({**files, **{f'{KIT}/{name}': data for name, data in kit.items()}})
    except lzma.LZMAError:
        raise Refused('an .xz file in the release cannot be unpacked') from None
    look_for_private_words(everything, private)
    if kit.get('modkit/version.txt') != (version + '\n').encode():
        raise Refused('modkit/version.txt is missing or does not name the version of the port')
    for disc in DISCS:
        name = f'modkit/facts/{disc}.json.xz'
        if name not in kit:
            raise Refused(f'the kit is missing {name}')
        try:
            facts = json.loads(everything[f'{KIT}/{name}, unpacked'])
            image = link.loaded(files[f'image/{disc}/game.elf'])
        except (ValueError, struct.error):
            raise Refused(f'cannot read {name} or its compiled game') from None
        if (not isinstance(facts, dict) or type(facts.get('format')) is not int or facts['format'] != kit_facts.FORMAT
                or facts.get('version') != disc or facts.get('commit') != decompilation or facts.get('image') != image):
            raise Refused(f'{name} does not describe the compiled game in the player archive')
    return everything


def discs_among(images):
    """{name of the program on it: the image} for the images of the discs. All of them have to be there: what is on a disc that is missing would be found by nobody."""
    import disc_compare  # needs numpy
    found = {}
    for image in images:
        with open(image, 'rb') as file:
            inside = {name: (first, size) for name, first, size in disc_compare.files_of_disc(file)}
            disc = next((name for name in DISCS if name in inside), None)
            if disc:
                file.seek(inside[disc][0])
                if hashlib.sha1(file.read(inside[disc][1])).hexdigest() != DISCS[disc][1]:
                    raise Refused(f'the program on {image} is not that of the {DISCS[disc][0]} version in the shops')
        if not disc:
            raise Refused(f'{image} is not one of the discs that the port runs with')
        if disc in found:
            raise Refused(f'two of the images are of the {DISCS[disc][0]} disc')
        found[disc] = image
    if missing := [version for disc, (version, _) in DISCS.items() if disc not in found]:
        raise Refused(f'every file is compared with all discs that the port runs with. Missing: the {" and the ".join(missing)} one. Give --disc once for each')
    return {disc: found[disc] for disc in DISCS}


def look_for_disc(files, discs, report):
    """Every file against every disc, also a compiled game against the other two: what the versions have in common is on all of them."""
    import disc_compare
    names = known_runs.mod_names(files)
    summary, lines, open_ones = [], [], 0
    for disc, image in discs.items():
        say(f'Comparing every file with the {DISCS[disc][0]} disc (some minutes)')
        runs, compared = disc_compare.compare(image, list(files.items()))
        head = ['', f'The {DISCS[disc][0]} disc: {compared:,} bytes looked through, the image, and once more each packed file of it unpacked.', '']
        summary += head
        lines += head
        lines += [f'{name}: {len(files[name]):,} bytes, nothing in common with the disc' for name, found in runs.items() if not found]
        summary.append(f'{sum(not found for found in runs.values())} files have nothing in common with it')
        for name, found in runs.items():
            if not found:
                continue
            reasons = {}
            for run in found:
                reasons.setdefault(known_runs.explanation(run.data, names.get(name), run.start), {}).setdefault(run.data, []).append(run)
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
    report.write_text('\n'.join(lines[1:]) + '\n', encoding='utf-8')
    if open_ones:
        raise Refused(f'{open_ones} runs of bytes are on a disc as well, and nobody has explained them. See {report}, and known_runs.py if there is a good reason')
    return summary[1:]


def release_info(version, date):
    return {'format': 1, 'name': NAME, 'version': version, 'date': str(date), 'source': f'{PAGE}/tree/v{version}', 'program': f'{NAME}.exe',
            'discs': [sum_of_program for _, sum_of_program in DISCS.values()]}


def file_list(files):
    return [{'path': name, 'size': len(data), 'sha256': sha256(data)} for name, data in sorted(files.items()) if name != 'manifest.json']


def make(options):
    out, keep = options.out.resolve(), options.keep.resolve()
    discs = discs_among(options.disc) if options.disc else {}  # first of all, because a build and a comparison take minutes
    images = image_files(options.image)
    decompilation = locked_images(images)
    look_at_hashes(images, options.trial)
    version = (ROOT / 'version.txt').read_text().strip()
    out.mkdir(parents=True, exist_ok=True)
    git = lambda *words: subprocess.run(['git', '-C', str(ROOT), *words], capture_output=True, text=True, check=True).stdout.strip()
    commit, changes = git('rev-parse', 'HEAD'), git('status', '--porcelain')
    if changes and not options.trial:
        raise Refused('the source has changes that are in no commit:\n' + changes)
    if not options.trial:
        look_for_ignored_files()
    if not options.build:
        build(out / 'build')
    built = options.build or out / 'build'

    program = (built / f'{NAME}.exe').read_bytes()
    build_number, symbols = symbols_of(program)
    libraries = look_at_imports(program)
    about_release = release_info(version, options.date)
    source = about_release['source']
    with tempfile.TemporaryDirectory() as folder:
        shutil.copy(built / f'{NAME}.exe', folder)
        about = subprocess.run([f'{folder}/{NAME}.exe', '--version'], capture_output=True, text=True, check=True).stdout.strip()
        if version not in about or build_number not in about or source not in about:
            raise Refused(f'the program says that it is another one: {about}')
        subprocess.run([f'{folder}/{NAME}.exe', '--write-settings', f'{folder}/settings'], check=True)
        settings = Path(folder, 'settings').read_text(encoding='utf-8')
    say(about)
    say('Making the kit, and the mods of the port with it')
    kit = kit_files(options.image, images, options.decomp, version)
    for_recomplauncher = (ROOT / 'recomplauncher.json').read_text(encoding='utf-8')
    look_at_recomplauncher(json.loads(for_recomplauncher), settings)

    def text(content):
        for name, value in {'VERSION': version, 'DATE': options.date.strftime('%d %B %Y').lstrip('0'), 'SOURCE': source}.items():
            content = content.replace(f'@{name}@', value)
        return content.replace('\n', '\r\n').encode('utf-8')

    files = {
        f'{NAME}.exe': program,
        for_wine.NAME: for_wine.for_wine(program),  # the same program for Proton on Linux
        f'{NAME}.ini': text(settings),
        'CREDITS.txt': text(plain((ROOT / 'CREDITS.md').read_text(encoding='utf-8'))),
        'LICENSE.txt': text((ROOT / 'LICENSE').read_text(encoding='utf-8')),
        'LICENSES-OF-OTHERS.txt': text(licences(options.decomp)),
        'README.txt': text((ROOT / 'docs/README-for-players.txt').read_text(encoding='utf-8')),
        'TESTED.txt': text(tested()),
        **images,
        **mod_files(kit),
        'recomplauncher.json': text(for_recomplauncher),
    }
    sums = file_list(files)
    files['manifest.json'] = (json.dumps({**about_release, 'files': sums}, indent=2) + '\n').encode()
    everything = release_contents(files, kit, version, decompilation, options.private)
    report = out / 'compared-with-the-discs.txt'
    if discs:
        look_at_mods(files, discs)
        lines = look_for_disc(everything, discs, report)
    else:
        lines = ['NOT COMPARED WITH THE DISCS. Do that before anybody gets this archive: release.py --check']
        report.write_text(lines[0] + '\n', encoding='utf-8')

    archive, kit_archive = out / f'{NAME}-{version}-windows-x64.zip', out / f'{KIT}-{version}.zip'
    about_archive, about_kit = pack(archive, files, options.date), pack(kit_archive, kit, options.date)
    archive.with_suffix('.json').write_bytes((json.dumps({**about_release, 'archive': about_archive, 'kit': about_kit, 'files': sums}, indent=2) + '\n').encode())

    kept = keep / f'{NAME}-{version}-{build_number}'
    kept.mkdir(parents=True, exist_ok=True)
    shutil.copy(built / symbols, kept)
    for name in (f'{NAME}.exe', *images, 'manifest.json'):
        (kept / name).parent.mkdir(parents=True, exist_ok=True)
        (kept / name).write_bytes(files[name])
    for name in (archive, archive.with_suffix('.json'), kit_archive, report):
        shutil.copy(name, kept)
    (kept / 'about.json').write_text(json.dumps({'version': version, 'build': build_number, 'commit': commit, 'changes_beside_it': changes.split('\n') if changes else [],
                                                 'decompilation': decompilation, 'imports': libraries}, indent=2) + '\n', encoding='utf-8')
    say('\n'.join(lines))
    say('')
    for entry in sums:
        say(f'{entry["size"]:>12,}  {entry["path"]}')
    for path, its in ((archive, about_archive), (kit_archive, about_kit)):
        say(f'{its["size"]:>12,}  {path}, SHA-256 {its["sha256"]}')
    say('Parts of Windows that the program needs: ' + ', '.join(sorted(libraries, key=str.lower)))
    say(f'Commit {commit}{" with changes" if changes else ""}, decompilation {decompilation}. Kept for reading logs: {kept}')


def pack(path, files, date):
    """Writes a zip file: the same files, day and Python give the same bytes. Returns what the list beside it says about it."""
    with zipfile.ZipFile(path, 'w') as archive:
        for name, data in sorted(files.items()):
            entry = zipfile.ZipInfo(name, (date.year, date.month, date.day, 0, 0, 0))
            entry.create_system = 0  # Windows, wherever this runs
            archive.writestr(entry, data, zipfile.ZIP_DEFLATED, 9)
    packed = path.read_bytes()
    return {'name': path.name, 'size': len(packed), 'sha256': sha256(packed)}


def unpacked(path):
    """{name: bytes}. A name can lead out of the folder it is unpacked into, and of two files with one name only the last would be looked at."""
    with zipfile.ZipFile(path) as archive:
        entries, seen = archive.infolist(), set()
        for name in (entry.orig_filename for entry in entries):  # Python makes / of each \\ and cuts at a zero
            if any(part in ('', '.', '..') or part[-1] in ' .' for part in name.split('/')) or re.search(r'[\\:\x00-\x1f]', name):
                raise Refused(f'{Path(path).name} has a file with a name that does not belong into an archive')
            if name.lower() in seen:
                raise Refused(f'{Path(path).name} has the same file name twice')
            seen.add(name.lower())
        return {entry.filename: archive.read(entry) for entry in entries}


def check(options):
    """An archive that somebody else has made, and the kit that belongs to it, against their lists, against Windows and against the discs."""
    discs = discs_among(options.disc)
    archive = options.check.resolve()
    beside = archive.with_suffix('.json')
    about = json.loads(beside.read_text(encoding='utf-8'))
    version = (ROOT / 'version.txt').read_text().strip()
    if not isinstance(about, dict) or about.get('version') != version or archive.name != f'{NAME}-{version}-windows-x64.zip':
        raise Refused('the player archive and its list must match the version in version.txt. Use the matching release tag')
    kit_archive = archive.with_name(f'{KIT}-{version}.zip')
    for path, its in ((archive, about.get('archive')), (kit_archive, about.get('kit'))):
        data = path.read_bytes()
        if its != {'name': path.name, 'size': len(data), 'sha256': sha256(data)}:
            raise Refused(f'{beside.name} is about another file than this {path.name}')
    files, kit = unpacked(archive), unpacked(kit_archive)
    manifest = json.loads(files.get('manifest.json', b'null'))
    if (not isinstance(manifest, dict) or type(manifest.get('format')) is not int or type(about.get('format')) is not int
            or manifest != {key: value for key, value in about.items() if key not in ('archive', 'kit')}):
        raise Refused(f'{beside.name} does not agree with manifest.json in the archive')
    if manifest.get('files') != file_list(files):
        raise Refused('the files are not those that manifest.json in it lists')
    try:
        date = datetime.date.fromisoformat(manifest.get('date'))
    except (TypeError, ValueError):
        raise Refused('manifest.json has no valid release date') from None
    expected = release_info(version, date)
    if manifest.get('discs') != expected['discs']:
        raise Refused('manifest.json in it promises other discs than those that the port runs with')
    if manifest != {**expected, 'files': manifest['files']}:
        raise Refused('manifest.json does not describe this release of the port')
    decompilation = locked_images(files)
    look_at_imports(files[f'{NAME}.exe'])
    look_at_second_file(files)
    everything = release_contents(files, kit, version, decompilation, options.private)
    say('\n'.join(look_for_disc(everything, discs, archive.with_suffix('.compared-with-the-discs.txt'))))
    look_at_mods(files, discs)  # last: this starts the program
    say(f'\nGood: {archive}, version {version}, SHA-256 {sha256(archive.read_bytes())}')


def main():
    sys.stdout.reconfigure(errors='backslashreplace')  # a folder can have letters that the console, or a file in its place, does not know
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--image', type=Path, help='folder with a folder for each disc, named after the program on it, that holds what gamebuild has made of the game: ' + ', '.join([*GAME, kit_facts.FILE]))
    parser.add_argument('--decomp', type=Path, help='tree of ae3-decomp, for the kit and for the licences of the libraries in the game')
    parser.add_argument('--disc', type=Path, action='append', default=[], help='image of a disc: once for the American, the European and the Japanese one, in any order')
    parser.add_argument('--not-compared', action='store_true', help='the discs are not here')
    parser.add_argument('--out', type=Path, help='folder for the archive')
    parser.add_argument('--keep', type=Path, help='private folder for the symbols of all releases; <out>/symbols by default')
    parser.add_argument('--check', type=Path, metavar='ARCHIVE', help='verify both ZIP signatures first. This check starts the program in the player archive')
    parser.add_argument('--build', type=Path, help='a build of the program that is there already')
    parser.add_argument('--date', type=datetime.date.fromisoformat, default=datetime.date.today(), help='of the release, like 2026-12-23')
    parser.add_argument('--private', action='append', default=[], help='one more word that no file may contain')
    parser.add_argument('--trial', action='store_true', help='the source may have changes that are in no commit')
    options = parser.parse_args()
    if not options.check and not (options.image and options.decomp and options.out):
        parser.error('--image, --decomp and --out are needed')
    if not options.disc and (options.check or not options.not_compared):
        parser.error('--disc is needed: nothing goes to anybody that was not compared with the discs')
    options.keep = options.keep or (options.out and options.out / 'symbols')
    try:
        check(options) if options.check else make(options)
    except (Refused, OSError, ValueError, subprocess.CalledProcessError) as problem:
        sys.exit(f'No release: {problem}')


if __name__ == '__main__':
    main()
