// The scene file codecs of the components that need more than a field table (#662): the camera's projection,
// the assets of sprites, tilemaps and texts, and the tiles of a tilemap. Only in a build with the renderer.

#include <teserra/core/log.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/renderer/text_layout.hpp>
#include <teserra/scene/lights.hpp>
#include <teserra/scene/localized_text.hpp>
#include <teserra/scene/particles.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/shapes.hpp>
#include <teserra/scene/sprite_animation.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/text_images.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/typed_text.hpp>
#include <teserra/scene/ui_theme.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include "scene_file_detail.hpp"
#include "scene_file_members.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace teserra::scene {

namespace {

using detail::JsonValue;
using detail::JsonWriter;
using detail::readNumbers;
using detail::writeF32;
using detail::writeNumbers;

using namespace detail::members;

} // namespace

// ---- Camera
// ----------------------------------------------------------------------------------------------------

template <>
struct SceneCodec<renderer::Camera> {
    static bool sameProjection(const renderer::Camera& a, const renderer::Camera& b) {
        if (const auto* x = std::get_if<renderer::Orthographic>(&a.projection)) {
            const auto* y = std::get_if<renderer::Orthographic>(&b.projection);
            return y != nullptr && same(x->height, y->height) && same(x->nearPlane, y->nearPlane) &&
                   same(x->farPlane, y->farPlane);
        }
        const auto& x = std::get<renderer::Perspective>(a.projection);
        const auto* y = std::get_if<renderer::Perspective>(&b.projection);
        return y != nullptr && same(x.fovYRadians, y->fovYRadians) && same(x.nearPlane, y->nearPlane) &&
               same(x.farPlane, y->farPlane);
    }

    static void write(JsonWriter& json, const renderer::Camera& value, const renderer::Camera& defaults,
                      const SceneWriteContext& /*context*/) {
        if (!sameProjection(value, defaults)) {
            json.key("projection").beginObject(JsonWriter::Layout::Inline);
            if (const auto* ortho = std::get_if<renderer::Orthographic>(&value.projection)) {
                json.key("type").string("Orthographic");
                json.key("height");
                writeF32(json, ortho->height);
                json.key("near");
                writeF32(json, ortho->nearPlane);
                json.key("far");
                writeF32(json, ortho->farPlane);
            } else {
                const auto& persp = std::get<renderer::Perspective>(value.projection);
                json.key("type").string("Perspective");
                json.key("fovY");
                writeF32(json, persp.fovYRadians);
                json.key("near");
                writeF32(json, persp.nearPlane);
                json.key("far");
                writeF32(json, persp.farPlane);
            }
            json.endObject();
        }
        put(json, "viewport", value.viewport, defaults.viewport);
        put(json, "order", value.order, defaults.order);
        put(json, "clearColor", value.clearColor, defaults.clearColor);
        put(json, "layerMask", value.layerMask, defaults.layerMask);
    }

    static SceneMember readProjection(const JsonValue& value, renderer::Camera& target) {
        const std::optional<std::string_view> type = value["type"].asString();
        if (type == "Orthographic") {
            renderer::Orthographic ortho;
            const bool ok = getOptional(value["height"], ortho.height) &&
                            getOptional(value["near"], ortho.nearPlane) &&
                            getOptional(value["far"], ortho.farPlane);
            target.projection = ortho;
            return result(ok);
        }
        if (type == "Perspective") {
            renderer::Perspective persp;
            const bool ok = getOptional(value["fovY"], persp.fovYRadians) &&
                            getOptional(value["near"], persp.nearPlane) &&
                            getOptional(value["far"], persp.farPlane);
            target.projection = persp;
            return result(ok);
        }
        return SceneMember::Bad;
    }

    static SceneMember read(std::string_view member, const JsonValue& value, renderer::Camera& target,
                            const SceneReadContext& /*context*/) {
        if (member == "projection") {
            return readProjection(value, target);
        }
        if (member == "viewport") {
            return result(get(value, target.viewport));
        }
        if (member == "order") {
            return result(get(value, target.order));
        }
        if (member == "clearColor") {
            return result(get(value, target.clearColor));
        }
        if (member == "layerMask") {
            return result(get(value, target.layerMask));
        }
        return SceneMember::Unknown;
    }
};

// ---- SpriteRenderer
// ---------------------------------------------------------------------------------------------

template <>
struct SceneCodec<SpriteRenderer> {
    static void write(JsonWriter& json, const SpriteRenderer& value, const SpriteRenderer& defaults,
                      const SceneWriteContext& context) {
        putAsset(json, "texture", value.texture, context);
        putAsset(json, "normalMap", value.normalMap, context);
        putAsset(json, "material", value.material, context);
        if (!(value.uv == defaults.uv)) {
            json.key("uv").beginObject(JsonWriter::Layout::Inline);
            json.key("min");
            emit(json, value.uv.min);
            json.key("max");
            emit(json, value.uv.max);
            json.endObject();
        }
        put(json, "size", value.size, defaults.size);
        put(json, "pivot", value.pivot, defaults.pivot);
        put(json, "tint", value.tint, defaults.tint);
        putEnum(json, "blend", value.blend, defaults.blend, kBlendNames);
        put(json, "emissive", value.emissive, defaults.emissive);
        put(json, "layer", value.layer, defaults.layer);
        put(json, "sortDepth", value.sortDepth, defaults.sortDepth);
        put(json, "visible", value.visible, defaults.visible);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, SpriteRenderer& target,
                            const SceneReadContext& context) {
        if (member == "texture") {
            return getAsset(value, target.texture, context);
        }
        if (member == "normalMap") {
            return getAsset(value, target.normalMap, context);
        }
        if (member == "material") {
            return getAsset(value, target.material, context);
        }
        if (member == "uv") {
            return result(value.isObject() && get(value["min"], target.uv.min) &&
                          get(value["max"], target.uv.max));
        }
        if (member == "size") {
            return result(get(value, target.size));
        }
        if (member == "pivot") {
            return result(get(value, target.pivot));
        }
        if (member == "tint") {
            return result(get(value, target.tint));
        }
        if (member == "blend") {
            return result(getEnum(value, target.blend, kBlendNames));
        }
        if (member == "emissive") {
            return result(get(value, target.emissive));
        }
        if (member == "layer") {
            return result(get(value, target.layer));
        }
        if (member == "sortDepth") {
            return result(get(value, target.sortDepth));
        }
        if (member == "visible") {
            return result(get(value, target.visible));
        }
        return SceneMember::Unknown;
    }
};

