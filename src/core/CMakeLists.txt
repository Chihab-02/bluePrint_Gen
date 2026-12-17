add_library(bp_core STATIC
    src/version.cpp
    src/model.cpp
    src/sample.cpp
    src/config.cpp)

target_include_directories(bp_core PUBLIC include)
target_link_libraries(bp_core PRIVATE bp_warnings)
target_compile_definitions(bp_core PRIVATE
    BP_VERSION_STRING="${PROJECT_VERSION}")
