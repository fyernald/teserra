teserra_add_test(debug_ui
    SOURCES
        asset_list_test.cpp
        audio_window_test.cpp
        behavior_tree_window_test.cpp
        console_window_test.cpp
        debug_ui_input_test.cpp
        debug_ui_windows_test.cpp
        dialogue_window_test.cpp
        entity_inspector_test.cpp
        imgui_pass_test.cpp
        input_window_test.cpp
        jobs_window_test.cpp
        log_console_test.cpp
        physics_window_test.cpp
        profiler_window_test.cpp
        services_window_test.cpp
        state_machine_window_test.cpp
        ui_contrast_window_test.cpp
    # The null backend runs the pass without a GPU (docs/guides/testing-strategy.md#rhi-and-renderer-tests).
    DEPENDS debug_ui rhi_null
)

# Every public header compiles on its own.
teserra_add_header_check(debug_ui)
