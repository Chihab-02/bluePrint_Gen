add_library(bp_xml STATIC
    src/xml.cpp)

target_include_directories(bp_xml PUBLIC include)
target_link_libraries(bp_xml
    PUBLIC  bp_core
    PRIVATE bp_warnings)