// ---- TilemapRenderer
// ---------------------------------------------------------------------------------------------

template <>
struct SceneCodec<TilemapRenderer> {
    static void write(JsonWriter& json, const TilemapRenderer& value, const TilemapRenderer& defaults,
                      const SceneWriteContext& context) {
        putAsset(json, "tileset", value.tileset, context);
        put(json, "tint", value.tint, defaults.tint);
        putEnum(json, "blend", value.blend, defaults.blend, kBlendNames);
        put(json, "layer", value.layer, defaults.layer);
        put(json, "layerSpacing", value.layerSpacing, defaults.layerSpacing);
        put(json, "ySortLayers", value.ySortLayers, defaults.ySortLayers);
        put(json, "visible", value.visible, defaults.visible);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, TilemapRenderer& target,
                            const SceneReadContext& context) {
        if (member == "tileset") {
            return getAsset(value, target.tileset, context);
        }
        if (member == "tint") {
            return result(get(value, target.tint));
        }
        if (member == "blend") {
            return result(getEnum(value, target.blend, kBlendNames));
        }
        if (member == "layer") {
            return result(get(value, target.layer));
        }
        if (member == "layerSpacing") {
            return result(get(value, target.layerSpacing));
        }
        if (member == "ySortLayers") {
            return result(get(value, target.ySortLayers));
        }
        if (member == "visible") {
            return result(get(value, target.visible));
        }
        return SceneMember::Unknown;
    }
};

// ---- YSort
// -----------------------------------------------------------------------------------------------------

template <>
struct SceneCodec<YSort> {
    static void write(JsonWriter& json, const YSort& value, const YSort& defaults,
                      const SceneWriteContext& /*context*/) {
        put(json, "offset", value.offset, defaults.offset);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, YSort& target,
                            const SceneReadContext& /*context*/) {
        if (member == "offset") {
            return result(get(value, target.offset));
        }
        return SceneMember::Unknown;
    }
};

// ---- RenderLayers
// -------------------------------------------------------------------------------------------------

template <>
struct SceneCodec<RenderLayers> {
    static void write(JsonWriter& json, const RenderLayers& value, const RenderLayers& defaults,
                      const SceneWriteContext& /*context*/) {
        put(json, "mask", value.mask, defaults.mask);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, RenderLayers& target,
                            const SceneReadContext& /*context*/) {
        if (member == "mask") {
            return result(get(value, target.mask));
        }
        return SceneMember::Unknown;
    }
};

// ---- Text
// --------------------------------------------------------------------------------------------------------

template <>
struct SceneCodec<Text> {
    static void write(JsonWriter& json, const Text& value, const Text& defaults,
                      const SceneWriteContext& context) {
        putAsset(json, "font", value.font, context);
        if (value.text != defaults.text) {
            json.key("text").string(value.text);
        }
        put(json, "size", value.size, defaults.size);
        put(json, "color", value.color, defaults.color);
        putEnum(json, "align", value.align, defaults.align, kAlignNames);
        put(json, "wrapWidth", value.wrapWidth, defaults.wrapWidth);
        put(json, "lineSpacing", value.lineSpacing, defaults.lineSpacing);
        put(json, "pivot", value.pivot, defaults.pivot);
        put(json, "layer", value.layer, defaults.layer);
        put(json, "sortDepth", value.sortDepth, defaults.sortDepth);
        put(json, "emissive", value.emissive, defaults.emissive);
        put(json, "visible", value.visible, defaults.visible);
        put(json, "markup", value.markup, defaults.markup);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, Text& target,
                            const SceneReadContext& context) {
        if (member == "font") {
            return getAsset(value, target.font, context);
        }
        if (member == "text") {
            const std::optional<std::string_view> text = value.asString();
            if (text) {
                target.text.assign(*text);
            }
            return result(text.has_value());
        }
        if (member == "size") {
            return result(get(value, target.size));
        }
        if (member == "color") {
            return result(get(value, target.color));
        }
        if (member == "align") {
            return result(getEnum(value, target.align, kAlignNames));
        }
        if (member == "wrapWidth") {
            return result(get(value, target.wrapWidth));
        }
        if (member == "lineSpacing") {
            return result(get(value, target.lineSpacing));
        }
        if (member == "pivot") {
            return result(get(value, target.pivot));
        }
        if (member == "layer") {
            return result(get(value, target.layer));
        }
        if (member == "sortDepth") {
            return result(get(value, target.sortDepth));
        }
        if (member == "emissive") {
            return result(get(value, target.emissive));
        }
        if (member == "visible") {
            return result(get(value, target.visible));
        }
        if (member == "markup") {
            return result(get(value, target.markup));
        }
        return SceneMember::Unknown;
    }
};

