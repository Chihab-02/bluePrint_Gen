add_library(bp_process STATIC src/process.cpp)

target_include_directories(bp_process PUBLIC include)

target_link_libraries(bp_process
    PUBLIC  bp_core
    PRIVATE bp_warnings)
