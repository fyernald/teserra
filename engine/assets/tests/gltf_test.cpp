// glTF models: a skinned character with a cutout part, saved as .gltf with its buffer in another file, as
// .glb and with its buffer in a data URI, loads with its joints in parent-first order, its parts in their
// bind pose and its animations; unsupported features and broken data fail with errors that name them.

#include <teserra/assets/gltf.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <cstddef>
#include <cstring>
#include <format>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::assets;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;

namespace {

constexpr std::string_view kModelPath = "assets://characters/hero.gltf";

constexpr u32 kFloat = 5126;
constexpr u32 kUnsignedShort = 5123;

std::vector<std::byte> bytesOf(std::string_view text) {
    const auto* first = reinterpret_cast<const std::byte*>(text.data());
    return {first, first + text.size()};
}

std::string base64(std::span<const std::byte> bytes) {
    constexpr std::string_view kDigits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text;
    for (usize at = 0; at < bytes.size(); at += 3) {
        const usize left = bytes.size() - at;
        u32 group = std::to_integer<u32>(bytes[at]) << 16U;
        group |= left > 1 ? std::to_integer<u32>(bytes[at + 1]) << 8U : 0U;
        group |= left > 2 ? std::to_integer<u32>(bytes[at + 2]) : 0U;
        text.push_back(kDigits[(group >> 18U) & 63U]);
        text.push_back(kDigits[(group >> 12U) & 63U]);
        text.push_back(left > 1 ? kDigits[(group >> 6U) & 63U] : '=');
        text.push_back(left > 2 ? kDigits[group & 63U] : '=');
    }
    return text;
}

// The binary buffer of a model, with a buffer view and an accessor for each array added to it.
struct Buffer {
    std::vector<std::byte> bytes;
    std::vector<std::string> views;
    std::vector<std::string> accessors;

    // Adds `count` elements of `type`; returns the accessor's index.
    template <typename T>
    u32 add(const std::vector<T>& data, usize count, std::string_view type, u32 componentType) {
        while (bytes.size() % 4 != 0) {
            bytes.push_back(std::byte{0});
        }
        const usize offset = bytes.size();
        bytes.resize(offset + (data.size() * sizeof(T)));
        std::memcpy(bytes.data() + offset, data.data(), data.size() * sizeof(T));
        views.push_back(std::format(R"({{"buffer":0,"byteOffset":{},"byteLength":{}}})", offset,
                                    data.size() * sizeof(T)));
        accessors.push_back(std::format(R"({{"bufferView":{},"componentType":{},"count":{},"type":"{}"}})",
                                        views.size() - 1, componentType, count, type));
        return static_cast<u32>(accessors.size() - 1);
    }

