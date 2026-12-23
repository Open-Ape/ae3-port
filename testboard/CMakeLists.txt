cmake_minimum_required(VERSION 3.20)
project(ae3_testboard LANGUAGES C CXX ASM)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # Microsoft's library goes into the program: a player has to install nothing

include(CTest)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../runtime runtime)

# The page is part of the program, so that a result is one file.
file(READ page.html page_html)
file(CONFIGURE OUTPUT page_text.h CONTENT "#pragma once\ninline constexpr char page_text[] = R\"page(@page_html@)page\";\n" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS page.html)

add_library(ae3_board STATIC page.cpp recording.cpp replay.cpp signature.cpp)
target_include_directories(ae3_board PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(ae3_board PUBLIC ae3_runtime)
target_compile_options(ae3_board PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)

add_executable(testboard main.cpp)
target_link_libraries(testboard PRIVATE ae3_board)
target_compile_options(testboard PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)

if(BUILD_TESTING)
    get_target_property(tiny_game tiny_game FILE)
    add_executable(board_tests tests/tests.cpp)
    add_dependencies(board_tests tiny_game testboard)
    target_include_directories(board_tests PRIVATE ../runtime/tests)
    target_link_libraries(board_tests PRIVATE ae3_board)
    target_compile_options(board_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    foreach(case answer run)
        add_test(NAME board_${case} COMMAND board_tests ${case} ${tiny_game} $<TARGET_FILE:testboard>)
        set_tests_properties(board_${case} PROPERTIES TIMEOUT 60)
    endforeach()
endif()
