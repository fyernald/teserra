#!/usr/bin/env bash
# Runs Teserra's setup, configure, build and tests in a clean environment, without changing the machine.
# For machines where Anaconda/Miniconda (or another MSYS copy) is on PATH ahead of Git Bash: conda stays
# installed and on PATH for everything else; only the commands this script runs do not see it.
#
#   bash tools/setup/teserra.sh               configure, build and test (preset windows-msvc-debug)
#   bash tools/setup/teserra.sh configure     cmake --preset
#   bash tools/setup/teserra.sh build         cmake --build --preset
#   bash tools/setup/teserra.sh test          ctest --preset --output-on-failure
#   bash tools/setup/teserra.sh setup [opts]  tools/setup/setup.sh in the clean environment
#   bash tools/setup/teserra.sh cmd <command> any command inside the VS developer environment
#
# PRESET=windows-msvc-release picks another preset. VCPKG_ROOT is used if set; otherwise a standalone clone
# at %USERPROFILE%\vcpkg, otherwise Visual Studio's own vcpkg.

set -uo pipefail

PRESET="${PRESET:-windows-msvc-debug}"

# --- Clean environment: drop conda from PATH and its variables, put Git's tools first --------------------
clean_path=""
IFS=':' read -r -a entries <<<"$PATH"
for entry in "${entries[@]}"; do
    case "${entry,,}" in
        *anaconda* | *miniconda* | *miniforge* | *mambaforge* | */conda/* | *condabin*) continue ;;
    esac
    clean_path+="${clean_path:+:}$entry"
done
export PATH="/usr/bin:/mingw64/bin:$clean_path"
unset CONDA_PREFIX CONDA_DEFAULT_ENV CONDA_EXE CONDA_PYTHON_EXE CONDA_SHLVL CONDA_PROMPT_MODIFIER _CE_M _CE_CONDA \
    PYTHONHOME PYTHONPATH

CYGPATH=/usr/bin/cygpath # Git's own, never conda's (conda's maps / to anaconda3\Library)
REPO_ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)

# --- Visual Studio and vcpkg --------------------------------------------------------------------------------
vswhere="/c/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe"
VS_PATH=$(MSYS2_ARG_CONV_EXCL='*' "$vswhere" -latest -products '*' \
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>/dev/null | tr -d '\r')
if [[ -z "$VS_PATH" ]]; then
    echo "No Visual Studio with the C++ tools found. Run: bash tools/setup/teserra.sh setup" >&2
    exit 1
fi

if [[ -z "${VCPKG_ROOT:-}" ]]; then
    if [[ -n "${USERPROFILE:-}" && -f "$($CYGPATH -u "$USERPROFILE")/vcpkg/vcpkg.exe" ]]; then
        VCPKG_ROOT="$USERPROFILE\\vcpkg"
    else
        VCPKG_ROOT="$VS_PATH\\VC\\vcpkg"
    fi
fi
export VCPKG_ROOT

# Runs a command in the VS developer environment from the repository root. VS's CMake and Ninja are put ahead
# of any separately installed CMake (a stray CMake 4.x breaks older vcpkg ports). VCPKG_ROOT is set again after
# vcvars64.bat, which overwrites it with Visual Studio's own vcpkg.
in_vs() {
    local script status
    script=$(mktemp "${TMPDIR:-/tmp}/teserra.XXXXXX.cmd")
    printf '@echo off\r\nset "PATH=%%PATH%%;C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer"\r\ncall "%s\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul || exit /b 90\r\nset "PATH=%s\\Common7\\IDE\\CommonExtensions\\Microsoft\\CMake\\CMake\\bin;%s\\Common7\\IDE\\CommonExtensions\\Microsoft\\CMake\\Ninja;%%PATH%%"\r\nset "VCPKG_ROOT=%s"\r\ncd /d "%s" || exit /b 91\r\n%s\r\n' \
        "$VS_PATH" "$VS_PATH" "$VS_PATH" "$VCPKG_ROOT" "$($CYGPATH -w "$REPO_ROOT")" "$1" >"$script"
    MSYS2_ARG_CONV_EXCL='*' cmd.exe /d /c "$($CYGPATH -w "$script")"
    status=$?
    rm -f "$script"
    return $status
}

step() { printf '\n\e[1m== %s ==\e[0m\n' "$1"; }

case "${1:-all}" in
    setup)
        shift
        exec bash "$REPO_ROOT/tools/setup/setup.sh" "$@"
        ;;
    configure) in_vs "cmake --preset $PRESET" ;;
    build) in_vs "cmake --build --preset $PRESET" ;;
    test) in_vs "ctest --preset $PRESET --output-on-failure" ;;
    cmd)
        shift
        in_vs "$*"
        ;;
    all)
        echo "Preset $PRESET, VCPKG_ROOT=$VCPKG_ROOT"
        step "Configure" && in_vs "cmake --preset $PRESET" &&
            step "Build" && in_vs "cmake --build --preset $PRESET" &&
            step "Test" && in_vs "ctest --preset $PRESET --output-on-failure"
        ;;
    -h | --help) sed -n '2,15p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//' ;;
    *)
        echo "Unknown command: $1 (try --help)" >&2
        exit 2
        ;;
esac
