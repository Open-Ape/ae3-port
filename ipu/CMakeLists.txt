cmake_minimum_required(VERSION 3.20)
project(ae3_ipu LANGUAGES CXX)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # Microsoft's library goes into the program: a player has to install nothing

add_library(ae3_ipu STATIC codes.cpp ipu.cpp picture.cpp)
target_include_directories(ae3_ipu PUBLIC .)
target_compile_features(ae3_ipu PUBLIC cxx_std_20)
set_target_properties(ae3_ipu PROPERTIES CXX_EXTENSIONS OFF)

if(MSVC)
    set(warnings /W4 /WX /permissive-)
else()
    set(warnings -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # What GCC says about sizes inside its own library is often wrong: shown, but not an error.
        list(APPEND warnings -Wno-error=array-bounds -Wno-error=stringop-overflow -Wno-error=stringop-overread -Wno-error=maybe-uninitialized)
    endif()
    # The inverse transform is the same on every processor as long as no two operations are joined into one.
    set_source_files_properties(picture.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
endif()
target_compile_options(ae3_ipu PRIVATE ${warnings})

include(CTest)
if(BUILD_TESTING)
    add_executable(ipu_chip_test tests/chip.cpp)
    target_compile_options(ipu_chip_test PRIVATE ${warnings})
    target_link_libraries(ipu_chip_test PRIVATE ae3_ipu)
    add_test(NAME ipu_chip COMMAND ipu_chip_test)
endif()
