cmake_minimum_required(VERSION 3.20)
project(ae3_sound LANGUAGES CXX)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # Microsoft's library goes into the program: a player has to install nothing

add_library(ae3_sound STATIC driver.cpp libsd.cpp spu2.cpp system.cpp)
target_include_directories(ae3_sound PUBLIC . PRIVATE ../common)
target_compile_features(ae3_sound PUBLIC cxx_std_20)
set_target_properties(ae3_sound PROPERTIES CXX_EXTENSIONS OFF)

if(MSVC)
    set(warnings /W4 /permissive- /WX)
else()
    set(warnings -Wall -Wextra -Wpedantic -Werror)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # What GCC says about sizes inside its own library is often wrong: shown, but not an error.
        list(APPEND warnings -Wno-error=array-bounds -Wno-error=stringop-overflow -Wno-error=stringop-overread -Wno-error=maybe-uninitialized)
    endif()
endif()
target_compile_options(ae3_sound PRIVATE ${warnings})

# The comparison with the original driver is not built here but by tests/build.sh: it needs the modules from the game's
# disc and an IOP to run them, and neither is in the repository.
include(CTest)
if(BUILD_TESTING)
    foreach(test IN ITEMS test_spu2 test_driver)
        add_executable(${test} tests/${test}.cpp)
        set_target_properties(${test} PROPERTIES CXX_EXTENSIONS OFF)
        target_compile_options(${test} PRIVATE ${warnings})
        target_link_libraries(${test} PRIVATE ae3_sound)
        add_test(NAME ${test} COMMAND ${test})
    endforeach()
endif()
