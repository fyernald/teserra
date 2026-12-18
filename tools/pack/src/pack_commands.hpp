#pragma once

// What teserra_pack does with a pack that exists: list, extract and verify (ADR-0035). Each command reports
// to the streams it is given and returns the error that stopped it, so the command line only has to choose.

#include <teserra/core/result.hpp>

#include <filesystem>
#include <iosfwd>

namespace teserra::pack {

/// Writes one line per entry of the pack at `pack` to `out`: its size, stored size, codec, content hash and
/// path, and a last line with the totals. Errors: those of assets::PackFile::open().
[[nodiscard]] Result<void> listPack(const std::filesystem::path& pack, std::ostream& out);

/// Writes every entry of the pack at `pack` to its path below `directory`, creating the directories, and the
/// number of files to `out`. Entry paths cannot leave `directory`: the pack rejects ".." and absolute paths
/// when it is opened. Errors: those of assets::PackFile::open() and read(), and IoFailure when a file cannot
/// be written.
[[nodiscard]] Result<void> extractPack(const std::filesystem::path& pack,
                                       const std::filesystem::path& directory, std::ostream& out);

/// Reads every entry of the pack at `pack` and checks its content hash, then writes the number of entries to
/// `out`. Errors: those of assets::PackFile::open() and verify().
[[nodiscard]] Result<void> verifyPack(const std::filesystem::path& pack, std::ostream& out);

} // namespace teserra::pack
