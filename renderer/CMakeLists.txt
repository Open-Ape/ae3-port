cmake_minimum_required(VERSION 3.20)
project(ae3_renderer LANGUAGES CXX)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # Microsoft's library goes into the program: a player has to install nothing

add_library(ae3_renderer STATIC display.cpp list.cpp memory.cpp packets.cpp picture_file.cpp png.cpp replacements.cpp software.cpp texture_sum.cpp worker.cpp)
find_package(Threads REQUIRED)
include(../common/zlib.cmake) # for PNG files
target_link_libraries(ae3_renderer PUBLIC Threads::Threads PRIVATE zlibstatic)
target_include_directories(ae3_renderer PUBLIC . ../common)
target_compile_features(ae3_renderer PUBLIC cxx_std_20)
set_target_properties(ae3_renderer PROPERTIES CXX_EXTENSIONS OFF)

# The software drawing and the vector programs change the rounding mode and count on every float operation.
if(MSVC)
    set(warnings /W4 /permissive- /wd4324) # 4324: "padded due to alignment", which is what alignas asks for
    set(exact_floats /fp:strict)
else()
    set(warnings -Wall -Wextra -Wpedantic)
    set(exact_floats -ffp-contract=off -frounding-math)
endif()
target_compile_options(ae3_renderer PRIVATE ${warnings})
set_source_files_properties(software.cpp PROPERTIES COMPILE_OPTIONS "${exact_floats}")
if(NOT MSVC)
    set_source_files_properties(list.cpp packets.cpp PROPERTIES COMPILE_OPTIONS -msse4.1)
endif()

# The game's programs for VU1 as C++. AE3_VECTOR_PROGRAMS_AS_RECORDED is for tests: it repeats the arithmetic of the model
# that made the recorded pictures, to the last bit. The library ae3_renderer_programs is the form that this option chooses;
# the one with "_recorded" in its name is always the recorded form.
option(AE3_VECTOR_PROGRAMS_AS_RECORDED "Run the vector programs with the arithmetic of the recordings" OFF)
set(AE3_GAME "${CMAKE_CURRENT_SOURCE_DIR}/../game" CACHE PATH "Folder with the game's code: ee and vu")
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    # ee.h is written for GCC and Clang. This makes a copy with other type definitions, which every source reads first.
    set(ee "${CMAKE_CURRENT_BINARY_DIR}/msvc/ee.h")
    add_custom_command(OUTPUT "${ee}"
        COMMAND "${CMAKE_COMMAND}" "-Dfrom=${AE3_GAME}/ee/ee.h" "-Dto=${ee}"
            "-Dtypes=${CMAKE_CURRENT_SOURCE_DIR}/msvc/vector_types.h" -P "${CMAKE_CURRENT_SOURCE_DIR}/msvc/make_ee.cmake"
        DEPENDS "${AE3_GAME}/ee/ee.h" msvc/make_ee.cmake
        VERBATIM)
    add_custom_target(ae3_renderer_ee DEPENDS "${ee}")
endif()
function(use_vector_headers name) # of game/vu; see msvc/vector_types.h for the order in which a source includes them
    # Another namespace, so that a program can hold the game's own copy of these sources as well.
    target_compile_definitions(${name} PRIVATE vu=ae3_renderer_vu)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        add_dependencies(${name} ae3_renderer_ee)
        target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/msvc")
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|i.86")
        target_compile_options(${name} PRIVATE -msse4.1)
    endif()
    target_include_directories(${name} SYSTEM PRIVATE "${AE3_GAME}/ee" "${AE3_GAME}/vu") # not our warnings
