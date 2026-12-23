#include <teserra/assets/gltf.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/assets/mount_table.hpp>

#include "base64.hpp"
#include "json_read.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace teserra::assets {

namespace {

using detail::invalid;
using detail::readString;
using detail::unsupported;

static_assert(std::endian::native == std::endian::little, "glTF buffers are little-endian, read as they are");

// The binary container (.glb): a 12-byte header, then chunks of a length, a type and the data.
constexpr u32 kGlbMagic = 0x46546C67U; // "glTF"
constexpr u32 kGlbVersion = 2;
constexpr u32 kGlbJsonChunk = 0x4E4F534AU; // "JSON"
constexpr u32 kGlbBinChunk = 0x004E4942U;  // "BIN\0"
constexpr usize kGlbHeaderSize = 12;
constexpr usize kGlbChunkHeaderSize = 8;

// Accessor component types.
constexpr u32 kByte = 5120;
constexpr u32 kUnsignedByte = 5121;
constexpr u32 kShort = 5122;
constexpr u32 kUnsignedShort = 5123;
constexpr u32 kUnsignedInt = 5125;
constexpr u32 kFloat = 5126;

// The primitive mode of triangle lists, the default.
constexpr i64 kTriangles = 4;

// A vertex's joints are stored as u16.
constexpr usize kMaxJoints = 65536;

// An index into an array of the file that is missing.
constexpr u32 kNone = std::numeric_limits<u32>::max();

[[nodiscard]] u32 componentSize(u32 type) noexcept {
    switch (type) {
        case kByte:
        case kUnsignedByte:
            return 1;
        case kShort:
        case kUnsignedShort:
            return 2;
        case kUnsignedInt:
        case kFloat:
            return 4;
        default:
            return 0;
    }
}

[[nodiscard]] u32 componentCount(std::string_view type) noexcept {
    if (type == "SCALAR") {
        return 1;
    }
    if (type == "VEC2") {
        return 2;
    }
    if (type == "VEC3") {
        return 3;
    }
    if (type == "VEC4" || type == "MAT2") {
        return 4;
    }
    if (type == "MAT3") {
        return 9;
    }
    if (type == "MAT4") {
        return 16;
    }
    return 0;
}

template <typename T>
[[nodiscard]] T load(const std::byte* at) noexcept {
    T value;
    std::memcpy(&value, at, sizeof(T));
    return value;
}

[[nodiscard]] u32 loadU32(std::span<const std::byte> bytes, usize at) noexcept {
    return load<u32>(bytes.data() + at);
}

// The JSON and the binary chunk of a file.
struct FileParts {
    std::span<const std::byte> json{};
    std::optional<std::span<const std::byte>> bin{};
};

Result<FileParts> splitFile(std::span<const std::byte> bytes, std::string_view context) {
    if (bytes.size() < 4 || loadU32(bytes, 0) != kGlbMagic) {
        return FileParts{.json = bytes};
    }
    if (bytes.size() < kGlbHeaderSize + kGlbChunkHeaderSize) {
        return Unexpected(invalid(context, "the binary file is shorter than its header"));
    }
    if (const u32 version = loadU32(bytes, 4); version != kGlbVersion) {
        return Unexpected(
            unsupported(context, std::format("binary glTF version {} is not supported", version)));
    }
    const usize length = loadU32(bytes, 8);
    if (length > bytes.size() || length < kGlbHeaderSize) {
        return Unexpected(invalid(context, std::format("the binary file says it has {} bytes, but it has {}",
                                                       length, bytes.size())));
    }
    const std::span<const std::byte> file = bytes.first(length);
    FileParts parts;
    usize at = kGlbHeaderSize;
    for (usize chunk = 0; at < file.size(); ++chunk) {
        if (file.size() - at < kGlbChunkHeaderSize) {
            return Unexpected(invalid(context, std::format("chunk {} is cut short", chunk)));
        }
        const usize chunkLength = loadU32(file, at);
        const u32 type = loadU32(file, at + 4);
        at += kGlbChunkHeaderSize;
        if (chunkLength > file.size() - at) {
            return Unexpected(invalid(context, std::format("chunk {} runs past the end of the file", chunk)));
        }
        const std::span<const std::byte> data = file.subspan(at, chunkLength);
        at += chunkLength;
        if (chunk == 0) {
            if (type != kGlbJsonChunk) {
                return Unexpected(invalid(context, "the first chunk is not JSON"));
            }
            parts.json = data;
        } else if (chunk == 1 && type == kGlbBinChunk) {
            parts.bin = data;
        }
        // Chunks of other types are skipped, as the format asks.
    }
    if (parts.json.empty()) {
        return Unexpected(invalid(context, "the binary file has no JSON chunk"));
    }
    return parts;
}

// An index member that must name an element of `array`; kNone when it is missing and optional.
Result<u32> readIndex(JsonValue object, std::string_view key, JsonValue array, std::string_view arrayName,
                      std::string_view context, bool optional = false) {
    const JsonValue value = object[key];
    if (!value.exists() && optional) {
        return kNone;
    }
    const std::optional<i64> index = value.asInt();
    if (!index) {
        return Unexpected(
            invalid(context, std::format("'{}' must be an index, not {}", key, value.typeName())));
    }
    if (*index < 0 || static_cast<u64>(*index) >= array.size()) {
        return Unexpected(invalid(context, std::format("'{}' is {}, but the file has {} {}", key, *index,
                                                       array.size(), arrayName)));
    }
    return static_cast<u32>(*index);
}

// An array member of exactly N numbers; `fallback` when it is missing.
template <usize N>
Result<std::array<f32, N>> readFloats(JsonValue object, std::string_view key, std::string_view context,
                                      const std::array<f32, N>& fallback) {
    const JsonValue value = object[key];
    if (!value.exists()) {
        return fallback;
    }
    if (!value.isArray() || value.size() != N) {
        return Unexpected(invalid(context, std::format("'{}' must be an array of {} numbers", key, N)));
    }
    std::array<f32, N> numbers{};
    usize at = 0;
    bool numeric = true;
    value.forEach([&](JsonValue entry) {
        const std::optional<f64> number = entry.asNumber();
        numeric = number.has_value() && std::isfinite(*number);
        if (numeric) {
            numbers[at++] = static_cast<f32>(*number);
        }
        return numeric;
    });
    if (!numeric) {
        return Unexpected(invalid(context, std::format("'{}' must be an array of {} numbers", key, N)));
    }
    return numbers;
}

// Decodes the %XX escapes of a URI's path.
std::optional<std::string> decodePercent(std::string_view uri) {
    std::string text;
    text.reserve(uri.size());
    for (usize at = 0; at < uri.size(); ++at) {
        if (uri[at] != '%') {
            text.push_back(uri[at]);
            continue;
        }
        if (uri.size() - at < 3) {
            return std::nullopt;
        }
        u32 value = 0;
        for (usize digit = 1; digit <= 2; ++digit) {
            const char c = uri[at + digit];
            u32 nibble = 0;
            if (c >= '0' && c <= '9') {
                nibble = static_cast<u32>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                nibble = static_cast<u32>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                nibble = static_cast<u32>(c - 'A' + 10);
            } else {
                return std::nullopt;
            }
            value = (value << 4U) | nibble;
        }
        text.push_back(static_cast<char>(value));
        at += 2;
    }
    return text;
}

// What a URI holds: the bytes of a data URI, or the virtual path of a file next to the model.
struct UriTarget {
    std::vector<std::byte> bytes{};
    std::string mimeType{};
    std::string path{};
};

Result<UriTarget> readUri(std::string_view uri, std::string_view modelPath, std::string_view context) {
    if (uri.starts_with("data:")) {
        const usize comma = uri.find(',');
        const std::string_view header = uri.substr(5, comma == std::string_view::npos ? 0 : comma - 5);
        if (comma == std::string_view::npos || !header.ends_with(";base64")) {
            return Unexpected(unsupported(context, "a data URI must be base64"));
        }
        std::optional<std::vector<std::byte>> bytes = detail::decodeBase64(uri.substr(comma + 1));
        if (!bytes) {
            return Unexpected(invalid(context, "its data URI is not base64"));
        }
        return UriTarget{.bytes = std::move(*bytes),
                         .mimeType = std::string(header.substr(0, header.size() - 7))};
    }
    if (uri.find("://") != std::string_view::npos) {
        return Unexpected(unsupported(context, "only files next to the model and data URIs can be read"));
    }
    const std::optional<std::string> decoded = decodePercent(uri);
    if (!decoded) {
        return Unexpected(invalid(context, std::format("'{}' has a broken '%' escape", uri)));
    }
    TESERRA_TRY_ASSIGN(std::string path, resolveRelativePath(modelPath, *decoded));
    return UriTarget{.path = std::move(path)};
}

// An accessor's elements in its buffer view.
struct AccessorView {
    std::span<const std::byte> bytes{};
    usize count = 0;
    usize stride = 0;
    u32 componentType = 0;
    u32 components = 0;
    bool normalized = false;

