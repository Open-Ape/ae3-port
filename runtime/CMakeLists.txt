cmake_minimum_required(VERSION 3.20)
project(ae3_runtime LANGUAGES C CXX ASM)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # Microsoft's library goes into the program: a player has to install nothing

if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR NOT WIN32)
    message(FATAL_ERROR "The runtime is a Windows program and is built with clang: -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++")
endif()

# The image and the way in and out of it. The test board uses this part alone.
add_library(ae3_runtime STATIC memory.cpp image.cpp json.cpp call.cpp call.S jumps.cpp faults.cpp instruction.cpp loops.cpp)
target_include_directories(ae3_runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_compile_features(ae3_runtime PUBLIC cxx_std_20)
set_target_properties(ae3_runtime PROPERTIES CXX_EXTENSIONS OFF)
target_compile_definitions(ae3_runtime PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX)
# The program lies above 4 GB, where nothing of the game is; the switch to another stack is not possible with a shadow stack.
# 8 MB of stack for the Windows side: with the usual 1 MB, a service that needs a megabyte would end the program.
target_link_options(ae3_runtime INTERFACE -Wl,/HIGHENTROPYVA,/DYNAMICBASE,/CETCOMPAT:NO,/STACK:0x800000)
target_compile_options(ae3_runtime PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror>)

# The console around the game, and the program that starts it
string(COMPARE EQUAL "${CMAKE_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}" alone)
if(alone)
    # The parts beside this one, without their tests, which belong to them. CTest asks the cache for this.
    option(BUILD_TESTING "Build the tests" ON)
    set(own_tests ${BUILD_TESTING})
    set(BUILD_TESTING OFF CACHE BOOL "Build the tests" FORCE)
    add_subdirectory(../services services EXCLUDE_FROM_ALL)
    add_subdirectory(../renderer renderer EXCLUDE_FROM_ALL)
    add_subdirectory(../platform platform EXCLUDE_FROM_ALL)
    set(AE3_IPU ../ipu CACHE PATH "Folder of the picture chip that decodes the movies")
    add_subdirectory(${AE3_IPU} ipu EXCLUDE_FROM_ALL)
    set(BUILD_TESTING ${own_tests} CACHE BOOL "Build the tests" FORCE)

    add_library(ae3_console STATIC kernel.cpp kernel_calls.cpp hardware.cpp timers.cpp dma.cpp graphics.cpp sif.cpp log.cpp)
    target_link_libraries(ae3_console PUBLIC ae3_runtime ae3_ipu PRIVATE ae3_renderer)
    set_target_properties(ae3_console PROPERTIES CXX_EXTENSIONS OFF)
    target_compile_options(ae3_console PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)

    # Which mods run, and what they change (docs/mods/FORMATS.md). A library for each piece, so that it can be built and tested without the others.
    # again.cpp knows whether two folders with memory cards hold the same, and waiting.cpp is for whoever reads a file on the game's thread.
    add_library(ae3_mods STATIC mods/json_text.cpp mods/list.cpp mods/choices.cpp mods/mod_json.cpp mods/start.cpp mods/sums.cpp program/again.cpp program/waiting.cpp)
    include(../common/zlib.cmake) # for packed files of the archive
    add_library(ae3_mods_files STATIC mods/files.cpp program/files_of_mods.cpp)
    add_library(ae3_mods_values STATIC mods/cards.cpp mods/keep.cpp mods/values.cpp)
    add_library(ae3_mods_code STATIC mods/code.cpp mods/object.cpp mods/services.cpp)
    add_library(ae3_mods_check STATIC mods/check.cpp)
    target_link_libraries(ae3_mods PUBLIC ae3_console PRIVATE bcrypt)
    target_link_libraries(ae3_mods_files PUBLIC ae3_mods PRIVATE ae3_renderer zlibstatic)
    target_link_libraries(ae3_mods_values PUBLIC ae3_mods)
    target_link_libraries(ae3_mods_code PUBLIC ae3_mods_values)
    target_link_libraries(ae3_mods_check PUBLIC ae3_mods_files ae3_mods_values ae3_mods_code)
    foreach(piece ae3_mods ae3_mods_files ae3_mods_values ae3_mods_code ae3_mods_check)
        set_target_properties(${piece} PROPERTIES CXX_EXTENSIONS OFF)
        target_compile_options(${piece} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)
    endforeach()

    add_library(ae3_start STATIC program/before_the_game.cpp program/watching.cpp program/chase.cpp program/disc_image.cpp program/options.cpp
                program/steering.cpp program/world.cpp program/question.cpp program/restart.cpp program/first_start.cpp program/version.cpp
                program/which_disc.cpp program/regional_disc.cpp program/frame_rate.cpp)
    target_link_libraries(ae3_start PUBLIC ae3_mods_check ae3_console ae3_services platform PRIVATE shell32 bcrypt comdlg32 zlibstatic)
    target_compile_options(ae3_start PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_executable(ae3-port program/main.cpp program/ending.cpp program/coverage.cpp program/drawing_thread.cpp program/patches.cpp program/pictures.cpp
                    program/player.cpp program/profile.cpp program/screen.cpp program/speed.cpp program/window_thread.cpp)
    target_link_libraries(ae3-port PRIVATE ae3_start ae3_renderer_programs ae3_renderer_window dbghelp)
    # Its version, its picture and what Windows shows of it
    enable_language(RC)
    set(menu_files program/menu_mods.cpp program/menu_draw.cpp ../renderer/window/letters.rc)
    target_sources(ae3-port PRIVATE program/menu_on_screen.cpp program/card.cpp program/extra_pictures.cpp program/between.cpp program/distance.cpp)
    set_source_files_properties(../renderer/window/letters.rc PROPERTIES OBJECT_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/../renderer/window/AtkinsonHyperlegible-Bold.ttf")
    target_sources(ae3-port PRIVATE program/menu.cpp program/menu_session.cpp ${menu_files})
    file(STRINGS ../version.txt version LIMIT_COUNT 1)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ../version.txt)
    string(REPLACE "." "," version_numbers "${version},0")
    target_sources(ae3-port PRIVATE program/card_load.cpp program/ae3-port.rc program/ae3-port.manifest)
    set_source_files_properties(program/version.cpp program/ae3-port.rc PROPERTIES COMPILE_DEFINITIONS "AE3_VERSION=\"${version}\";AE3_VERSION_NUMBERS=${version_numbers}")
    set_source_files_properties(program/ae3-port.rc PROPERTIES OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/program/open-ape.ico)
    # A program with a window: a double click opens no console beside it. What it prints still arrives where a script has asked for it.
    # The file of symbols is named without the folder in which it was made: that is nobody's business.
    target_link_options(ae3-port PRIVATE -Wl,/SUBSYSTEM:WINDOWS,/ENTRY:mainCRTStartup,/PDBALTPATH:ae3-port.pdb)
    target_compile_options(ae3-port PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

include(CTest)
if(BUILD_TESTING)
    # A tiny image in the format of the real one. The game's compiler target is not the one of this project, so clang and the
    # linker are called directly.
    get_filename_component(tools ${CMAKE_CXX_COMPILER} DIRECTORY)
    find_program(AE3_LLD NAMES ld.lld HINTS ${tools} REQUIRED)
    set(tiny_game ${CMAKE_CURRENT_BINARY_DIR}/tiny.elf)
    add_custom_command(OUTPUT ${tiny_game}
        COMMAND ${CMAKE_CXX_COMPILER} -x c --target=x86_64-pc-linux-gnux32 -Xclang -fforce-enable-int128 -O2 -msse4.1 -ffreestanding -fno-builtin
                -fno-pic -mno-red-zone -fno-stack-protector -fno-asynchronous-unwind-tables -fno-optimize-sibling-calls -Wall -Werror
                -c ${CMAKE_CURRENT_SOURCE_DIR}/tests/game.c -o tiny.o
        COMMAND ${AE3_LLD} -m elf32_x86_64 --image-base=0x03000000 -e 0 --build-id=none -z noexecstack --defsym=ps2=0
                --defsym=c_00100000=0x00100000 --defsym=c_001000A8=0x001000A8 --defsym=c_001000E0=0x001000E0 --defsym=c_00100118=0x00100118
                --defsym=c_00100128=0x00100128 --defsym=c_00100138=0x00100138 --defsym=c_00100170=0x00100170
                --defsym=runtime_missing=0x06000000 --defsym=runtime_service=0x06000010 --defsym=runtime_many=0x06000020 --defsym=runtime_fails=0x06000030 -o ${tiny_game} tiny.o
        DEPENDS tests/game.c)
    add_custom_target(tiny_game DEPENDS ${tiny_game})
    set_target_properties(tiny_game PROPERTIES FILE ${tiny_game}) # the test board uses it too
    add_executable(runtime_tests tests/tests.cpp)
    add_dependencies(runtime_tests tiny_game)
    target_link_libraries(runtime_tests PRIVATE ae3_runtime)
    target_compile_options(runtime_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    foreach(case address_space restart blocked_drawing blocked_view crossing registers failing_service null_pointers rounded_addresses divisions wrong_accesses jumps_at_the_end code_of_mods endless loader json places images found_at_a_jump stack_used_up given_a_wrong_address)
        add_test(NAME runtime_${case} COMMAND runtime_tests ${case} ${tiny_game})
        set_tests_properties(runtime_${case} PROPERTIES TIMEOUT 30)
    endforeach()
    # These two end with a sentence instead of going on.
    set_tests_properties(runtime_stack_used_up PROPERTIES PASS_REGULAR_EXPRESSION "used up the stack of the Windows side")
    set_tests_properties(runtime_given_a_wrong_address PROPERTIES PASS_REGULAR_EXPRESSION
        "used the address 0x12345678[.] It was answering a call of hands_on [(]mod moon-jump[)] [+]0x6[.] The wrong address can come from there[.]")
    add_executable(blocked tests/blocked.cpp)
    add_dependencies(blocked ae3_runtime)
    target_include_directories(blocked PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(blocked PRIVATE cxx_std_20)
    target_link_libraries(blocked PRIVATE $<TARGET_FILE:ae3_runtime>) # the file alone: its link options ask for the opposite
    target_link_options(blocked PRIVATE -Wl,/DYNAMICBASE:NO,/HIGHENTROPYVA:NO,/FIXED,/BASE:0x1000000)
    add_test(NAME runtime_blocked COMMAND blocked)
    set_tests_properties(runtime_blocked PROPERTIES TIMEOUT 30 PASS_REGULAR_EXPRESSION "where the game's main memory has to be. This was also so in a fresh process")
    # The same program under the name that only Linux needs (tools/for_wine.py): somebody has started that file on Windows.
    add_custom_command(TARGET blocked POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:blocked> $<TARGET_FILE_DIR:blocked>/blocked-wine.exe)
    add_test(NAME runtime_wrong_file COMMAND $<TARGET_FILE_DIR:blocked>/blocked-wine.exe)
    set_tests_properties(runtime_wrong_file PROPERTIES TIMEOUT 30 PASS_REGULAR_EXPRESSION "Please start the one without \"-wine\" in its name")

    if(alone)
        # Not a test itself: tries the program's window on a desktop that no screen shows.
        add_executable(hidden_desktop tests/hidden_desktop.cpp)
        target_compile_features(hidden_desktop PRIVATE cxx_std_20)
        target_compile_definitions(hidden_desktop PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _CRT_SECURE_NO_WARNINGS)
        target_compile_options(hidden_desktop PRIVATE -Wall -Wextra -Wpedantic -Werror)
        target_link_libraries(hidden_desktop PRIVATE user32)

        add_executable(oddities_tests tests/oddities_tests.cpp)
        target_compile_features(oddities_tests PRIVATE cxx_std_20)
        target_include_directories(oddities_tests PRIVATE ../common)
        target_compile_options(oddities_tests PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)
        add_test(NAME common_oddities COMMAND oddities_tests)

        # Parts of the program that need no game
        add_executable(program_tests tests/program_tests.cpp program/patches.cpp program/player.cpp program/version.cpp program/waiting.cpp)
        target_link_libraries(program_tests PRIVATE ae3_console)
        target_compile_options(program_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        foreach(case stillness disc expected slow_drive stage_entry picture_clock black_picture patches)
            add_test(NAME program_${case} COMMAND program_tests ${case})
            set_tests_properties(program_${case} PROPERTIES TIMEOUT 30)
        endforeach()
        add_test(NAME program_another_thread COMMAND program_tests another_thread)
        set_tests_properties(program_another_thread PROPERTIES PASS_REGULAR_EXPRESSION "nobody has caught .the drive with the pictures is away")

        add_executable(start_tests tests/start_tests.cpp)
        target_link_libraries(start_tests PRIVATE ae3_start)
        target_compile_options(start_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_dependencies(start_tests tiny_game)
        add_test(NAME program_start COMMAND start_tests game=${tiny_game})

        add_executable(face_press_tests tests/face_press_tests.cpp)
        target_include_directories(face_press_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(face_press_tests PRIVATE platform)
        target_compile_options(face_press_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_test(NAME program_face_press COMMAND face_press_tests)

        add_executable(question_tests tests/question_tests.cpp program/question.cpp program/version.cpp)
        target_link_libraries(question_tests PRIVATE ae3_console platform)
        target_compile_options(question_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_test(NAME program_questions COMMAND question_tests)
        # Each real dialog can spend two seconds taking focus on an isolated desktop.
        set_tests_properties(program_questions PROPERTIES TIMEOUT 180)

        add_executable(stop_messages_tests tests/stop_messages_tests.cpp program/player.cpp)
        target_link_libraries(stop_messages_tests PRIVATE ae3_console)
        target_compile_options(stop_messages_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        foreach(where own driver)
            add_test(NAME program_stop_message_${where} COMMAND stop_messages_tests ${where})
            set_tests_properties(program_stop_message_${where} PROPERTIES TIMEOUT 30 PASS_REGULAR_EXPRESSION "read 1 of 1")
        endforeach()

        add_test(NAME program_stop_message_fails COMMAND stop_messages_tests reporter)
        set_tests_properties(program_stop_message_fails PROPERTIES TIMEOUT 10 PASS_REGULAR_EXPRESSION "message 1:" FAIL_REGULAR_EXPRESSION "message 2:|read 1 of")

        add_executable(restart_tests tests/restart_tests.cpp program/restart.cpp)
        target_link_libraries(restart_tests PRIVATE ae3_console shell32)
        target_compile_options(restart_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_test(NAME program_restart COMMAND restart_tests --again last --settings "a b.ini" --mods off --without one,two --mods "my mods\\")
        set_tests_properties(program_restart PROPERTIES TIMEOUT 15)

        add_executable(again_tests tests/again_tests.cpp program/again.cpp)
        target_compile_features(again_tests PRIVATE cxx_std_20)
        target_include_directories(again_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_options(again_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_test(NAME program_again COMMAND again_tests)
        add_test(NAME program_settings_list COMMAND ae3-port --settings-list json)
        set_tests_properties(program_settings_list PROPERTIES TIMEOUT 10 PASS_REGULAR_EXPRESSION "\"section\":\"controller\",\"name\":\"cross\"")

        # The console around it, with a tiny game of its own. Every kernel call has its PS2 address here too.
        set(console_game ${CMAKE_CURRENT_BINARY_DIR}/console.elf)
        file(STRINGS tests/console_game.c calls REGEX "#define [A-Za-z0-9]+ c_00")
        set(addresses "")
        foreach(line IN LISTS calls ITEMS "c_00435700")
            string(REGEX REPLACE ".*c_(00[0-9A-F]+).*" "--defsym=c_\\1=0x\\1" symbol ${line})
            list(APPEND addresses ${symbol})
        endforeach()
        add_custom_command(OUTPUT ${console_game}
            COMMAND ${CMAKE_CXX_COMPILER} -x c --target=x86_64-pc-linux-gnux32 -Xclang -fforce-enable-int128 -O2 -msse4.1 -ffreestanding -fno-builtin
                    -fno-pic -mno-red-zone -fno-stack-protector -fno-asynchronous-unwind-tables -fno-strict-aliasing -Wall -Werror
                    -c ${CMAKE_CURRENT_SOURCE_DIR}/tests/console_game.c -o console.o
            COMMAND ${AE3_LLD} -m elf32_x86_64 --image-base=0x03000000 -e 0 --build-id=none -z noexecstack ${addresses}
                    --defsym=runtime_print=0x06000010 -o ${console_game} console.o
            DEPENDS tests/console_game.c)
        add_custom_target(console_game DEPENDS ${console_game})
        add_executable(console_tests tests/console_tests.cpp program/coverage.cpp)
        add_dependencies(console_tests console_game)
        target_link_libraries(console_tests PRIVATE ae3_console)
        target_compile_options(console_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        foreach(case delete exit resume suspend terminate wakeup sleep stat dmac_order intc_order order no_signal loops_and_timers registers long_jumps second_processor late_packet
                scratchpad scratchpad_chain scratchpad_parts tag_interrupt signal label list_interrupts storm loop_place handler_suspends many_waits european_many_waits polls text_line
                all_wait register_waits loop_waits handler_waits handler_loops unknown_strict signal_never register_for_ever signal_never_for_a_player unknown register_given_up)
            add_test(NAME console_${case} COMMAND console_tests ${case} ${console_game} ${CMAKE_CURRENT_SOURCE_DIR}/tests/ps2autotests)
            set_tests_properties(console_${case} PROPERTIES TIMEOUT 30)
        endforeach()
        add_test(NAME console_coverage COMMAND console_tests order ${console_game} ${CMAKE_CURRENT_SOURCE_DIR}/tests/ps2autotests ${CMAKE_CURRENT_BINARY_DIR}/coverage.txt)
        set_tests_properties(console_coverage PROPERTIES TIMEOUT 30)
        # These end with a sentence: what they wait for never comes.
        set_tests_properties(console_all_wait PROPERTIES PASS_REGULAR_EXPRESSION "all threads have waited for ten seconds")
        set_tests_properties(console_register_waits PROPERTIES PASS_REGULAR_EXPRESSION "has read I_STAT for ten seconds")
        set_tests_properties(console_loop_waits PROPERTIES PASS_REGULAR_EXPRESSION "has waited here for ten seconds")
        set_tests_properties(console_handler_waits PROPERTIES PASS_REGULAR_EXPRESSION "calls WaitSema in an interrupt handler")
        set_tests_properties(console_handler_loops PROPERTIES PASS_REGULAR_EXPRESSION "waits in an interrupt handler")
        set_tests_properties(console_unknown_strict PROPERTIES PASS_REGULAR_EXPRESSION "The game has stopped. It called a function of this program that failed: reads register 10003040|The game has stopped. It reads register 10003040, which is not there yet")
        set_tests_properties(console_signal_never PROPERTIES PASS_REGULAR_EXPRESSION "for half a minute in the thread that draws the pictures")
        set_tests_properties(console_register_for_ever PROPERTIES PASS_REGULAR_EXPRESSION "has read I_STAT for ten seconds")
        set_tests_properties(console_signal_never_for_a_player PROPERTIES PASS_REGULAR_EXPRESSION "has waited for a signal for a minute, and that does not come")

        # How far the graphics card is behind, and how fine a picture it can draw in time. With the processor as the card
        add_executable(card_load_tests tests/card_load_tests.cpp program/card_load.cpp)
        target_include_directories(card_load_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_definitions(card_load_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
        target_compile_options(card_load_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -Wno-language-extension-token)
        target_link_libraries(card_load_tests PRIVATE ae3_renderer_d3d11 d3d11)
        add_test(NAME program_card_load COMMAND card_load_tests)

        # The window of the program with its drawing thread, without a game. The test looks into both
        add_executable(screen_tests tests/screen_tests.cpp program/drawing_thread.cpp program/speed.cpp program/window_thread.cpp)
        target_link_libraries(screen_tests PRIVATE ae3_console ae3_renderer_programs ae3_renderer_window)
        target_compile_options(screen_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        set_source_files_properties(tests/screen_tests.cpp PROPERTIES COMPILE_OPTIONS -fno-access-control)
        target_sources(screen_tests PRIVATE program/menu_on_screen.cpp program/card.cpp program/extra_pictures.cpp program/between.cpp program/distance.cpp program/menu.cpp program/menu_session.cpp ${menu_files})
        target_link_libraries(screen_tests PRIVATE platform ae3_mods)
        foreach(part finer fetched_later european restored idle between end end_with_failure menu menu_open)
            add_test(NAME program_screen_${part} COMMAND screen_tests ${part})
            set_tests_properties(program_screen_${part} PROPERTIES TIMEOUT 60)
        endforeach()

        # What the port's menu says and does, without a window. It draws with the processor
        add_executable(menu_tests tests/menu_tests.cpp program/menu.cpp ${menu_files})
        target_link_libraries(menu_tests PRIVATE ae3_renderer_window platform ae3_mods)
        target_include_directories(menu_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_options(menu_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_test(NAME program_menu COMMAND menu_tests)

        # What is said about a file that is not the disc
        add_executable(disc_tests tests/disc_tests.cpp program/which_disc.cpp)
        target_compile_features(disc_tests PRIVATE cxx_std_20)
        target_compile_definitions(disc_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
        target_include_directories(disc_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_options(disc_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        target_link_libraries(disc_tests PRIVATE bcrypt)
        add_test(NAME program_which_disc COMMAND disc_tests)
        add_executable(regional_tests tests/regional_tests.cpp program/disc_image.cpp program/which_disc.cpp)
        target_link_libraries(regional_tests PRIVATE ae3_mods_files platform bcrypt zlibstatic)
        target_compile_options(regional_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_test(NAME program_regional COMMAND regional_tests)

        add_executable(input_tests tests/input_tests.cpp program/world.cpp program/steering.cpp program/chase.cpp program/again.cpp
                       program/regional_disc.cpp program/disc_image.cpp program/waiting.cpp program/which_disc.cpp)
        target_link_libraries(input_tests PRIVATE ae3_mods_files platform bcrypt zlibstatic)
        target_compile_options(input_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_test(NAME program_recorded_input COMMAND input_tests)

        # Mods (docs/mods/FORMATS.md). Objects as their makers have them: each source in tests/mods becomes one, for the tiny game
        set(kit ${CMAKE_CURRENT_SOURCE_DIR}/../tools/modkit)
        set(folder_for_objects ${CMAKE_CURRENT_BINARY_DIR}/mods)
        file(MAKE_DIRECTORY ${folder_for_objects})
        file(GLOB sources CONFIGURE_DEPENDS tests/mods/*.c tests/mods/*.cpp)
        set(objects "")
        foreach(source IN LISTS sources)
            get_filename_component(name ${source} NAME_WE)
            set(own_options "")
            if(source MATCHES "[.]cpp$")
                set(own_options -std=c++20 -fno-exceptions -fno-rtti -fno-threadsafe-statics)
            endif()
            add_custom_command(OUTPUT ${folder_for_objects}/${name}.o
                COMMAND ${CMAKE_C_COMPILER} --target=x86_64-pc-linux-gnux32 -Xclang -fforce-enable-int128 -O2 -msse4.1 -ffreestanding -fno-pic -mno-red-zone
                        -fstack-clash-protection -fno-stack-protector -fno-asynchronous-unwind-tables -fno-optimize-sibling-calls -fno-strict-aliasing -fwrapv
                        -ffp-contract=off ${own_options}
                        -Wall -Wextra -Werror -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/mods -I ${kit}/include -c ${source} -o ${folder_for_objects}/${name}.o
                DEPENDS ${source} tests/mods/common.h tests/mods/loader_part.h ../game/mods/moments.h ${kit}/include/ae3_mod.h)
            list(APPEND objects ${folder_for_objects}/${name}.o)
        endforeach()
        add_custom_target(made_up_mods DEPENDS ${objects})
        # Each of these programs runs all of its cases side by side, so a new case needs no line here (tests/mods_tests.h).
        set(jumps_needs ae3_console)
        set(mods_json_needs ae3_mods)
        set(mods_list_needs ae3_mods)
        set(mods_check_needs ae3_mods_check ae3_renderer) # it makes PNG files for them
        set(mods_files_needs ae3_mods_files ae3_renderer zlibstatic)
        set(mods_disc_needs ae3_mods_files platform bcrypt zlibstatic)
        set(mods_second_disc_needs ${mods_disc_needs})
        set(mods_values_needs ae3_mods_values)
        set(mods_cards_needs ae3_mods_values)
        set(mods_object_needs ae3_mods_code)
        foreach(name jumps mods_json mods_list mods_check mods_files mods_disc mods_second_disc mods_values mods_cards mods_object)
            set(test ${name}_tests)
            add_executable(${test} tests/${test}.cpp)
            add_dependencies(${test} tiny_game made_up_mods)
            target_link_libraries(${test} PRIVATE ${${name}_needs})
            target_compile_options(${test} PRIVATE -Wall -Wextra -Wpedantic -Werror)
            add_test(NAME ${name} COMMAND ${test} game=${tiny_game} objects=${folder_for_objects} examples=${CMAKE_CURRENT_SOURCE_DIR}/../docs/mods/examples
                     header=${kit}/include/ae3_mod.h closed=${kit}/closed.txt)
            set_tests_properties(${name} PROPERTIES TIMEOUT 60)
        endforeach()
        # The program itself says the same about mods as mods/check.cpp. It is not built for the test above, which each piece can run without the others.
        add_test(NAME program_check_mods COMMAND mods_check_tests program=$<TARGET_FILE:ae3-port> the_program)
        set_tests_properties(program_check_mods PROPERTIES TIMEOUT 60)
        target_sources(jumps_tests PRIVATE program/coverage.cpp)
        target_sources(mods_disc_tests PRIVATE program/regional_disc.cpp program/disc_image.cpp program/which_disc.cpp)
        target_sources(mods_second_disc_tests PRIVATE program/regional_disc.cpp program/disc_image.cpp) # it has a which_disc.cpp of its own for its made-up discs
    endif()
endif()
