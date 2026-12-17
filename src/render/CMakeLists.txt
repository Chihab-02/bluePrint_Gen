add_library(bp_render STATIC
    src/markdown.cpp
    src/svg.cpp)

target_include_directories(bp_render PUBLIC include)

# PUBLIC: the public header includes blueprint/model.hpp.
target_link_libraries(bp_render
    PUBLIC  bp_core
    PRIVATE bp_warnings)