    [[nodiscard]] const std::byte* at(usize element, u32 component) const noexcept {
        return bytes.data() + (element * stride) +
               (static_cast<usize>(component) * componentSize(componentType));
    }

    // A component as a float; normalized integers as glTF defines them.
    [[nodiscard]] f32 real(usize element, u32 component) const noexcept {
        const std::byte* p = at(element, component);
        switch (componentType) {
            case kFloat:
                return load<f32>(p);
            case kByte:
                return std::max(static_cast<f32>(load<i8>(p)) / 127.0F, -1.0F);
            case kUnsignedByte:
                return static_cast<f32>(load<u8>(p)) / 255.0F;
            case kShort:
                return std::max(static_cast<f32>(load<i16>(p)) / 32767.0F, -1.0F);
            case kUnsignedShort:
                return static_cast<f32>(load<u16>(p)) / 65535.0F;
            default:
                return 0.0F;
        }
    }

    // A component of an unsigned integer accessor.
    [[nodiscard]] u32 integer(usize element, u32 component) const noexcept {
        const std::byte* p = at(element, component);
        switch (componentType) {
            case kUnsignedByte:
                return load<u8>(p);
            case kUnsignedShort:
                return load<u16>(p);
            case kUnsignedInt:
                return load<u32>(p);
            default:
                return 0;
        }
    }
};

// What an accessor may be: its types ("VEC3") and component types, and whether its integers must be
// normalized (true), must not be (false), or floats only (std::nullopt).
struct AccessorRule {
    std::string_view type{};
    std::span<const u32> componentTypes{};
    std::optional<bool> normalized{};
};

constexpr std::array<u32, 1> kFloats{kFloat};
constexpr std::array<u32, 3> kUnsignedFloats{kFloat, kUnsignedByte, kUnsignedShort};
constexpr std::array<u32, 5> kSignedFloats{kFloat, kByte, kUnsignedByte, kShort, kUnsignedShort};
constexpr std::array<u32, 2> kSmallUnsigned{kUnsignedByte, kUnsignedShort};
constexpr std::array<u32, 3> kUnsigned{kUnsignedByte, kUnsignedShort, kUnsignedInt};

// The element `index` of an array; a missing value past its end.
[[nodiscard]] JsonValue element(JsonValue array, usize index) noexcept {
    JsonValue found;
    usize at = 0;
    array.forEach([&](JsonValue value) {
        if (at++ == index) {
            found = value;
            return false;
        }
        return true;
    });
    return found;
}

// The file: its JSON and its buffers.
class GltfFile {
public:
    GltfFile(JsonValue root, std::string_view modelPath, std::string context) noexcept
        : m_root(root), m_modelPath(modelPath), m_context(std::move(context)) {}

    [[nodiscard]] JsonValue root() const noexcept { return m_root; }
    [[nodiscard]] JsonValue array(std::string_view key) const noexcept { return m_root[key]; }
    [[nodiscard]] std::string_view modelPath() const noexcept { return m_modelPath; }
    [[nodiscard]] const std::string& context() const noexcept { return m_context; }
    // "<model context>: <what>".
    [[nodiscard]] std::string where(std::string_view what) const {
        return std::format("{}: {}", m_context, what);
    }

