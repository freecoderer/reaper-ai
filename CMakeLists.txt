cmake_minimum_required(VERSION 3.24)

project(reaper_production_os VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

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

set(REAPER_SDK_INCLUDE_DIR "${reaper_sdk_SOURCE_DIR}/sdk")
if(NOT EXISTS "${REAPER_SDK_INCLUDE_DIR}/reaper_plugin.h")
  message(FATAL_ERROR "REAPER SDK headers not found at ${REAPER_SDK_INCLUDE_DIR}")
endif()

add_library(reaper_os_protocol STATIC
  src/protocol/json_codec.cpp
  src/commands/validator.cpp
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
  src/state/inspector.cpp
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

target_link_libraries(reaper_production_os
  PRIVATE
    reaper_os_protocol
    ws2_32
)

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
endif()

set(REAPER_USERPLUGINS "$ENV{APPDATA}/REAPER/UserPlugins")
if(EXISTS "${REAPER_USERPLUGINS}")
  add_custom_command(
    TARGET reaper_production_os
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "$<TARGET_FILE:reaper_production_os>"
      "${REAPER_USERPLUGINS}/$<TARGET_FILE_NAME:reaper_production_os>"
    COMMENT "Installing reaper_production_os.dll to REAPER UserPlugins"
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