// ---- TextImages
// -----------------------------------------------------------------------------------------------------

// Its images as a list of {"name", "texture", "uv", "size", "bottom"}, each but the name only when it is not
// the default.
template <>
struct SceneCodec<TextImages> {
    static void write(JsonWriter& json, const TextImages& value, const TextImages& /*defaults*/,
                      const SceneWriteContext& context) {
        if (value.images.empty()) {
            return;
        }
        const TextImage defaults;
        json.key("images").beginArray(JsonWriter::Layout::Expanded);
        for (const TextImage& image : value.images) {
            json.beginObject(JsonWriter::Layout::Inline);
            json.key("name").string(image.name);
            putAsset(json, "texture", image.texture, context);
            if (!(image.uv == defaults.uv)) {
                json.key("uv").beginObject(JsonWriter::Layout::Inline);
                json.key("min");
                emit(json, image.uv.min);
                json.key("max");
                emit(json, image.uv.max);
                json.endObject();
            }
            put(json, "size", image.size, defaults.size);
            put(json, "bottom", image.bottom, defaults.bottom);
            json.endObject();
        }
        json.endArray();
    }

    static bool readImage(const JsonValue& value, TextImage& image, const SceneReadContext& context) {
        const std::optional<std::string_view> name = value["name"].asString();
        if (!name) {
            return false;
        }
        image.name.assign(*name);
        const JsonValue uv = value["uv"];
        const JsonValue texture = value["texture"];
        return (!texture.exists() || getAsset(texture, image.texture, context) == SceneMember::Read) &&
               (!uv.exists() || (get(uv["min"], image.uv.min) && get(uv["max"], image.uv.max))) &&
               getOptional(value["size"], image.size) && getOptional(value["bottom"], image.bottom);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, TextImages& target,
                            const SceneReadContext& context) {
        if (member != "images") {
            return SceneMember::Unknown;
        }
        if (!value.isArray()) {
            return SceneMember::Bad;
        }
        bool ok = true;
        target.images.clear();
        value.forEach([&](const JsonValue& entry) {
            TextImage image;
            ok = readImage(entry, image, context) && ok;
            if (!image.name.empty()) {
                target.images.push_back(std::move(image));
            }
        });
        return result(ok);
    }
};

// ---- Tilemap
// -----------------------------------------------------------------------------------------------------

// A tilemap is its tile size, its grid, its art's size and offset, and its layers; a layer is its name and
// its chunks of 32 x 32 tiles, written only for the chunks that have a tile: `{"at": [chunkX, chunkY],
// "rows":
// [[...32 ids...], ...]}`, the bottom row first, so a changed tile is one changed line. The grid's members
// are written flat ("orientation", "staggerAxis", "staggerIndex", "hexSideLength"), each only when it is not
// the default.
template <>
struct SceneCodec<Tilemap> {
    static void write(JsonWriter& json, const Tilemap& value, const Tilemap& defaults,
                      const SceneWriteContext& /*context*/) {
        put(json, "tileSize", value.tileSize, defaults.tileSize);
        putEnum(json, "orientation", value.grid.orientation, defaults.grid.orientation, kOrientationNames);
        putEnum(json, "staggerAxis", value.grid.staggerAxis, defaults.grid.staggerAxis, kStaggerAxisNames);
        putEnum(json, "staggerIndex", value.grid.staggerIndex, defaults.grid.staggerIndex,
                kStaggerIndexNames);
        put(json, "hexSideLength", value.grid.hexSideLength, defaults.grid.hexSideLength);
        put(json, "artSize", value.artSize, defaults.artSize);
        put(json, "artOffset", value.artOffset, defaults.artOffset);
        if (value.layers.empty()) {
            return;
        }
        json.key("layers").beginArray(JsonWriter::Layout::Expanded);
        for (const TilemapLayer& layer : value.layers) {
            json.beginObject();
            json.key("name").string(layer.name());
            std::vector<std::pair<IVec2, const TilemapChunk*>> chunks;
            layer.forEachChunk([&](IVec2 coord, const TilemapChunk& chunk) {
                if (chunk.tileCount > 0) {
                    chunks.emplace_back(coord, &chunk);
                }
            });
            std::ranges::sort(chunks, [](const auto& a, const auto& b) {
                return a.first.y != b.first.y ? a.first.y < b.first.y : a.first.x < b.first.x;
            });
            if (!chunks.empty()) {
                json.key("chunks").beginArray(JsonWriter::Layout::Expanded);
                for (const auto& [coord, chunk] : chunks) {
                    json.beginObject();
                    json.key("at").beginArray().integer(coord.x).integer(coord.y).endArray();
                    json.key("rows").beginArray(JsonWriter::Layout::Expanded);
                    for (i32 y = 0; y < kTilemapChunkSize; ++y) {
                        json.beginArray();
                        for (i32 x = 0; x < kTilemapChunkSize; ++x) {
                            json.integer(chunk->tiles[(static_cast<usize>(y) * kTilemapChunkSize) +
                                                      static_cast<usize>(x)]);
                        }
                        json.endArray();
                    }
                    json.endArray();
                    json.endObject();
                }
                json.endArray();
            }
            json.endObject();
        }
        json.endArray();
    }

