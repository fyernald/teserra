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
    static constexpr std::array kMembers{SceneMemberInfo{.name = "projection"}};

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
        return SceneMember::Unknown;
    }
};

// ---- SpriteRenderer
// ---------------------------------------------------------------------------------------------

template <>
struct SceneCodec<SpriteRenderer> {
    static constexpr std::array kMembers{SceneMemberInfo{.name = "texture", .files = "png"},
                                         SceneMemberInfo{.name = "normalMap", .files = "png"},
                                         SceneMemberInfo{.name = "material", .files = "tmatinst"},
                                         SceneMemberInfo{.name = "uv"}};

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
        return SceneMember::Unknown;
    }
};

// ---- TilemapRenderer
// ---------------------------------------------------------------------------------------------

template <>
struct SceneCodec<TilemapRenderer> {
    static constexpr std::array kMembers{SceneMemberInfo{.name = "tileset", .files = "ttileset"}};

    static void write(JsonWriter& json, const TilemapRenderer& value, const TilemapRenderer& /*defaults*/,
                      const SceneWriteContext& context) {
        putAsset(json, "tileset", value.tileset, context);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, TilemapRenderer& target,
                            const SceneReadContext& context) {
        if (member == "tileset") {
            return getAsset(value, target.tileset, context);
        }
        return SceneMember::Unknown;
    }
};

// ---- Text
// --------------------------------------------------------------------------------------------------------

template <>
struct SceneCodec<Text> {
    static constexpr std::array kMembers{SceneMemberInfo{.name = "font", .files = "tfont fnt"}};

    static void write(JsonWriter& json, const Text& value, const Text& /*defaults*/,
                      const SceneWriteContext& context) {
        putAsset(json, "font", value.font, context);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, Text& target,
                            const SceneReadContext& context) {
        if (member == "font") {
            return getAsset(value, target.font, context);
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
    static constexpr std::array kMembers{SceneMemberInfo{.name = "images"}};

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
    static constexpr std::array kMembers{
        SceneMemberInfo{.name = "tileSize"},      SceneMemberInfo{.name = "orientation"},
        SceneMemberInfo{.name = "staggerAxis"},   SceneMemberInfo{.name = "staggerIndex"},
        SceneMemberInfo{.name = "hexSideLength"}, SceneMemberInfo{.name = "artSize"},
        SceneMemberInfo{.name = "artOffset"},     SceneMemberInfo{.name = "layers"}};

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
    static constexpr std::array kMembers{
        SceneMemberInfo{.name = "clip", .files = "tanim"},
        SceneMemberInfo{.name = "sheet", .files = "tsheet tatlas aseprite ase"},
        SceneMemberInfo{.name = "frames"}};

    static void write(JsonWriter& json, const SpriteAnimation& value, const SpriteAnimation& /*defaults*/,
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
        return SceneMember::Unknown;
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
    static constexpr std::array kMembers{SceneMemberInfo{.name = "texture", .files = "png"},
                                         SceneMemberInfo{.name = "sizeOverLife"},
                                         SceneMemberInfo{.name = "colorOverLife"},
                                         SceneMemberInfo{.name = "speedOverLife"},
                                         SceneMemberInfo{.name = "collision"},
                                         SceneMemberInfo{.name = "subEmitters"}};

    static void write(JsonWriter& json, const E& value, const E& /*defaults*/,
                      const SceneWriteContext& context) {
        putAsset(json, "texture", value.texture, context);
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
        return SceneMember::Unknown;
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
    static constexpr std::array kMembers{SceneMemberInfo{.name = "offsets"}};

    static void write(JsonWriter& json, const E& value, const E& /*defaults*/,
                      const SceneWriteContext& /*context*/) {
        putPoints(json, "offsets", value.offsets);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, E& target,
                            const SceneReadContext& /*context*/) {
        if (member == "offsets") {
            return result(getPoints(value, target.offsets));
        }
        return SceneMember::Unknown;
    }
};

// ---- LineRenderer, PolygonRenderer, TrailRenderer
// -------------------------------------------------------------------

// The points of a line or a polygon as an array of [x, y]; what a polygon's or a trail's systems keep
// (triangles, the trail's points) is made again after loading and is not saved.
template <>
struct SceneCodec<LineRenderer> {
    using E = LineRenderer;
    static constexpr std::array kMembers{SceneMemberInfo{.name = "points"},
                                         SceneMemberInfo{.name = "texture", .files = "png"}};

    static void write(JsonWriter& json, const E& value, const E& /*defaults*/,
                      const SceneWriteContext& context) {
        putPoints(json, "points", value.points);
        putAsset(json, "texture", value.texture, context);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, E& target,
                            const SceneReadContext& context) {
        if (member == "points") {
            return result(getPoints(value, target.points));
        }
        if (member == "texture") {
            return getAsset(value, target.texture, context);
        }
        return SceneMember::Unknown;
    }
};

template <>
struct SceneCodec<PolygonRenderer> {
    using E = PolygonRenderer;
    static constexpr std::array kMembers{SceneMemberInfo{.name = "points"},
                                         SceneMemberInfo{.name = "texture", .files = "png"},
                                         SceneMemberInfo{.name = "outlineTexture", .files = "png"}};

    static void write(JsonWriter& json, const E& value, const E& /*defaults*/,
                      const SceneWriteContext& context) {
        putPoints(json, "points", value.points);
        putAsset(json, "texture", value.texture, context);
        putAsset(json, "outlineTexture", value.outlineTexture, context);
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
        return SceneMember::Unknown;
    }
};

// An occluder's outline, saved as a polygon's points are.
template <>
struct SceneCodec<LightOccluder2D> {
    using E = LightOccluder2D;
    static constexpr std::array kMembers{SceneMemberInfo{.name = "points"}};

    static void write(JsonWriter& json, const E& value, const E& /*defaults*/,
                      const SceneWriteContext& /*context*/) {
        putPoints(json, "points", value.points);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, E& target,
                            const SceneReadContext& /*context*/) {
        if (member == "points") {
            return result(getPoints(value, target.points));
        }
        return SceneMember::Unknown;
    }
};

template <>
struct SceneCodec<TrailRenderer> {
    using E = TrailRenderer;
    static constexpr std::array kMembers{SceneMemberInfo{.name = "texture", .files = "png"}};

    static void write(JsonWriter& json, const E& value, const E& /*defaults*/,
                      const SceneWriteContext& context) {
        putAsset(json, "texture", value.texture, context);
    }

    static SceneMember read(std::string_view member, const JsonValue& value, E& target,
                            const SceneReadContext& context) {
        if (member == "texture") {
            return getAsset(value, target.texture, context);
        }
        return SceneMember::Unknown;
    }
};

// ---- LocalizedText
// ---------------------------------------------------------------------------------------------

// The key, the count and the arguments: what the Text shows once the language tables are read. Whether it
// is shown, and as of which revision, is the system's and is not saved, so a loaded text is shown again.
template <>
struct SceneCodec<LocalizedText> {
    static constexpr std::array kMembers{SceneMemberInfo{.name = "key"}, SceneMemberInfo{.name = "count"},
                                         SceneMemberInfo{.name = "arguments"}};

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
    schema.add<UiToggleMark>();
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
