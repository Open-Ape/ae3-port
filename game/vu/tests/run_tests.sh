#!/bin/bash
# Builds and runs the tests in all three forms of the arithmetic.
#   INTERPRETER=<folder with ps2_vu1_core.cpp ...> VU0_PROGRAM=<file> MODEL_PROGRAM=<file> PARTICLES_PROGRAM=<file> run_tests.sh <recorded .vu1>...
# Also from the environment: CXX (clang++), EE (folder game/ee), OUT (where to build), ARGS (for test_runs, for example "-c 1"),
# FORMS ("recorded exact fast"), FLAGS. The program images are only read by the interpreter; without them those tests are left out.
here=$(cd "$(dirname "$0")" && pwd); vu=$here/..
CXX=${CXX:-clang++}; export EE=${EE:-$vu/../ee}; OUT=${OUT:-$(mktemp -d)}; ARGS=${ARGS--c 1}
[ -f "$INTERPRETER/ps2_vu1_core.cpp" ] || { echo "INTERPRETER does not name the folder of the interpreter"; exit 2; }
result=0
for form in ${FORMS:-recorded exact fast}; do
    case $form in
        recorded) define=-DVU_AS_RECORDED; reference=recorded;;
        exact) define=-DEE_EXACT; reference=console;;
        fast) define=; reference=console;;
    esac
    [ -f "$OUT/$reference/ps2float.o" ] || bash "$here/reference/build.sh" "$INTERPRETER" "$OUT/$reference" "$CXX" "$reference" || exit 2
    o=$OUT/$reference
    $CXX -std=c++17 -O2 -msse4.1 -frounding-math -ffp-contract=off -Wall -Wextra $FLAGS $define -I"$EE" "$here/test_runs.cpp" \
        "$vu"/vu0.cpp "$vu"/vu1_model.cpp "$vu"/vu1_particles.cpp "$vu"/vu1_movie.cpp "$vu"/vu_common.cpp "$EE/ee_builtins.cpp" \
        "$o"/ps2_vu1_core.o "$o"/ps2_vu1_lower.o "$o"/ps2_vu1_upper.o "$o"/reference.o "$o"/ps2float.o -o "$OUT/test_$form" || exit 2
    "$OUT/test_$form" $ARGS "$@" || result=1
done
[ $result = 0 ] && echo "ALL SAME" || echo "DIFFERENCES FOUND"
exit $result