    // The tiles of one chunk into `layer`; false if its shape is not 32 rows of 32 ids.
    static bool readChunk(const JsonValue& chunk, TilemapLayer& layer) {
        const JsonValue rows = chunk["rows"];
        const JsonValue place = chunk["at"];
        if (!place.isArray() || place.size() != 2 || !rows.isArray() || rows.size() != kTilemapChunkSize) {
            return false;
        }
        std::array<i64, 2> origin{};
        usize index = 0;
        bool ok = true;
        place.forEach([&](const JsonValue& number) {
            const std::optional<i64> value = number.asInt();
            ok = ok && value.has_value();
            origin[index++] = value.value_or(0);
        });
        if (!ok) {
            return false;
        }
        i32 y = 0;
        rows.forEach([&](const JsonValue& row) {
            if (!ok) {
                return;
            }
            if (!row.isArray() || row.size() != kTilemapChunkSize) {
                ok = false;
                return;
            }
            i32 x = 0;
            row.forEach([&](const JsonValue& cell) {
                const std::optional<i64> id = cell.asInt();
                if (!id || *id < 0 || *id > std::numeric_limits<TileId>::max()) {
                    ok = false;
                    return;
                }
                if (*id != kNoTile) {
                    layer.setTile({static_cast<i32>(origin[0]) * kTilemapChunkSize + x,
                                   static_cast<i32>(origin[1]) * kTilemapChunkSize + y},
                                  static_cast<TileId>(*id));
                }
                ++x;
            });
            ++y;
        });
        return ok;
    }

    static SceneMember read(std::string_view member, const JsonValue& value, Tilemap& target,
                            const SceneReadContext& /*context*/) {
        if (member == "tileSize") {
            return result(get(value, target.tileSize));
        }
        if (member == "orientation") {
            return result(getEnum(value, target.grid.orientation, kOrientationNames));
        }
        if (member == "staggerAxis") {
            return result(getEnum(value, target.grid.staggerAxis, kStaggerAxisNames));
        }
        if (member == "staggerIndex") {
            return result(getEnum(value, target.grid.staggerIndex, kStaggerIndexNames));
        }
        if (member == "hexSideLength") {
            return result(get(value, target.grid.hexSideLength));
        }
        if (member == "artSize") {
            return result(get(value, target.artSize));
        }
        if (member == "artOffset") {
            return result(get(value, target.artOffset));
        }
        if (member != "layers") {
            return SceneMember::Unknown;
        }
        if (!value.isArray()) {
            return SceneMember::Bad;
        }
        bool ok = true;
        value.forEach([&](const JsonValue& entry) {
            const std::optional<std::string_view> name = entry["name"].asString();
            if (!name) {
                ok = false;
                return;
            }
            TilemapLayer& layer = target.addLayer(std::string(*name));
            entry["chunks"].forEach([&](const JsonValue& chunk) { ok = readChunk(chunk, layer) && ok; });
        });
        return result(ok);
    }
};

// ---- SpriteAnimation
// ------------------------------------------------------------------------------------------

// What a designer sets of an animation: the clip or the sheet and its frames, the speed and the mode. Where
// the animation is (time, frame, finished) is not saved: a loaded scene plays it from the start.
template <>
struct SceneCodec<SpriteAnimation> {
    static constexpr auto kFps = Plain<SpriteAnimation, f32>{"fps", &SpriteAnimation::fps};
    static constexpr auto kPlaying = Plain<SpriteAnimation, bool>{"playing", &SpriteAnimation::playing};
    static constexpr auto kSpeed = Plain<SpriteAnimation, f32>{"speed", &SpriteAnimation::speed};
    static constexpr auto kSetSize = Plain<SpriteAnimation, bool>{"setSize", &SpriteAnimation::setSize};

    static void write(JsonWriter& json, const SpriteAnimation& value, const SpriteAnimation& defaults,
                      const SceneWriteContext& context) {
        putAsset(json, "clip", value.clip, context);
        putAsset(json, "sheet", value.sheet, context);
        if (!value.frames.empty()) {
            json.key("frames").beginArray(JsonWriter::Layout::Inline);
            for (const u32 frame : value.frames) {
                json.integer(static_cast<i64>(frame));
            }
            json.endArray();
        }
        putEnum(json, "mode", value.mode, defaults.mode, kAnimationModeNames);
        putPlain(json, value, defaults, kFps, kPlaying, kSpeed, kSetSize);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, SpriteAnimation& target,
                            const SceneReadContext& context) {
        if (member == "clip") {
            return getAsset(value, target.clip, context);
        }
        if (member == "sheet") {
            return getAsset(value, target.sheet, context);
        }
        if (member == "frames") {
            if (!value.isArray()) {
                return SceneMember::Bad;
            }
            std::vector<u32> frames;
            bool ok = true;
            value.forEach([&](const JsonValue& entry) {
                u32 frame = 0;
                ok = get(entry, frame) && ok;
                frames.push_back(frame);
            });
            target.frames = ok ? std::move(frames) : std::move(target.frames);
            return result(ok);
        }
        if (member == "mode") {
            return result(getEnum(value, target.mode, kAnimationModeNames));
        }
        return getPlain(member, value, target, kFps, kPlaying, kSpeed, kSetSize);
    }
};

// ---- ParticleEmitter
// ---------------------------------------------------------------------------------------------

