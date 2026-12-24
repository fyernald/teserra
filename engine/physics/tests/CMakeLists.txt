teserra_add_test(physics
    SOURCES
        world2d_test.cpp
    DEPENDS physics
)

# Every public header compiles on its own and shows nothing of Box2D.
teserra_add_header_check(physics)
