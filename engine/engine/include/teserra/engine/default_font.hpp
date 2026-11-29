#pragma once

// The engine's default font (#380, ADR-0031): Atkinson Hyperlegible Regular (SIL Open Font License 1.1),
// compiled by teserra_fontc to an MSDF atlas of printable ASCII and Latin-1 and embedded in teserra_engine,
// so text works without any asset file.
//
//   Result<renderer::FontData> font = renderer::FontData::read(engine::defaultFontBytes());

#include <cstddef>
#include <span>

namespace teserra::engine {

/// The default font's .tfont bytes, for renderer::FontData::read().
[[nodiscard]] std::span<const std::byte> defaultFontBytes() noexcept;

} // namespace teserra::engine