// The settings of an emitter, its simulation ("Cpu" or "Gpu", Cpu when missing), its texture by path, its
// curves over life as lists of keys, its collision as {"tilemap": id, "layer": name, "colliders": mask,
// "bounce": b, "friction": f, "lifeLost": l} (the tilemap and layer only when the tilemap is in the file),
// and its sub-emitters as {"emitter": id, "trigger": name, "count": n} (one whose emitter is not in the file
// is left out). The particles that are alive, the burst waiting and the random state are not saved: a loaded
// scene starts the emitter again (seed keeps its look).
template <>
struct SceneCodec<ParticleEmitter> {
    using E = ParticleEmitter;
    static constexpr auto kRate = Plain<E, f32>{"rate", &E::rate};
    static constexpr auto kEmitting = Plain<E, bool>{"emitting", &E::emitting};
    static constexpr auto kMax = Plain<E, u32>{"maxParticles", &E::maxParticles};
    static constexpr auto kLifetime = Plain<E, f32>{"lifetime", &E::lifetime};
    static constexpr auto kLifetimeJitter = Plain<E, f32>{"lifetimeJitter", &E::lifetimeJitter};
    static constexpr auto kSpeed = Plain<E, f32>{"speed", &E::speed};
    static constexpr auto kSpeedJitter = Plain<E, f32>{"speedJitter", &E::speedJitter};
    static constexpr auto kDirection = Plain<E, f32>{"direction", &E::direction};
    static constexpr auto kSpread = Plain<E, f32>{"spread", &E::spread};
    static constexpr auto kSpawnArea = Plain<E, Vec2>{"spawnArea", &E::spawnArea};
    static constexpr auto kGravity = Plain<E, Vec2>{"gravity", &E::gravity};
    static constexpr auto kDrag = Plain<E, f32>{"drag", &E::drag};
    static constexpr auto kStartSize = Plain<E, f32>{"startSize", &E::startSize};
    static constexpr auto kEndSize = Plain<E, f32>{"endSize", &E::endSize};
    static constexpr auto kStartColor = Plain<E, Color>{"startColor", &E::startColor};
    static constexpr auto kEndColor = Plain<E, Color>{"endColor", &E::endColor};
    static constexpr auto kEmissive = Plain<E, bool>{"emissive", &E::emissive};
    static constexpr auto kLayer = Plain<E, i16>{"layer", &E::layer};
    static constexpr auto kSortDepth = Plain<E, f32>{"sortDepth", &E::sortDepth};
    static constexpr auto kLocalSpace = Plain<E, bool>{"localSpace", &E::localSpace};
    static constexpr auto kSeed = Plain<E, u32>{"seed", &E::seed};
    static constexpr auto kStartAngle = Plain<E, f32>{"startAngle", &E::startAngle};
    static constexpr auto kStartAngleJitter = Plain<E, f32>{"startAngleJitter", &E::startAngleJitter};
    static constexpr auto kAngularVelocity = Plain<E, f32>{"angularVelocity", &E::angularVelocity};
    static constexpr auto kAngularVelocityJitter =
        Plain<E, f32>{"angularVelocityJitter", &E::angularVelocityJitter};
    static constexpr auto kSwayAmplitude = Plain<E, f32>{"swayAmplitude", &E::swayAmplitude};
    static constexpr auto kSwayFrequency = Plain<E, f32>{"swayFrequency", &E::swayFrequency};
    static constexpr auto kWindInfluence = Plain<E, f32>{"windInfluence", &E::windInfluence};
    static constexpr auto kAttractorInfluence = Plain<E, f32>{"attractorInfluence", &E::attractorInfluence};
    static constexpr auto kSnap = Plain<E, bool>{"snapToPixels", &E::snapToPixels};

    static void write(JsonWriter& json, const E& value, const E& defaults, const SceneWriteContext& context) {
        putAsset(json, "texture", value.texture, context);
        putEnum(json, "blend", value.blend, defaults.blend, kBlendNames);
        putEnum(json, "simulation", value.simulation, defaults.simulation, kParticleSimulationNames);
        putPlain(json, value, defaults, kRate, kEmitting, kMax, kLifetime, kLifetimeJitter, kSpeed,
                 kSpeedJitter, kDirection, kSpread, kSpawnArea, kGravity, kDrag, kStartSize, kEndSize,
                 kStartColor, kEndColor, kEmissive, kLayer, kSortDepth, kLocalSpace, kSeed, kStartAngle,
                 kStartAngleJitter, kAngularVelocity, kAngularVelocityJitter, kSwayAmplitude, kSwayFrequency,
                 kWindInfluence, kAttractorInfluence, kSnap);
        putCurve(json, "sizeOverLife", value.sizeOverLife);
        putCurve(json, "colorOverLife", value.colorOverLife);
        putCurve(json, "speedOverLife", value.speedOverLife);
        putCollision(json, value.collision, context);
        putSubEmitters(json, value.subEmitters, context);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, E& target,
                            const SceneReadContext& context) {
        if (member == "texture") {
            return getAsset(value, target.texture, context);
        }
        if (member == "blend") {
            return result(getEnum(value, target.blend, kBlendNames));
        }
        if (member == "simulation") {
            return result(getEnum(value, target.simulation, kParticleSimulationNames));
        }
        if (member == "sizeOverLife") {
            return result(getCurve(value, target.sizeOverLife));
        }
        if (member == "colorOverLife") {
            return result(getCurve(value, target.colorOverLife));
        }
        if (member == "speedOverLife") {
            return result(getCurve(value, target.speedOverLife));
        }
        if (member == "collision") {
            return result(getCollision(value, target.collision, context));
        }
        if (member == "subEmitters") {
            return result(getSubEmitters(value, target.subEmitters, context));
        }
        return getPlain(member, value, target, kRate, kEmitting, kMax, kLifetime, kLifetimeJitter, kSpeed,
                        kSpeedJitter, kDirection, kSpread, kSpawnArea, kGravity, kDrag, kStartSize, kEndSize,
                        kStartColor, kEndColor, kEmissive, kLayer, kSortDepth, kLocalSpace, kSeed,
                        kStartAngle, kStartAngleJitter, kAngularVelocity, kAngularVelocityJitter,
                        kSwayAmplitude, kSwayFrequency, kWindInfluence, kAttractorInfluence, kSnap);
    }

