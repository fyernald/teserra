add_executable(teserra_character main.cpp)
target_link_libraries(teserra_character PRIVATE Teserra::Engine)
teserra_set_warnings(teserra_character)
# An example of the public API only.
teserra_check_public_includes(teserra_character)

# The example reads its knight as assets://knight.gltf, which the App mounts at assets/ next to the
# executable. The copy runs on every build and only writes when the file changed.
teserra_copy_assets(teserra_character)

# Smoke runs (docs/guides/testing-strategy.md#example-smoke-runs): 240 frames, also with the debug UI open. The
# knight runs, attacks and turns by itself.
if(TESERRA_BUILD_TESTS)
    teserra_add_smoke_run(character TARGET teserra_character FRAMES 240 ARGS --autoplay)
endif()
