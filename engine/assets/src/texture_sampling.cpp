#include <teserra/assets/texture_sampling.hpp>

#include <optional>
#include <string_view>

namespace teserra::assets {

std::optional<TextureFilter> textureFilterFromName(std::string_view name) noexcept {
    if (name == "default") {
        return TextureFilter::Default;
    }
    if (name == "nearest") {
        return TextureFilter::Nearest;
    }
    if (name == "linear") {
        return TextureFilter::Linear;
    }
    return std::nullopt;
}

std::optional<TextureWrap> textureWrapFromName(std::string_view name) noexcept {
    if (name == "clamp") {
        return TextureWrap::Clamp;
    }
    if (name == "repeat") {
        return TextureWrap::Repeat;
    }
    if (name == "mirror") {
        return TextureWrap::Mirror;
    }
    return std::nullopt;
}

} // namespace teserra::assets
