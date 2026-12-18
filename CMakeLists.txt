cmake_minimum_required(VERSION 3.25)

project(BluePrintGen
    VERSION 0.1.0
    DESCRIPTION "Generate engineering blueprints of embedded devices"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Project-wide warning policy, applied by linking against bp_warnings.
add_library(bp_warnings INTERFACE)
target_compile_options(bp_warnings INTERFACE
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)

find_package(CURL 8 REQUIRED)
find_package(ZLIB REQUIRED)

add_subdirectory(src/core)
add_subdirectory(src/json)
add_subdirectory(src/xml)
add_subdirectory(src/sexpr)
add_subdirectory(src/archive)
add_subdirectory(src/net)
add_subdirectory(src/process)
add_subdirectory(src/sources)
add_subdirectory(src/resolve)
add_subdirectory(src/render)
add_subdirectory(src/cli)

enable_testing()
add_subdirectory(tests)
