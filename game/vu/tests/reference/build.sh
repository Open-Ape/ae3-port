#!/bin/bash
# Builds the interpreter outside of its project, with the headers in standins/ in place of the parts it does not need here.
#   build.sh <folder of the interpreter (reape3)> <target folder> <compiler> [console]
# "console": with the console's arithmetic (ps2float) for add, multiply, multiply-add, minimum, maximum, division and roots.
here=$(cd "$(dirname "$0")" && pwd)
source=$1; target=$2; cxx=$3; console=$4
ee=${EE:-$here/../../../ee}
mkdir -p "$target/runtime"
cp "$source"/ps2_vu1_core.cpp "$source"/ps2_vu1_lower.cpp "$source"/ps2_vu1_upper.cpp "$source"/ps2_vu1_detail.h "$source"/ps2_vu1_aot.h "$target/"
cp "$source"/ps2_vu1.h "$source"/ps2_vu1_capture.h "$target/runtime/"
flags="-std=c++20 -O2 -msse4.1 -frounding-math -ffp-contract=off -mlong-double-64 -w -I$target -I$here -I$here/standins -I$ee/ps2float"
if [ "$console" = console ]; then python3 "$here/console_arithmetic.py" "$target" || exit 1; fi
# long double has 64 bits as with the compiler the recordings were made with.
for part in ps2_vu1_core ps2_vu1_lower ps2_vu1_upper; do $cxx $flags -c "$target/$part.cpp" -o "$target/$part.o" || exit 1; done
$cxx $flags -c "$here/reference.cpp" -o "$target/reference.o" || exit 1
$cxx -x c++ -O2 -c "$ee/ps2float/ps2float.c" -o "$target/ps2float.o" || exit 1
