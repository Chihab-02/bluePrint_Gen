cmake_minimum_required(VERSION 3.25)

project(BluePrintGen
    VERSION 0.1.0
    DESCRIPTION "Generate engineering blueprints of embedded devices"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Project-wide warning policy, applied by linking against bp_warnings.
add_library(bp_warnings INTERFACE)
target_compile_options(bp_warnings INTERFACE
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)

add_subdirectory(src/core)
add_subdirectory(src/render)
add_subdirectory(src/cli)
