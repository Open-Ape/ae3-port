#!/usr/bin/env bash
# Builds the services, their tests and the comparisons with the original modules.
# usage: build.sh <ps2xIOP with the recorder> <build folder> [compiler]
# ps2xIOP must let LWR directly behind LWL see what LWL has loaded: mcman, sio2d, CDVDMAN and CDVDFSV rely on it.
# Expects sound/, runtime/, common/ and recorder/ next to services/; other places: SOUND, RUNTIME, COMMON, RECORDER.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
iop=$(cd "$1" && pwd)
sound=${SOUND:-$root/sound} runtime=${RUNTIME:-$root/runtime} common=${COMMON:-$root/common} recorder=${RECORDER:-$root/recorder}
mkdir -p "$2" && cd "$2"
cxx=${3:-g++}
# The last one: the C library of Windows calls getenv and gmtime deprecated.
strict="-std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -D_CRT_SECURE_NO_WARNINGS"
includes="-I$here -I$here/.. -I$runtime -I$common -I$sound -I$recorder"

# The interpreter is not ours to clean up here: no -Werror for it.
if [ ! -f libps2_iop.a ]; then
    (cd "$iop/src" && find . -name '*.cpp' ! -name mcserv.cpp) | sed 's|^\./||' |
        xargs -P"$(nproc)" -I{} sh -c 'o=$(echo "$1" | tr / _); '"$cxx"' -std=c++20 -O2 -w -I"$2/include" -I"$2/src" -c "$2/src/$1" -o "iop_${o%.cpp}.o"' _ {} "$iop"
    ar rcs libps2_iop.a iop_*.o
fi
rm -f svc_*.o libservices.a
compile() { echo "$cxx $strict $includes -c '$1' -o 'svc_$(basename "${1%.cpp}").o'"; }
for source in "$here"/../*.cpp "$sound"/driver.cpp "$sound"/libsd.cpp "$sound"/spu2.cpp "$sound"/system.cpp; do compile "$source"; done |
    xargs -P"$(nproc)" -d '\n' -n1 sh -c
ar rcs libservices.a svc_*.o
for test in "$here"/test_*.cpp; do echo "$cxx $strict $includes '$test' libservices.a -o '$(basename "${test%.cpp}")'"; done |
    xargs -P"$(nproc)" -d '\n' -n1 sh -c
for test in "$here"/compare_*.cpp "$here"/replay_session.cpp; do
    echo "$cxx $strict $includes -isystem '$iop/include' -isystem '$iop' -isystem '$iop/src' '$test' libservices.a libps2_iop.a -o '$(basename "${test%.cpp}")'"
done | xargs -P"$(nproc)" -d '\n' -n1 sh -c
