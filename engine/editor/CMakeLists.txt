teserra_add_module(editor LAYER 8
    # The editor as a library (ADR-0050): documents of scenes with undo and redo, the edits every editor offers,
    # and its window of docked panels drawn with the engine's own UI (ADR-0051, #1022). The documents and the
    # edits need no window. A game links it into an editor of its own, never into the game.
    DEPENDS core platform ecs assets renderer scene engine
    PUBLIC_HEADERS
        include/teserra/editor/actions.hpp
        include/teserra/editor/document.hpp
        include/teserra/editor/editor_window.hpp
        include/teserra/editor/edits.hpp
        include/teserra/editor/file_prompts.hpp
        include/teserra/editor/history.hpp
        include/teserra/editor/layout_file.hpp
        include/teserra/editor/panel.hpp
        include/teserra/editor/panels/console.hpp
        include/teserra/editor/panels/inspector.hpp
        include/teserra/editor/panels/outliner.hpp
        include/teserra/editor/panels/viewport.hpp
        include/teserra/editor/scene_files.hpp
        include/teserra/editor/theme.hpp
        include/teserra/editor/ui_builder.hpp
        include/teserra/editor/view_tools.hpp
    SOURCES
        src/actions.cpp
        src/document.cpp
        src/editor_window.cpp
        src/edits.cpp
        src/file_browser.cpp
        src/file_browser.hpp
        src/file_prompts.cpp
        src/history.cpp
        src/layout_file.cpp
        src/panels/console.cpp
        src/panels/inspector.cpp
        src/panels/outliner.cpp
        src/panels/viewport.cpp
        src/scene_files.cpp
        src/theme.cpp
        src/ui_builder.cpp
        src/view_tools.cpp
)

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()