endfunction()
function(add_vector_programs name)
    set(programs "${AE3_GAME}/vu/vu1_model.cpp" "${AE3_GAME}/vu/vu1_movie.cpp" "${AE3_GAME}/vu/vu1_particles.cpp")
    add_library(${name} STATIC vector_programs.cpp ${programs})
    target_link_libraries(${name} PUBLIC ae3_renderer)
    target_compile_definitions(${name} PRIVATE ${ARGN})
    target_compile_options(${name} PRIVATE ${warnings} ${exact_floats})
    use_vector_headers(${name})
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        set_source_files_properties(${programs} PROPERTIES
            COMPILE_OPTIONS "/FI${CMAKE_CURRENT_BINARY_DIR}/msvc/ee.h;/wd4805") # 4805: "|" of a bool and an int
    endif()
endfunction()
if(AE3_VECTOR_PROGRAMS_AS_RECORDED)
    add_vector_programs(ae3_renderer_programs VU_AS_RECORDED)
else()
    add_vector_programs(ae3_renderer_programs)
endif()

if(WIN32)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND NOT MSVC)
        # Only the files that use __uuidof, including through the Windows SDK's IID_PPV_ARGS.
        set_property(SOURCE d3d11/work.cpp d3d11/replaced.cpp window/overlay.cpp window/presenter.cpp
            tests/compare.cpp tests/film_check.cpp tests/film_speed.cpp tests/film_textures.cpp tests/fuzz.cpp tests/look_speed.cpp tests/look_test.cpp
            tests/replaced_d3d11.cpp tests/speed.cpp tests/synthetic_d3d11.cpp tests/viewer.cpp tests/window_test.cpp
            APPEND PROPERTY COMPILE_OPTIONS -Wno-language-extension-token)
    endif()
    # The graphics card. Its shaders are compiled while building, with the compiler library of the Windows SDK.
    add_executable(compile_shaders d3d11/shaders/compile.cpp)
    target_compile_features(compile_shaders PRIVATE cxx_std_20)
    target_link_libraries(compile_shaders PRIVATE d3dcompiler)
    set(shaders "${CMAKE_CURRENT_SOURCE_DIR}/d3d11/shaders")
    set(compiled "${CMAKE_CURRENT_BINARY_DIR}/shaders")
    file(MAKE_DIRECTORY "${compiled}")
    add_custom_command(OUTPUT "${compiled}/shaders.h"
        COMMAND compile_shaders "${shaders}" "${compiled}/shaders.h"
        DEPENDS compile_shaders "${shaders}/constants.hlsli" "${shaders}/copy.hlsl" "${shaders}/draw.hlsli"
            "${shaders}/draw_pixel.hlsl" "${shaders}/draw_vertex.hlsl" "${shaders}/look.hlsl" "${shaders}/replaced.hlsli"
        VERBATIM)
    add_library(ae3_renderer_d3d11 STATIC d3d11/d3d11.cpp d3d11/geometry.cpp d3d11/mirror.cpp d3d11/pipeline.cpp d3d11/plan.cpp
        d3d11/replaced.cpp d3d11/targets.cpp d3d11/texels.cpp d3d11/textures.cpp d3d11/work.cpp "${compiled}/shaders.h")
    target_include_directories(ae3_renderer_d3d11 PRIVATE "${compiled}" INTERFACE d3d11)
    target_compile_definitions(ae3_renderer_d3d11 PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(ae3_renderer_d3d11 PRIVATE ${warnings})
    target_link_libraries(ae3_renderer_d3d11 PUBLIC ae3_renderer d3d11)

    # The window with its swap chain, and the times at which it needs pictures.
    add_library(ae3_renderer_window STATIC window/pacer.cpp window/presenter.cpp window/window.cpp)
    target_include_directories(ae3_renderer_window PUBLIC window)
    target_compile_definitions(ae3_renderer_window PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE)
    target_compile_options(ae3_renderer_window PRIVATE ${warnings})
    target_link_libraries(ae3_renderer_window PUBLIC ae3_renderer_d3d11 dxgi user32)
    target_sources(ae3_renderer_window PRIVATE window/overlay.cpp)
    target_link_libraries(ae3_renderer_window PRIVATE d2d1 dwrite imm32)
endif()

include(CTest)
if(BUILD_TESTING)
    add_vector_programs(ae3_renderer_programs_recorded VU_AS_RECORDED)

    # Recorded lists, with the programs in the recorded form and in the form of the port.
    foreach(form IN ITEMS "" _fast)
        add_library(ae3_renderer_recording${form} STATIC tests/recording.cpp tests/film.cpp)
        target_include_directories(ae3_renderer_recording${form} PUBLIC tests)
        target_compile_options(ae3_renderer_recording${form} PRIVATE ${warnings})
    endforeach()
    target_link_libraries(ae3_renderer_recording PUBLIC ae3_renderer_programs_recorded)
    target_link_libraries(ae3_renderer_recording_fast PUBLIC ae3_renderer_programs)

    foreach(tool IN ITEMS picture statistics make_film film_reader)
        add_executable(${tool} tests/${tool}.cpp)
        target_compile_options(${tool} PRIVATE ${warnings})
        target_link_libraries(${tool} PRIVATE ae3_renderer_recording)
    endforeach()
    add_executable(picture_fast tests/picture.cpp)
    add_executable(programs tests/programs.cpp)
    add_executable(programs_recorded tests/programs.cpp)
    foreach(tool IN ITEMS picture_fast programs programs_recorded)
        target_compile_options(${tool} PRIVATE ${warnings})
    endforeach()
    target_link_libraries(picture_fast PRIVATE ae3_renderer_recording_fast)
    target_link_libraries(programs PRIVATE ae3_renderer_recording_fast)
    target_link_libraries(programs_recorded PRIVATE ae3_renderer_recording)
    add_test(NAME programs COMMAND programs)
    add_test(NAME programs_recorded COMMAND programs_recorded)
    add_executable(jacket_test tests/jacket.cpp)
    target_compile_options(jacket_test PRIVATE ${warnings})
    target_link_libraries(jacket_test PRIVATE ae3_renderer_programs)
    use_vector_headers(jacket_test)
    add_test(NAME jacket COMMAND jacket_test)
    add_executable(clipping_test tests/clipping.cpp)
    target_compile_options(clipping_test PRIVATE ${warnings})
    target_link_libraries(clipping_test PRIVATE ae3_renderer_programs)
    use_vector_headers(clipping_test)
    add_test(NAME clipping COMMAND clipping_test)
    add_executable(movie_colours tests/movie_colours.cpp)
    target_compile_options(movie_colours PRIVATE ${warnings})
    target_link_libraries(movie_colours PRIVATE ae3_renderer_programs)
    use_vector_headers(movie_colours)
    add_test(NAME movie_colours COMMAND movie_colours)
    add_executable(synthetic tests/synthetic.cpp)
    target_compile_options(synthetic PRIVATE ${warnings})
    target_link_libraries(synthetic PRIVATE ae3_renderer)
    add_test(NAME synthetic COMMAND synthetic)
    add_executable(comfort_test tests/comfort.cpp window/pacer.cpp)
    target_compile_options(comfort_test PRIVATE ${warnings})
    target_link_libraries(comfort_test PRIVATE ae3_renderer)
    add_test(NAME renderer_comfort COMMAND comfort_test)
    add_test(NAME film_reader COMMAND film_reader)
    # Lists on a thread of their own, against the same lists without one. Also with -fsanitize=thread.
    add_executable(worker_test tests/worker_test.cpp)
    target_compile_options(worker_test PRIVATE ${warnings})
    target_link_libraries(worker_test PRIVATE ae3_renderer)
    add_test(NAME worker_test COMMAND worker_test)
    # Pictures in place of the game's textures: their names, the files, and which one counts
    add_executable(replacements_tests tests/replacements_tests.cpp)
    target_compile_options(replacements_tests PRIVATE ${warnings})
    target_link_libraries(replacements_tests PRIVATE ae3_renderer zlibstatic) # it makes PNG files of its own
    add_test(NAME replacements COMMAND replacements_tests)

    # Damaged lists. Runs longer, and with recorded lists, when started by hand.
    add_executable(fuzz tests/fuzz.cpp)
    target_compile_options(fuzz PRIVATE ${warnings})
    target_link_libraries(fuzz PRIVATE ae3_renderer_recording)
    if(WIN32)
        target_compile_definitions(fuzz PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(fuzz PRIVATE ae3_renderer_d3d11 dxgi)
    endif()
    add_test(NAME fuzz COMMAND fuzz 5)

    if(WIN32)
        foreach(tool IN ITEMS compare speed synthetic_d3d11 replaced_d3d11 film_check look_test look_speed)
            add_executable(${tool} tests/${tool}.cpp)
            target_compile_definitions(${tool} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
            target_compile_options(${tool} PRIVATE ${warnings})
            target_link_libraries(${tool} PRIVATE ae3_renderer_recording ae3_renderer_d3d11 dxgi)
        endforeach()
        # A film with pictures of a mod, beside the same one without them
        add_executable(film_textures tests/film_textures.cpp)
        target_compile_definitions(film_textures PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_compile_options(film_textures PRIVATE ${warnings})
        target_link_libraries(film_textures PRIVATE ae3_renderer_recording_fast ae3_renderer_d3d11 dxgi)
        # The time of each field of a film, with the programs as the port runs them
        add_executable(film_speed tests/film_speed.cpp)
        target_compile_definitions(film_speed PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_compile_options(film_speed PRIVATE ${warnings})
        target_link_libraries(film_speed PRIVATE ae3_renderer_recording_fast ae3_renderer_d3d11 dxgi dbghelp winmm)
        add_test(NAME synthetic_d3d11 COMMAND synthetic_d3d11)
        add_test(NAME replaced_d3d11 COMMAND replaced_d3d11)
        add_test(NAME picture_look COMMAND look_test)
        # A film that is made while testing, compared now and then, and once more only at its end
        set(film "${CMAKE_CURRENT_BINARY_DIR}/synthetic_film")
        add_test(NAME make_film COMMAND make_film "${film}" 300 synthetic)
        add_test(NAME film_software COMMAND film_check "${film}" every=10) # more memories than wait for a card
        add_test(NAME film_compared COMMAND film_check "${film}" warp every=30 kept=${film}/kept)
        add_test(NAME film_at_the_end COMMAND film_check "${film}" warp every=0 fresh kept=${film}/kept)
        add_test(NAME film_textures COMMAND film_textures "${film}" "${film}/start" card=warp most=0 strict) # a folder without pictures, so nothing may be different
        set_tests_properties(make_film PROPERTIES FIXTURES_SETUP film)
        set_tests_properties(film_software film_compared film_at_the_end film_textures PROPERTIES FIXTURES_REQUIRED film)
        set_tests_properties(film_at_the_end PROPERTIES DEPENDS film_compared)

        foreach(tool IN ITEMS viewer window_test)
            add_executable(${tool} tests/${tool}.cpp tests/player.cpp)
            target_compile_definitions(${tool} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
            target_compile_options(${tool} PRIVATE ${warnings})
            target_link_libraries(${tool} PRIVATE ae3_renderer_window)
        endforeach()
        target_link_libraries(viewer PRIVATE ae3_renderer_recording_fast)
        add_test(NAME window_test COMMAND window_test)
    endif()

    # Recorded pictures hold data of the game and are not in the repository. Name their folder to test with them.
    set(AE3_PICTURES "" CACHE PATH "Folder with recorded pictures, one folder for each")
    if(AE3_PICTURES)
        file(GLOB fields LIST_DIRECTORIES true "${AE3_PICTURES}/*")
        foreach(field IN LISTS fields)
            get_filename_component(name "${field}" NAME)
            add_test(NAME picture_${name} COMMAND picture "${field}")
        endforeach()
    endif()
endif()