    void addMatrices(const std::vector<Mat4>& matrices) {
        std::vector<f32> floats;
        for (const Mat4& matrix : matrices) {
            for (i32 column = 0; column < 4; ++column) {
                for (i32 row = 0; row < 4; ++row) {
                    floats.push_back(matrix[column][row]);
                }
            }
        }
        add(floats, matrices.size(), "MAT4", kFloat);
    }
};

std::string joined(const std::vector<std::string>& parts) {
    std::string text;
    for (const std::string& part : parts) {
        text += text.empty() ? part : "," + part;
    }
    return text;
}

Mat4 translation(const Vec3& offset) {
    Mat4 matrix{1.0F};
    matrix[3] = Vec4{offset, 1.0F};
    return matrix;
}

Mat4 scaling(const Vec3& factors) {
    Mat4 matrix{1.0F};
    matrix[0][0] = factors.x;
    matrix[1][1] = factors.y;
    matrix[2][2] = factors.z;
    return matrix;
}

// The rest pose of the test model: an armature scaled by 2 holds 'root' at (0, 1); 'arm' is 1 to the right
// of 'root', turned a quarter about +Z, and holds the cutout 'hat' 0.5 above it; 'body' is skinned.
Mat4 armature() {
    return scaling(Vec3{2.0F});
}

Mat4 rootLocal() {
    return translation(Vec3{0.0F, 1.0F, 0.0F});
}

Mat4 armLocal() {
    return translation(Vec3{1.0F, 0.0F, 0.0F}) *
           math::toMat4(math::angleAxis(math::radians(90.0F), Vec3{0.0F, 0.0F, 1.0F}));
}

Mat4 hatLocal() {
    return translation(Vec3{0.0F, 0.5F, 0.0F});
}

// What the test model's data holds; a test changes it to break the model.
struct ModelData {
    std::vector<f32> bodyWeights{2.0F, 2.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 3.0F, 0.0F, 0.0F};
    std::vector<u16> bodyIndices{0, 1, 2};
    std::vector<f32> translationTimes{0.0F, 0.5F, 1.25F};
};

// A model as glTF saves it: its JSON, which names its buffer "hero.bin", and that buffer.
struct Model {
    std::string json;
    std::vector<std::byte> bin;
};

Model makeModel(const ModelData& data = {}) {
    Buffer buffer;
    const u32 bodyPositions =
        buffer.add(std::vector<f32>{0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F}, 3, "VEC3", kFloat);
    const u32 bodyUvs = buffer.add(std::vector<f32>{0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F}, 3, "VEC2", kFloat);
    // Entries of the skin's joints: 0 is 'arm', 1 is 'root'.
    const u32 bodyJoints =
        buffer.add(std::vector<u16>{0, 1, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0}, 3, "VEC4", kUnsignedShort);
    const u32 bodyWeights = buffer.add(data.bodyWeights, 3, "VEC4", kFloat);
    const u32 bodyIndices = buffer.add(data.bodyIndices, data.bodyIndices.size(), "SCALAR", kUnsignedShort);
    const u32 hatPositions = buffer.add(
        std::vector<f32>{-0.5F, 0.0F, 0.0F, 0.5F, 0.0F, 0.0F, 0.0F, 0.5F, 0.0F}, 3, "VEC3", kFloat);
    // The inverse bind matrices of the skin's entries, 'arm' then 'root'.
    const u32 inverseBinds = static_cast<u32>(buffer.accessors.size());
    buffer.addMatrices(
        {math::inverse(armature() * rootLocal() * armLocal()), math::inverse(armature() * rootLocal())});
    const u32 rotationTimes = buffer.add(std::vector<f32>{0.0F, 1.0F}, 2, "SCALAR", kFloat);
    const u32 rotations =
        buffer.add(std::vector<f32>{0.0F, 0.0F, 0.0F, 2.0F, 0.0F, 0.0F, 1.0F, 1.0F}, 2, "VEC4", kFloat);
    const u32 translationTimes =
        buffer.add(data.translationTimes, data.translationTimes.size(), "SCALAR", kFloat);
    const u32 translations =
        buffer.add(std::vector<f32>{0.0F, 1.0F, 0.0F, 0.0F, 1.5F, 0.0F, 0.0F, 1.0F, 0.0F}, 3, "VEC3", kFloat);

    Model model;
    model.bin = buffer.bytes;
    model.json = std::format(
        R"({{"asset":{{"version":"2.0","generator":"test"}},
"scene":0,
"scenes":[{{"nodes":[0]}}],
"nodes":[
 {{"name":"Armature","scale":[2,2,2],"children":[3,1]}},
 {{"name":"root","translation":[0,1,0],"children":[2]}},
 {{"name":"arm","translation":[1,0,0],"rotation":[0,0,0.70710678,0.70710678],"children":[4]}},
 {{"name":"body","mesh":0,"skin":0}},
 {{"name":"hat","mesh":1,"translation":[0,0.5,0]}}],
"skins":[{{"joints":[2,1],"inverseBindMatrices":{}}}],
"meshes":[
 {{"name":"body","primitives":[{{"attributes":{{"POSITION":{},"TEXCOORD_0":{},"JOINTS_0":{},"WEIGHTS_0":{}}},"indices":{},"material":0}}]}},
 {{"name":"hat","primitives":[{{"attributes":{{"POSITION":{}}}}}]}}],
"materials":[{{"pbrMetallicRoughness":{{"baseColorFactor":[1,0.5,0.25,1],"baseColorTexture":{{"index":0}}}}}}],
"textures":[{{"source":0}}],
"images":[{{"uri":"textures/body%20skin.png"}}],
"animations":[{{"name":"walk",
 "channels":[{{"sampler":0,"target":{{"node":2,"path":"rotation"}}}},{{"sampler":1,"target":{{"node":1,"path":"translation"}}}}],
 "samplers":[{{"input":{},"output":{}}},{{"input":{},"output":{},"interpolation":"STEP"}}],
 "extras":{{"events":[{{"t":0.5,"name":"step"}},{{"t":0.25,"name":"lift"}}]}}}}],
"buffers":[{{"uri":"hero.bin","byteLength":{}}}],
"bufferViews":[{}],
"accessors":[{}]}})",
        inverseBinds, bodyPositions, bodyUvs, bodyJoints, bodyWeights, bodyIndices, hatPositions,
        rotationTimes, rotations, translationTimes, translations, buffer.bytes.size(), joined(buffer.views),
        joined(buffer.accessors));
    return model;
}

