# teserra_editor_program: the stock editor (ADR-0050), the editor's window with the engine's own components.
# A game builds an editor of its own the same way. Its window is drawn with the engine's UI and font (ADR-0051).
# The folder editor/ next to it is mounted as editor://, for the files of the editor's own.

add_executable(teserra_editor_program main.cpp)
set_target_properties(teserra_editor_program PROPERTIES OUTPUT_NAME teserra_editor_app)
target_compile_features(teserra_editor_program PRIVATE cxx_std_20)
teserra_set_warnings(teserra_editor_program)
target_link_libraries(teserra_editor_program PRIVATE teserra_editor)
# File > Export game (ADR-0054) ships the player and the notices from the editor's folder.
add_dependencies(teserra_editor_program teserra_player)
add_custom_command(TARGET teserra_editor_program POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:teserra_editor_program>/editor"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:teserra_player>"
            "${PROJECT_SOURCE_DIR}/LICENSE" "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
            "$<TARGET_FILE_DIR:teserra_editor_program>"
    VERBATIM
)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): the editor with an empty scene, with a small
# scene file opened from its command line, and with the player's small project.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(editor TARGET teserra_editor_program FRAMES 120)
    teserra_add_smoke_run(editor.open TARGET teserra_editor_program FRAMES 120
        ARGS "${CMAKE_CURRENT_SOURCE_DIR}/smoke/room.tscene")
    teserra_add_smoke_run(editor.project TARGET teserra_editor_program FRAMES 120
        ARGS "${PROJECT_SOURCE_DIR}/tools/player/smoke/smoke.tproject")
endif()
