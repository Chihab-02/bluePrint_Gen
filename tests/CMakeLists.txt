# Unit tests: one executable per module, each returns non-zero on failure.
function(bp_add_unit_test name)
    add_executable(${name} ${name}.cpp)
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(${name} PRIVATE ${ARGN} bp_warnings)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

bp_add_unit_test(json_tests    bp_json)
bp_add_unit_test(xml_tests     bp_xml)
bp_add_unit_test(sexpr_tests   bp_sexpr)
bp_add_unit_test(archive_tests bp_archive ZLIB::ZLIB)
bp_add_unit_test(net_tests     bp_net)
bp_add_unit_test(sources_tests bp_sources bp_archive ZLIB::ZLIB)
bp_add_unit_test(render_tests  bp_render bp_xml)
bp_add_unit_test(resolve_tests bp_resolve)
bp_add_unit_test(process_tests bp_process)

# CLI tests: run the real executable in an empty directory (no .env, no cache)
# in offline mode with the API key cleared, so none of them reach the network.
set(BP_CLI_SANDBOX ${CMAKE_CURRENT_BINARY_DIR}/cli_sandbox)
file(MAKE_DIRECTORY ${BP_CLI_SANDBOX})

function(bp_add_cli_test name expected_output)
    add_test(NAME cli_${name} COMMAND blueprint ${ARGN} WORKING_DIRECTORY ${BP_CLI_SANDBOX})
    set_tests_properties(cli_${name} PROPERTIES
        ENVIRONMENT "MOUSER_API_KEY=;BLUEPRINT_OFFLINE=1"
        PASS_REGULAR_EXPRESSION "${expected_output}")
endfunction()

# Exit codes are checked separately: PASS_REGULAR_EXPRESSION ignores them.
function(bp_add_cli_exit_test name)
    add_test(NAME cli_${name}_exit COMMAND blueprint ${ARGN} WORKING_DIRECTORY ${BP_CLI_SANDBOX})
    set_tests_properties(cli_${name}_exit PROPERTIES ENVIRONMENT "MOUSER_API_KEY=;BLUEPRINT_OFFLINE=1" WILL_FAIL TRUE)
endfunction()

bp_add_cli_test(no_args             "usage:")
bp_add_cli_test(unknown_option      "usage:" --bogus)
bp_add_cli_test(unknown_option_arg  "usage:" --bogus STM32F103C8T6)
bp_add_cli_test(svg_missing_arg     "usage:" --svg)
bp_add_cli_test(mouser_missing_arg  "usage:" --mouser)
bp_add_cli_test(too_many_args       "usage:" --svg a b)
bp_add_cli_test(sheets_missing_arg  "usage:" --sheets out)
bp_add_cli_test(mouser_missing_key  "MOUSER_API_KEY is not set" --mouser STM32F103C8T6)

bp_add_cli_exit_test(no_args)
bp_add_cli_exit_test(unknown_option --bogus)
bp_add_cli_exit_test(svg_missing_arg --svg)
bp_add_cli_exit_test(mouser_missing_key --mouser STM32F103C8T6)

# Offline success path: a non-STM32 query renders without any fetch.
bp_add_cli_test(markdown_offline "# .*ESP32" ESP32-S3)
bp_add_cli_test(sheets_offline "03-peripheral-map.svg" --sheets sheets ESP32-S3)
bp_add_cli_test(png_missing_arg     "usage:" --png out)
# PNG export needs librsvg's rsvg-convert; only tested where it is installed.
find_program(BP_RSVG_CONVERT rsvg-convert)
if(BP_RSVG_CONVERT)
    bp_add_cli_test(png_offline "03-peripheral-map.png" --png "png sheets" ESP32-S3)
endif()
