# teserra_pack: the pack tool (ADR-0035). It packs the files of a directory into a .tpak pack for an exported
# game, and lists, extracts and verifies packs. A host tool, not an engine module: games never link it. It links
# teserra_assets for the pack format (<teserra/assets/pack_file.hpp>).
#
#   teserra_pack_tool   static library with the packing and the commands (src/pack_builder.hpp,
#                       src/pack_commands.hpp) and the command line (src/cli.hpp)
#   teserra_pack        the executable

add_library(teserra_pack_tool STATIC
    src/cli.cpp
    src/cli.hpp
    src/pack_builder.cpp
    src/pack_builder.hpp
    src/pack_commands.cpp
    src/pack_commands.hpp
    src/utf8_path.hpp
)
target_compile_features(teserra_pack_tool PUBLIC cxx_std_20)
teserra_set_warnings(teserra_pack_tool)
target_include_directories(teserra_pack_tool PUBLIC src)
target_link_libraries(teserra_pack_tool PUBLIC teserra_assets teserra_platform)

add_executable(teserra_pack src/main.cpp)
target_compile_features(teserra_pack PRIVATE cxx_std_20)
teserra_set_warnings(teserra_pack)
target_link_libraries(teserra_pack PRIVATE teserra_pack_tool)

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()
