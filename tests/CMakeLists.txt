add_executable(json_tests json_tests.cpp)
target_link_libraries(json_tests PRIVATE bp_json bp_warnings)
add_test(NAME json_tests COMMAND json_tests)
