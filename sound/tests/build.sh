#!/usr/bin/env bash
# Builds the comparison with the original modules. usage: build.sh <ps2xIOP with the recorder patch> <build folder> [compiler]
# The player of recordings (iop_replay.h) is expected in recorder/ next to sound/; another place: RECORDER.
# Needs Linux and GNU ld or lld, because of --wrap (session.cpp). The tests for the repository are in CMakeLists.txt.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
iop=$(cd "$1" && pwd)
mkdir -p "$2" && cd "$2"
cxx=${3:-g++}
strict="-std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror"
includes="-I$here/.. -I${RECORDER:-$here/../../recorder} -I$iop/include -I$iop/src"

# The interpreter is not ours to clean up here: no -Werror for it.
if [ ! -f libps2_iop.a ] || [ -n "$(find "$iop/src" -newer libps2_iop.a -name '*.[ch]*' | head -1)" ]; then
    (cd "$iop/src" && find . -name '*.cpp' ! -name mcserv.cpp) | sed 's|^\./||' |
        xargs -P"$(nproc)" -I{} sh -c 'o=$(echo "$1" | tr / _); '"$cxx"' -std=c++20 -O2 -w -I"$2/include" -I"$2/src" -c "$2/src/$1" -o "iop_${o%.cpp}.o"' _ {} "$iop"
    rm -f libps2_iop.a && ar rcs libps2_iop.a iop_*.o
fi
pids=
for source in "$here"/../*.cpp "$here"/compare.cpp "$here"/session.cpp "$here"/make_session.cpp "$here"/chip_against_reference.cpp; do
    $cxx $strict $includes -c "$source" -o "$(basename "${source%.cpp}").o" & pids="$pids $!"
done
for pid in $pids; do wait "$pid"; done
wrap=
for name in 26read16Ej 27write16Ejt 28dmaWriteEjPKhjj 213setStatusBitsEjt; do
    wrap="$wrap -Wl,--wrap=_ZN4ps2x3iop6detail7IopSpu$name"
done
wrap="$wrap -Wl,--wrap=_ZNK4ps2x3iop6detail17IopImportRegistry6decodeEj" # IopImportRegistry::decode, called before each instruction
$cxx $wrap compare.o session.o driver.o libsd.o spu2.o system.o libps2_iop.a -o compare
$cxx make_session.o libps2_iop.a -o make_session
$cxx chip_against_reference.o spu2.o libps2_iop.a -o chip_against_reference
