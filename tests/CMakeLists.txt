add_executable(json_tests json_tests.cpp)
target_link_libraries(json_tests PRIVATE bp_json bp_warnings)
add_test(NAME json_tests COMMAND json_tests)

add_executable(xml_tests xml_tests.cpp)
target_link_libraries(xml_tests PRIVATE bp_xml bp_warnings)
add_test(NAME xml_tests COMMAND xml_tests)
