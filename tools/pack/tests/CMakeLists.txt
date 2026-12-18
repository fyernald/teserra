# Tests of the pack tool: its command line on real directories and files.
teserra_add_test(pack
    SOURCES
        cli_test.cpp
        pack_builder_test.cpp
    LIBRARIES teserra_pack_tool
)
target_compile_definitions(teserra_pack_tests PRIVATE
    "TESERRA_PACK_TEST_OUTPUT=\"${CMAKE_CURRENT_BINARY_DIR}/output\""
)
