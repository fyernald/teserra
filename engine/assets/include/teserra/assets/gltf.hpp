#pragma once

// glTF 2.0 models for 2D skeletal animation (docs/architecture/assets.md#gltf-models, ADR-0038): a character
// made in Blender or another glTF tool, read as `.glb` or as `.gltf` with its buffers and images in other
// files or in base64 data URIs. This is the model as glTF describes it, in glTF's units (right-handed, +Y up,
// as the engine's world): the joints of its skin, the parts that follow them and the animations of the
// joints. The scene layer poses and draws it.
//
//   registry.registerLoader<GltfModel>(std::make_unique<GltfModelLoader>());
//   Asset<GltfModel> hero = registry.load<GltfModel>("assets://characters/hero.glb");
//
// What a 2D character needs is read: one skin, triangle meshes with positions, texture coordinates, joints
// and weights, a material's base color texture and factor, and animations of the joints' translation,
// rotation and scale with step or linear keys. A mesh with no skin under a joint follows that joint
// (cutout animation). Anything else that changes the result fails the load with an Error that names it
// (morph targets, cubic spline keys, sparse accessors, more than four joints per vertex, a second skin);
// what does not (cameras, lights, normals, samplers) is ignored.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <array>
#include <cstddef>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::assets {

/// The parent of a joint that has none in the skin.
inline constexpr u32 kNoGltfJoint = std::numeric_limits<u32>::max();

/// A joint (bone) of a model's skin. Joints are in an order where a parent comes before its children.
struct GltfJoint {
    /// The node's name, or "joint <index>".
    std::string name{};
    /// The index of the parent joint, or kNoGltfJoint for a root.
    u32 parent = kNoGltfJoint;
    /// The transforms of the nodes between the parent joint (or the scene's root) and this joint that are
    /// not joints, such as the armature of a Blender export; identity when there are none.
    Mat4 parentOffset{1.0F};
    /// The rest pose relative to `parentOffset`: the node's translation, rotation and scale.
    Vec3 translation{0.0F};
    /// The rest rotation, normalized.
    Quat rotation{1.0F, 0.0F, 0.0F, 0.0F};
    /// The rest scale.
    Vec3 scale{1.0F};
    /// From model space to the joint's space in the bind pose.
    Mat4 inverseBind{1.0F};
};

/// A vertex of a part: where it is in the bind pose and the joints that move it.
struct GltfVertex {
    /// The position in model space in the bind pose.
    Vec3 position{0.0F};
    /// Texture coordinates, (0, 0) at the image's top left as in glTF and the engine.
    Vec2 uv{0.0F};
    /// Indices into GltfModel::joints.
    std::array<u16, 4> joints{};
    /// How much each joint moves the vertex; they add up to 1.
    Vec4 weights{1.0F, 0.0F, 0.0F, 0.0F};
};

/// An image of a model: a file next to it, or bytes stored in it.
struct GltfImage {
    /// The image's virtual path, resolved against the model's file; empty for an image stored in the model.
    std::string path{};
    /// The encoded image (PNG or JPEG) stored in the model; empty for an image in a file.
    std::vector<std::byte> bytes{};
    /// "image/png" or "image/jpeg" for stored bytes; as the file says for a path, often empty.
    std::string mimeType{};
};

/// A triangle mesh that follows the skin: a primitive of a skinned mesh, or of a mesh under a joint, whose
/// vertices are then weighted 1 to that joint.
struct GltfPart {
    /// The mesh's name, or "mesh <index>", with "/<primitive index>" after it when the mesh has more than one
    /// primitive.
    std::string name{};
    /// The part's vertices, in the order the indices name them.
    std::vector<GltfVertex> vertices{};
    /// Three per triangle, counter-clockwise, each less than vertices.size().
    std::vector<u32> indices{};
    /// The material's base color factor (linear), white without a material.
    Color color{1.0F, 1.0F, 1.0F, 1.0F};
    /// The material's base color texture as an index into GltfModel::images; none for an untextured part.
    std::optional<u32> image{};
};

