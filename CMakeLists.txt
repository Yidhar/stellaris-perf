cmake_minimum_required(VERSION 3.20)
project(StellarisPerf LANGUAGES C CXX ASM_MASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

# MinHook (the perf plugin's inline hooks)
FetchContent_Declare(
    minhook
    GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
    GIT_TAG        v1.3.4
)
FetchContent_MakeAvailable(minhook)

# the plugin's version, in the names of the compiled shaders it keeps on disk
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS plugin/stl-plugin.json)
file(READ plugin/stl-plugin.json PERF_MANIFEST)
string(JSON PERF_VERSION GET "${PERF_MANIFEST}" version)
# failures on demand for the tests of the fallbacks (perf_fault.hpp); never in a release
option(PERF_TEST_FAULTS "the ini key test_faults makes parts of the plugin fail" OFF)

# Which way strike crafts are shown by default is set in one place, the shipped ini: the DLL uses the same number when an
# older ini of the user does not have the key.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS plugin/defaults/stellaris_perf.ini)
file(STRINGS plugin/defaults/stellaris_perf.ini PERF_CRAFT_DISPLAY REGEX "^craft_display=[0-3]$")
if (NOT PERF_CRAFT_DISPLAY)
    message(FATAL_ERROR "plugin/defaults/stellaris_perf.ini: craft_display is missing")
endif()
string(REPLACE "craft_display=" "" PERF_CRAFT_DISPLAY "${PERF_CRAFT_DISPLAY}")
add_compile_definitions(PERF_CRAFT_DISPLAY=${PERF_CRAFT_DISPLAY})

# stellaris_perf.dll: the optimizations
add_library(stellaris_perf SHARED
    perf/src/perf_main.cpp
    perf/src/perf_tweaks.cpp
    perf/src/perf_alloc.cpp
    perf/src/perf_combat.cpp
    perf/src/perf_micro.cpp
    perf/src/perf_colony.cpp
    perf/src/perf_jobs.cpp
    perf/src/perf_nodes.cpp
    perf/src/perf_ai.cpp
    perf/src/perf_weight.cpp
    perf/src/perf_trigger.cpp
    perf/src/perf_ships.cpp
    perf/src/perf_save.cpp
    perf/src/perf_writer.cpp
    perf/src/perf_render.cpp
    perf/src/perf_galaxy.cpp
    perf/src/perf_galaxy_capture.cpp
    perf/src/perf_galaxy_gpu.cpp
    perf/src/perf_galaxy_display.cpp
    perf/src/perf_frame_walks.cpp
    perf/src/perf_view.cpp
    perf/src/perf_trails.cpp
    perf/src/perf_flock.cpp
    perf/src/perf_exhaust.cpp
    perf/src/perf_turrets.cpp
    perf/src/perf_instances.cpp
    perf/src/perf_pool.cpp
    perf/src/perf_craft_lookup.cpp
    perf/src/perf_frame_wait.cpp
    perf/src/perf_gateway.cpp
    perf/src/perf_autodesign.cpp
    perf/src/perf_gateway_sites.asm
    perf/src/perf_walk_hints.asm
    perf/src/perf_particles.cpp
    perf/src/perf_particle_sites.asm
    perf/src/perf_trail_sites.asm
    perf/src/perf_ui.cpp
    perf/src/perf_tooltip.cpp
    perf/src/perf_gui.cpp
    perf/src/perf_design.cpp
    perf/src/perf_startup.cpp
    perf/src/perf_startup_files.cpp
    perf/src/perf_startup_script.cpp
    perf/src/perf_input.cpp
    perf/src/perf_phase.cpp
)
target_include_directories(stellaris_perf PRIVATE perf/include sdk)
target_link_libraries(stellaris_perf PRIVATE minhook d3d11 d3dcompiler dxgi dcomp dwmapi ole32)
target_compile_definitions(stellaris_perf PRIVATE PERF_VERSION="${PERF_VERSION}" $<$<BOOL:${PERF_TEST_FAULTS}>:PERF_TEST_FAULTS>)

