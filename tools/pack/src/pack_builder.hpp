#pragma once

// Packing a directory (ADR-0035): which files go into the pack and which of them are stored as they are.

#include <teserra/core/result.hpp>

#include <cstddef>
#include <filesystem>
#include <string_view>
#include <vector>

namespace teserra::pack {

/// Whether a file of this name is compressed already (images, audio and fonts), so that compressing it again
/// would only cost time. Decided by the extension, without case.
[[nodiscard]] bool isCompressedFormat(std::string_view path) noexcept;

/// The pack of every file below `directory`, with paths relative to it. A file is stored as it is when its
/// format is compressed already (isCompressedFormat()) or its sidecar marks it as streamed, so that a stored
/// entry can be read in ranges. The sidecar is `<file>.tmeta`, else the old `<file>.asset.json`, as the asset
/// registry reads it. The bytes depend only on the files.
///
/// Errors: NotFound (`directory` is not a directory), IoFailure (a file could not be read), InvalidData (a
/// sidecar is not valid), and those of assets::writePack().
[[nodiscard]] Result<std::vector<std::byte>> packDirectory(const std::filesystem::path& directory);

} // namespace teserra::pack