// `text` with `from` replaced by `to`, which must occur in it.
std::string edited(std::string text, std::string_view from, std::string_view to) {
    const usize at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

// Parses `json` as kModelPath, with `bin` as assets://characters/hero.bin.
Result<GltfModel> parse(std::string_view json, const std::vector<std::byte>& bin) {
    return parseGltfModel(
        bytesOf(json), kModelPath, [&](std::string_view path) -> Result<std::vector<std::byte>> {
            if (path != "assets://characters/hero.bin") {
                return fail(ErrorCode::NotFound, Module::Platform, "File '{}' not found", path);
            }
            return bin;
        });
}

Error parseError(std::string_view json, const std::vector<std::byte>& bin = makeModel().bin) {
    const Result<GltfModel> model = parse(json, bin);
    REQUIRE_FALSE(model.has_value());
    return model.error();
}

// A .glb of `model`: its JSON, with the buffer in the binary chunk, then that chunk.
std::vector<std::byte> glbOf(const Model& model) {
    std::string json = edited(model.json, R"("uri":"hero.bin",)", "");
    while (json.size() % 4 != 0) {
        json.push_back(' ');
    }
    std::vector<std::byte> bin = model.bin;
    while (bin.size() % 4 != 0) {
        bin.push_back(std::byte{0});
    }
    std::vector<std::byte> file;
    const auto put = [&](u32 value) {
        const usize at = file.size();
        file.resize(at + 4);
        std::memcpy(file.data() + at, &value, 4);
    };
    put(0x46546C67U);
    put(2);
    put(static_cast<u32>(12 + 8 + json.size() + 8 + bin.size()));
    put(static_cast<u32>(json.size()));
    put(0x4E4F534AU);
    const std::vector<std::byte> jsonBytes = bytesOf(json);
    file.insert(file.end(), jsonBytes.begin(), jsonBytes.end());
    put(static_cast<u32>(bin.size()));
    put(0x004E4942U);
    file.insert(file.end(), bin.begin(), bin.end());
    return file;
}

// The model-space transform of each joint in the rest pose, from the joints alone.
std::vector<Mat4> restPose(const GltfModel& model) {
    std::vector<Mat4> world(model.joints.size());
    for (usize index = 0; index < model.joints.size(); ++index) {
        const GltfJoint& joint = model.joints[index];
        const Mat4 local = joint.parentOffset * translation(joint.translation) *
                           math::toMat4(joint.rotation) * scaling(joint.scale);
        world[index] = joint.parent == kNoGltfJoint ? local : world[joint.parent] * local;
    }
    return world;
}

// Where `vertex` of `model` is in the rest pose, skinned as the engine skins it.
Vec3 skinned(const GltfModel& model, const GltfVertex& vertex) {
    const std::vector<Mat4> world = restPose(model);
    Vec4 position{0.0F};
    for (usize i = 0; i < 4; ++i) {
        const u16 joint = vertex.joints[i];
        position += vertex.weights[static_cast<i32>(i)] *
                    (world[joint] * model.joints[joint].inverseBind * Vec4{vertex.position, 1.0F});
    }
    return Vec3{position};
}

void checkVec3(const Vec3& actual, const Vec3& expected) {
    CHECK(actual.x == Approx(expected.x).margin(1e-5));
    CHECK(actual.y == Approx(expected.y).margin(1e-5));
    CHECK(actual.z == Approx(expected.z).margin(1e-5));
}

void checkModel(const GltfModel& model) {
    REQUIRE(model.joints.size() == 2);
    const GltfJoint& root = model.joints[0]; // parents first, though the skin lists 'arm' first
    const GltfJoint& arm = model.joints[1];
    CHECK(root.name == "root");
    CHECK(root.parent == kNoGltfJoint);
    CHECK(root.parentOffset == armature()); // the armature is not a joint
    checkVec3(root.translation, Vec3{0.0F, 1.0F, 0.0F});
    CHECK(arm.name == "arm");
    CHECK(arm.parent == 0);
    CHECK(arm.parentOffset == Mat4{1.0F});
    CHECK(arm.rotation.z == Approx(0.70710678F));
    CHECK(model.findJoint("arm") == 1U);
    CHECK_FALSE(model.findJoint("leg").has_value());
    const std::vector<Mat4> rest = restPose(model);
    checkVec3(Vec3{rest[1] * arm.inverseBind * Vec4{1.0F, 2.0F, 0.0F, 1.0F}}, Vec3{1.0F, 2.0F, 0.0F});

    REQUIRE(model.parts.size() == 2);
    const GltfPart& body = model.parts[0];
    CHECK(body.name == "body");
    REQUIRE(body.vertices.size() == 3);
    CHECK(body.indices == std::vector<u32>{0, 1, 2});
    CHECK(body.vertices[0].joints == std::array<u16, 4>{1, 0, 1, 1}); // entries remapped to joints
    CHECK(body.vertices[0].weights == Vec4{0.5F, 0.5F, 0.0F, 0.0F});  // normalized
    CHECK(body.vertices[2].joints[1] == 0);
    CHECK(body.vertices[2].weights == Vec4{0.0F, 1.0F, 0.0F, 0.0F});
    CHECK(body.vertices[1].uv == Vec2{1.0F, 0.0F});
    CHECK(body.color == Color{.r = 1.0F, .g = 0.5F, .b = 0.25F, .a = 1.0F});
    CHECK(body.image == 0U);
    // A skinned vertex at rest is where the bind pose puts it.
    checkVec3(skinned(model, body.vertices[1]), Vec3{1.0F, 0.0F, 0.0F});

    const GltfPart& hat = model.parts[1];
    CHECK(hat.name == "hat");
    CHECK(hat.indices == std::vector<u32>{0, 1, 2}); // no indices: the vertices in order
    CHECK(hat.color == Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F});
    CHECK_FALSE(hat.image.has_value());
    // The cutout part follows 'arm' and, at rest, sits where its node puts it.
    CHECK(hat.vertices[0].joints[0] == 1);
    CHECK(hat.vertices[0].weights == Vec4{1.0F, 0.0F, 0.0F, 0.0F});
    const Mat4 hatModel = armature() * rootLocal() * armLocal() * hatLocal();
    checkVec3(skinned(model, hat.vertices[2]), Vec3{hatModel * Vec4{0.0F, 0.5F, 0.0F, 1.0F}});

    REQUIRE(model.images.size() == 1);
    CHECK(model.images[0].path == "assets://characters/textures/body skin.png");
    CHECK(model.images[0].bytes.empty());

    REQUIRE(model.animations.size() == 1);
    const GltfAnimation* walk = model.findAnimation("walk");
    REQUIRE(walk != nullptr);
    CHECK(model.findAnimation("run") == nullptr);
    CHECK(walk->duration == 1.25F);
    REQUIRE(walk->channels.size() == 2);
    const GltfChannel& turn = walk->channels[0];
    CHECK(turn.joint == 1);
    CHECK(turn.path == GltfChannelPath::Rotation);
    CHECK(turn.interpolation == GltfInterpolation::Linear);
    CHECK(turn.times == std::vector<f32>{0.0F, 1.0F});
    CHECK(turn.values[0] == Vec4{0.0F, 0.0F, 0.0F, 1.0F}); // normalized, x y z w
    CHECK(turn.values[1].z == Approx(0.70710678F));
    const GltfChannel& bob = walk->channels[1];
    CHECK(bob.joint == 0);
    CHECK(bob.path == GltfChannelPath::Translation);
    CHECK(bob.interpolation == GltfInterpolation::Step);
    CHECK(bob.values[1] == Vec4{0.0F, 1.5F, 0.0F, 0.0F});
    REQUIRE(walk->events.size() == 2);
    CHECK(walk->events[0].name == "lift"); // sorted by time
    CHECK(walk->events[1].time == 0.5F);
}

} // namespace

