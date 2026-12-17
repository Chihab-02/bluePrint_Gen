add_library(bp_json STATIC
    src/value.cpp
    src/parser.cpp)

target_include_directories(bp_json PUBLIC include)
target_link_libraries(bp_json
    PUBLIC  bp_core
    PRIVATE bp_warnings)
