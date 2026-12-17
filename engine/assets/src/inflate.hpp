#pragma once

// Deflate streams, decoded by the zlib decoder that stb_image carries for PNG (src/image.cpp compiles it):
// what Tiled writes for compressed layer data. Private to teserra_assets.

#include <teserra/core/types.hpp>

#include <cstddef>
#include <span>

namespace teserra::assets::detail {

/// The frame around a deflate stream.
enum class DeflateFrame : u8 {
    Zlib, ///< RFC 1950: a 2-byte header and a checksum.
    Gzip, ///< RFC 1952: the gzip header, then the stream, its CRC-32 and its size.
};

/// Decodes `bytes` into `out`, which the decoded data must fill exactly. False for broken data, data of
/// another size and, for gzip, a CRC-32 or size that does not match.
[[nodiscard]] bool inflateExactly(std::span<const std::byte> bytes, DeflateFrame frame,
                                  std::span<std::byte> out);

} // namespace teserra::assets::detail
