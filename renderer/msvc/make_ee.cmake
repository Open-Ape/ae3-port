# Writes ${to}: game/ee/ee.h with its type definitions replaced by vector_types.h. Its arithmetic is not touched.
file(READ "${from}" text)
string(REGEX REPLACE "typedef [a-z0-9_]+ ee_[a-z0-9]+ __attribute__\\(\\(vector_size\\(16\\)\\)\\);\r?\n" "" text "${text}")
string(REPLACE "typedef unsigned __int128 ee_u128;" "#include \"${types}\"" text "${text}")
# A choice between __m128 and the type that vector_types.h puts in its place has no common type.
string(REPLACE ": (__m128)a;" ": a.value;" text "${text}")
if(text MATCHES "vector_size|__int128" OR NOT text MATCHES "vector_types.h")
    message(FATAL_ERROR "${from}: the type definitions are not the ones that make_ee.cmake knows")
endif()
# This compiler leaves some of these small functions as calls, inside the innermost loops of the vector programs.
string(REGEX REPLACE "#define EE_FN [^\r\n]*" "#define EE_FN static __forceinline" text "${text}")
file(WRITE "${to}" "${text}")
