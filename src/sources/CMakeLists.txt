add_library(bp_sources STATIC
    src/digikey.cpp
    src/kicad.cpp
    src/mouser.cpp
    src/st_pin_data.cpp)

target_include_directories(bp_sources PUBLIC include)

target_link_libraries(bp_sources
    PUBLIC  bp_net bp_json bp_xml bp_core
    PRIVATE bp_sexpr bp_archive
    PRIVATE bp_warnings)
