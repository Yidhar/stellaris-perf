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
    perf/src/perf_state.cpp
    perf/src/perf_tweaks.cpp
    perf/src/perf_name_ids.cpp
    perf/src/perf_name_wide.cpp
    perf/src/perf_name_reverse.asm
    perf/src/perf_name_gates.asm
    perf/src/perf_flag_bridge.asm
    perf/src/perf_alloc.cpp
    perf/src/perf_combat.cpp
    perf/src/perf_sim_prefetch.cpp
    perf/src/prefetch_ship.asm
    perf/src/prefetch_fleet.asm
    perf/src/prefetch_collect.asm
    perf/src/prefetch_post.asm
    perf/src/prefetch_planet.asm
    perf/src/prefetch_aura.asm
    perf/src/prefetch_sail.asm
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
    perf/src/perf_scene.cpp
    perf/src/perf_gpu_trace.cpp
    perf/src/perf_device_trace.cpp
    perf/src/perf_gpu_watch.cpp
    perf/src/perf_galaxy.cpp
    perf/src/perf_galaxy_pins.cpp
    perf/src/galaxy_pins.asm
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
    perf/src/species_scratch_fill.cpp
    perf/src/species_scratch_fill_sites.asm
    perf/src/modifier_scan_simd.cpp
    perf/src/modifier_scan_simd_sites.asm
    perf/src/utility_slot_prefix.cpp
    perf/src/utility_slot_prefix_sites.asm
    perf/src/aura_fleet_chunk.cpp
    perf/src/perf_gateway_sites.asm
    perf/src/fleet_end.asm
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
# Derive assembler operands directly from the extracted C++ SDK.
set(_pf_header "${CMAKE_CURRENT_SOURCE_DIR}/sdk/stellaris_sdk.hpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_pf_header}")
file(READ "${_pf_header}" _pf_sdk)
set(_pf_output "")
macro(pf_equ target_name field)
    string(REGEX MATCHALL "inline constexpr [a-zA-Z0-9_:]+ ${field} = 0x[0-9a-fA-F]+" _pf_hits "${_pf_sdk}")
    list(LENGTH _pf_hits _pf_count)
    if(NOT _pf_count EQUAL 1)
        message(FATAL_ERROR "Missing or ambiguous SDK field for prefetch: ${field}")
    endif()
    string(REGEX REPLACE ".* = 0x" "" _pf_hex "${_pf_hits}")
    string(APPEND _pf_output "PF_${target_name} EQU 0${_pf_hex}h\n")
