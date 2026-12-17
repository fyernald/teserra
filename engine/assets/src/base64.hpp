#pragma once

// Base64 text (RFC 4648, the standard alphabet), as Tiled writes layer data and glTF writes buffers in data
// URIs. Private to teserra_assets.

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace teserra::assets::detail {

/// The bytes of base64 `text`, padded with '=' to a multiple of four characters; std::nullopt for any other
/// text.
[[nodiscard]] std::optional<std::vector<std::byte>> decodeBase64(std::string_view text);

} // namespace teserra::assets::detail
