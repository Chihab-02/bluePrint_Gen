add_library(bp_sexpr STATIC
    src/sexpr.cpp)

target_include_directories(bp_sexpr PUBLIC include)
target_link_libraries(bp_sexpr
    PUBLIC  bp_core
    PRIVATE bp_warnings)
