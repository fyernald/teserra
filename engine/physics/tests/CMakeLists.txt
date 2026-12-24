teserra_add_test(physics
    SOURCES
        character_test.cpp
        debug_lines_test.cpp
        world2d_test.cpp
    DEPENDS physics
)

# Every public header compiles on its own and shows nothing of Box2D.
teserra_add_header_check(physics)
