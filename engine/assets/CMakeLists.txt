teserra_add_module(assets LAYER 2
    # platform for the FileSystem interface that mount points read through; no OS code is used.
    DEPENDS core platform
    PUBLIC_HEADERS
        include/teserra/assets/achievements_file.hpp
        include/teserra/assets/aseprite.hpp
        include/teserra/assets/asset_id.hpp
        include/teserra/assets/asset_registry.hpp
        include/teserra/assets/atlas.hpp
        include/teserra/assets/gltf.hpp
        include/teserra/assets/image.hpp
        include/teserra/assets/json.hpp
        include/teserra/assets/json_writer.hpp
        include/teserra/assets/mount_table.hpp
        include/teserra/assets/pack_file.hpp
        include/teserra/assets/presence_file.hpp
        include/teserra/assets/save_data.hpp
        include/teserra/assets/texture_sampling.hpp
        include/teserra/assets/tiled.hpp
    SOURCES
        src/achievements_file.cpp
        src/aseprite.cpp
        src/asset_load_queue.cpp
        src/asset_registry.cpp
        src/atlas.cpp
        src/base64.cpp
        src/gltf.cpp
        src/image.cpp
        src/json.cpp
        src/json_writer.cpp
        src/mount_source.cpp
        src/mount_table.cpp
        src/pack_file.cpp
        src/presence_file.cpp
        src/save_data.cpp
        src/texture_sampling.cpp
        src/tiled.cpp
)

# stb_image decodes images (ADR-0010). It is PRIVATE: src/image.cpp is the one translation unit that
# compiles it. stb is a header with no CMake package: the vcpkg port's FindStb.cmake is only reachable
# through the vcpkg toolchain, so the header is found directly, which also works from a plain prefix path
# and with distributions that install it to include/stb/. An imported target carries the directory; the
# include directories of imported targets are SYSTEM, so stb's own warnings do not count.
find_path(TESERRA_STB_INCLUDE_DIR NAMES stb_image.h PATH_SUFFIXES stb REQUIRED)
mark_as_advanced(TESERRA_STB_INCLUDE_DIR)
add_library(teserra_stb_image INTERFACE IMPORTED)
set_target_properties(teserra_stb_image PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${TESERRA_STB_INCLUDE_DIR}")
# Build interface only: stb_image is compiled into teserra_assets, so the installed package does not need it.
teserra_link_third_party(assets PRIVATE $<BUILD_INTERFACE:teserra_stb_image>)

# yyjson parses JSON (ADR-0025). It is PRIVATE: src/json.cpp is the one translation unit that includes it, and
# the rest of the engine reads JSON through <teserra/assets/json.hpp>.
find_package(yyjson CONFIG REQUIRED)
teserra_link_third_party(assets PRIVATE yyjson::yyjson)

# LZ4 compresses the entries of pack files (ADR-0035). It is PRIVATE: src/pack_file.cpp is the one translation unit
# that includes it.
find_package(lz4 CONFIG REQUIRED)
teserra_link_third_party(assets PRIVATE lz4::lz4)

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()
