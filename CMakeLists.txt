cmake_minimum_required(VERSION 3.24)

project(reaper_production_os VERSION 0.12.0 LANGUAGES CXX)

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
  src/production/accompaniment.cpp
  src/production/arrangement.cpp
  src/production/mixing.cpp
)
target_include_directories(reaper_os_protocol PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(reaper_os_protocol PUBLIC nlohmann_json::nlohmann_json)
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
  src/reaper/sends.cpp
  src/reaper/sections.cpp
  src/timeline/reaper_map.cpp
  src/state/inspector.cpp
  src/state/analyze.cpp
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
  add_custom_command(
    TARGET reaper_production_os
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "$<TARGET_FILE:reaper_production_os>"
      "${REAPER_USERPLUGINS}/$<TARGET_FILE_NAME:reaper_production_os>"
    COMMENT "Installing reaper_production_os to REAPER UserPlugins"
  )
endif()

enable_testing()

add_executable(protocol_tests tests/protocol/test_json_codec.cpp)
target_link_libraries(protocol_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET protocol_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(protocol_tests PRIVATE /W3 /EHsc /utf-8)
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

add_executable(accompaniment_tests tests/unit/test_accompaniment.cpp)
target_link_libraries(accompaniment_tests PRIVATE reaper_os_protocol)
if(MSVC)
  set_property(TARGET accompaniment_tests PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_compile_options(accompaniment_tests PRIVATE /W3 /EHsc /utf-8)
endif()
add_test(NAME accompaniment_tests COMMAND accompaniment_tests)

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
