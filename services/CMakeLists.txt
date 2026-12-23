cmake_minimum_required(VERSION 3.20)
project(ae3_services LANGUAGES CXX)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # Microsoft's library goes into the program: a player has to install nothing

if(NOT TARGET ae3_sound)
    add_subdirectory(../sound sound)
endif()

add_library(ae3_services STATIC board.cpp card_folder.cpp cards.cpp device_file.cpp disc.cpp drive.cpp dualshock2.cpp file3.cpp
    file3_index.cpp file3_streams.cpp heap.cpp iso.cpp modules.cpp pads.cpp processor.cpp sound_service.cpp system_files.cpp)
target_include_directories(ae3_services PUBLIC . ../runtime ../common)
target_link_libraries(ae3_services PUBLIC ae3_sound)
target_compile_features(ae3_services PUBLIC cxx_std_20)
set_target_properties(ae3_services PROPERTIES CXX_EXTENSIONS OFF)

if(MSVC)
    set(warnings /W4 /permissive- /WX)
else()
    set(warnings -Wall -Wextra -Wpedantic -Werror)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # What GCC says about sizes inside its own library is often wrong: shown, but not an error.
        list(APPEND warnings -Wno-error=array-bounds -Wno-error=stringop-overflow -Wno-error=stringop-overread -Wno-error=maybe-uninitialized)
    endif()
endif()
target_compile_options(ae3_services PRIVATE ${warnings})

include(CTest)
if(BUILD_TESTING)
    foreach(name IN ITEMS system disc drive file3 pads cards)
        add_executable(test_services_${name} tests/test_${name}.cpp)
        target_include_directories(test_services_${name} PRIVATE tests)
        target_compile_options(test_services_${name} PRIVATE ${warnings})
        target_link_libraries(test_services_${name} PRIVATE ae3_services)
        add_test(NAME services_${name} COMMAND test_services_${name})
    endforeach()
    # The comparisons with the original modules (tests/compare_*.cpp, tests/replay_session.cpp) need ps2xIOP and files from
    # the disc, which are not in the repository. tests/build.sh builds them.
endif()
