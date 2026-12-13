// The scene file codecs of the components that need more than a field table (#662): the camera's projection,
// the assets of sprites, tilemaps and texts, and the tiles of a tilemap. Only in a build with the renderer.

#include <teserra/core/log.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/renderer/text_layout.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/tilemap.hpp>

#include "scene_file_detail.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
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

// ---- one member of a component, written when it is not the default and read back
// ----------------------------

SceneMember result(bool ok) {
    return ok ? SceneMember::Read : SceneMember::Bad;
}

bool same(bool a, bool b) {
    return a == b;
}
bool same(i32 a, i32 b) {
    return a == b;
}
bool same(i16 a, i16 b) {
    return a == b;
}
bool same(f32 a, f32 b) {
    return std::bit_cast<u32>(a) == std::bit_cast<u32>(b);
}
bool same(const Vec2& a, const Vec2& b) {
    return same(a.x, b.x) && same(a.y, b.y);
}
bool same(const Color& a, const Color& b) {
    return same(a.r, b.r) && same(a.g, b.g) && same(a.b, b.b) && same(a.a, b.a);
}
bool same(const Rect& a, const Rect& b) {
    return same(a.position, b.position) && same(a.size, b.size);
}

void emit(JsonWriter& json, bool value) {
    json.boolean(value);
}
void emit(JsonWriter& json, i32 value) {
    json.integer(value);
}
void emit(JsonWriter& json, i16 value) {
    json.integer(value);
}
void emit(JsonWriter& json, f32 value) {
    writeF32(json, value);
}
void emit(JsonWriter& json, const Vec2& value) {
    writeNumbers(json, std::array{value.x, value.y});
}
void emit(JsonWriter& json, const Color& value) {
    writeNumbers(json, std::array{value.r, value.g, value.b, value.a});
}
void emit(JsonWriter& json, const Rect& value) {
    writeNumbers(json, std::array{value.position.x, value.position.y, value.size.x, value.size.y});
}

// Writes `name` and `value` unless it is what `defaults` has.
template <typename T>
void put(JsonWriter& json, std::string_view name, const T& value, const T& defaults) {
    if (!same(value, defaults)) {
        json.key(name);
        emit(json, value);
    }
}

bool get(const JsonValue& value, bool& out) {
    const std::optional<bool> flag = value.asBool();
    out = flag.value_or(out);
    return flag.has_value();
}
bool get(const JsonValue& value, i32& out) {
    const std::optional<i64> number = value.asInt();
    const bool ok =
        number && *number >= std::numeric_limits<i32>::min() && *number <= std::numeric_limits<i32>::max();
    out = ok ? static_cast<i32>(*number) : out;
    return ok;
}
bool get(const JsonValue& value, i16& out) {
    const std::optional<i64> number = value.asInt();
    const bool ok =
        number && *number >= std::numeric_limits<i16>::min() && *number <= std::numeric_limits<i16>::max();
    out = ok ? static_cast<i16>(*number) : out;
    return ok;
}
bool get(const JsonValue& value, f32& out) {
    const std::optional<f64> number = value.asNumber();
    const bool ok = number && std::isfinite(*number);
    out = ok ? static_cast<f32>(*number) : out;
    return ok;
}
bool get(const JsonValue& value, Vec2& out) {
    std::array<f32, 2> numbers{};
    const bool ok = readNumbers(value, 2, numbers.data());
    out = ok ? Vec2{numbers[0], numbers[1]} : out;
    return ok;
}
bool get(const JsonValue& value, Color& out) {
    std::array<f32, 4> numbers{};
    const bool ok = readNumbers(value, 4, numbers.data());
    out = ok ? Color{.r = numbers[0], .g = numbers[1], .b = numbers[2], .a = numbers[3]} : out;
    return ok;
}
bool get(const JsonValue& value, Rect& out) {
    std::array<f32, 4> numbers{};
    const bool ok = readNumbers(value, 4, numbers.data());
    out = ok ? Rect{.position = {numbers[0], numbers[1]}, .size = {numbers[2], numbers[3]}} : out;
    return ok;
}