endmacro()
pf_equ(NameStringSize CString_size)
pf_equ(WideFlag_ReadNameSP WideFlag_ReadNameSP)
pf_equ(WideFlag_ReadDateBP WideFlag_ReadDateBP)
pf_equ(WideFlag_ReadDaysSP WideFlag_ReadDaysSP)
pf_equ(WideFlag_WriteDaysBP WideFlag_WriteDaysBP)
pf_equ(WideFlag_HasDI WideFlag_HasDI)
pf_equ(WideFlag_HasSI WideFlag_HasSI)
pf_equ(WideFlag_DaysDI WideFlag_DaysDI)
pf_equ(WideFlag_DaysSI WideFlag_DaysSI)
pf_equ(NameId_inserted NameId_inserted)
pf_equ(NameId_target NameId_target)
pf_equ(CFleet_id CFleet_id)
pf_equ(CFleet_selectable CFleet_selectable)
pf_equ(CGameState_ShipArray CGameState_ShipArray)
pf_equ(CPdxArray_count CPdxArray_count)
pf_equ(CPdxArray_data CPdxArray_data)
pf_equ(CShip_fleet fleet)
pf_equ(CShip_id CShip_id)
pf_equ(CombatParticipantsPerFleet CombatParticipantsPerFleet)
pf_equ(Participant_array Participant_array)
pf_equ(Participant_hashBasis Participant_hashBasis)
pf_equ(Participant_hashPrime Participant_hashPrime)
pf_equ(Participant_mask Participant_mask)
pf_equ(Participant_probe Participant_probe)
pf_equ(Participant_slots Participant_slots)
pf_equ(Participant_stride Participant_stride)
pf_equ(Participant_value Participant_value)
pf_equ(SimPF_Collect_count SimPF_Collect_count)
pf_equ(SimPF_Collect_data SimPF_Collect_data)
pf_equ(SimPF_Fleet_CombatSpan SimPF_Fleet_CombatSpan)
pf_equ(SimPF_Fleet_Ids SimPF_Fleet_Ids)
pf_equ(SimPF_Fleet_OrderCount SimPF_Fleet_OrderCount)
pf_equ(SimPF_Planet_count SimPF_Planet_count)
pf_equ(SimPF_Planet_data SimPF_Planet_data)
pf_equ(SimPF_Planet_firstQueueCount SimPF_Planet_firstQueueCount)
pf_equ(SimPF_Planet_secondQueueCount SimPF_Planet_secondQueueCount)
pf_equ(SimPF_Post_FleetRefs SimPF_Post_FleetRefs)
pf_equ(SimPF_Sail_iface SimPF_Sail_iface)
pf_equ(SimPF_Sail_pos SimPF_Sail_pos)
pf_equ(SimPF_Sail_state SimPF_Sail_state)
pf_equ(SimPF_Sail_timer SimPF_Sail_timer)
pf_equ(SimPF_Ship_craftCount SimPF_Ship_craftCount)
pf_equ(SimPF_Ship_idCount SimPF_Ship_idCount)
pf_equ(SimPF_Ship_ids SimPF_Ship_ids)
pf_equ(SimPF_Ship_sectionCount SimPF_Ship_sectionCount)
pf_equ(SimPF_Ship_sections SimPF_Ship_sections)
pf_equ(TPdxRefDatabase_capacity TPdxRefDatabase_capacity)
pf_equ(TPdxRefDatabase_slot_object TPdxRefDatabase_slot_object)
pf_equ(TPdxRefDatabase_slot_size TPdxRefDatabase_slot_size)
pf_equ(TPdxRefDatabase_slots TPdxRefDatabase_slots)
pf_equ(TPdxRef_CFleet_pDatabase TPdxRef_CFleet_pDatabase)
pf_equ(TPdxRef_CShip_pDatabase TPdxRef_CShip_pDatabase)
pf_equ(TPdxRef_index_mask TPdxRef_index_mask)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/prefetch_layout.inc" CONTENT "${_pf_output}")
target_include_directories(stellaris_perf PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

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

# scene_test.exe: frames written down and played again against the same calls made at once, on the software renderer; objects
# and the camera between two frames (no game needed)
add_executable(scene_test tests/scene_test.cpp perf/src/perf_pool.cpp perf/src/perf_gpu_trace.cpp)
target_include_directories(scene_test PRIVATE perf/include)
target_link_libraries(scene_test PRIVATE d3d11 d3dcompiler)

# pool_test.exe: the plugin's threads: every element once, exceptions, jobs in quick succession (no game needed)
add_executable(pool_test tests/pool_test.cpp perf/src/perf_pool.cpp)
target_include_directories(pool_test PRIVATE perf/include)

# boids_test.exe: the strike crafts' flocking: limits, frame rates, threads, pauses, how steady the paths are (no game needed)
add_executable(boids_test tests/boids_test.cpp)
target_include_directories(boids_test PRIVATE perf/include)

# short_list_test.exe: the short list of turrets lent to the engine, whatever is done to it (no game needed)
add_executable(short_list_test tests/short_list_test.cpp)
target_include_directories(short_list_test PRIVATE perf/include)

# Real auto-design fitting and candidate hooks, with stand-ins for engine calls.
add_executable(available_test tests/available_test.cpp)
target_include_directories(available_test PRIVATE perf/include sdk)
target_link_libraries(available_test PRIVATE minhook)

add_executable(wide_flag_test tests/wide_flag_test.cpp)
target_include_directories(wide_flag_test PRIVATE perf/include perf/src sdk)
add_executable(name_id_test tests/name_id_test.cpp perf/src/perf_flag_bridge.asm perf/src/perf_name_gates.asm perf/src/perf_name_reverse.asm perf/src/perf_name_wide.cpp)
target_include_directories(name_id_test PRIVATE perf/include perf/src sdk "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(name_id_test PRIVATE minhook)

add_executable(scene_imgui_test tests/scene_imgui_test.cpp perf/src/perf_pool.cpp perf/src/perf_gpu_trace.cpp)
target_link_libraries(scene_imgui_test PRIVATE d3d11 d3dcompiler)
add_executable(scene_icons_test tests/scene_icons_test.cpp)
target_link_libraries(scene_icons_test PRIVATE d3d11)
add_executable(scene_unbind_test tests/scene_unbind_test.cpp perf/src/perf_pool.cpp perf/src/perf_gpu_trace.cpp)
target_link_libraries(scene_unbind_test PRIVATE d3d11)
add_executable(tiled_test tests/tiled_probe.cpp perf/src/perf_pool.cpp perf/src/perf_gpu_trace.cpp)
target_link_libraries(tiled_test PRIVATE d3d11 d3dcompiler)
add_executable(scene_guard_test tests/scene_guard_test.cpp perf/src/perf_gpu_trace.cpp)
target_link_libraries(scene_guard_test PRIVATE d3d11)
add_executable(picture_test tests/picture_test.cpp)
add_executable(gpu_trace_test tests/gpu_trace_test.cpp perf/src/perf_gpu_trace.cpp)
target_link_libraries(gpu_trace_test PRIVATE d3d11)
add_executable(constant_ranges_test tests/constant_ranges_test.cpp perf/src/perf_gpu_trace.cpp)
target_include_directories(constant_ranges_test PRIVATE sdk)
target_link_libraries(constant_ranges_test PRIVATE minhook d3dcompiler)
target_compile_definitions(constant_ranges_test PRIVATE PERF_VERSION="${PERF_VERSION}")

add_executable(galaxy_world_test tests/galaxy_world_test.cpp)
add_executable(gpu_handoff_test tests/gpu_handoff_test.cpp)

add_executable(state_test tests/state_test.cpp perf/src/perf_state.cpp)
add_executable(galaxy_retry_test tests/galaxy_retry_test.cpp)
add_executable(mesh_retry_test tests/mesh_retry_test.cpp)
add_executable(exhaust_retry_test tests/exhaust_retry_test.cpp)
foreach(target scene_imgui_test scene_icons_test scene_unbind_test tiled_test scene_guard_test picture_test constant_ranges_test galaxy_world_test gpu_handoff_test gpu_trace_test state_test galaxy_retry_test mesh_retry_test exhaust_retry_test)
    target_include_directories(${target} PRIVATE perf/include perf/src)
    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
endforeach()
target_link_libraries(galaxy_retry_test PRIVATE d3dcompiler)

foreach(target scene_imgui_test scene_icons_test scene_unbind_test tiled_test scene_guard_test picture_test constant_ranges_test galaxy_world_test gpu_handoff_test gpu_trace_test state_test galaxy_retry_test mesh_retry_test exhaust_retry_test stellaris_perf stellaris_bench wide_flag_test name_id_test tooltip_test design_test available_test gateway_test bulk_test craft_test shader_test pool_test boids_test short_list_test exhaust_test scene_test)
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