# stellaris_bench.dll: frame counter, pause and speed control for the benchmark scripts
add_library(stellaris_bench SHARED
    bench/src/bench_main.cpp
    bench/src/bench_frame.cpp
)
target_include_directories(stellaris_bench PRIVATE bench/include sdk)
target_link_libraries(stellaris_bench PRIVATE d3d11 dxgi)

# tooltip_test.exe: perf_tooltip's call-site hooks and cache against a stand-in for the engine's code (no game needed)
add_executable(tooltip_test
    tests/tooltip_test.cpp
    perf/src/perf_tooltip.cpp
    perf/src/perf_input.cpp
)
target_include_directories(tooltip_test PRIVATE perf/include sdk)
target_link_libraries(tooltip_test PRIVATE minhook)

# design_test.exe: perf_design's hooks, its per-evaluation multipliers and its GUI cache against a stand-in for the
# engine's design ranking (no game needed)
add_executable(design_test
    tests/design_test.cpp
    perf/src/perf_design.cpp
    perf/src/perf_input.cpp
)
target_include_directories(design_test PRIVATE perf/include sdk)
target_link_libraries(design_test PRIVATE minhook)

add_executable(gateway_test tests/gateway_test.cpp)
target_include_directories(gateway_test PRIVATE perf/include sdk)

# bulk_test.exe: perf_bulk's batched removal against the engine's plain algorithm (no game needed)
add_executable(bulk_test tests/bulk_test.cpp)
target_include_directories(bulk_test PRIVATE perf/include)

# craft_test.exe: the strike craft table against the engine's search, under every change its list goes through (no game needed)
add_executable(craft_test tests/craft_test.cpp)
target_include_directories(craft_test PRIVATE perf/include)

# shader_test.exe: the engine's shader text rewritten for instancing, drawn on the software renderer both ways and compared;
# the disk cache with damaged, foreign and missing files (no game needed)
add_executable(shader_test tests/shader_test.cpp)
target_include_directories(shader_test PRIVATE perf/include)
target_link_libraries(shader_test PRIVATE d3d11 d3dcompiler)

# exhaust_test.exe: the strike crafts' flames: the time a flame has burnt after days of battle, the crafts' data, and the
# particle shader rewritten, drawn on the software renderer and compared with the places worked out here (no game needed)
add_executable(exhaust_test tests/exhaust_test.cpp)
target_include_directories(exhaust_test PRIVATE perf/include)
target_link_libraries(exhaust_test PRIVATE d3d11 d3dcompiler)

# pool_test.exe: the plugin's threads: every element once, exceptions, jobs in quick succession (no game needed)
add_executable(pool_test tests/pool_test.cpp perf/src/perf_pool.cpp)
target_include_directories(pool_test PRIVATE perf/include)

# boids_test.exe: the strike crafts' flocking: limits, frame rates, threads, pauses, how steady the paths are (no game needed)
add_executable(boids_test tests/boids_test.cpp)
target_include_directories(boids_test PRIVATE perf/include)

# short_list_test.exe: the short list of turrets lent to the engine, whatever is done to it (no game needed)
add_executable(short_list_test tests/short_list_test.cpp)
target_include_directories(short_list_test PRIVATE perf/include)

foreach(target stellaris_perf stellaris_bench tooltip_test design_test gateway_test bulk_test craft_test shader_test pool_test boids_test short_list_test exhaust_test)
    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
    endif()
    set_target_properties(${target} PROPERTIES OUTPUT_NAME ${target} PREFIX "")
endforeach()

# The plugin folder as the launcher expects it (docs/PLUGINS.md of the launcher): stl-plugin.json, the DLL, defaults\.
# Build\plugin\stellaris-perf can be installed or linked with `stl plugin install [--link] build\plugin\stellaris-perf`.
set(PERF_PLUGIN_DIR "${CMAKE_BINARY_DIR}/plugin/stellaris-perf")
add_custom_target(stellaris_perf_plugin ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${PERF_PLUGIN_DIR}/defaults"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:stellaris_perf>" "${PERF_PLUGIN_DIR}/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/plugin/stl-plugin.json" "${PERF_PLUGIN_DIR}/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/plugin/defaults/stellaris_perf.ini" "${PERF_PLUGIN_DIR}/defaults/"
    DEPENDS stellaris_perf
    COMMENT "Assembling ${PERF_PLUGIN_DIR}")
