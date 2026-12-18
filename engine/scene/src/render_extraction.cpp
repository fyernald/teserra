#include <teserra/scene/render_extraction.hpp>

#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_shake.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/lights.hpp>
#include <teserra/scene/particles.hpp>
#include <teserra/scene/post_process.hpp>
#include <teserra/scene/scene_fade.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <span>
#include <utility>
#include <variant>

namespace teserra::scene {

namespace {

// A box that the first point it grows by replaces: min at +max, max at -max.
Aabb emptyBox() noexcept {
    constexpr f32 kMax = std::numeric_limits<f32>::max();
    return {.min = Vec3{kMax}, .max = Vec3{-kMax}};
}

void grow(Aabb& box, const Vec3& point) noexcept {
    box = math::merge(box, Aabb{.min = point, .max = point});
}

bool seenByAnyView(const Aabb& bounds, const std::vector<Aabb>& views) noexcept {
    return std::ranges::any_of(views, [&](const Aabb& view) { return math::intersects(bounds, view); });
}

u8 unorm8(f32 value) noexcept {
    return static_cast<u8>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
}

u64 hashCombine(u64 seed, u64 value) noexcept {
    return seed ^ (value + 0x9e3779b97f4a7c15ULL + (seed << 6U) + (seed >> 2U));
}

// What a tilemap's chunk meshes are made from besides their tiles and placement: a change rebuilds them.
u64 meshTag(const TilemapRenderer& tilemap, rhi::TextureHandle texture, Vec2 tileSize) noexcept {
    u64 tag = std::hash<const void*>{}(&tilemap.tileset.get());
    tag = hashCombine(tag, std::hash<rhi::TextureHandle>{}(texture));
    for (const f32 value :
         {tilemap.tint.r, tilemap.tint.g, tilemap.tint.b, tilemap.tint.a, tileSize.x, tileSize.y}) {
        tag = hashCombine(tag, std::bit_cast<u32>(value));
    }
    return tag;
}

// Writes the quads of the tiles of `chunk` at `chunkCoord`, placed by `world`, in the corner order of
// SpriteBatcher::writeVertices(). UVs are pulled in by a fraction of a texel, so a sample at a tile's edge
// never reaches the neighboring tile of the sheet.
// Returns whether the chunk has an animated tile, which `seconds` (game time) picks the frame of.
bool writeChunkVertices(const TilemapChunk& chunk, IVec2 chunkCoord, Vec2 tileSize, const Mat4& world,
                        const Tileset& tileset, f64 seconds, Vec2 uvInset, std::array<u8, 4> color,
                        std::vector<renderer::SpriteVertex>& vertices) {
    vertices.clear();
    bool animated = false;
    const IVec2 origin = chunkCoord * kTilemapChunkSize;
    for (i32 y = 0; y < kTilemapChunkSize; ++y) {
        for (i32 x = 0; x < kTilemapChunkSize; ++x) {
            const TileId tile =
                chunk.tiles[(static_cast<usize>(y) * kTilemapChunkSize) + static_cast<usize>(x)];
            if (!tileset.contains(tile)) {
                continue; // no tile, or an id the tileset does not have
            }
            // Corners from integer tile coordinates, so neighboring tiles share their edges exactly.
            const Vec2 min = Vec2{origin + IVec2{x, y}} * tileSize;
            const Vec2 max = Vec2{origin + IVec2{x + 1, y + 1}} * tileSize;
            // An animated tile draws as the frame of the moment, with its own flip flags.
            const TileId drawn = tileset.shown(tile, seconds);
            animated = animated || tileset.isAnimated(tile);
            const renderer::UvRect uv = tileset.uv(drawn);
            const Vec2 uvMin = uv.min + uvInset;
            const Vec2 uvMax = uv.max - uvInset;
            // The corner of the screen quad at (cx, cy) in the unit square (origin top-left) shows that point
            // of the tile's art, turned by the tile's flip flags.
            const auto corner = [&](f32 px, f32 py, f32 cx, f32 cy) {
                const Vec2 art = tileArtCorner(tile, {cx, cy});
                vertices.push_back(
                    {.position = Vec3{world * Vec4{px, py, 0.0F, 1.0F}},
                     .uv = {uvMin.x + (art.x * (uvMax.x - uvMin.x)), uvMin.y + (art.y * (uvMax.y - uvMin.y))},
                     .color = color});
            };
            // Top-left, bottom-left, bottom-right, top-right; UVs have their origin at the top-left.
            corner(min.x, max.y, 0.0F, 0.0F);
            corner(min.x, min.y, 0.0F, 1.0F);
            corner(max.x, min.y, 1.0F, 1.0F);
            corner(max.x, max.y, 1.0F, 0.0F);
        }
    }
    return animated;
}

// Rounds `value` to the nearest whole multiple of 1 / pixelsPerUnit.
f32 roundToPixel(f32 value, f32 pixelsPerUnit) noexcept {
    return std::round(value * pixelsPerUnit) / pixelsPerUnit;
}

// The PixelSnap of the scene, or 0 without one (or with one that is not above 0).
f32 snapPixelsPerUnit(ecs::SystemContext& context) {
    const PixelSnap* const snap = context.tryResource<const PixelSnap>();
    return snap != nullptr && snap->pixelsPerUnit > 0.0F ? snap->pixelsPerUnit : 0.0F;
}

void extractTilemaps(ecs::SystemContext& context, RenderExtraction& extraction, f32 pixelsPerUnit) {
    renderer::ChunkMeshCache& cache = *extraction.chunkMeshes;
    for (auto [entity, map, tilemap, globalTransform] :
         context.view<Tilemap, const TilemapRenderer, const GlobalTransform>()) {
        if (!tilemap.visible || !tilemap.tileset.isReady()) {
            continue;
        }
        const GlobalTransform global{.matrix = pixelsPerUnit > 0.0F
                                                   ? snapToPixels(globalTransform.matrix, pixelsPerUnit)
                                                   : globalTransform.matrix};
        const Tileset& tileset = tilemap.tileset.get();
        const assets::Asset<renderer::Texture>& texture = tileset.sheet().texture();
        if (!texture.isReady()) {
            continue;
        }
        const rhi::TextureHandle textureHandle = texture.get().handle();
        const Vec2 uvInset =
            texture.isFallback() || texture.get().size().x == 0 || texture.get().size().y == 0
                ? Vec2{0.0F}
                : Vec2{1.0F / 64.0F} / Vec2{texture.get().size()};
        const std::array<u8, 4> color{unorm8(tilemap.tint.r), unorm8(tilemap.tint.g), unorm8(tilemap.tint.b),
                                      unorm8(tilemap.tint.a)};
        const u64 tag = meshTag(tilemap, textureHandle, map.tileSize);
        // Chunks with animated tiles are made from the frame each tile shows, so they rebuild when it
        // changes.
        const f64 seconds = context.resource<const Time>().elapsedSeconds();
        const u64 animatedTag = tag ^ tileset.animationPhase(seconds);
        const u64 owner = std::hash<ecs::Entity>{}(entity);

        for (u32 layerIndex = 0; layerIndex < map.layers.size(); ++layerIndex) {
            TilemapLayer& layer = map.layers[layerIndex];
            const auto drawLayer = static_cast<i16>(
                std::clamp<i32>(tilemap.layer + (static_cast<i32>(layerIndex) * tilemap.layerSpacing),
                                std::numeric_limits<i16>::min(), std::numeric_limits<i16>::max()));
            layer.forEachChunk([&](IVec2 chunkCoord, const TilemapChunk& chunk) {
                if (!seenByAnyView(chunkBounds(chunkCoord, map.tileSize, global.matrix),
                                   extraction.viewBounds)) {
                    ++extraction.culledChunks;
                    return; // built when it comes into view; a dirty chunk stays dirty until then
                }
                const renderer::ChunkMeshKey key{
                    .scope = &extraction, .owner = owner, .layer = layerIndex, .chunk = chunkCoord};
                const renderer::ChunkMesh* mesh = cache.find(key);
                if (mesh == nullptr || chunk.dirty || mesh->tag != (mesh->animated ? animatedTag : tag) ||
                    mesh->world != global.matrix) {
                    const bool animated =
                        writeChunkVertices(chunk, chunkCoord, map.tileSize, global.matrix, tileset, seconds,
                                           uvInset, color, extraction.chunkVertices);
                    Result<const renderer::ChunkMesh*> built = cache.build(
                        key, extraction.chunkVertices, global.matrix, animated ? animatedTag : tag, animated);
                    if (!built) {
                        TESERRA_LOG_ERROR(LogCategory::Renderer, "Cannot build tilemap chunk ({}, {}): {}",
                                          chunkCoord.x, chunkCoord.y, built.error());
                        return;
                    }
                    mesh = *built;
                    ++extraction.builtChunks;
                    layer.clearDirty(chunkCoord);
                }
                if (mesh->quadCount > 0) {
                    extraction.packet.tilemapChunks.push_back({.vertexBuffer = mesh->vertexBuffer,
                                                               .quadCount = mesh->quadCount,
                                                               .texture = textureHandle,
                                                               .blend = tilemap.blend,
                                                               .layer = drawLayer});
                }
            });
        }
    }
}

} // namespace

Aabb viewBounds(const renderer::CameraData& camera) noexcept {
    Aabb box = emptyBox();
    // The corners of clip space: x and y in [-1, 1], depth in [0, 1] (ADR-0024).
    for (const f32 x : {-1.0F, 1.0F}) {
        for (const f32 y : {-1.0F, 1.0F}) {
            for (const f32 z : {0.0F, 1.0F}) {
                const Vec4 corner = camera.inverseViewProjection * Vec4{x, y, z, 1.0F};
                grow(box, Vec3{corner} / corner.w);
            }
        }
    }
    return box;
}

Aabb spriteBounds(const SpriteRenderer& sprite, const Mat4& world) noexcept {
    // The quad's corners as the sprite batcher places them: x grows right and y up from the pivot, which is
    // normalized from the image's top-left corner.
    const f32 left = -sprite.pivot.x * sprite.size.x;
    const f32 right = (1.0F - sprite.pivot.x) * sprite.size.x;
    const f32 top = sprite.pivot.y * sprite.size.y;
    const f32 bottom = (sprite.pivot.y - 1.0F) * sprite.size.y;
    Aabb box = emptyBox();
    for (const Vec2 corner :
         std::array{Vec2{left, top}, Vec2{left, bottom}, Vec2{right, bottom}, Vec2{right, top}}) {
        grow(box, Vec3{world * Vec4{corner, 0.0F, 1.0F}});
    }
    return box;
}

Mat4 snapToPixels(Mat4 world, f32 pixelsPerUnit) noexcept {
    world[3].x = roundToPixel(world[3].x, pixelsPerUnit);
    world[3].y = roundToPixel(world[3].y, pixelsPerUnit);
    return world;
}

Mat4 snapSpriteToPixels(const SpriteRenderer& sprite, Mat4 world, f32 pixelsPerUnit) noexcept {
    // The bottom-left corner of the quad, as spriteBounds() places it.
    const Vec2 corner{-sprite.pivot.x * sprite.size.x, (sprite.pivot.y - 1.0F) * sprite.size.y};
    const Vec4 placed = world * Vec4{corner, 0.0F, 1.0F};
    world[3].x += roundToPixel(placed.x, pixelsPerUnit) - placed.x;
    world[3].y += roundToPixel(placed.y, pixelsPerUnit) - placed.y;
    return world;
}

Aabb chunkBounds(IVec2 chunkCoord, Vec2 tileSize, const Mat4& world) noexcept {
    const Vec2 min = Vec2{chunkCoord * kTilemapChunkSize} * tileSize;
    const Vec2 max = Vec2{(chunkCoord + IVec2{1}) * kTilemapChunkSize} * tileSize;
    Aabb box = emptyBox();
    for (const Vec2 corner : std::array{min, Vec2{min.x, max.y}, max, Vec2{max.x, min.y}}) {
        grow(box, Vec3{world * Vec4{corner, 0.0F, 1.0F}});
    }
    return box;
}

namespace {

// Lays `text` out in `font` and its fallbacks into extraction.textLayout (#690); extraction.fontChain says
// which font drew each glyph. The characters no font has are reported once.
void layoutTextInChain(RenderExtraction& extraction, const renderer::Font& font, const Text& text) {
    font.collectChain(extraction.fontChain);
    extraction.fontDataChain.clear();
    for (const renderer::Font* link : extraction.fontChain) {
        extraction.fontDataChain.push_back(&link->data());
    }
    renderer::layoutText(extraction.fontDataChain, text.text,
                         {.size = text.size,
                          .align = text.align,
                          .wrapWidth = text.wrapWidth,
                          .lineSpacing = text.lineSpacing},
                         extraction.textLayout);
    for (const u32 codepoint : extraction.textLayout.missing) {
        font.reportMissingGlyph(codepoint);
    }
}

// Every visible Text becomes one sprite per glyph, drawn with its font's material (#381).
void extractTexts(ecs::SystemContext& context, RenderExtraction& extraction) {
    const DefaultFont* const fallback = context.tryResource<const DefaultFont>();
    for (const auto& [entity, text, global] : context.view<const Text, const GlobalTransform>()) {
        if (!text.visible || text.text.empty() || context.has<UiRect>(entity)) {
            continue;
        }
        const assets::Asset<renderer::Font>& asset =
            !text.font.isNull() ? text.font : (fallback != nullptr ? fallback->font : text.font);
        if (!asset.isReady()) {
            continue;
        }
        const renderer::Font& font = asset.get();
        if (!font.atlas().isReady()) {
            continue;
        }
        layoutTextInChain(extraction, font, text);
        const renderer::TextLayout& layout = extraction.textLayout;
        // The block's top-left corner is at -pivot * size from the origin (y up, so the block goes down).
        const Vec2 offset{-text.pivot.x * layout.size.x, text.pivot.y * layout.size.y};
        Aabb block = emptyBox();
        for (const Vec2 corner :
             std::array{offset, offset + Vec2{layout.size.x, 0.0F}, offset + Vec2{0.0F, -layout.size.y},
                        offset + Vec2{layout.size.x, -layout.size.y}}) {
            grow(block, Vec3{global.matrix * Vec4{corner, 0.0F, 1.0F}});
        }
        if (!seenByAnyView(block, extraction.viewBounds)) {
            continue;
        }
        for (const renderer::PositionedGlyph& glyph : layout.glyphs) {
            const renderer::Font& drawn = *extraction.fontChain[glyph.font];
            const Vec2 bottomLeft = glyph.min + offset;
            Mat4 place{1.0F};
            place[3] = Vec4{bottomLeft, 0.0F, 1.0F};
            extraction.packet.sprites.push_back({
                .world = global.matrix * place,
                .uv = glyph.uv,
                .size = glyph.max - glyph.min,
                .pivot = {0.0F, 1.0F}, // the quad's bottom-left corner at the glyph's position
                .tint = text.color,
                .texture = drawn.atlas().get().handle(),
                .blend = renderer::SpriteBlend::Alpha,
                .material = &drawn.material(),
                .layer = text.layer,
                .sortDepth = text.sortDepth,
                .emissive = text.emissive,
            });
        }
    }
}

// An axis-aligned UI quad from `min` to `max` showing `uv`, cut to `clip`: false when nothing is left.
bool clipQuad(const Rect& clip, Vec2& min, Vec2& max, renderer::UvRect& uv) noexcept {
    const Vec2 cutMin{std::max(min.x, clip.position.x), std::max(min.y, clip.position.y)};
    const Vec2 cutMax{std::min(max.x, clip.position.x + clip.size.x),
                      std::min(max.y, clip.position.y + clip.size.y)};
    if (cutMin.x >= cutMax.x || cutMin.y >= cutMax.y) {
        return false;
    }
    const Vec2 size = max - min;
    const Vec2 uvSize = uv.max - uv.min;
    // The image's rows go down from the top of the quad.
    uv = {.min = {uv.min.x + (((cutMin.x - min.x) / size.x) * uvSize.x),
                  uv.min.y + (((max.y - cutMax.y) / size.y) * uvSize.y)},
          .max = {uv.min.x + (((cutMax.x - min.x) / size.x) * uvSize.x),
                  uv.min.y + (((max.y - cutMin.y) / size.y) * uvSize.y)}};
    min = cutMin;
    max = cutMax;
    return true;
}

// Adds the UI quad at `corner` (bottom-left, before the visual transform) of `size` to the UI sprites, cut to
// the clip of `resolved` when its visual transform keeps it axis-aligned.
void pushUiQuad(std::vector<renderer::SpriteDrawItem>& sprites, const UiResolved& resolved, Vec2 corner,
                Vec2 size, renderer::SpriteDrawItem item) {
    item.pivot = {0.0F, 1.0F}; // the quad's bottom-left corner at its origin
    item.layer = resolved.layer;
    const Mat4& visual = resolved.visual;
    const bool axisAligned =
        visual[0][1] == 0.0F && visual[1][0] == 0.0F && visual[0][0] > 0.0F && visual[1][1] > 0.0F;
    if (resolved.clipped && axisAligned) {
        Vec2 min = Vec2{visual * Vec4{corner, 0.0F, 1.0F}};
        Vec2 max = Vec2{visual * Vec4{corner + size, 0.0F, 1.0F}};
        if (!clipQuad(resolved.clip, min, max, item.uv)) {
            return;
        }
        item.world = Mat4{1.0F};
        item.world[3] = Vec4{min, 0.0F, 1.0F};
        item.size = max - min;
    } else {
        Mat4 place{1.0F};
        place[3] = Vec4{corner, 0.0F, 1.0F};
        item.world = visual * place;
        item.size = size;
    }
    sprites.push_back(item);
}

// The nine pieces of `item` over the rect at `corner` of `size` (UI units), from borders in texels of a
// texture `texture` texels large: corners keep their size, edges and the middle stretch.
void pushNineSlice(std::vector<renderer::SpriteDrawItem>& sprites, const UiResolved& resolved, Vec2 corner,
                   Vec2 size, const UiNineSlice& slice, Vec2 texture, const renderer::SpriteDrawItem& item) {
    const f32 unit = slice.unitsPerTexel;
    Vec4 units = slice.border * unit; // left, top, right, bottom
    // A rect smaller than its borders shrinks them in proportion.
    const f32 across = units.x + units.z;
    const f32 down = units.y + units.w;
    if (across > size.x && across > 0.0F) {
        units.x *= size.x / across;
        units.z *= size.x / across;
    }
    if (down > size.y && down > 0.0F) {
        units.y *= size.y / down;
        units.w *= size.y / down;
    }
    const std::array<f32, 4> xs{0.0F, units.x, size.x - units.z, size.x};
    const std::array<f32, 4> ys{0.0F, units.w, size.y - units.y, size.y}; // bottom to top
    const renderer::UvRect uv = item.uv;
    const std::array<f32, 4> us{uv.min.x, uv.min.x + (slice.border.x / texture.x),
                                uv.max.x - (slice.border.z / texture.x), uv.max.x};
    // The image's rows go down from the top: the bottom of the rect shows the bottom of the region.
    const std::array<f32, 4> vs{uv.max.y, uv.max.y - (slice.border.w / texture.y),
                                uv.min.y + (slice.border.y / texture.y), uv.min.y};
    for (usize row = 0; row < 3; ++row) {
        for (usize column = 0; column < 3; ++column) {
            const Vec2 piece{xs[column + 1] - xs[column], ys[row + 1] - ys[row]};
            if (piece.x <= 0.0F || piece.y <= 0.0F) {
                continue;
            }
            renderer::SpriteDrawItem part = item;
            part.uv = {.min = {us[column], vs[row + 1]}, .max = {us[column + 1], vs[row]}};
            pushUiQuad(sprites, resolved, corner + Vec2{xs[column], ys[row]}, piece, part);
        }
    }
}

// The part of the rect a bar filled to `value` covers.
std::pair<Vec2, Vec2> filledPart(const Rect& rect, f32 value, UiFillDirection direction) noexcept {
    const f32 amount = std::clamp(value, 0.0F, 1.0F);
    switch (direction) {
        case UiFillDirection::LeftToRight:
            break;
        case UiFillDirection::RightToLeft:
            return {{rect.position.x + (rect.size.x * (1.0F - amount)), rect.position.y},
                    {rect.size.x * amount, rect.size.y}};
        case UiFillDirection::BottomToTop:
            return {rect.position, {rect.size.x, rect.size.y * amount}};
    }
    return {rect.position, {rect.size.x * amount, rect.size.y}};
}

// The player's settings for the engine's effects (#637); the defaults when the scene has none.
AccessibilitySettings accessibilityOf(ecs::SystemContext& context) {
    const AccessibilitySettings* const settings = context.tryResource<const AccessibilitySettings>();
    return settings != nullptr ? *settings : AccessibilitySettings{};
}

// A sprite's flash at the share the player allows.
Color flashAt(Color flash, f32 share) noexcept {
    flash.a *= share;
    return flash;
}

// The game UI (docs/adr/0032-game-ui.md): every visible UiRect's SpriteRenderer fills it, and its Text is
// laid out inside it, in a list of their own drawn through the UI view.
void extractUi(ecs::SystemContext& context, RenderExtraction& extraction) {
    TESERRA_PROFILE_FUNCTION();
    const UiScreen& screen = context.resource<const UiScreen>();
    const Vec2 size = uiScreenSize(context.resource<const UiSettings>(), screen.outputSize);
    if (size.x <= 0.0F || size.y <= 0.0F) {
        return;
    }
    std::vector<renderer::SpriteDrawItem>& sprites = extraction.packet.uiSprites;
    const DefaultFont* const fallback = context.tryResource<const DefaultFont>();
    for (const auto& [entity, resolved, rect] : context.view<const UiResolved, const UiRect>()) {
        if (!resolved.visible ||
            (resolved.clipped && (resolved.clip.size.x <= 0.0F || resolved.clip.size.y <= 0.0F))) {
            continue;
        }
        const f32 depth = static_cast<f32>(resolved.depth) * 4.0F;
        if (const SpriteRenderer* sprite = context.tryGet<const SpriteRenderer>(entity);
            sprite != nullptr && sprite->visible) {
            rhi::TextureHandle texture{};
            if (!sprite->renderTarget.isNull()) {
                const renderer::FrameTarget* const target =
                    extraction.renderer != nullptr ? extraction.renderer->renderTarget(sprite->renderTarget)
                                                   : nullptr;
                texture = target != nullptr ? target->texture : rhi::TextureHandle{};
            } else if (sprite->texture.isReady()) {
                texture = sprite->texture.get().handle();
            }
            if (!texture.isNull()) {
                const renderer::SpriteDrawItem item{
                    .uv = sprite->uv,
                    .tint = sprite->tint,
                    .flash = flashAt(sprite->flash, accessibilityOf(context).flash),
                    .texture = texture,
                    .blend = sprite->blend,
                    .material = sprite->material.isReady() ? &sprite->material.get() : nullptr,
                    .sortDepth = depth};
                const UiNineSlice* slice = context.tryGet<const UiNineSlice>(entity);
                if (slice != nullptr && sprite->texture.isLoaded()) {
                    pushNineSlice(sprites, resolved, resolved.rect.position, resolved.rect.size, *slice,
                                  Vec2{sprite->texture.get().size()}, item);
                } else if (item.tint.a > 0.0F) {
                    pushUiQuad(sprites, resolved, resolved.rect.position, resolved.rect.size, item);
                }
                // Bars and sliders fill part of the rect over the sprite, with its texture.
                const auto fill = [&](f32 value, UiFillDirection direction, Color color, f32 above) {
                    const auto [corner, part] = filledPart(resolved.rect, value, direction);
                    if (part.x > 0.0F && part.y > 0.0F) {
                        renderer::SpriteDrawItem filled = item;
                        filled.tint = color;
                        filled.sortDepth = depth + above;
                        pushUiQuad(sprites, resolved, corner, part, filled);
                    }
                };
                if (const UiProgressBar* bar = context.tryGet<const UiProgressBar>(entity)) {
                    if (bar->trail > bar->value) {
                        fill(bar->trail, bar->direction, bar->trailColor, 0.25F);
                    }
                    fill(bar->value, bar->direction, bar->fill, 0.5F);
                }
                if (const UiSlider* slider = context.tryGet<const UiSlider>(entity)) {
                    fill(slider->value, UiFillDirection::LeftToRight, slider->fill, 0.5F);
                }
            }
        }
        const Text* text = context.tryGet<const Text>(entity);
        if (text == nullptr || !text->visible || text->text.empty()) {
            continue;
        }
        const assets::Asset<renderer::Font>& asset =
            !text->font.isNull() ? text->font : (fallback != nullptr ? fallback->font : text->font);
        if (!asset.isReady() || !asset.get().atlas().isReady()) {
            continue;
        }
        const renderer::Font& font = asset.get();
        layoutTextInChain(extraction, font, *text);
        const renderer::TextLayout& layout = extraction.textLayout;
        // text.pivot (top-left origin) maps that point of the block onto the same point of the rect.
        const Vec2 anchor{resolved.rect.position.x + (text->pivot.x * resolved.rect.size.x),
                          resolved.rect.position.y + resolved.rect.size.y -
                              (text->pivot.y * resolved.rect.size.y)};
        const Vec2 offset{-text->pivot.x * layout.size.x, text->pivot.y * layout.size.y};
        for (const renderer::PositionedGlyph& glyph : layout.glyphs) {
            const renderer::Font& drawn = *extraction.fontChain[glyph.font];
            pushUiQuad(sprites, resolved, anchor + offset + glyph.min, glyph.max - glyph.min,
                       {.uv = glyph.uv,
                        .tint = text->color,
                        .texture = drawn.atlas().get().handle(),
                        .blend = renderer::SpriteBlend::Alpha,
                        .material = &drawn.material(),
                        .sortDepth = depth + 1.0F});
        }
    }
    if (!sprites.empty()) {
        Mat4 world{1.0F};
        world[3] = Vec4{size * 0.5F, 0.0F, 1.0F};
        extraction.packet.uiView = renderer::renderView(
            renderer::Camera{.projection = Orthographic{.height = size.y}}, world, screen.outputSize,
            static_cast<f32>(context.resource<const Time>().elapsedSeconds()));
    }
}

// Every live particle as a sprite item: one culling test per emitter, on the box around its particles.
void extractParticles(ecs::SystemContext& context, RenderExtraction& extraction) {
    const f32 pixelsPerUnit = snapPixelsPerUnit(context);
    for (const auto& [entity, emitter, global] :
         context.view<const ParticleEmitter, const GlobalTransform>()) {
        if (emitter.particles.empty() || !emitter.texture.isReady()) {
            continue;
        }
        const f32 z = global.matrix[3].z;
        // A turning square reaches as far as its diagonal.
        const bool turns = emitter.startAngle != 0.0F || emitter.startAngleJitter != 0.0F ||
                           emitter.angularVelocity != 0.0F || emitter.angularVelocityJitter != 0.0F;
        const f32 reach =
            std::max(emitter.startSize, emitter.endSize) * (turns ? std::numbers::sqrt2_v<f32> : 1.0F) * 0.5F;
        Aabb box = emptyBox();
        for (const Particle& particle : emitter.particles) {
            const Vec3 at = emitter.localSpace ? Vec3{global.matrix * Vec4{particle.position, 0.0F, 1.0F}}
                                               : Vec3{particle.position, z};
            grow(box, at);
        }
        box.min -= Vec3{reach, reach, 0.0F};
        box.max += Vec3{reach, reach, 0.0F};
        if (!seenByAnyView(box, extraction.viewBounds)) {
            extraction.culledSprites += emitter.particles.size();
            continue;
        }
        const rhi::TextureHandle texture = emitter.texture.get().handle();
        const bool snapping = emitter.snapToPixels && pixelsPerUnit > 0.0F;
        for (const Particle& particle : emitter.particles) {
            const f32 t = particle.age / particle.lifetime;
            extraction.packet.sprites.push_back({
                .size = Vec2{math::lerp(emitter.startSize, emitter.endSize, t)},
                .tint = math::lerp(emitter.startColor, emitter.endColor, t),
                .texture = texture,
                .blend = emitter.blend,
                .layer = emitter.layer,
                .sortDepth = emitter.sortDepth,
                .emissive = emitter.emissive,
            });
            // The matrix is written where it lies, not built apart and copied in: there are thousands of
            // these (benchmarks/scene/particles_bench.cpp).
            Mat4& world = extraction.packet.sprites.back().world;
            world[3] =
                emitter.localSpace ? Vec4{particle.position, 0.0F, 1.0F} : Vec4{particle.position, z, 1.0F};
            if (particle.angle != 0.0F) {
                const f32 cosine = std::cos(particle.angle);
                const f32 sine = std::sin(particle.angle);
                world[0] = Vec4{cosine, sine, 0.0F, 0.0F};
                world[1] = Vec4{-sine, cosine, 0.0F, 0.0F};
            }
            if (emitter.localSpace) {
                world = global.matrix * world;
            }
            if (snapping) {
                world = snapToPixels(world, pixelsPerUnit);
            }
        }
    }
}

// The scene's post-processing, as it is, without its effects when RenderExtraction::postEffects is off.
void extractPostProcess(ecs::SystemContext& context, RenderExtraction& extraction) {
    if (const PostProcess* const post = context.tryResource<const PostProcess>()) {
        extraction.packet.post = *post;
    }
    if (!extraction.postEffects) {
        renderer::PostProcess& effects = extraction.packet.post;
        effects.bloom.enabled = false;
        effects.colorGrade.enabled = false;
        effects.vignette.enabled = false;
        effects.aberration.enabled = false;
        effects.distortion.enabled = false;
    }
    // The fade of a scene change, unless the game's own covers more.
    if (const SceneFade* const fade = context.tryResource<const SceneFade>();
        fade != nullptr && fade->amount > extraction.packet.post.fade.amount) {
        extraction.packet.post.fade = {.color = fade->color, .amount = fade->amount};
    }
    const AccessibilitySettings& access = accessibilityOf(context);
    if (!access.lensEffects) {
        extraction.packet.post.aberration.enabled = false;
        extraction.packet.post.distortion.enabled = false;
    }
    // The player's correction, unless the game simulates a deficiency itself.
    renderer::ColorVision& vision = extraction.packet.post.colorVision;
    if (access.colorblind >= kColorblindProtanopia && access.colorblind <= kColorblindTritanopia &&
        !vision.enabled) {
        vision = {.enabled = true,
                  .kind = static_cast<renderer::ColorVisionKind>(access.colorblind - kColorblindProtanopia),
                  .correct = true,
                  .strength = access.colorblindStrength};
    }
}

// The ambient light, and every visible PointLight2D that reaches a view, flickered and scaled. Nothing when
// the ambient light is switched off.
void extractLights(ecs::SystemContext& context, RenderExtraction& extraction) {
    if (const AmbientLight* const ambient = context.tryResource<const AmbientLight>()) {
        if (!ambient->enabled) {
            return;
        }
        extraction.packet.ambient = ambient->color;
        extraction.packet.lightScale = ambient->bufferScale;
        extraction.packet.showLightBuffer = ambient->showBuffer;
        extraction.packet.lightPixelsPerUnit = ambient->pixelated ? snapPixelsPerUnit(context) : 0.0F;
        extraction.packet.lightBands = ambient->bands;
        extraction.packet.lightDither = ambient->dither;
    }
    const f64 seconds = context.resource<const Time>().elapsedSeconds();
    for (const auto& [entity, light, global] : context.view<const PointLight2D, const GlobalTransform>()) {
        if (!light.visible) {
            continue;
        }
        const f32 scale =
            std::max(math::length(Vec3{global.matrix[0]}), math::length(Vec3{global.matrix[1]}));
        const f32 radius = light.radius * scale;
        const f32 intensity = light.intensity * flickerFactor(light, entity.index(), seconds);
        if (!(radius > 0.0F) || !(intensity > 0.0F)) {
            continue; // nothing to add; also leaves out NaN
        }
        const Vec3 position{global.matrix[3]};
        const Vec3 reach{radius, radius, 0.0F};
        if (!seenByAnyView({.min = position - reach, .max = position + reach}, extraction.viewBounds)) {
            ++extraction.culledLights;
            continue;
        }
        extraction.packet.lights.push_back(
            {.position = position,
             .radius = radius,
             .color = Vec3{light.color.r, light.color.g, light.color.b} * intensity,
             .falloff = std::max(light.falloff, kMinLightFalloff)});
    }
}

} // namespace

void renderExtractionSystem(ecs::SystemContext& context) {
    RenderExtraction& extraction = context.resource<RenderExtraction>();
    extraction.packet.clear();
    extraction.viewBounds.clear();
    extraction.viewCameras.clear();
    extraction.culledSprites = 0;
    extraction.culledLights = 0;
    extraction.culledMeshes = 0;
    extraction.culledChunks = 0;
    extraction.builtChunks = 0;
    if (extraction.chunkMeshes != nullptr) {
        extraction.chunkMeshes->beginFrame();
    }
    extractPostProcess(context, extraction); // it needs no camera
    // Debug lines live for one frame: they are taken into the packet (when it is rendered) and cleared.
    if (auto* debug = context.tryResource<renderer::DebugDrawList>()) {
        if (extraction.targetSize.x != 0 && extraction.targetSize.y != 0) {
            const std::span<const renderer::DebugVertex> lines = debug->vertices();
            extraction.packet.debugLines.insert(extraction.packet.debugLines.end(), lines.begin(),
                                                lines.end());
        }
        debug->clear();
    }
    const UVec2 targetSize = extraction.targetSize;
    if (targetSize.x == 0 || targetSize.y == 0) {
        return;
    }

    const auto time = static_cast<f32>(context.resource<const Time>().elapsedSeconds());
    const f32 pixelsPerUnit = snapPixelsPerUnit(context);
    const AccessibilitySettings access = accessibilityOf(context);
    for (const auto& [entity, camera, global] : context.view<const Camera, const GlobalTransform>()) {
        UVec2 size = targetSize;
        if (!camera.target.isNull()) {
            const renderer::FrameTarget* target =
                extraction.renderer != nullptr ? extraction.renderer->renderTarget(camera.target) : nullptr;
            if (target == nullptr) {
                continue;
            }
            size = target->size;
        }
        const bool snap = pixelsPerUnit > 0.0F && std::holds_alternative<Orthographic>(camera.projection);
        // A CameraZoom changes how much the view shows, not the Camera component.
        renderer::Camera zoomed;
        const renderer::Camera* shown = &camera;
        if (const CameraZoom* const zoom = context.tryGet<const CameraZoom>(entity)) {
            if (const auto* ortho = std::get_if<Orthographic>(&camera.projection)) {
                zoomed = camera;
                std::get<Orthographic>(zoomed.projection).height =
                    zoomedHeight(ortho->height, zoom->current, zoom->wholePixels,
                                 static_cast<f32>(size.y) * camera.viewport.size.y, pixelsPerUnit);
                shown = &zoomed;
            }
        }
        // Limits and shake move only the view: the camera's Transform stays as the game set it.
        Mat4 shaken = global.matrix;
        if (const CameraLimits* const limits = context.tryGet<const CameraLimits>(entity)) {
            if (const auto* ortho = std::get_if<Orthographic>(&shown->projection)) {
                const Vec2 pixels = Vec2{size} * camera.viewport.size;
                const f32 aspect = pixels.y > 0.0F ? pixels.x / pixels.y : 1.0F;
                const Vec2 halfView{0.5F * ortho->height * aspect, 0.5F * ortho->height};
                const Vec2 center = limitView(Vec2{shaken[3]}, halfView, limits->min, limits->max);
                shaken[3].x = center.x;
                shaken[3].y = center.y;
            }
        }
        if (const CameraShake* const shake = context.tryGet<const CameraShake>(entity);
            shake != nullptr && shake->trauma > 0.0F && access.shake > 0.0F) {
            const ShakeOffset offset = shakeOffset(*shake);
            Transform local{.position = {offset.offset * access.shake, 0.0F}};
            local.setRotation2D(offset.roll * access.shake);
            shaken = shaken * local.matrix();
        }
        const Mat4 world = snap ? snapToPixels(shaken, pixelsPerUnit) : shaken;
        extraction.packet.views.push_back(renderer::renderView(*shown, world, size, time));
        extraction.viewBounds.push_back(viewBounds(extraction.packet.views.back().camera));
        extraction.viewCameras.push_back(entity);
    }
    extractUi(context, extraction);
    if (extraction.viewBounds.empty()) {
        return;
    }

    // Sprites mostly share textures: the last texture asset resolved in this pass is remembered, so a run of
    // sprites with the same one asks the registry once (#339).
    assets::AssetHandle lastAsset{};
    rhi::TextureHandle lastTexture{};
    for (const auto& [entity, sprite, global] : context.view<const SpriteRenderer, const GlobalTransform>()) {
        if (!sprite.visible || context.has<UiRect>(entity)) {
            continue;
        }
        rhi::TextureHandle texture{};
        if (sprite.renderTarget.isNull() && !lastAsset.isNull() && sprite.texture.handle() == lastAsset) {
            texture = lastTexture;
        } else if (!sprite.renderTarget.isNull()) {
            const renderer::FrameTarget* const target =
                extraction.renderer != nullptr ? extraction.renderer->renderTarget(sprite.renderTarget)
                                               : nullptr;
            if (target == nullptr) {
                continue; // destroyed, or no renderer to resolve it
            }
            texture = target->texture;
        } else if (sprite.texture.isReady()) {
            texture = sprite.texture.get().handle();
            lastAsset = sprite.texture.handle();
            lastTexture = texture;
        } else {
            continue;
        }
        const Mat4 world =
            pixelsPerUnit > 0.0F ? snapSpriteToPixels(sprite, global.matrix, pixelsPerUnit) : global.matrix;
        if (!seenByAnyView(spriteBounds(sprite, world), extraction.viewBounds)) {
            ++extraction.culledSprites;
            continue;
        }
        extraction.packet.sprites.push_back({
            .world = world,
            .uv = sprite.uv,
            .size = sprite.size,
            .pivot = sprite.pivot,
            .tint = sprite.tint,
            .flash = flashAt(sprite.flash, access.flash),
            .texture = texture,
            .blend = sprite.blend,
            .material = sprite.material.isReady() ? &sprite.material.get() : nullptr,
            .layer = sprite.layer,
            .sortDepth = sprite.sortDepth,
            .emissive = sprite.emissive,
        });
    }

    extractLights(context, extraction);
    extractTexts(context, extraction);
    extractParticles(context, extraction);
    if (extraction.chunkMeshes != nullptr) {
        extractTilemaps(context, extraction, pixelsPerUnit);
    }
}

} // namespace teserra::scene