TEST_CASE("glTF: a skinned character loads with its joints, parts and animations", "[assets][gltf]") {
    const Model model = makeModel();
    const Result<GltfModel> loaded = parse(model.json, model.bin);
    REQUIRE(loaded.has_value());
    checkModel(loaded.value());
}

TEST_CASE("glTF: a .glb and a buffer in a data URI load as the .gltf does", "[assets][gltf]") {
    const Model model = makeModel();
    SECTION(".glb") {
        const Result<GltfModel> loaded = parseGltfModel(glbOf(model), kModelPath);
        REQUIRE(loaded.has_value());
        checkModel(loaded.value());
    }
    SECTION("data URI") {
        const std::string json =
            edited(model.json, R"("uri":"hero.bin")",
                   std::format(R"("uri":"data:application/octet-stream;base64,{}")", base64(model.bin)));
        const Result<GltfModel> loaded = parseGltfModel(bytesOf(json), kModelPath);
        REQUIRE(loaded.has_value());
        checkModel(loaded.value());
    }
    SECTION("an image in a data URI or in the binary chunk keeps its bytes") {
        const std::string json = edited(model.json, R"({"uri":"textures/body%20skin.png"})",
                                        R"({"uri":"data:image/png;base64,iVBORw=="})");
        const Result<GltfModel> loaded = parse(json, model.bin);
        REQUIRE(loaded.has_value());
        CHECK(loaded->images[0].mimeType == "image/png");
        CHECK(loaded->images[0].bytes.size() == 4);
        CHECK(loaded->images[0].path.empty());

        const std::string inBuffer = edited(model.json, R"({"uri":"textures/body%20skin.png"})",
                                            R"({"bufferView":0,"mimeType":"image/png"})");
        const Result<GltfModel> fromView = parse(inBuffer, model.bin);
        REQUIRE(fromView.has_value());
        CHECK(fromView->images[0].bytes.size() == 36); // the bytes of buffer view 0
    }
}

