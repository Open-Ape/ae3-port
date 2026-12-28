cmake_minimum_required(VERSION 3.20)
project(ae3_platform LANGUAGES CXX)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # Microsoft's library goes into the program: a player has to install nothing

add_library(platform STATIC
    controller.cpp controllers_list.cpp gaming_input.cpp keyboard.cpp layout.cpp pad_state.cpp pads.cpp polled_controllers.cpp
    ports.cpp settings.cpp setting_words.cpp sony.cpp
    sony_controllers.cpp switch2.cpp switch2_controllers.cpp sound_format.cpp sound_stream.cpp speaker.cpp wasapi.cpp)
target_compile_features(platform PUBLIC cxx_std_20)
set_target_properties(platform PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(platform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_compile_definitions(platform PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
# All of them belong to Windows.
target_link_libraries(platform PUBLIC avrt cfgmgr32 hid ole32 oleaut32 runtimeobject user32 winusb xinput)

add_library(platform_warnings INTERFACE)
if(MSVC)
    target_compile_options(platform_warnings INTERFACE /W4 /WX /permissive- /utf-8 /EHsc)
else()
    target_compile_options(platform_warnings INTERFACE -Wall -Wextra -Wpedantic -Werror)
endif()
target_link_libraries(platform PRIVATE platform_warnings)

# Only for the folder alone; the program has tests of its own.
if(NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    return()
endif()
enable_testing()
foreach(name pads sound settings switch2 comfort input tempo)
    add_executable(test_${name} tests/test_${name}.cpp)
    target_link_libraries(test_${name} PRIVATE platform platform_warnings)
endforeach()
add_test(NAME platform_pads COMMAND test_pads)
add_test(NAME platform_input COMMAND test_input)
add_test(NAME platform_switch2 COMMAND test_switch2)
add_test(NAME platform_settings COMMAND test_settings)
add_test(NAME platform_comfort COMMAND test_comfort)
add_test(NAME platform_tempo COMMAND test_tempo)
foreach(part filter stop slow faster slower screens speaker european european_slow european_hours)
    add_test(NAME platform_sound_${part} COMMAND test_sound ${part})
endforeach()
# Not a test of its own accord: they need this PC's devices. See README.md.
foreach(name try_speaker try_pads)
    add_executable(${name} tests/${name}.cpp)
    target_link_libraries(${name} PRIVATE platform platform_warnings)
endforeach()
