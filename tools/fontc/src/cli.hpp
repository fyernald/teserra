#pragma once

// The command line of teserra_fontc (#380, ADR-0031):
//
//   teserra_fontc <input.ttf|.otf> -o <output.tfont> [--ranges 32-126,160-255,0xFFFD] [--px 32] [--range 4]
//                 [--atlas-width 1024] [--cpp <file.cpp> --symbol <kName> --namespace <ns> --header <path>]

#include <iosfwd>
#include <span>
#include <string_view>

namespace teserra::fontc {

inline constexpr int kExitSuccess = 0;
inline constexpr int kExitFontError = 1;  ///< the font could not be read or compiled; the reason was printed
inline constexpr int kExitUsageError = 2; ///< bad arguments, or a file could not be read or written

/// Runs the tool with `args`, without the program name. Help goes to `out`, errors to `err`. On failure the
/// output file is removed, so a stale one never looks up to date to the build. Returns the process exit code.
[[nodiscard]] int run(std::span<const std::string_view> args, std::ostream& out, std::ostream& err);

} // namespace teserra::fontc