// An enum by the name of its value.
template <typename E, usize N>
void putEnum(JsonWriter& json, std::string_view name, E value, E defaults,
             const std::array<std::string_view, N>& names) {
    if (value != defaults && static_cast<usize>(value) < N) {
        json.key(name).string(names[static_cast<usize>(value)]);
    }
}

template <typename E, usize N>
bool getEnum(const JsonValue& value, E& out, const std::array<std::string_view, N>& names) {
    const std::optional<std::string_view> text = value.asString();
    if (!text) {
        return false;
    }
    const auto found = std::ranges::find(names, *text);
    if (found == names.end()) {
        return false;
    }
    out = static_cast<E>(found - names.begin());
    return true;
}

constexpr std::array<std::string_view, 3> kBlendNames{"Alpha", "Premultiplied", "Additive"};
constexpr std::array<std::string_view, 3> kAlignNames{"Left", "Center", "Right"};

// ---- assets, by their virtual paths
// -------------------------------------------------------------------------

template <typename T>
void putAsset(JsonWriter& json, std::string_view name, const assets::Asset<T>& asset,
              const SceneWriteContext& context) {
    if (asset.isNull()) {
        return;
    }
    const std::string path = context.pathOf(asset);
    if (path.empty()) {
        TESERRA_LOG_WARN(LogCategory::Scene,
                         "The asset of '{}' has no path the scene can write: it is left out", name);
        return;
    }
    json.key(name).string(path);
}

template <typename T>
SceneMember getAsset(const JsonValue& value, assets::Asset<T>& out, const SceneReadContext& context) {
    const std::optional<std::string_view> path = value.asString();
    if (!path || path->empty()) {
        return SceneMember::Bad;
    }
    if (!context.hasAssets()) {
        TESERRA_LOG_WARN(LogCategory::Scene, "'{}' is an asset and readScene() was given no asset registry",
                         *path);
        return SceneMember::Bad;
    }
    out = context.load<T>(*path);
    return SceneMember::Read;
}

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
    }

    static SceneMember readProjection(const JsonValue& value, renderer::Camera& target) {
        const std::optional<std::string_view> type = value["type"].asString();
        if (type == "Orthographic") {
            renderer::Orthographic ortho;
            const bool ok = optional(value["height"], ortho.height) &&
                            optional(value["near"], ortho.nearPlane) &&
                            optional(value["far"], ortho.farPlane);
            target.projection = ortho;
            return result(ok);
        }
        if (type == "Perspective") {
            renderer::Perspective persp;
            const bool ok = optional(value["fovY"], persp.fovYRadians) &&
                            optional(value["near"], persp.nearPlane) &&
                            optional(value["far"], persp.farPlane);
            target.projection = persp;
            return result(ok);
        }
        return SceneMember::Bad;
    }

    // A member that may be missing (it keeps its default), but is a number when it is there.
    static bool optional(const JsonValue& value, f32& out) { return !value.exists() || get(value, out); }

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
        if (member == "visible") {
            return result(get(value, target.visible));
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
        return SceneMember::Unknown;
    }
};

// ---- Tilemap
// -----------------------------------------------------------------------------------------------------

// A tilemap is its tile size and its layers; a layer is its name and its chunks of 32 x 32 tiles, written
// only for the chunks that have a tile: `{"at": [chunkX, chunkY], "rows": [[...32 ids...], ...]}`, the bottom
// row first, so a changed tile is one changed line.
template <>
struct SceneCodec<Tilemap> {
    static void write(JsonWriter& json, const Tilemap& value, const Tilemap& defaults,
                      const SceneWriteContext& /*context*/) {
        put(json, "tileSize", value.tileSize, defaults.tileSize);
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

void registerRenderSceneComponents(SceneSchema& schema) {
    schema.add<renderer::Camera>();
    schema.add<SpriteRenderer>();
    schema.add<TilemapRenderer>();
    schema.add<Tilemap>();
    schema.add<Text>();
}

} // namespace teserra::scene