    static void putCollision(JsonWriter& json, const ParticleCollision& collision,
                             const SceneWriteContext& context) {
        const u64 tilemap = context.idOf(collision.tilemap);
        if (tilemap == 0 && collision.colliders == 0) {
            return; // nothing stops the particles (a tilemap outside the file stops none once loaded)
        }
        json.key("collision").beginObject(JsonWriter::Layout::Inline);
        if (tilemap != 0) {
            json.key("tilemap").string(detail::idToText(tilemap));
            json.key("layer").string(collision.layer);
        }
        const ParticleCollision defaults;
        put(json, "colliders", collision.colliders, defaults.colliders);
        put(json, "bounce", collision.bounce, defaults.bounce);
        put(json, "friction", collision.friction, defaults.friction);
        put(json, "lifeLost", collision.lifeLost, defaults.lifeLost);
        json.endObject();
    }

    // Reads what putCollision() writes; `out` is left as it was when it is not valid.
    static bool getCollision(const JsonValue& value, ParticleCollision& out,
                             const SceneReadContext& context) {
        if (!value.isObject()) {
            return false;
        }
        ParticleCollision collision;
        bool ok = true;
        if (value["tilemap"].exists()) {
            const std::optional<std::string_view> text = value["tilemap"].asString();
            const std::optional<u64> id = text ? detail::idFromText(*text) : std::nullopt;
            collision.tilemap = id ? context.entityOf(*id) : ecs::Entity{};
            const std::optional<std::string_view> layer = value["layer"].asString();
            ok = !collision.tilemap.isNull() && layer.has_value();
            collision.layer = layer.value_or(std::string_view{});
        }
        ok = ok && getOptional(value["colliders"], collision.colliders) &&
             getOptional(value["bounce"], collision.bounce) &&
             getOptional(value["friction"], collision.friction) &&
             getOptional(value["lifeLost"], collision.lifeLost);
        if (ok) {
            out = std::move(collision);
        }
        return ok;
    }

    static void putSubEmitters(JsonWriter& json, const std::vector<SubEmitter>& subs,
                               const SceneWriteContext& context) {
        const auto saved = [&](const SubEmitter& sub) { return context.idOf(sub.emitter) != 0; };
        if (std::ranges::none_of(subs, saved)) {
            return;
        }
        json.key("subEmitters").beginArray(JsonWriter::Layout::Expanded);
        for (const SubEmitter& sub : subs) {
            if (!saved(sub)) {
                continue;
            }
            json.beginObject(JsonWriter::Layout::Inline)
                .key("emitter")
                .string(detail::idToText(context.idOf(sub.emitter)));
            json.key("trigger").string(kSubEmitterTriggerNames[static_cast<usize>(sub.trigger)]);
            json.key("count");
            emit(json, sub.count);
            json.endObject();
        }
        json.endArray();
    }

    // Reads what putSubEmitters() writes; `out` is left as it was when the list is not valid.
    static bool getSubEmitters(const JsonValue& value, std::vector<SubEmitter>& out,
                               const SceneReadContext& context) {
        if (!value.isArray()) {
            return false;
        }
        std::vector<SubEmitter> subs;
        subs.reserve(value.size());
        bool ok = true;
        value.forEach([&](const JsonValue& entry) {
            SubEmitter sub;
            const std::optional<std::string_view> text = entry["emitter"].asString();
            const std::optional<u64> id = text ? detail::idFromText(*text) : std::nullopt;
            sub.emitter = id ? context.entityOf(*id) : ecs::Entity{};
            ok = ok && !sub.emitter.isNull() &&
                 getEnum(entry["trigger"], sub.trigger, kSubEmitterTriggerNames) &&
                 get(entry["count"], sub.count);
            subs.push_back(sub);
        });
        if (ok) {
            out = std::move(subs);
        }
        return ok;
    }
};

// ---- SpriteDeform ---------------------------------------------------------------------------------------

// The grid and its corners' offsets, as a polygon's points are saved.
template <>
struct SceneCodec<SpriteDeform> {
    using E = SpriteDeform;
    static constexpr auto kColumns = Plain<E, u32>{"columns", &E::columns};
    static constexpr auto kRows = Plain<E, u32>{"rows", &E::rows};

    static void write(JsonWriter& json, const E& value, const E& defaults,
                      const SceneWriteContext& /*context*/) {
        putPlain(json, value, defaults, kColumns, kRows);
        putPoints(json, "offsets", value.offsets);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, E& target,
                            const SceneReadContext& /*context*/) {
        if (member == "offsets") {
            return result(getPoints(value, target.offsets));
        }
        return getPlain(member, value, target, kColumns, kRows);
    }
};

