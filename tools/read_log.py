"""Reads the log that a player has sent: says which release it is from, and turns places in the program into lines of its source.
The second program file, ae3-port-wine.exe, has the same places as ae3-port.exe (tools/for_wine.py).

    python tools/read_log.py <ae3-port.log> --keep <private folder of release.py>

Places in the game need no help: the log names its functions itself. Needs llvm-symbolizer (LLVM).
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

PLACE = re.compile(r'(?:ae3-port(?:-wine)?\.exe|its code at )\+0x([0-9A-Fa-f]+)')


def lines_of(program, places):
    """{place: "function, file:line" with everything that was written into it}"""
    result = {}
    for place in sorted(places):
        out = subprocess.run(['llvm-symbolizer', f'--obj={program}', '--relative-address', '0x' + place], capture_output=True, text=True, check=True).stdout.split('\n')
        steps = [f'{function} ({re.sub(r"^.*[\\/]", "", line)})' for function, line in zip(out[::2], out[1::2]) if function]
        result[place] = ', called by '.join(steps)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('log', type=Path)
    parser.add_argument('--keep', type=Path, required=True)
    options = parser.parse_args()
    text = options.log.read_text(encoding='utf-8', errors='replace')
    about = re.search(r'ae3-port (\S+), build ([0-9A-F]+)\.', text)
    if not about:
        sys.exit('This log does not say which version it is from: it is older than 0.1.0, or it is not a log of the port.')
    folder = options.keep / f'ae3-port-{about[1]}-{about[2]}'
    if not folder.is_dir():
        sys.exit(f'Version {about[1]}, build {about[2]}: there is no folder {folder}. Somebody has built this program themselves, or its symbols were not kept.')
    print(f'Version {about[1]}, build {about[2]}: {folder}')
    places = lines_of(folder / 'ae3-port.exe', {place[1] for place in PLACE.finditer(text)})
    print(PLACE.sub(lambda place: f'{place[0]} [{places[place[1]]}]', text) if places else text)


if __name__ == '__main__':
    main()