    Result<void> readBuffers(std::optional<std::span<const std::byte>> bin, const GltfFileReader& readFile) {
        const JsonValue buffers = m_root["buffers"];
        Result<void> result;
        usize index = 0;
        buffers.forEach([&](JsonValue buffer) {
            result = readBuffer(buffer, index++, bin, readFile);
            return result.has_value();
        });
        return result;
    }

    // The accessor at `index` (an index member of `object` named `key`), checked against `rule`; `what` names
    // it in errors ("mesh 'body': POSITION").
    [[nodiscard]] Result<AccessorView> accessor(JsonValue object, std::string_view key, std::string_view what,
                                                const AccessorRule& rule) const {
        const std::string context = where(what);
        const JsonValue accessors = m_root["accessors"];
        TESERRA_TRY_ASSIGN(const u32 index, readIndex(object, key, accessors, "accessors", context));
        const JsonValue accessor = element(accessors, index);
        const std::string self = std::format("{} (accessor {})", context, index);
        if (accessor["sparse"].exists()) {
            return Unexpected(unsupported(self, "sparse accessors are not supported"));
        }
        TESERRA_TRY_ASSIGN(const std::string type, readString(accessor, "type", self));
        if (type != rule.type) {
            return Unexpected(invalid(self, std::format("must be {}, not {}", rule.type, type)));
        }
        TESERRA_TRY_ASSIGN(const i64 componentType, detail::readInt(accessor, "componentType", self, 0,
                                                                    std::numeric_limits<u32>::max()));
        const auto component = static_cast<u32>(componentType);
        if (std::ranges::find(rule.componentTypes, component) == rule.componentTypes.end()) {
            return Unexpected(
                invalid(self, std::format("component type {} is not allowed here", componentType)));
        }
        TESERRA_TRY_ASSIGN(const bool normalized, detail::readBool(accessor, "normalized", self, false));
        if (component != kFloat && rule.normalized && normalized != *rule.normalized) {
            return Unexpected(invalid(self, normalized ? "must not be normalized" : "must be normalized"));
        }
        TESERRA_TRY_ASSIGN(const u32 count, detail::readCount(accessor, "count", self, 1));
        if (!accessor["bufferView"].exists()) {
            return Unexpected(unsupported(self, "an accessor without a buffer view is not supported"));
        }
        const JsonValue views = m_root["bufferViews"];
        TESERRA_TRY_ASSIGN(const u32 viewIndex,
                           readIndex(accessor, "bufferView", views, "buffer views", self));
        TESERRA_TRY_ASSIGN(const std::span<const std::byte> view, bufferView(viewIndex));
        TESERRA_TRY_ASSIGN(const u32 offset, detail::readCount(accessor, "byteOffset", self, 0, 0));
        const JsonValue viewObject = element(views, viewIndex);
        const usize elementSize = static_cast<usize>(componentSize(component)) * componentCount(type);
        TESERRA_TRY_ASSIGN(const u32 stride, detail::readCount(viewObject, "byteStride", self, 4,
                                                               static_cast<i64>(elementSize)));
        if (stride < elementSize || stride % componentSize(component) != 0) {
            return Unexpected(invalid(
                self, std::format("a byte stride of {} does not fit {}-byte elements", stride, elementSize)));
        }
        // The last element ends at offset + stride * (count - 1) + elementSize, within the view.
        if (offset > view.size() || view.size() - offset < elementSize ||
            (count - 1) > (view.size() - offset - elementSize) / stride) {
            return Unexpected(invalid(self, std::format("{} elements do not fit its buffer view", count)));
        }
        return AccessorView{.bytes = view.subspan(offset),
                            .count = count,
                            .stride = stride,
                            .componentType = component,
                            .components = componentCount(type),
                            .normalized = normalized};
    }

    // The bytes of the buffer view at `index`.
    [[nodiscard]] Result<std::span<const std::byte>> bufferView(u32 index) const {
        const std::string self = where(std::format("buffer view {}", index));
        const JsonValue view = element(m_root["bufferViews"], index);
        TESERRA_TRY_ASSIGN(const u32 buffer, readIndex(view, "buffer", m_root["buffers"], "buffers", self));
        TESERRA_TRY_ASSIGN(const u32 offset, detail::readCount(view, "byteOffset", self, 0, 0));
        TESERRA_TRY_ASSIGN(const u32 length, detail::readCount(view, "byteLength", self, 1));
        const std::span<const std::byte> bytes = m_buffers[buffer];
        if (offset > bytes.size() || length > bytes.size() - offset) {
            return Unexpected(
                invalid(self, std::format("bytes {} to {} are outside buffer {} of {} bytes", offset,
                                          static_cast<u64>(offset) + length, buffer, bytes.size())));
        }
        return bytes.subspan(offset, length);
    }

private:
    Result<void> readBuffer(JsonValue buffer, usize index, std::optional<std::span<const std::byte>> bin,
                            const GltfFileReader& readFile) {
        const std::string self = where(std::format("buffer {}", index));
        TESERRA_TRY_ASSIGN(const u32 length, detail::readCount(buffer, "byteLength", self, 1));
        std::span<const std::byte> bytes;
        if (!buffer["uri"].exists()) {
            if (index != 0 || !bin) {
                return Unexpected(invalid(self, "has no 'uri' and is not the binary chunk of a .glb"));
            }
            bytes = *bin;
        } else {
            TESERRA_TRY_ASSIGN(const std::string uri, readString(buffer, "uri", self));
            TESERRA_TRY_ASSIGN(UriTarget target, readUri(uri, m_modelPath, self));
            if (!target.path.empty()) {
                if (!readFile) {
                    return Unexpected(unsupported(self, "a buffer in another file needs a file reader"));
                }
                Result<std::vector<std::byte>> file = readFile(target.path);
                if (!file) {
                    return Unexpected(Error{.code = file.error().code,
                                            .module = Module::Assets,
                                            .message = std::format("{}: {}", self, file.error().message)});
                }
                target.bytes = std::move(*file);
            }
            m_owned.push_back(std::move(target.bytes));
            bytes = m_owned.back();
        }
        if (bytes.size() < length) {
            return Unexpected(
                invalid(self, std::format("says it has {} bytes, but it has {}", length, bytes.size())));
        }
        m_buffers.push_back(bytes.first(length));
        return {};
    }

