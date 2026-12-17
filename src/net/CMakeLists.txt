add_library(bp_net STATIC
    src/http.cpp)

target_include_directories(bp_net PUBLIC include)

# libcurl is an implementation detail: it never appears in our public headers.
target_link_libraries(bp_net
    PUBLIC  bp_core
    PRIVATE CURL::libcurl bp_warnings)
