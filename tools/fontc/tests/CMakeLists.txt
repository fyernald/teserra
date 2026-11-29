# Tests of the font compiler, on the engine's default font (engine/engine/fonts).
teserra_add_test(fontc
    SOURCES
        cli_test.cpp
        font_compiler_test.cpp
    LIBRARIES teserra_fontc_compiler
)
target_compile_definitions(teserra_fontc_tests PRIVATE
    "TESERRA_TEST_FONT=\"${PROJECT_SOURCE_DIR}/engine/engine/fonts/AtkinsonHyperlegible-Regular.ttf\""
    "TESERRA_FONTC_TEST_OUTPUT=\"${CMAKE_CURRENT_BINARY_DIR}/output\""
)