/// What a channel of an animation moves.
enum class GltfChannelPath : u8 {
    Translation,
    Rotation,
    Scale,
};

/// How a channel's value goes from one key to the next.
enum class GltfInterpolation : u8 {
    Linear, ///< Linearly, and rotations by spherical interpolation.
    Step,   ///< Not at all: each key holds until the next.
};

/// The keys of one joint's translation, rotation or scale.
struct GltfChannel {
    /// An index into GltfModel::joints.
    u32 joint = 0;
    /// What the channel moves.
    GltfChannelPath path = GltfChannelPath::Translation;
    /// How its value goes between keys.
    GltfInterpolation interpolation = GltfInterpolation::Linear;
    /// Seconds, increasing.
    std::vector<f32> times{};
    /// One per time: x, y, z (and 0) for a translation or scale; a unit quaternion as x, y, z, w (glTF's
    /// order) for a rotation.
    std::vector<Vec4> values{};
};

/// A moment of an animation that game code reacts to, such as a footstep.
struct GltfEvent {
    /// Seconds from the animation's start, at most its duration.
    f32 time = 0.0F;
    /// What happens, as the game code knows it ("footstep").
    std::string name{};
};

/// An animation of the skin's joints.
struct GltfAnimation {
    /// The animation's name, or "animation <index>".
    std::string name{};
    /// The time of its last key, in seconds.
    f32 duration = 0.0F;
    /// One per joint and what it moves.
    std::vector<GltfChannel> channels{};
    /// From the animation's `extras.events` (`[{"t": 0.2, "name": "footstep"}]`), by time.
    std::vector<GltfEvent> events{};
};

/// A skinned model as glTF describes it. Parts are in the file's order: the nodes of its scene depth first,
/// each mesh's primitives in order.
struct GltfModel {
    /// The skin's joints, parents first.
    std::vector<GltfJoint> joints{};
    /// The parts, in the order they draw.
    std::vector<GltfPart> parts{};
    /// The images the parts' materials name.
    std::vector<GltfImage> images{};
    /// The animations of the joints.
    std::vector<GltfAnimation> animations{};

    /// The index of the joint named `name`, or std::nullopt.
    [[nodiscard]] std::optional<u32> findJoint(std::string_view name) const noexcept;
    /// The animation named `name`, or nullptr.
    [[nodiscard]] const GltfAnimation* findAnimation(std::string_view name) const noexcept;
};

/// Reads other files by virtual path: the buffers and images next to a `.gltf`.
using GltfFileReader = std::function<Result<std::vector<std::byte>>(std::string_view virtualPath)>;

/// Reads a model from the bytes of a `.glb` or `.gltf` file at `modelPath`, which is used to resolve the
/// paths of its buffers and images and to name it in errors; `readFile` reads its buffers, and may be empty
/// for a model that names no other file. Errors: InvalidData for a file that is not glTF 2.0 or breaks its
/// rules (an index out of range, a buffer shorter than it says, an accessor outside its buffer view, a node
/// with two parents, keys out of order); Unsupported for what the reader does not do (see above). Errors name
/// the model and the node, mesh, accessor or animation.
[[nodiscard]] Result<GltfModel> parseGltfModel(std::span<const std::byte> bytes, std::string_view modelPath,
                                               const GltfFileReader& readFile = {});

/// Loads glTF models (`.glb`, `.gltf`) through the registry, reading external buffers through the mount
/// points. The App registers it with the engine's other asset loaders.
class GltfModelLoader final : public AssetLoader<GltfModel> {
public:
    /// "GltfModel".
    [[nodiscard]] std::string_view typeName() const override { return "GltfModel"; }
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<GltfModel> load(AssetLoadContext& context,
                                         std::span<const std::byte> bytes) override;
    /// Parses the file and the buffers it names, for a load in the background.
    [[nodiscard]] Result<PreparedAsset> prepare(const AssetPrepareContext& context,
                                                std::span<const std::byte> bytes) const override;

private:
    static constexpr std::array<std::string_view, 2> kExtensions{"glb", "gltf"};
};

} // namespace teserra::assets
