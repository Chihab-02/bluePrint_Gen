add_library(bp_resolve STATIC
    src/default_sources.cpp
    src/merge.cpp
    src/resolver.cpp)

target_include_directories(bp_resolve PUBLIC include)

target_link_libraries(bp_resolve
    PUBLIC  bp_core bp_sources
    PRIVATE bp_net bp_warnings)
