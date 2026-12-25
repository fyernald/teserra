teserra_add_test(editor
    SOURCES
        document_test.cpp
        edits_test.cpp
        tile_edits_test.cpp
        history_test.cpp
        play_session_test.cpp
    DEPENDS editor
)

teserra_add_header_check(editor)