TEST_CASE("glTF: the loader reads the model and its buffer through the mount points", "[assets][gltf]") {
    const Model model = makeModel();
    test::MemoryFileSystem files;
    files.addTextFile("/game/assets/characters/hero.gltf", model.json);
    files.addFile("/game/assets/characters/hero.bin", model.bin);
    files.addFile("/game/assets/characters/hero.glb", glbOf(model));
    MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));
    AssetRegistry registry{{.mounts = &mounts}};
    registry.registerLoader<GltfModel>(std::make_unique<GltfModelLoader>());

    const Asset<GltfModel> gltf = registry.load<GltfModel>(std::string(kModelPath));
    REQUIRE(gltf.isLoaded());
    CHECK(gltf.get().joints.size() == 2);
    const Asset<GltfModel> glb = registry.load<GltfModel>("assets://characters/hero.glb");
    REQUIRE(glb.isLoaded());
    CHECK(glb.get().parts.size() == 2);
}

TEST_CASE("glTF: unsupported features fail with errors that name them", "[assets][gltf]") {
    const std::string json = makeModel().json;
    const auto unsupported = [](std::string_view text, std::string_view expected) {
        const Error error = parseError(text);
        CHECK(error.code == ErrorCode::Unsupported);
        CHECK_THAT(error.message, ContainsSubstring(std::string(expected)));
        CHECK_THAT(error.message, ContainsSubstring(std::string(kModelPath)));
    };
    unsupported(edited(json, R"("version":"2.0")", R"("version":"1.0")"), "glTF 1.0 is not supported");
    unsupported(
        edited(json, R"("asset":{)", R"("extensionsRequired":["KHR_draco_mesh_compression"],"asset":{)"),
        "it requires extensions: KHR_draco_mesh_compression");
    unsupported(edited(json, R"("skins":[{"joints":[2,1],"inverseBindMatrices":6}])", R"("skins":[])"),
                "the model has no skin");
    unsupported(edited(json, R"("skins":[)", R"("skins":[{"joints":[1]},)"), "the model has 2 skins");
    unsupported(edited(json, R"({"attributes":{"POSITION":0)", R"({"mode":1,"attributes":{"POSITION":0)"),
                "mesh 'body': primitive mode 1 is not supported");
    unsupported(
        edited(json, R"({"attributes":{"POSITION":0)", R"({"targets":[{}],"attributes":{"POSITION":0)"),
        "mesh 'body': morph targets are not supported");
    unsupported(edited(json, R"("JOINTS_0")", R"("JOINTS_1":2,"JOINTS_0")"),
                "mesh 'body': more than four joints per vertex");
    unsupported(edited(json, R"({"bufferView":0,)", R"({"sparse":{},"bufferView":0,)"),
                "mesh 'body': POSITION (accessor 0): sparse accessors are not supported");
    unsupported(edited(json, R"("mesh":0,"skin":0)", R"("mesh":0)"),
                "node 'body': a mesh that is neither skinned nor under a joint");
    unsupported(edited(json, R"("interpolation":"STEP")", R"("interpolation":"CUBICSPLINE")"),
                "animation 'walk': channel 1: cubic spline keys are not supported");
    unsupported(edited(json, R"("path":"rotation")", R"("path":"weights")"),
                "animation 'walk': channel 0: morph target weights are not supported");
    unsupported(edited(json, R"("node":2,"path":"rotation")", R"("node":4,"path":"rotation")"),
                "it moves node 'hat', which is not a joint of the skin");
    unsupported(
        edited(json, R"("uri":"textures/body%20skin.png")", R"("uri":"https://example.com/skin.png")"),
        "image 0: only files next to the model and data URIs can be read");
    unsupported(edited(json, R"("uri":"textures/body%20skin.png")", R"("uri":"data:image/png,abc")"),
                "image 0: a data URI must be base64");
    unsupported(edited(json, R"("name":"arm","translation":[1,0,0],"rotation":[0,0,0.70710678,0.70710678])",
                       R"("name":"arm","matrix":[1,0,0,0,0,1,0,0,0,0,1,0,1,0,0,1])"),
                "joint 'arm' has a matrix");
}

TEST_CASE("glTF: broken data fails with errors that name the part, the accessor or the key",
          "[assets][gltf]") {
    const Model model = makeModel();
    const auto broken = [](const Error& error, std::string_view expected) {
        CHECK(error.code == ErrorCode::InvalidData);
        CHECK_THAT(error.message, ContainsSubstring(std::string(expected)));
    };
    broken(parseError(edited(model.json, R"("count":3,"type":"VEC3")", R"("count":300,"type":"VEC3")")),
           "mesh 'body': POSITION (accessor 0): 300 elements do not fit its buffer view");
    broken(parseError(edited(model.json, R"("JOINTS_0":2)", R"("JOINTS_0":3)")),
           "mesh 'body': JOINTS_0 (accessor 3): component type 5126 is not allowed here");
    broken(parseError(edited(model.json, R"("POSITION":0)", R"("POSITION":40)")),
           "mesh 'body': POSITION: 'POSITION' is 40, but the file has");
    broken(parseError(edited(model.json, R"("joints":[2,1],"inverseBindMatrices":6)", R"("joints":[2])")),
           "mesh 'body': vertex 0 names joint 1, but the skin has 1");
    broken(parseError(edited(model.json, R"("joints":[2,1])", R"("joints":[2,2])")),
           "joint 'arm' is listed twice");
    broken(parseError(edited(model.json, R"("children":[2])", R"("children":[2,4])")), "has two parents");
    broken(parseError(edited(model.json, R"("byteLength":)", R"("byteLength":9999999,"x":)")),
           "buffer 0: says it has 9999999 bytes");
    broken(parseError(
               edited(model.json, R"("rotation":[0,0,0.70710678,0.70710678])", R"("rotation":[0,0,0,0])")),
           "node 'arm': 'rotation' is not a quaternion");

    ModelData noWeight;
    noWeight.bodyWeights[4] = 0.0F;
    const Model weightless = makeModel(noWeight);
    broken(parseError(weightless.json, weightless.bin), "mesh 'body': vertex 1 has no weight");

    ModelData badIndex;
    badIndex.bodyIndices = {0, 1, 3};
    const Model outOfRange = makeModel(badIndex);
    broken(parseError(outOfRange.json, outOfRange.bin), "mesh 'body': index 2 is 3, but it has 3 vertices");

    ModelData notTriangles;
    notTriangles.bodyIndices = {0, 1};
    const Model twoIndices = makeModel(notTriangles);
    broken(parseError(twoIndices.json, twoIndices.bin), "mesh 'body': 2 indices are not whole triangles");

    ModelData backwards;
    backwards.translationTimes = {0.0F, 0.75F, 0.5F};
    const Model unordered = makeModel(backwards);
    broken(parseError(unordered.json, unordered.bin),
           "animation 'walk': channel 1: key 2 is at 0.5 s; times must increase from 0");

    const std::string lateEvent =
        edited(model.json, R"({"t":0.5,"name":"step"})", R"({"t":2,"name":"step"})");
    broken(parseError(lateEvent), "event 'step' must have a time 't' from 0 to 1.25");

    SECTION("a missing buffer file names the buffer") {
        const Error error = parseError(edited(model.json, R"("uri":"hero.bin")", R"("uri":"other.bin")"));
        CHECK(error.code == ErrorCode::NotFound);
        CHECK_THAT(error.message,
                   ContainsSubstring("buffer 0: File 'assets://characters/other.bin' not found"));
    }
    SECTION("broken .glb files") {
        std::vector<std::byte> glb = glbOf(model);
        const auto glbError = [&](std::vector<std::byte> bytes) {
            const Result<GltfModel> loaded = parseGltfModel(bytes, kModelPath);
            REQUIRE_FALSE(loaded.has_value());
            return loaded.error();
        };
        broken(glbError({glb.begin(), glb.begin() + 16}), "the binary file is shorter than its header");
        std::vector<std::byte> cut(glb.begin(), glb.end() - 4);
        broken(glbError(cut), "the binary file says it has");
        std::vector<std::byte> version = glb;
        version[4] = std::byte{1};
        CHECK(glbError(version).code == ErrorCode::Unsupported);
        std::vector<std::byte> longChunk = glb;
        longChunk[12] = std::byte{0xFF};
        longChunk[13] = std::byte{0xFF};
        longChunk[14] = std::byte{0xFF};
        broken(glbError(longChunk), "chunk 0 runs past the end of the file");
    }
}
