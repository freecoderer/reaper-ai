cmake_minimum_required(VERSION 3.24)

project(reaper_production_os VERSION 0.19.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

find_package(Threads REQUIRED)

include(FetchContent)

set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
  nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG v3.11.3
  GIT_SHALLOW TRUE
)

FetchContent_Declare(
  reaper_sdk
  GIT_REPOSITORY https://github.com/justinfrankel/reaper-sdk.git
  GIT_TAG main
  GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(nlohmann_json reaper_sdk)

if(NOT WIN32)
  FetchContent_Declare(
    wdl
    GIT_REPOSITORY https://github.com/justinfrankel/WDL.git
    GIT_TAG main
    GIT_SHALLOW TRUE
  )
  FetchContent_GetProperties(wdl)
  if(NOT wdl_POPULATED)
    FetchContent_MakeAvailable(wdl)
  endif()
  if(NOT EXISTS "${reaper_sdk_SOURCE_DIR}/WDL/swell/swell.h")
    file(COPY "${wdl_SOURCE_DIR}/WDL" DESTINATION "${reaper_sdk_SOURCE_DIR}")
  endif()
endif()

set(REAPER_SDK_INCLUDE_DIR "${reaper_sdk_SOURCE_DIR}/sdk")
if(NOT EXISTS "${REAPER_SDK_INCLUDE_DIR}/reaper_plugin.h")
  message(FATAL_ERROR "REAPER SDK headers not found at ${REAPER_SDK_INCLUDE_DIR}")
endif()

add_library(reaper_os_protocol STATIC
  src/protocol/json_codec.cpp
  src/commands/validator.cpp
  src/commands/types.cpp
  src/commands/refs.cpp
  src/commands/section_type.cpp
  src/timeline/convert.cpp
  src/music/pitch.cpp
  src/music/scale.cpp
  src/music/chord.cpp
  src/music/rhythm.cpp
  src/music/progression.cpp
  src/analysis/midi.cpp
  src/analysis/audio.cpp
  src/analysis/harmony.cpp
  src/analysis/mix.cpp
  src/production/accompaniment.cpp
  src/production/midi_part.cpp
  src/production/arrangement.cpp
  src/production/mixing.cpp
  src/production/mastering.cpp
  src/production/sound_design.cpp
  src/production/automation.cpp
  src/plugins/capabilities.cpp
  src/plugins/install.cpp
  src/plugins/download.cpp
  src/utility/sha256.cpp
  src/dsp/graph.cpp
  src/dsp/jsfx.cpp
  src/state/context.cpp
)
target_include_directories(reaper_os_protocol PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(reaper_os_protocol PUBLIC nlohmann_json::nlohmann_json)
if(WIN32)
  target_link_libraries(reaper_os_protocol PUBLIC winhttp)
endif()
target_compile_definitions(reaper_os_protocol PUBLIC RPOS_VERSION="${PROJECT_VERSION}")

add_library(reaper_production_os SHARED
  src/extension/api.cpp
  src/extension/entry.cpp
  src/ipc/server.cpp
  src/utility/log.cpp
  src/executor/dispatcher.cpp
  src/executor/handlers.cpp
  src/reaper/project.cpp
  src/reaper/ids.cpp
  src/reaper/undo.cpp
  src/reaper/markers.cpp
  src/reaper/items.cpp
  src/reaper/midi.cpp
  src/reaper/audio.cpp
  src/reaper/fx.cpp
  src/reaper/automation.cpp
  src/reaper/sends.cpp
  src/reaper/sections.cpp
  src/reaper/render.cpp
  src/timeline/reaper_map.cpp
  src/state/inspector.cpp
  src/state/analyze.cpp
  src/state/snapshot.cpp
  src/transactions/history.cpp
  src/utility/uuid.cpp
)

set_target_properties(reaper_production_os PROPERTIES
  PREFIX ""
  OUTPUT_NAME "reaper_production_os"
)

target_include_directories(reaper_production_os
  PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
    "${REAPER_SDK_INCLUDE_DIR}"
)

if(NOT WIN32)
  target_sources(reaper_production_os PRIVATE
    "${reaper_sdk_SOURCE_DIR}/WDL/swell/swell-modstub-generic.cpp"
  )
  target_include_directories(reaper_production_os PRIVATE
    "${reaper_sdk_SOURCE_DIR}/WDL"
    "${reaper_sdk_SOURCE_DIR}/WDL/swell"
  )
  target_compile_definitions(reaper_production_os PRIVATE SWELL_PROVIDED_BY_APP)
  set_source_files_properties(
    "${reaper_sdk_SOURCE_DIR}/WDL/swell/swell-modstub-generic.cpp"
    PROPERTIES COMPILE_FLAGS "-w"
  )
endif()

target_link_libraries(reaper_production_os
  PRIVATE
    reaper_os_protocol
    Threads::Threads
)
if(WIN32)
  target_link_libraries(reaper_production_os PRIVATE ws2_32)
endif()

target_compile_definitions(reaper_production_os
  PRIVATE
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
)

if(MSVC)
  set_property(TARGET reaper_production_os PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  set_property(TARGET reaper_os_protocol PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(reaper_production_os PRIVATE /W3 /EHsc /utf-8)
  target_compile_options(reaper_os_protocol PRIVATE /W3 /EHsc /utf-8)
elseif(UNIX)
  target_compile_options(reaper_production_os PRIVATE -Wall -Wextra)
  target_compile_options(reaper_os_protocol PRIVATE -Wall -Wextra)
endif()

if(DEFINED ENV{REAPER_RESOURCE_PATH} AND NOT "$ENV{REAPER_RESOURCE_PATH}" STREQUAL "")
  set(REAPER_USERPLUGINS "$ENV{REAPER_RESOURCE_PATH}/UserPlugins")
  file(MAKE_DIRECTORY "${REAPER_USERPLUGINS}")
elseif(WIN32)
  set(REAPER_USERPLUGINS "$ENV{APPDATA}/REAPER/UserPlugins")
elseif(DEFINED ENV{XDG_CONFIG_HOME} AND NOT "$ENV{XDG_CONFIG_HOME}" STREQUAL "")
  set(REAPER_USERPLUGINS "$ENV{XDG_CONFIG_HOME}/REAPER/UserPlugins")
else()
  set(REAPER_USERPLUGINS "$ENV{HOME}/.config/REAPER/UserPlugins")
endif()
if(EXISTS "${REAPER_USERPLUGINS}")
  get_filename_component(REAPER_RESOURCE "${REAPER_USERPLUGINS}" DIRECTORY)
  set(REAPER_AI_SCRIPTS "${REAPER_RESOURCE}/Scripts/reaper_ai")
  add_custom_command(
    TARGET reaper_production_os
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "$<TARGET_FILE:reaper_production_os>"
      "${REAPER_USERPLUGINS}/$<TARGET_FILE_NAME:reaper_production_os>"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${REAPER_AI_SCRIPTS}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_SOURCE_DIR}/reascripts/reaper_ai/write_midi.lua"
      "${REAPER_AI_SCRIPTS}/write_midi.lua"
    COMMENT "Installing reaper_production_os and ReaScript helpers"
  )
endif()

enable_testing()

add_executable(protocol_tests tests/protocol/test_json_codec.cpp)
target_link_libraries(protocol_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET protocol_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(protocol_tests PRIVATE /W3 /EHsc /utf-8)
  # Command is a fat value type; this test keeps many DecodeResults in one frame.
  target_link_options(protocol_tests PRIVATE /STACK:8388608)
endif()
add_test(NAME protocol_tests COMMAND protocol_tests)

add_executable(music_tests tests/unit/test_music.cpp)
target_link_libraries(music_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET music_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(music_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME music_tests COMMAND music_tests)

add_executable(analysis_tests tests/unit/test_analysis.cpp)
target_link_libraries(analysis_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET analysis_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(analysis_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME analysis_tests COMMAND analysis_tests)

add_executable(mix_tests tests/unit/test_mix.cpp)
target_link_libraries(mix_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET mix_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(mix_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME mix_tests COMMAND mix_tests)

add_executable(accompaniment_tests tests/unit/test_accompaniment.cpp)
target_link_libraries(accompaniment_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET accompaniment_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(accompaniment_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME accompaniment_tests COMMAND accompaniment_tests)

add_executable(midi_part_tests tests/unit/test_midi_part.cpp)
target_link_libraries(midi_part_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET midi_part_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(midi_part_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME midi_part_tests COMMAND midi_part_tests)

add_executable(arrangement_tests tests/unit/test_arrangement.cpp)
target_link_libraries(arrangement_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET arrangement_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(arrangement_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME arrangement_tests COMMAND arrangement_tests)

add_executable(mixing_tests tests/unit/test_mixing.cpp)
target_link_libraries(mixing_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET mixing_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(mixing_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME mixing_tests COMMAND mixing_tests)

add_executable(mastering_tests tests/unit/test_mastering.cpp)
target_link_libraries(mastering_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET mastering_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(mastering_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME mastering_tests COMMAND mastering_tests)

add_executable(dsp_graph_tests tests/unit/test_dsp_graph.cpp)
target_link_libraries(dsp_graph_tests PRIVATE reaper_os_protocol)
target_compile_definitions(dsp_graph_tests PRIVATE RPOS_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/dsp")
if(MSVC)
  set_property(TARGET dsp_graph_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(dsp_graph_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME dsp_graph_tests COMMAND dsp_graph_tests)

add_executable(plugin_tests tests/unit/test_plugins.cpp)
target_link_libraries(plugin_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET plugin_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(plugin_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME plugin_tests COMMAND plugin_tests)

add_executable(plugin_install_tests tests/unit/test_plugin_install.cpp)
target_link_libraries(plugin_install_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET plugin_install_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(plugin_install_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME plugin_install_tests COMMAND plugin_install_tests)

add_executable(sound_design_tests tests/unit/test_sound_design.cpp)
target_link_libraries(sound_design_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET sound_design_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(sound_design_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME sound_design_tests COMMAND sound_design_tests)

add_executable(automation_tests tests/unit/test_automation.cpp)
target_link_libraries(automation_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET automation_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(automation_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME automation_tests COMMAND automation_tests)

add_executable(snapshot_tests tests/unit/test_snapshot_context.cpp)
target_link_libraries(snapshot_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET snapshot_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(snapshot_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME snapshot_tests COMMAND snapshot_tests)
