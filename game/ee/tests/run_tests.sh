#!/bin/bash
# Builds and runs all tests.
#   run_tests.sh <folder "tests" of ps2autotests> [<signatures.json>] [<root of the decompilation>]
# Compilers: $CXX_LIST, or g++ and clang++ as far as they exist. The statement check needs mips-linux-gnu-as and Linux.
here=$(cd "$(dirname "$0")" && pwd)
ee=$(dirname "$here")
if [ $# -lt 1 ]; then sed -n 2,4p "$0"; exit 2; fi
tests=$1; signatures=$2; decomp=$3
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
bad=0
list=${CXX_LIST:-$(for c in g++ clang++; do command -v $c; done)}
for cxx in $list; do
    $cxx -x c++ -O2 -c "$ee/ps2float/ps2float.c" -o "$tmp/ps2float.o" || exit 1
    for form in fast exact soft; do
        case $form in fast) flag=;; exact) flag=-DEE_EXACT;; soft) flag=-DEE_SOFT;; esac
        for level in -O0 -O2; do
            echo "== $(basename "$cxx") $form $level"
            $cxx -std=c++17 $level -msse4.1 -Wall -Wextra $flag "$here/test_ee.cpp" "$ee/ee_builtins.cpp" "$tmp/ps2float.o" -o "$tmp/test_ee" || { bad=1; continue; }
            "$tmp/test_ee" "$tests" > "$tmp/log" || bad=1
            grep -E 'FAILED|^all' "$tmp/log"
        done
    done
    # The software arithmetic must not depend on the caller's rounding mode.
    EE_TRUNCATE=1 "$tmp/test_ee" "$tests" > "$tmp/log" || bad=1
    echo "== $(basename "$cxx") soft, with MXCSR set to truncate"; grep -E 'FAILED|^all' "$tmp/log"
    if [ -n "$decomp" ]; then
        src=$decomp/src/lib/libgcc-3.2
        # One file per function, as libgcc is built.
        objects=
        printf '#define FINE_GRAINED_LIBRARIES\n#define US_SOFTWARE_GOFAST\n#define L_thenan_df\n#include "fp-bit.c"\n' > "$tmp/thenan.c"
        for name in dp_addsub_df dp_mul_df dp_div_df dp_fpcmp_parts_df dp_compare_df dp_si_to_df dp_df_to_si dp_make_df dp_pack_df \
            dp_unpack_df dp_df_to_sf fp_sf_to_df fp_make_sf thenan; do
            file=$src/$name.c; [ -f "$file" ] || file=$tmp/$name.c
            $cxx -x c -std=gnu89 -w -O1 -fno-strict-aliasing -DIN_GCC -DIN_LIBGCC2 -I "$src" -c "$file" -o "$tmp/$name.o" || bad=1
            objects="$objects $tmp/$name.o"
        done
        $cxx -std=c++17 -O2 -msse4.1 "$here/test_double.cpp" $objects -o "$tmp/test_double" && "$tmp/test_double" || bad=1
    fi
    if [ -n "$signatures" ] && command -v mips-linux-gnu-as > /dev/null; then
        echo "== $(basename "$cxx") statements"
        python3 "$here/check_asm.py" "$signatures" --cxx "$cxx" || bad=1
    fi
done
[ $bad = 0 ] && echo "all tests passed" || echo "THERE ARE FAILURES"
exit $bad