// ---- LineRenderer, PolygonRenderer, TrailRenderer
// -------------------------------------------------------------------

// The points of a line or a polygon as an array of [x, y]; what a polygon's or a trail's systems keep
// (triangles, the trail's points) is made again after loading and is not saved.
template <>
struct SceneCodec<LineRenderer> {
    using E = LineRenderer;
    static constexpr auto kWidth = Plain<E, f32>{"width", &E::width};
    static constexpr auto kEndWidth = Plain<E, f32>{"endWidth", &E::endWidth};
    static constexpr auto kColor = Plain<E, Color>{"color", &E::color};
    static constexpr auto kEndColor = Plain<E, Color>{"endColor", &E::endColor};
    static constexpr auto kClosed = Plain<E, bool>{"closed", &E::closed};
    static constexpr auto kMiterLimit = Plain<E, f32>{"miterLimit", &E::miterLimit};
    static constexpr auto kDash = Plain<E, f32>{"dash", &E::dash};
    static constexpr auto kGap = Plain<E, f32>{"gap", &E::gap};
    static constexpr auto kDashOffset = Plain<E, f32>{"dashOffset", &E::dashOffset};
    static constexpr auto kLayer = Plain<E, i16>{"layer", &E::layer};
    static constexpr auto kSortDepth = Plain<E, f32>{"sortDepth", &E::sortDepth};
    static constexpr auto kVisible = Plain<E, bool>{"visible", &E::visible};

    static void write(JsonWriter& json, const E& value, const E& defaults, const SceneWriteContext& context) {
        putPoints(json, "points", value.points);
        putAsset(json, "texture", value.texture, context);
        putEnum(json, "join", value.join, defaults.join, kLineJoinNames);
        putEnum(json, "cap", value.cap, defaults.cap, kLineCapNames);
        putEnum(json, "textureMode", value.textureMode, defaults.textureMode, kLineTextureNames);
        putEnum(json, "blend", value.blend, defaults.blend, kBlendNames);
        putPlain(json, value, defaults, kWidth, kEndWidth, kColor, kEndColor, kClosed, kMiterLimit, kDash,
                 kGap, kDashOffset, kLayer, kSortDepth, kVisible);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, E& target,
                            const SceneReadContext& context) {
        if (member == "points") {
            return result(getPoints(value, target.points));
        }
        if (member == "texture") {
            return getAsset(value, target.texture, context);
        }
        if (member == "join") {
            return result(getEnum(value, target.join, kLineJoinNames));
        }
        if (member == "cap") {
            return result(getEnum(value, target.cap, kLineCapNames));
        }
        if (member == "textureMode") {
            return result(getEnum(value, target.textureMode, kLineTextureNames));
        }
        if (member == "blend") {
            return result(getEnum(value, target.blend, kBlendNames));
        }
        return getPlain(member, value, target, kWidth, kEndWidth, kColor, kEndColor, kClosed, kMiterLimit,
                        kDash, kGap, kDashOffset, kLayer, kSortDepth, kVisible);
    }
};

template <>
struct SceneCodec<PolygonRenderer> {
    using E = PolygonRenderer;
    static constexpr auto kColor = Plain<E, Color>{"color", &E::color};
    static constexpr auto kLayer = Plain<E, i16>{"layer", &E::layer};
    static constexpr auto kSortDepth = Plain<E, f32>{"sortDepth", &E::sortDepth};
    static constexpr auto kVisible = Plain<E, bool>{"visible", &E::visible};
    static constexpr auto kOutlineWidth = Plain<E, f32>{"outlineWidth", &E::outlineWidth};
    static constexpr auto kOutlineColor = Plain<E, Color>{"outlineColor", &E::outlineColor};

    static void write(JsonWriter& json, const E& value, const E& defaults, const SceneWriteContext& context) {
        putPoints(json, "points", value.points);
        putAsset(json, "texture", value.texture, context);
        putAsset(json, "outlineTexture", value.outlineTexture, context);
        putEnum(json, "blend", value.blend, defaults.blend, kBlendNames);
        putEnum(json, "outlineJoin", value.outlineJoin, defaults.outlineJoin, kLineJoinNames);
        putPlain(json, value, defaults, kColor, kLayer, kSortDepth, kVisible, kOutlineWidth, kOutlineColor);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, E& target,
                            const SceneReadContext& context) {
        if (member == "points") {
            return result(getPoints(value, target.points));
        }
        if (member == "texture") {
            return getAsset(value, target.texture, context);
        }
        if (member == "outlineTexture") {
            return getAsset(value, target.outlineTexture, context);
        }
        if (member == "blend") {
            return result(getEnum(value, target.blend, kBlendNames));
        }
        if (member == "outlineJoin") {
            return result(getEnum(value, target.outlineJoin, kLineJoinNames));
        }
        return getPlain(member, value, target, kColor, kLayer, kSortDepth, kVisible, kOutlineWidth,
                        kOutlineColor);
    }
};

// An occluder's outline, saved as a polygon's points are.
template <>
struct SceneCodec<LightOccluder2D> {
    using E = LightOccluder2D;
    static constexpr auto kClosed = Plain<E, bool>{"closed", &E::closed};
    static constexpr auto kVisible = Plain<E, bool>{"visible", &E::visible};

