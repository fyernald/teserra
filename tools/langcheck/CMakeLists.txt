# teserra_langcheck: the build-time check of a game's language tables (#594). It reads each .tlang table with the
# engine's Localizer and fails when a table does not read, two tables are the same language, or a language lacks
# a key of the reference language. A host tool, not an engine module: games never link it. teserra_check_
# localization() (cmake/TeserraLocalization.cmake) runs it as part of building a game.
#
#   teserra_langcheck_lib   static library with the command line (src/cli.hpp)
#   teserra_langcheck       the executable

add_library(teserra_langcheck_lib STATIC
    src/cli.cpp
    src/cli.hpp
)
target_compile_features(teserra_langcheck_lib PUBLIC cxx_std_20)
teserra_set_warnings(teserra_langcheck_lib)
target_include_directories(teserra_langcheck_lib PUBLIC src)
target_link_libraries(teserra_langcheck_lib PUBLIC teserra_scene)

add_executable(teserra_langcheck src/main.cpp)
target_compile_features(teserra_langcheck PRIVATE cxx_std_20)
teserra_set_warnings(teserra_langcheck)
target_link_libraries(teserra_langcheck PRIVATE teserra_langcheck_lib)

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()
