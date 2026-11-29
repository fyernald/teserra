#include <teserra/engine/default_font.hpp>

#include <teserra_engine/fonts.hpp>

namespace teserra::engine {

std::span<const std::byte> defaultFontBytes() noexcept {
    return fonts::kAtkinsonHyperlegibleRegularTtf;
}

} // namespace teserra::engine
