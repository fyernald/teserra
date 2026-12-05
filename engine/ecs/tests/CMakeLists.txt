teserra_add_test(ecs
    SOURCES
        commands_test.cpp
        events_test.cpp
        parallel_schedule_test.cpp
        component_test.cpp
        entity_pool_test.cpp
        resource_test.cpp
        schedule_test.cpp
        view_test.cpp
        world_test.cpp
    DEPENDS ecs
)

# Every public header compiles on its own.
teserra_add_header_check(ecs)
