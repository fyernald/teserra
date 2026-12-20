# Debug symbols for Release builds (#556, docs/guides/build-and-ci.md#release-symbols), for every target defined
# after this file is included.
#
# A crash report of a released build (#554) only resolves to functions, files and lines with the symbols of that
# very build, so Release builds make them: a PDB per executable and DLL with MSVC, debug sections that packaging
# moves into .debug files with Clang and GCC. The generated code is the same as without them.

include_guard(GLOBAL)

if(NOT TESERRA_RELEASE_SYMBOLS)
    return()
endif()

if(MSVC)
    # /Zi for Release as well; CMake's default (CMP0141) only has it for Debug and RelWithDebInfo. A build that
    # chose a format keeps it: a compiler cache such as sccache needs Embedded (/Z7), which the linker turns into
    # the same PDBs.
    if(NOT DEFINED CMAKE_MSVC_DEBUG_INFORMATION_FORMAT)
        set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo,Release>:ProgramDatabase>")
    endif()
    # /DEBUG alone turns off /OPT:REF and /OPT:ICF, which would change the binary. /PDBALTPATH records the PDB's
    # file name only, not the build machine's path.
    add_link_options("$<$<CONFIG:Release>:/DEBUG;/OPT:REF;/OPT:ICF;/PDBALTPATH:%_PDB%>")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    add_compile_options("$<$<CONFIG:Release>:-g>")
    # The build id lets gdb find the debug file of exactly this executable.
    add_link_options("$<$<CONFIG:Release>:LINKER:--build-id>")
else()
    message(FATAL_ERROR "TESERRA_RELEASE_SYMBOLS: no debug symbol flags known for '${CMAKE_CXX_COMPILER_ID}'")
endif()
