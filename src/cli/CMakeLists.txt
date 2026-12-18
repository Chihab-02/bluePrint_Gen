add_executable(blueprint main.cpp)
target_link_libraries(blueprint PRIVATE bp_process bp_render bp_resolve bp_sources bp_net bp_core bp_warnings)
