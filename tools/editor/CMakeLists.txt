# teserra_editor_program: the stock editor (ADR-0050), the editor's window with the engine's own components.
# A game builds an editor of its own the same way. Its files (the font of its window) are copied next to it as
# editor/, which it mounts as editor://, with the font's license.

add_executable(teserra_editor_program main.cpp)
set_target_properties(teserra_editor_program PROPERTIES OUTPUT_NAME teserra_editor_app)
target_compile_features(teserra_editor_program PRIVATE cxx_std_20)
teserra_set_warnings(teserra_editor_program)
target_link_libraries(teserra_editor_program PRIVATE teserra_editor)
add_custom_command(TARGET teserra_editor_program POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:teserra_editor_program>/editor/fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PROJECT_SOURCE_DIR}/engine/engine/fonts/AtkinsonHyperlegible-Regular.ttf"
        "$<TARGET_FILE_DIR:teserra_editor_program>/editor/fonts/AtkinsonHyperlegible-Regular.ttf"
    # The font's license goes with it.
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/engine/engine/fonts/OFL.txt"
        "$<TARGET_FILE_DIR:teserra_editor_program>/editor/fonts/OFL.txt"
    VERBATIM
)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): the editor with an empty scene, and with a
# small scene file opened from its command line.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(editor TARGET teserra_editor_program FRAMES 120)
    teserra_add_smoke_run(editor.open TARGET teserra_editor_program FRAMES 120
        ARGS "${CMAKE_CURRENT_SOURCE_DIR}/smoke/room.tscene")
endif()
