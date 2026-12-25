teserra_add_module(editor LAYER 8
    # The editor as a library (ADR-0050): documents of scenes with undo and redo, and the edits every editor
    # offers. Headless so far; the window comes on top of it (#1022). A game links it into an editor of its own,
    # never into the game.
    DEPENDS core ecs assets scene
    PUBLIC_HEADERS
        include/teserra/editor/document.hpp
        include/teserra/editor/edits.hpp
        include/teserra/editor/tile_edits.hpp
        include/teserra/editor/history.hpp
        include/teserra/editor/play_session.hpp
    SOURCES
        src/document.cpp
        src/edits.cpp
        src/tile_edits.cpp
        src/history.cpp
        src/play_session.cpp
)

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()
