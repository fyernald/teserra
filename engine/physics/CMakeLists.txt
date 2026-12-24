teserra_add_module(physics LAYER 4
    # Only core: entities and scenes are teserra_scene's, which steps the world (docs/architecture/physics.md).
    DEPENDS core
    PUBLIC_HEADERS
        include/teserra/physics/character.hpp
        include/teserra/physics/world2d.hpp
    SOURCES
        src/character.cpp
        src/debug_lines.cpp
        src/world2d.cpp
)

# Box2D stays behind World2D (ADR-0033): PRIVATE, so its headers do not reach users of teserra_physics. The
# header check in tests/ verifies it.
find_package(box2d CONFIG REQUIRED)
teserra_link_third_party(physics PRIVATE box2d::box2d)

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()
