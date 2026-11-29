# teserra_fontc: the build-time font compiler (#380, ADR-0031). It turns a TrueType / OpenType font into a .tfont
# MSDF glyph atlas with stb_truetype and msdfgen's core. A host tool, not an engine module: games never link it
# or msdfgen. It links teserra_renderer for the .tfont format (<teserra/renderer/font_data.hpp>), so
# teserra_renderer itself cannot embed fonts; teserra_engine embeds the default font.
#
#   teserra_fontc_compiler   static library with the compiler and the command line (src/font_compiler.hpp,
#                            src/cli.hpp); the only code that includes msdfgen and stb_truetype
#   teserra_fontc            the executable

find_package(msdfgen CONFIG REQUIRED)
# stb is a header without a CMake package; found like in engine/assets.
find_path(TESERRA_STB_INCLUDE_DIR NAMES stb_image.h PATH_SUFFIXES stb REQUIRED)
mark_as_advanced(TESERRA_STB_INCLUDE_DIR)

add_library(teserra_fontc_compiler STATIC
    src/cli.cpp
    src/cli.hpp
    src/font_compiler.cpp
    src/font_compiler.hpp
    src/stb_truetype.cpp
)
target_compile_features(teserra_fontc_compiler PUBLIC cxx_std_20)
teserra_set_warnings(teserra_fontc_compiler)
target_include_directories(teserra_fontc_compiler PUBLIC src)
target_include_directories(teserra_fontc_compiler SYSTEM PRIVATE "${TESERRA_STB_INCLUDE_DIR}")
target_link_libraries(teserra_fontc_compiler
    PUBLIC
        teserra_renderer
    PRIVATE
        msdfgen::msdfgen-core
)

add_executable(teserra_fontc src/main.cpp)
target_compile_features(teserra_fontc PRIVATE cxx_std_20)
teserra_set_warnings(teserra_fontc)
target_link_libraries(teserra_fontc PRIVATE teserra_fontc_compiler)

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()
