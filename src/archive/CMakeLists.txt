add_library(bp_archive STATIC
    src/archive.cpp)

target_include_directories(bp_archive PUBLIC include)

# zlib is an implementation detail: the public header has no zlib types.
target_link_libraries(bp_archive
    PUBLIC  bp_core
    PRIVATE ZLIB::ZLIB bp_warnings)
