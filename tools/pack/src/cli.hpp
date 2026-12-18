#pragma once

// The command line of teserra_pack (ADR-0035):
//
//   teserra_pack create <directory> <output.tpak>   pack the files below <directory>
//   teserra_pack list <pack.tpak>                   one line per entry: size, stored size, codec, hash, path
//   teserra_pack extract <pack.tpak> <directory>    write every entry below <directory>
//   teserra_pack verify <pack.tpak>                 read every entry and check its content hash

#include <iosfwd>
#include <span>
#include <string_view>

namespace teserra::pack {

inline constexpr int kExitSuccess = 0;
inline constexpr int kExitPackError =
    1; ///< a pack could not be written or is damaged; the reason was printed
inline constexpr int kExitUsageError =
    2; ///< bad arguments, or a file or directory could not be read or written

/// Runs the tool with `args`, without the program name. Results and help go to `out`, errors to `err`. A
/// failed `create` removes its output, so a stale pack never looks up to date to the build. Returns the
/// process exit code.
[[nodiscard]] int run(std::span<const std::string_view> args, std::ostream& out, std::ostream& err);

} // namespace teserra::pack
