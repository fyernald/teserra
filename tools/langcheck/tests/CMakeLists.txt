# Tests of the language table check, on tables written to the build directory.
teserra_add_test(langcheck
    SOURCES cli_test.cpp
    LIBRARIES teserra_langcheck_lib
)
target_compile_definitions(teserra_langcheck_tests PRIVATE
    "TESERRA_LANGCHECK_TEST_OUTPUT=\"${CMAKE_CURRENT_BINARY_DIR}/output\""
)
