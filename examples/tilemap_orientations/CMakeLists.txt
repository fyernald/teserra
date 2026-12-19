add_executable(teserra_tilemap_orientations main.cpp)
target_link_libraries(teserra_tilemap_orientations PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_tilemap_orientations)
teserra_check_public_includes(teserra_tilemap_orientations)

# The maps and their tilesets are read from assets/ next to the executable (assets://isometric.tmj, ...).
teserra_copy_assets(teserra_tilemap_orientations)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 120 frames, also with the debug UI open.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(tilemap_orientations TARGET teserra_tilemap_orientations FRAMES 120)
endif()
