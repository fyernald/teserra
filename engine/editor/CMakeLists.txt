teserra_add_module(editor LAYER 8
    # The editor as a library (ADR-0050): documents of scenes with undo and redo, the edits every editor offers,
    # and its window of docked panels drawn with the engine's own UI (ADR-0051, #1022). The documents and the
    # edits need no window. A game links it into an editor of its own, never into the game.
    DEPENDS core platform rhi ecs assets renderer scene engine
    PUBLIC_HEADERS
        include/teserra/editor/actions.hpp
        include/teserra/editor/asset_browser.hpp
        include/teserra/editor/document.hpp
        include/teserra/editor/editor_window.hpp
        include/teserra/editor/edits.hpp
        include/teserra/editor/file_prompts.hpp
        include/teserra/editor/history.hpp
        include/teserra/editor/layout_file.hpp
        include/teserra/editor/panel.hpp
        include/teserra/editor/panels/assets.hpp
        include/teserra/editor/panels/camera.hpp
        include/teserra/editor/panels/console.hpp
        include/teserra/editor/panels/game.hpp
        include/teserra/editor/panels/inspector.hpp
        include/teserra/editor/panels/outliner.hpp
        include/teserra/editor/panels/profiler.hpp
        include/teserra/editor/panels/tiles.hpp
        include/teserra/editor/panels/timeline.hpp
        include/teserra/editor/panels/viewport.hpp
        include/teserra/editor/play_session.hpp
        include/teserra/editor/project_export.hpp
        include/teserra/editor/project_settings.hpp
        include/teserra/editor/scene_files.hpp
        include/teserra/editor/theme.hpp
        include/teserra/editor/tile_edits.hpp
        include/teserra/editor/tile_tool.hpp
        include/teserra/editor/ui_builder.hpp
        include/teserra/editor/view_tools.hpp
        include/teserra/editor/viewport_tool.hpp
    SOURCES
        src/actions.cpp
        src/asset_browser.cpp
        src/document.cpp
        src/editor_window.cpp
        src/edits.cpp
        src/file_browser.cpp
        src/file_browser.hpp
        src/file_prompts.cpp
        src/history.cpp
        src/layout_file.cpp
        src/panels/assets.cpp
        src/panels/camera.cpp
        src/panels/console.cpp
        src/panels/game.cpp
        src/panels/inspector.cpp
        src/panels/outliner.cpp
        src/panels/profiler.cpp
        src/panels/scene_view.cpp
        src/panels/scene_view.hpp
        src/panels/tiles.cpp
        src/panels/timeline.cpp
        src/panels/viewport.cpp
        src/play_session.cpp
        src/project_export.cpp
        src/project_settings.cpp
        src/scene_files.cpp
        src/theme.cpp
        src/tile_edits.cpp
        src/tile_tool.cpp
        src/ui_builder.cpp
        src/view_tools.cpp
)

# The editor's own fonts, compiled in (ADR-0031): Roboto for its text, and of Lucide's icons only those
# iconCodepoint() names (src/theme.cpp), so the atlas holds what the window draws.
teserra_add_fonts(teserra_editor EMBED
    NAMESPACE teserra::editor::fonts
    HEADER teserra_editor/fonts.hpp
    RANGES "32-126,160-255,0x2026,0xFFFD,0xE04E,0xE065,0xE068,0xE070,0xE071,0xE073,0xE088,0xE0BE,0xE0BF,0xE0C1,0xE0C4,0xE0CD,0xE0D4,0xE0DC,0xE0EC,0xE0F9,0xE105,0xE114,0xE125,0xE12D,0xE132,0xE140,0xE141,0xE14B,0xE14D,0xE151,0xE155,0xE16B,0xE193,0xE198,0xE1AB,0xE1B2,0xE1C2,0xE1C3,0xE1CB,0xE207,0xE247,0xE29B,0xE29E,0xE2A0,0xE2A1,0xE2AD,0xE2B5,0xE2EC,0xE349,0xE3EE,0xE417"
    SOURCES fonts/Roboto-Regular.ttf fonts/Lucide.ttf
)

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()
