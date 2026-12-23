# Fixture project for cmake/TeserraSteam.cmake. tests/cmake/steam/TestSteam.cmake copies it to a scratch
# directory and builds it. sdk/ stands in for the Steamworks SDK: its library files are text.
# TESERRA_SOURCE_DIR is the Teserra checkout.

cmake_minimum_required(VERSION 3.28)
project(TeserraSteamFixture LANGUAGES CXX)

include("${TESERRA_SOURCE_DIR}/cmake/TeserraSteam.cmake")

add_executable(game main.cpp)
target_compile_features(game PRIVATE cxx_std_20)
teserra_steam_library(game SDK_DIR sdk)
teserra_steam_build_scripts(game APP_ID 480 DEPOT_ID 481 DESCRIPTION "Lantern \"Rush\" 1.0")

if(TESERRA_FIXTURE_CASE STREQUAL "bad_id")
    teserra_steam_build_scripts(game APP_ID 0 DEPOT_ID 481)
elseif(TESERRA_FIXTURE_CASE STREQUAL "no_sdk")
    teserra_steam_library(game SDK_DIR missing)
endif()
