teserra_add_module(engine LAYER 7
    # The RHI backends the build includes; App passes them to rhi::createDevice(). The null backend is
    # always built. The renderer draws the active scene; assets provides the mount points. The debug UI
    # exists with TESERRA_WITH_DEBUG_UI.
    DEPENDS core platform rhi rhi_null assets audio renderer ecs scene
    OPTIONAL_DEPENDS rhi_opengl debug_ui
    PUBLIC_HEADERS
        include/teserra/engine/app.hpp
        include/teserra/engine/default_font.hpp
        include/teserra/engine/display_settings.hpp
        include/teserra/engine/input_bindings.hpp
        include/teserra/engine/project.hpp
        include/teserra/teserra.hpp
    SOURCES
        src/app.cpp
        src/default_font.cpp
        src/display_settings.cpp
        src/input_bindings.cpp
        src/project.cpp
)

# The default font (ADR-0031): Atkinson Hyperlegible (SIL OFL 1.1, fonts/OFL.txt), compiled to an MSDF atlas and
# embedded, so text works without any asset file.
teserra_add_fonts(teserra_engine EMBED
    NAMESPACE teserra::engine::fonts
    HEADER teserra_engine/fonts.hpp
    SOURCES fonts/AtkinsonHyperlegible-Regular.ttf
)

# Public, so that games can wrap their own debug windows in #if TESERRA_WITH_DEBUG_UI and build both ways.
if(TARGET teserra_debug_ui)
    target_compile_definitions(teserra_engine PUBLIC TESERRA_WITH_DEBUG_UI=1)
else()
    target_compile_definitions(teserra_engine PUBLIC TESERRA_WITH_DEBUG_UI=0)
endif()

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()