    JsonValue m_root;
    std::string_view m_modelPath;
    std::string m_context;
    // The data of buffers read from data URIs and files; a list, so the spans into it stay valid.
    std::vector<std::vector<std::byte>> m_owned;
    std::vector<std::span<const std::byte>> m_buffers;
};

// A node of the file: where it sits in the scene and its transform.
struct Node {
    JsonValue json{};
    std::string name{};
    u32 parent = kNone;
    std::vector<u32> children{};
    bool hasMatrix = false;
    Vec3 translation{0.0F};
    Quat rotation{1.0F, 0.0F, 0.0F, 0.0F};
    Vec3 scale{1.0F};
    Mat4 local{1.0F};
    // From the node to the scene's root, at rest; set for the nodes of the scene.
    Mat4 model{1.0F};
    bool inScene = false;
    // The node's index in GltfModel::joints, or kNone.
    u32 joint = kNone;
};

Result<std::vector<Node>> readNodes(const GltfFile& file) {
    const JsonValue nodes = file.array("nodes");
    std::vector<Node> result(nodes.size());
    usize index = 0;
    Result<void> visited;
    nodes.forEach([&](JsonValue json) {
        visited = [&]() -> Result<void> {
            Node& node = result[index];
            node.json = json;
            TESERRA_TRY_ASSIGN(node.name,
                               readString(json, "name", file.context(), std::format("node {}", index)));
            const std::string self = file.where(std::format("node '{}'", node.name));
            TESERRA_TRY(detail::forEachIn(json, "children", self, [&](JsonValue child) -> Result<void> {
                const std::optional<i64> childIndex = child.asInt();
                if (!childIndex || *childIndex < 0 || static_cast<u64>(*childIndex) >= result.size()) {
                    return Unexpected(invalid(self, "'children' must hold indices of nodes"));
                }
                const auto c = static_cast<u32>(*childIndex);
                if (result[c].parent != kNone || c == index) {
                    return Unexpected(invalid(self, std::format("node {} has two parents", c)));
                }
                result[c].parent = static_cast<u32>(index);
                node.children.push_back(c);
                return {};
            }));
            if (json["matrix"].exists()) {
                TESERRA_TRY_ASSIGN(const auto m, readFloats<16>(json, "matrix", self, {}));
                node.hasMatrix = true;
                for (usize column = 0; column < 4; ++column) {
                    for (usize row = 0; row < 4; ++row) {
                        node.local[static_cast<i32>(column)][static_cast<i32>(row)] = m[(column * 4) + row];
                    }
                }
            } else {
                TESERRA_TRY_ASSIGN(const auto t,
                                   readFloats<3>(json, "translation", self, {0.0F, 0.0F, 0.0F}));
                TESERRA_TRY_ASSIGN(const auto r,
                                   readFloats<4>(json, "rotation", self, {0.0F, 0.0F, 0.0F, 1.0F}));
                TESERRA_TRY_ASSIGN(const auto s, readFloats<3>(json, "scale", self, {1.0F, 1.0F, 1.0F}));
                node.translation = Vec3{t[0], t[1], t[2]};
                const Quat rotation{r[3], r[0], r[1], r[2]};
                if (math::dot(Vec4{r[0], r[1], r[2], r[3]}, Vec4{r[0], r[1], r[2], r[3]}) <= 0.0F) {
                    return Unexpected(invalid(self, "'rotation' is not a quaternion"));
                }
                node.rotation = math::normalize(rotation);
                node.scale = Vec3{s[0], s[1], s[2]};
                node.local = math::compose(node.translation, node.rotation, node.scale);
            }
            ++index;
            return {};
        }();
        return visited.has_value();
    });
    TESERRA_TRY(visited);
    return result;
}

// The roots of the scene the file shows: its `scene`, else its first scene, else every node without a parent.
Result<std::vector<u32>> sceneRoots(const GltfFile& file, const std::vector<Node>& nodes) {
    const JsonValue scenes = file.array("scenes");
    std::vector<u32> roots;
    if (scenes.size() == 0) {
        for (usize index = 0; index < nodes.size(); ++index) {
            if (nodes[index].parent == kNone) {
                roots.push_back(static_cast<u32>(index));
            }
        }
        return roots;
    }
    TESERRA_TRY_ASSIGN(u32 scene, readIndex(file.root(), "scene", scenes, "scenes", file.context(), true));
    scene = scene == kNone ? 0 : scene;
    const std::string self = file.where(std::format("scene {}", scene));
    TESERRA_TRY(detail::forEachIn(element(scenes, scene), "nodes", self, [&](JsonValue node) -> Result<void> {
        const std::optional<i64> index = node.asInt();
        if (!index || *index < 0 || static_cast<u64>(*index) >= nodes.size() ||
            nodes[static_cast<usize>(*index)].parent != kNone) {
            return Unexpected(invalid(self, "'nodes' must hold indices of nodes without a parent"));
        }
        roots.push_back(static_cast<u32>(*index));
        return {};
    }));
    return roots;
}

// The nodes of the scene depth first, with their model matrices set.
std::vector<u32> walkScene(std::vector<Node>& nodes, const std::vector<u32>& roots) {
    std::vector<u32> order;
    std::vector<u32> stack(roots.rbegin(), roots.rend());
    while (!stack.empty()) {
        const u32 index = stack.back();
        stack.pop_back();
        Node& node = nodes[index];
        if (node.inScene) {
            continue; // a root listed twice
        }
        node.inScene = true;
        node.model = node.parent == kNone ? node.local : nodes[node.parent].model * node.local;
        order.push_back(index);
        stack.insert(stack.end(), node.children.rbegin(), node.children.rend());
    }
    return order;
}

// The joints of the one skin, ordered parents first; returns the joint index of each of the skin's entries.
Result<std::vector<u32>> readSkin(const GltfFile& file, std::vector<Node>& nodes, GltfModel& model) {
    const JsonValue skins = file.array("skins");
    if (skins.size() == 0) {
        return Unexpected(unsupported(file.context(), "the model has no skin; a skinned model is expected"));
    }
    if (skins.size() > 1) {
        return Unexpected(unsupported(file.context(),
                                      std::format("the model has {} skins; one is supported", skins.size())));
    }
    const JsonValue skin = element(skins, 0);
    const std::string self = file.where("skin 0");
    std::vector<u32> jointNodes;
    TESERRA_TRY(detail::forEachIn(skin, "joints", self, [&](JsonValue joint) -> Result<void> {
        const std::optional<i64> index = joint.asInt();
        if (!index || *index < 0 || static_cast<u64>(*index) >= nodes.size()) {
            return Unexpected(invalid(self, "'joints' must hold indices of nodes"));
        }
        const auto node = static_cast<u32>(*index);
        if (!nodes[node].inScene) {
            return Unexpected(invalid(self, std::format("joint '{}' is not in the scene", nodes[node].name)));
        }
        if (nodes[node].joint != kNone) {
            return Unexpected(invalid(self, std::format("joint '{}' is listed twice", nodes[node].name)));
        }
        if (nodes[node].hasMatrix) {
            return Unexpected(unsupported(
                self, std::format("joint '{}' has a matrix; joints need translation, rotation and scale",
                                  nodes[node].name)));
        }
        nodes[node].joint = 0; // marks it; numbered below
        jointNodes.push_back(node);
        return {};
    }));
    if (jointNodes.empty() || jointNodes.size() > kMaxJoints) {
        return Unexpected(
            invalid(self, std::format("must have 1 to {} joints, not {}", kMaxJoints, jointNodes.size())));
    }

    // Parents first: by the number of joints above each joint, keeping the file's order otherwise.
    const auto jointDepth = [&](u32 node) {
        usize depth = 0;
        for (u32 at = nodes[node].parent; at != kNone; at = nodes[at].parent) {
            depth += nodes[at].joint != kNone ? 1U : 0U;
        }
        return depth;
    };
    std::vector<usize> order(jointNodes.size());
    for (usize i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::ranges::stable_sort(order, {}, [&](usize entry) { return jointDepth(jointNodes[entry]); });
    std::vector<u32> jointOfEntry(jointNodes.size());
    for (usize joint = 0; joint < order.size(); ++joint) {
        jointOfEntry[order[joint]] = static_cast<u32>(joint);
        nodes[jointNodes[order[joint]]].joint = static_cast<u32>(joint);
    }

    model.joints.resize(jointNodes.size());
    for (usize joint = 0; joint < order.size(); ++joint) {
        const Node& node = nodes[jointNodes[order[joint]]];
        GltfJoint& result = model.joints[joint];
        result.name = node.name;
        result.translation = node.translation;
        result.rotation = node.rotation;
        result.scale = node.scale;
        // The nodes between this joint and its parent joint (or the root), top down.
        std::vector<u32> between;
        u32 at = node.parent;
        for (; at != kNone && nodes[at].joint == kNone; at = nodes[at].parent) {
            between.push_back(at);
        }
        result.parent = at == kNone ? kNoGltfJoint : nodes[at].joint;
        for (const u32 offsetNode : std::views::reverse(between)) {
            result.parentOffset = result.parentOffset * nodes[offsetNode].local;
        }
    }

    if (skin["inverseBindMatrices"].exists()) {
        TESERRA_TRY_ASSIGN(const AccessorView matrices,
                           file.accessor(skin, "inverseBindMatrices", "skin 0: inverseBindMatrices",
                                         {.type = "MAT4", .componentTypes = kFloats}));
        if (matrices.count != jointNodes.size()) {
            return Unexpected(invalid(self, std::format("has {} joints but {} inverse bind matrices",
                                                        jointNodes.size(), matrices.count)));
        }
        for (usize entry = 0; entry < jointNodes.size(); ++entry) {
            Mat4& inverseBind = model.joints[jointOfEntry[entry]].inverseBind;
            for (u32 component = 0; component < 16; ++component) {
                inverseBind[static_cast<i32>(component / 4)][static_cast<i32>(component % 4)] =
                    matrices.real(entry, component);
            }
        }
    }
    return jointOfEntry;
}

// The images of the file.
Result<void> readImages(const GltfFile& file, GltfModel& model) {
    usize index = 0;
    return detail::forEachIn(file.root(), "images", file.context(), [&](JsonValue image) -> Result<void> {
        const std::string self = file.where(std::format("image {}", index++));
        GltfImage result;
        TESERRA_TRY_ASSIGN(result.mimeType, readString(image, "mimeType", self, ""));
        if (image["uri"].exists()) {
            TESERRA_TRY_ASSIGN(const std::string uri, readString(image, "uri", self));
            TESERRA_TRY_ASSIGN(UriTarget target, readUri(uri, file.modelPath(), self));
            result.path = std::move(target.path);
            result.bytes = std::move(target.bytes);
            if (!target.mimeType.empty()) {
                result.mimeType = std::move(target.mimeType);
            }
        } else {
            TESERRA_TRY_ASSIGN(const u32 view, readIndex(image, "bufferView", file.array("bufferViews"),
                                                         "buffer views", self));
            TESERRA_TRY_ASSIGN(const std::span<const std::byte> bytes, file.bufferView(view));
            if (result.mimeType.empty()) {
                return Unexpected(invalid(self, "an image in a buffer view needs a 'mimeType'"));
            }
            result.bytes.assign(bytes.begin(), bytes.end());
        }
        model.images.push_back(std::move(result));
        return {};
    });
}

// A part's material: its base color factor and texture.
Result<void> readMaterial(const GltfFile& file, JsonValue primitive, std::string_view what, GltfPart& part) {
    const std::string self = file.where(what);
    TESERRA_TRY_ASSIGN(const u32 index,
                       readIndex(primitive, "material", file.array("materials"), "materials", self, true));
    if (index == kNone) {
        return {};
    }
    const JsonValue pbr = element(file.array("materials"), index)["pbrMetallicRoughness"];
    TESERRA_TRY_ASSIGN(const auto color,
                       readFloats<4>(pbr, "baseColorFactor", self, {1.0F, 1.0F, 1.0F, 1.0F}));
    part.color = Color{color[0], color[1], color[2], color[3]};
    const JsonValue texture = pbr["baseColorTexture"];
    if (!texture.exists()) {
        return {};
    }
    TESERRA_TRY_ASSIGN(const i64 texCoord, detail::readInt(texture, "texCoord", self, 0, 255, 0));
    if (texCoord != 0) {
        return Unexpected(unsupported(self, "a base color texture on texture coordinates other than 0"));
    }
    TESERRA_TRY_ASSIGN(const u32 textureIndex,
                       readIndex(texture, "index", file.array("textures"), "textures", self));
    TESERRA_TRY_ASSIGN(const u32 image, readIndex(element(file.array("textures"), textureIndex), "source",
                                                  file.array("images"), "images", self, true));
    if (image != kNone) {
        part.image = image;
    }
    return {};
}

// How the vertices of a mesh node follow the skin.
struct Binding {
    // The skin's joint index of each entry of JOINTS_0, for a skinned mesh; empty for a rigid one.
    const std::vector<u32>* jointOfEntry = nullptr;
    // For a mesh under a joint: that joint, and the matrix that puts its vertices into the bind pose.
    u32 joint = kNone;
    Mat4 toBind{1.0F};
};

// The joints (entries of the skin, as skin joints) and normalized weights of the vertices of a skinned part.
Result<void> readWeights(const AccessorView& joints, const AccessorView& weights,
                         const std::vector<u32>& jointOfEntry, std::string_view self,
                         std::vector<GltfVertex>& vertices) {
    for (usize v = 0; v < vertices.size(); ++v) {
        GltfVertex& vertex = vertices[v];
        f32 total = 0.0F;
        for (u32 c = 0; c < 4; ++c) {
            const u32 entry = joints.integer(v, c);
            if (entry >= jointOfEntry.size()) {
                return Unexpected(invalid(self, std::format("vertex {} names joint {}, but the skin has {}",
                                                            v, entry, jointOfEntry.size())));
            }
            vertex.joints[c] = static_cast<u16>(jointOfEntry[entry]);
            const f32 weight = weights.real(v, c);
            if (!(weight >= 0.0F)) {
                return Unexpected(invalid(self, std::format("vertex {} has a negative weight", v)));
            }
            vertex.weights[static_cast<i32>(c)] = weight;
            total += weight;
        }
        if (!(total > 0.0F)) {
            return Unexpected(invalid(self, std::format("vertex {} has no weight", v)));
        }
        vertex.weights /= total;
    }
    return {};
}

Result<GltfPart> readPrimitive(const GltfFile& file, JsonValue primitive, std::string partName,
                               const Binding& binding) {
    const std::string what = std::format("mesh '{}'", partName);
    const std::string self = file.where(what);
    TESERRA_TRY_ASSIGN(const i64 mode, detail::readInt(primitive, "mode", self, 0, 6, kTriangles));
    if (mode != kTriangles) {
        return Unexpected(
            unsupported(self, std::format("primitive mode {} is not supported, only triangles (4)", mode)));
    }
    if (primitive["targets"].exists()) {
        return Unexpected(unsupported(self, "morph targets are not supported"));
    }
    const JsonValue attributes = primitive["attributes"];
    if (attributes["JOINTS_1"].exists() || attributes["WEIGHTS_1"].exists()) {
        return Unexpected(unsupported(self, "more than four joints per vertex are not supported"));
    }
    TESERRA_TRY_ASSIGN(const AccessorView positions,
                       file.accessor(attributes, "POSITION", what + ": POSITION",
                                     {.type = "VEC3", .componentTypes = kFloats}));
    const usize count = positions.count;
    std::optional<AccessorView> uvs;
    if (attributes["TEXCOORD_0"].exists()) {
        TESERRA_TRY_ASSIGN(
            uvs, file.accessor(attributes, "TEXCOORD_0", what + ": TEXCOORD_0",
                               {.type = "VEC2", .componentTypes = kUnsignedFloats, .normalized = true}));
    }
    std::optional<AccessorView> joints;
    std::optional<AccessorView> weights;
    if (binding.jointOfEntry != nullptr) {
        TESERRA_TRY_ASSIGN(
            joints, file.accessor(attributes, "JOINTS_0", what + ": JOINTS_0",
                                  {.type = "VEC4", .componentTypes = kSmallUnsigned, .normalized = false}));
        TESERRA_TRY_ASSIGN(
            weights, file.accessor(attributes, "WEIGHTS_0", what + ": WEIGHTS_0",
                                   {.type = "VEC4", .componentTypes = kUnsignedFloats, .normalized = true}));
    }
    for (const std::optional<AccessorView>* attribute : {&uvs, &joints, &weights}) {
        if (*attribute && (*attribute)->count != count) {
            return Unexpected(invalid(self, "its attributes do not all have the same number of vertices"));
        }
    }

    GltfPart part{.name = std::move(partName)};
    TESERRA_TRY(readMaterial(file, primitive, what, part));
    part.vertices.resize(count);
    for (usize v = 0; v < count; ++v) {
        GltfVertex& vertex = part.vertices[v];
        vertex.position = Vec3{positions.real(v, 0), positions.real(v, 1), positions.real(v, 2)};
        if (uvs) {
            vertex.uv = Vec2{uvs->real(v, 0), uvs->real(v, 1)};
        }
        if (binding.jointOfEntry == nullptr) {
            vertex.position = Vec3{binding.toBind * Vec4{vertex.position, 1.0F}};
            vertex.joints = {static_cast<u16>(binding.joint), 0, 0, 0};
            vertex.weights = Vec4{1.0F, 0.0F, 0.0F, 0.0F};
        }
    }
    if (joints && weights) {
        TESERRA_TRY(readWeights(*joints, *weights, *binding.jointOfEntry, self, part.vertices));
    }

    if (primitive["indices"].exists()) {
        TESERRA_TRY_ASSIGN(
            const AccessorView indices,
            file.accessor(primitive, "indices", what + ": indices",
                          {.type = "SCALAR", .componentTypes = kUnsigned, .normalized = false}));
        part.indices.resize(indices.count);
        for (usize i = 0; i < indices.count; ++i) {
            part.indices[i] = indices.integer(i, 0);
            if (part.indices[i] >= count) {
                return Unexpected(invalid(
                    self, std::format("index {} is {}, but it has {} vertices", i, part.indices[i], count)));
            }
        }
    } else {
        part.indices.resize(count);
        for (usize i = 0; i < count; ++i) {
            part.indices[i] = static_cast<u32>(i);
        }
    }
    if (part.indices.size() % 3 != 0) {
        return Unexpected(
            invalid(self, std::format("{} indices are not whole triangles", part.indices.size())));
    }
    return part;
}

// The parts of the mesh nodes of the scene, in its order.
Result<void> readParts(const GltfFile& file, const std::vector<Node>& nodes,
                       const std::vector<u32>& sceneOrder, const std::vector<u32>& jointOfEntry,
                       GltfModel& model) {
    const JsonValue meshes = file.array("meshes");
    for (const u32 index : sceneOrder) {
        const Node& node = nodes[index];
        const std::string self = file.where(std::format("node '{}'", node.name));
        TESERRA_TRY_ASSIGN(const u32 mesh, readIndex(node.json, "mesh", meshes, "meshes", self, true));
        if (mesh == kNone) {
            continue;
        }
        Binding binding;
        if (node.json["skin"].exists()) {
            TESERRA_TRY(readIndex(node.json, "skin", file.array("skins"), "skins", self));
            binding.jointOfEntry = &jointOfEntry;
        } else {
            u32 at = index;
            while (at != kNone && nodes[at].joint == kNone) {
                at = nodes[at].parent;
            }
            if (at == kNone) {
                return Unexpected(unsupported(self, "a mesh that is neither skinned nor under a joint"));
            }
            binding.joint = nodes[at].joint;
            binding.toBind =
                math::inverse(nodes[at].model * model.joints[binding.joint].inverseBind) * node.model;
        }
        const JsonValue meshJson = element(meshes, mesh);
        TESERRA_TRY_ASSIGN(const std::string meshName,
                           readString(meshJson, "name", self, std::format("mesh {}", mesh)));
        const JsonValue primitives = meshJson["primitives"];
        if (!primitives.isArray() || primitives.size() == 0) {
            return Unexpected(invalid(file.where(std::format("mesh '{}'", meshName)), "has no primitives"));
        }
        usize primitiveIndex = 0;
        Result<void> read;
        primitives.forEach([&](JsonValue primitive) {
            std::string partName =
                primitives.size() == 1 ? meshName : std::format("{}/{}", meshName, primitiveIndex);
            ++primitiveIndex;
            Result<GltfPart> part = readPrimitive(file, primitive, std::move(partName), binding);
            if (!part) {
                read = Unexpected(std::move(part.error()));
                return false;
            }
            model.parts.push_back(std::move(*part));
            return true;
        });
        TESERRA_TRY(read);
    }
    return {};
}

Result<GltfChannel> readChannel(const GltfFile& file, JsonValue animation, JsonValue channel,
                                std::string_view what, const std::vector<Node>& nodes) {
    const std::string self = file.where(what);
    const JsonValue target = channel["target"];
    TESERRA_TRY_ASSIGN(const std::string path, readString(target, "path", self));
    if (!target["node"].exists()) {
        return Unexpected(
            unsupported(self, std::format("a channel of '{}' without a node is not supported", path)));
    }
    TESERRA_TRY_ASSIGN(const u32 nodeIndex, readIndex(target, "node", file.array("nodes"), "nodes", self));
    const Node& node = nodes[nodeIndex];
    GltfChannel result;
    if (path == "translation") {
        result.path = GltfChannelPath::Translation;
    } else if (path == "rotation") {
        result.path = GltfChannelPath::Rotation;
    } else if (path == "scale") {
        result.path = GltfChannelPath::Scale;
    } else if (path == "weights") {
        return Unexpected(unsupported(self, "morph target weights are not supported"));
    } else {
        return Unexpected(unsupported(self, std::format("a channel of '{}' is not supported", path)));
    }
    if (node.joint == kNone) {
        return Unexpected(unsupported(
            self, std::format("it moves node '{}', which is not a joint of the skin", node.name)));
    }
    result.joint = node.joint;

    const JsonValue samplers = animation["samplers"];
    TESERRA_TRY_ASSIGN(const u32 samplerIndex, readIndex(channel, "sampler", samplers, "samplers", self));
    const JsonValue sampler = element(samplers, samplerIndex);
    TESERRA_TRY_ASSIGN(const std::string interpolation, readString(sampler, "interpolation", self, "LINEAR"));
    if (interpolation == "LINEAR") {
        result.interpolation = GltfInterpolation::Linear;
    } else if (interpolation == "STEP") {
        result.interpolation = GltfInterpolation::Step;
    } else if (interpolation == "CUBICSPLINE") {
        return Unexpected(unsupported(self, "cubic spline keys are not supported; export linear keys"));
    } else {
        return Unexpected(invalid(self, std::format("'{}' is not an interpolation", interpolation)));
    }
    TESERRA_TRY_ASSIGN(const AccessorView input,
                       file.accessor(sampler, "input", std::string(what) + ": input",
                                     {.type = "SCALAR", .componentTypes = kFloats}));
    const bool rotation = result.path == GltfChannelPath::Rotation;
    TESERRA_TRY_ASSIGN(
        const AccessorView output,
        file.accessor(sampler, "output", std::string(what) + ": output",
                      rotation
                          ? AccessorRule{.type = "VEC4", .componentTypes = kSignedFloats, .normalized = true}
                          : AccessorRule{.type = "VEC3", .componentTypes = kFloats}));
    if (output.count != input.count) {
        return Unexpected(
            invalid(self, std::format("has {} times but {} values", input.count, output.count)));
    }
    result.times.resize(input.count);
    result.values.resize(input.count);
    for (usize key = 0; key < input.count; ++key) {
        const f32 time = input.real(key, 0);
        if (!std::isfinite(time) || time < 0.0F || (key > 0 && time <= result.times[key - 1])) {
            return Unexpected(
                invalid(self, std::format("key {} is at {} s; times must increase from 0", key, time)));
        }
        result.times[key] = time;
        Vec4 value{output.real(key, 0), output.real(key, 1), output.real(key, 2),
                   rotation ? output.real(key, 3) : 0.0F};
        if (rotation) {
            const f32 length = std::sqrt(math::dot(value, value));
            if (!(length > 0.0F) || !std::isfinite(length)) {
                return Unexpected(invalid(self, std::format("key {} is not a rotation", key)));
            }
            value /= length;
        }
        result.values[key] = value;
    }
    return result;
}

Result<std::vector<GltfEvent>> readEvents(JsonValue animation, std::string_view self, f32 duration) {
    std::vector<GltfEvent> events;
    TESERRA_TRY(detail::forEachIn(animation["extras"], "events", self, [&](JsonValue event) -> Result<void> {
        TESERRA_TRY_ASSIGN(std::string name, readString(event, "name", self));
        if (name.empty()) {
            return Unexpected(invalid(self, "an event has no name"));
        }
        const std::optional<f64> time = event["t"].asNumber();
        if (!time || !(*time >= 0.0) || *time > duration) {
            return Unexpected(
                invalid(self, std::format("event '{}' must have a time 't' from 0 to {}", name, duration)));
        }
        events.push_back({.time = static_cast<f32>(*time), .name = std::move(name)});
        return {};
    }));
    std::ranges::stable_sort(events, {}, &GltfEvent::time);
    return events;
}

Result<void> readAnimations(const GltfFile& file, const std::vector<Node>& nodes, GltfModel& model) {
    usize index = 0;
    return detail::forEachIn(
        file.root(), "animations", file.context(), [&](JsonValue animation) -> Result<void> {
            GltfAnimation result;
            TESERRA_TRY_ASSIGN(result.name, readString(animation, "name", file.context(),
                                                       std::format("animation {}", index)));
            ++index;
            const std::string what = std::format("animation '{}'", result.name);
            usize channelIndex = 0;
            TESERRA_TRY(detail::forEachIn(
                animation, "channels", file.where(what), [&](JsonValue channel) -> Result<void> {
                    TESERRA_TRY_ASSIGN(GltfChannel read,
                                       readChannel(file, animation, channel,
                                                   std::format("{}: channel {}", what, channelIndex++),
                                                   nodes));
                    result.duration = std::max(result.duration, read.times.back());
                    result.channels.push_back(std::move(read));
                    return {};
                }));
            TESERRA_TRY_ASSIGN(result.events, readEvents(animation, file.where(what), result.duration));
            model.animations.push_back(std::move(result));
            return {};
        });
}

Result<void> checkVersion(const GltfFile& file) {
    const JsonValue asset = file.root()["asset"];
    TESERRA_TRY_ASSIGN(const std::string version, readString(asset, "version", file.where("asset")));
    TESERRA_TRY_ASSIGN(const std::string minVersion,
                       readString(asset, "minVersion", file.where("asset"), "2.0"));
    if (!version.starts_with("2.") || minVersion != "2.0") {
        return Unexpected(
            unsupported(file.context(), std::format("glTF {} is not supported, only 2.0", version)));
    }
    std::string required;
    TESERRA_TRY(detail::forEachIn(
        file.root(), "extensionsRequired", file.context(), [&](JsonValue name) -> Result<void> {
            required += std::format("{}{}", required.empty() ? "" : ", ", name.asString().value_or("?"));
            return {};
        }));
    if (!required.empty()) {
        return Unexpected(unsupported(file.context(), std::format("it requires extensions: {}", required)));
    }
    return {};
}

} // namespace

std::optional<u32> GltfModel::findJoint(std::string_view name) const noexcept {
    const auto found = std::ranges::find(joints, name, &GltfJoint::name);
    return found == joints.end() ? std::nullopt
                                 : std::optional<u32>(static_cast<u32>(found - joints.begin()));
}

const GltfAnimation* GltfModel::findAnimation(std::string_view name) const noexcept {
    const auto found = std::ranges::find(animations, name, &GltfAnimation::name);
    return found == animations.end() ? nullptr : &*found;
}

Result<GltfModel> parseGltfModel(std::span<const std::byte> bytes, std::string_view modelPath,
                                 const GltfFileReader& readFile) {
    const std::string context = std::format("glTF model '{}'", modelPath);
    TESERRA_TRY_ASSIGN(const FileParts parts, splitFile(bytes, context));
    Result<JsonDocument> document = JsonDocument::parse(parts.json);
    if (!document) {
        return Unexpected(invalid(context, document.error().message));
    }
    GltfFile file(document->root(), modelPath, context);
    TESERRA_TRY(checkVersion(file));
    TESERRA_TRY(file.readBuffers(parts.bin, readFile));

    GltfModel model;
    TESERRA_TRY_ASSIGN(std::vector<Node> nodes, readNodes(file));
    TESERRA_TRY_ASSIGN(const std::vector<u32> roots, sceneRoots(file, nodes));
    const std::vector<u32> sceneOrder = walkScene(nodes, roots);
    TESERRA_TRY_ASSIGN(const std::vector<u32> jointOfEntry, readSkin(file, nodes, model));
    TESERRA_TRY(readImages(file, model));
    TESERRA_TRY(readParts(file, nodes, sceneOrder, jointOfEntry, model));
    TESERRA_TRY(readAnimations(file, nodes, model));
    return model;
}

Result<PreparedAsset> GltfModelLoader::prepare(const AssetPrepareContext& context,
                                               std::span<const std::byte> bytes) const {
    TESERRA_TRY_ASSIGN(GltfModel model,
                       parseGltfModel(bytes, context.path(), [&](std::string_view virtualPath) {
                           return context.readFile(virtualPath);
                       }));
    return PreparedAsset::make(std::move(model));
}

Result<GltfModel> GltfModelLoader::load(AssetLoadContext& context, std::span<const std::byte> bytes) {
    if (auto* const model = context.prepared<GltfModel>()) {
        return std::move(*model);
    }
    return parseGltfModel(bytes, context.path(),
                          [&](std::string_view virtualPath) { return context.readFile(virtualPath); });
}

} // namespace teserra::assets