    static void write(JsonWriter& json, const E& value, const E& defaults,
                      const SceneWriteContext& /*context*/) {
        putPoints(json, "points", value.points);
        putPlain(json, value, defaults, kClosed, kVisible);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, E& target,
                            const SceneReadContext& /*context*/) {
        if (member == "points") {
            return result(getPoints(value, target.points));
        }
        return getPlain(member, value, target, kClosed, kVisible);
    }
};

template <>
struct SceneCodec<TrailRenderer> {
    using E = TrailRenderer;
    static constexpr auto kLifetime = Plain<E, f32>{"lifetime", &E::lifetime};
    static constexpr auto kMinDistance = Plain<E, f32>{"minDistance", &E::minDistance};
    static constexpr auto kMaxPoints = Plain<E, u32>{"maxPoints", &E::maxPoints};
    static constexpr auto kWidth = Plain<E, f32>{"width", &E::width};
    static constexpr auto kEndWidth = Plain<E, f32>{"endWidth", &E::endWidth};
    static constexpr auto kColor = Plain<E, Color>{"color", &E::color};
    static constexpr auto kEndColor = Plain<E, Color>{"endColor", &E::endColor};
    static constexpr auto kEmitting = Plain<E, bool>{"emitting", &E::emitting};
    static constexpr auto kLayer = Plain<E, i16>{"layer", &E::layer};
    static constexpr auto kSortDepth = Plain<E, f32>{"sortDepth", &E::sortDepth};
    static constexpr auto kVisible = Plain<E, bool>{"visible", &E::visible};

    static void write(JsonWriter& json, const E& value, const E& defaults, const SceneWriteContext& context) {
        putAsset(json, "texture", value.texture, context);
        putEnum(json, "join", value.join, defaults.join, kLineJoinNames);
        putEnum(json, "blend", value.blend, defaults.blend, kBlendNames);
        putPlain(json, value, defaults, kLifetime, kMinDistance, kMaxPoints, kWidth, kEndWidth, kColor,
                 kEndColor, kEmitting, kLayer, kSortDepth, kVisible);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, E& target,
                            const SceneReadContext& context) {
        if (member == "texture") {
            return getAsset(value, target.texture, context);
        }
        if (member == "join") {
            return result(getEnum(value, target.join, kLineJoinNames));
        }
        if (member == "blend") {
            return result(getEnum(value, target.blend, kBlendNames));
        }
        return getPlain(member, value, target, kLifetime, kMinDistance, kMaxPoints, kWidth, kEndWidth, kColor,
                        kEndColor, kEmitting, kLayer, kSortDepth, kVisible);
    }
};

// ---- LocalizedText
// ---------------------------------------------------------------------------------------------

// The key, the count and the arguments: what the Text shows once the language tables are read. Whether it
// is shown, and as of which revision, is the system's and is not saved, so a loaded text is shown again.
template <>
struct SceneCodec<LocalizedText> {
    static void write(JsonWriter& json, const LocalizedText& value, const LocalizedText& /*defaults*/,
                      const SceneWriteContext& /*context*/) {
        if (!value.key.empty()) {
            json.key("key").string(value.key);
        }
        if (value.count) {
            json.key("count").integer(*value.count);
        }
        putVariables(json, "arguments", value.arguments);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, LocalizedText& target,
                            const SceneReadContext& /*context*/) {
        if (member == "key") {
            const std::optional<std::string_view> key = value.asString();
            if (!key) {
                return SceneMember::Bad;
            }
            target.key = std::string(*key);
            return SceneMember::Read;
        }
        if (member == "count") {
            std::optional<i64> count = value.asInt();
            if (!count) {
                return SceneMember::Bad;
            }
            target.count = count;
            return SceneMember::Read;
        }
        if (member == "arguments") {
            return result(getVariables(value, target.arguments));
        }
        return SceneMember::Unknown;
    }
};

void registerRenderSceneComponents(SceneSchema& schema) {
    schema.add<renderer::Camera>();
    schema.add<SpriteRenderer>();
    schema.add<TilemapRenderer>();
    schema.add<YSort>();
    schema.add<RenderLayers>();
    schema.add<Tilemap>();
    schema.add<Text>();
    schema.add<TextImages>();
    schema.add<TypedText>();
    schema.add<LocalizedText>();
    schema.add<SpriteAnimation>();
    schema.add<ParticleEmitter>();
    schema.add<ParticleAttractor>();
    schema.add<LineRenderer>();
    schema.add<SpriteDeform>();
    schema.add<PolygonRenderer>();
    schema.add<LightOccluder2D>();
    schema.add<TrailRenderer>();
    schema.add<UiButton>();
    schema.add<UiTextStates>();
    schema.add<UiSlider>();
    schema.add<UiProgressBar>();
    schema.add<UiNineSlice>();
    schema.add<UiStyle>();
    schema.add<UiToggle>();
    schema.add<UiToggleGroup>();
    schema.add<UiTextInput>();
    schema.add<UiTabIndex>();
    schema.add<UiTabPanel>();
    schema.add<UiDropdown>();
    schema.add<UiDropdownList>();
    schema.add<UiDropdownOption>();
    schema.add<UiMenu>();
    schema.add<UiMenuList>();
    schema.add<UiMenuItem>();
    schema.add<UiContextMenu>();
    schema.add<UiTooltip>();
    schema.add<UiScrollBar>();
    schema.add<UiNumberField>();
    schema.add<UiSplitter>();
    schema.add<UiTextFit>();
    schema.add<UiLinks>();
    schema.add<UiModal>();
    schema.add<UiDraggable>();
    schema.add<UiDropTarget>();
}

} // namespace teserra::scene
