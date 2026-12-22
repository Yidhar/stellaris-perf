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

# stellaris_perf.dll: the optimizations
add_library(stellaris_perf SHARED
    perf/src/perf_main.cpp
    perf/src/perf_tweaks.cpp
    perf/src/perf_alloc.cpp
    perf/src/perf_combat.cpp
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
    perf/src/perf_frame_walks.cpp
    perf/src/perf_frame_wait.cpp
    perf/src/perf_gateway.cpp
    perf/src/perf_autodesign.cpp
    perf/src/perf_gateway_sites.asm
    perf/src/perf_walk_hints.asm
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
target_link_libraries(stellaris_perf PRIVATE minhook)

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

foreach(target stellaris_perf stellaris_bench tooltip_test design_test gateway_test)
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
