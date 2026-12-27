teserra_add_test(editor
    SOURCES
        assets_test.cpp
        camera_test.cpp
        document_test.cpp
        edits_test.cpp
        tile_edits_test.cpp
        tiles_test.cpp
        timeline_test.cpp
        history_test.cpp
        inspector_test.cpp
        layout_file_test.cpp
        outliner_test.cpp
        panels_test.cpp
        play_session_test.cpp
        project_export_test.cpp
        project_settings_test.cpp
        scene_files_test.cpp
        view_tools_test.cpp
        window_test.cpp
    DEPENDS editor rhi_null
)

teserra_add_header_check(editor)
