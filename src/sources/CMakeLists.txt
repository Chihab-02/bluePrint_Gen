add_library(bp_sources STATIC
    src/mouser.cpp
    src/st_pin_data.cpp)

target_include_directories(bp_sources PUBLIC include)

target_link_libraries(bp_sources
    PUBLIC  bp_net bp_json bp_xml bp_core
    PRIVATE bp_warnings)
