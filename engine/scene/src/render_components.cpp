#include <teserra/scene/render_components.hpp>

#include <teserra/core/assert.hpp>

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

Vec2& SpriteDeform::offset(u32 column, u32 row) {
    TESERRA_ASSERT(column <= columns && row <= rows,
                   "SpriteDeform::offset: corner ({}, {}) of a {} x {} grid", column, row, columns, rows);
    if (offsets.size() < cornerCount()) {
        offsets.resize(cornerCount(), Vec2{0.0F});
    }
    return offsets[(usize{row} * (usize{columns} + 1)) + column];
}

} // namespace teserra::scene
