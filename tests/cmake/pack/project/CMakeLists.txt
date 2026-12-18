# Fixture project for teserra_pack_assets() in cmake/TeserraPack.cmake. tests/cmake/pack/TestPackAssets.cmake
# copies it to a scratch directory, builds it and edits its assets.
# TESERRA_SOURCE_DIR is the Teserra checkout, TESERRA_PACK the built teserra_pack executable.

cmake_minimum_required(VERSION 3.28)
project(TeserraPackFixture LANGUAGES CXX)

include("${TESERRA_SOURCE_DIR}/cmake/TeserraPack.cmake")

add_executable(teserra_pack IMPORTED)
set_target_properties(teserra_pack PROPERTIES IMPORTED_LOCATION "${TESERRA_PACK}")

add_executable(game main.cpp)
target_compile_features(game PRIVATE cxx_std_20)
teserra_pack_assets(game)

# Another directory and output name.
add_executable(other main.cpp)
target_compile_features(other PRIVATE cxx_std_20)
teserra_pack_assets(other SOURCE_DIR extra OUTPUT data/extra.tpak)

if(TESERRA_FIXTURE_CASE STREQUAL "bad_output")
    teserra_pack_assets(game OUTPUT ../escape.tpak)
elseif(TESERRA_FIXTURE_CASE STREQUAL "twice")
    teserra_pack_assets(game OUTPUT second.tpak)
elseif(TESERRA_FIXTURE_CASE STREQUAL "no_directory")
    add_executable(lonely main.cpp)
    teserra_pack_assets(lonely SOURCE_DIR missing)
endif()
