#include <teserra/scene/render_components.hpp>

namespace teserra::scene {

SpriteRenderer spriteFromSheet(const renderer::SpriteSheet& sheet, usize region) {
    return {
        .texture = sheet.texture(),
        .uv = sheet.uv(region),
        .size = sheet.worldSize(region),
    };
}

std::optional<SpriteRenderer> spriteFromSheet(const renderer::SpriteSheet& sheet, std::string_view name) {
    const std::optional<usize> region = sheet.find(name);
    return region ? std::optional<SpriteRenderer>(spriteFromSheet(sheet, *region)) : std::nullopt;
}

} // namespace teserra::scene
