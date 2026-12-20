#include <teserra/scene/skinning.hpp>

#include <teserra/assets/image.hpp>
#include <teserra/core/assert.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/core/result.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/renderer/sprite_vertex.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/skeleton.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <string>

namespace teserra::scene {

using assets::GltfModel;
using assets::GltfPart;
using assets::GltfVertex;
using renderer::SpriteVertex;
using renderer::Texture;

namespace {

// The path of the white texture that parts without an image draw with.
constexpr std::string_view kWhiteTexturePath = "engine://textures/white";

assets::Asset<Texture> whiteTexture(assets::AssetRegistry& registry, rhi::Device& device) {
    return registry.load<Texture>(kWhiteTexturePath, [&]() -> Result<Texture> {
        constexpr std::array<std::byte, 4> kWhite{std::byte{0xFF}, std::byte{0xFF}, std::byte{0xFF},
                                                  std::byte{0xFF}};
        return Texture::create(device, UVec2{1U}, kWhite, rhi::Format::Rgba8Srgb, kWhiteTexturePath);
    });
}

assets::Asset<Texture> imageTexture(const assets::GltfImage& image, usize index, std::string_view modelPath,
                                    assets::AssetRegistry& registry, rhi::Device& device) {
    if (!image.path.empty()) {
        return registry.load<Texture>(image.path);
    }
    const std::string path = std::string(modelPath) + "#image" + std::to_string(index);
    return registry.load<Texture>(path, [&]() -> Result<Texture> {
        TESERRA_TRY_ASSIGN(const assets::ImageData decoded, assets::decodeImage(image.bytes));
        return Texture::create(device, UVec2{decoded.width, decoded.height}, decoded.pixels,
                               rhi::Format::Rgba8Srgb, path);
    });
}

// The color of the parts' vertices: `color` times `tint`, channel by channel.
Color multiply(const Color& color, const Color& tint) noexcept {
    return {.r = color.r * tint.r, .g = color.g * tint.g, .b = color.b * tint.b, .a = color.a * tint.a};
}

// Where `vertex` is in world space: its bind-pose position moved by each of its joints' skin matrices, by
// weight. Weights of 0 are skipped, so a rigid part (one joint, weight 1) costs one matrix product.
Vec3 skinned(const GltfVertex& vertex, const std::vector<Mat4>& skin) noexcept {
    const Vec4 position{vertex.position, 1.0F};
    Vec4 moved{0.0F};
    for (i32 index = 0; index < 4; ++index) {
        const f32 weight = vertex.weights[index];
        if (weight != 0.0F) {
            moved += weight * (skin[vertex.joints[static_cast<usize>(index)]] * position);
        }
    }
    return Vec3{moved};
}

void grow(Aabb& box, const Vec3& point) noexcept {
    box.min = Vec3{std::min(box.min.x, point.x), std::min(box.min.y, point.y), std::min(box.min.z, point.z)};
    box.max = Vec3{std::max(box.max.x, point.x), std::max(box.max.y, point.y), std::max(box.max.z, point.z)};
}

} // namespace

std::vector<assets::Asset<Texture>> gltfPartTextures(const GltfModel& model, std::string_view modelPath,
                                                     assets::AssetRegistry& registry, rhi::Device& device) {
    std::vector<assets::Asset<Texture>> images(model.images.size());
    assets::Asset<Texture> white;
    std::vector<assets::Asset<Texture>> textures;
    textures.reserve(model.parts.size());
    for (const GltfPart& part : model.parts) {
        if (!part.image) {
            if (white.isNull()) {
                white = whiteTexture(registry, device);
            }
            textures.push_back(white);
            continue;
        }
        const usize index = *part.image;
        TESERRA_ASSERT(index < images.size(), "a part names an image of its model");
        if (images[index].isNull()) {
            images[index] = imageTexture(model.images[index], index, modelPath, registry, device);
        }
        textures.push_back(images[index]);
    }
    return textures;
}

void skinningSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    RenderExtraction& extraction = context.resource<RenderExtraction>();
    if (extraction.viewBounds.empty()) {
        return; // nothing to draw into this frame
    }
    const AccessibilitySettings* const access = context.tryResource<const AccessibilitySettings>();
    const f32 flashShare = access != nullptr ? access->flash : 1.0F;
    renderer::FramePacket& packet = extraction.packet;
    std::vector<Mat4>& skin = extraction.skinMatrices;
    for (const auto& [entity, skeleton, mesh, global] :
         context.view<const Skeleton, const SkinnedMeshRenderer, const GlobalTransform>()) {
        if (!mesh.visible || !skeleton.model.isReady()) {
            continue;
        }
        const GltfModel& model = skeleton.model.get();
        if (skeleton.bound != &model || skeleton.joints.size() != model.joints.size()) {
            continue; // not posed yet
        }
        // One matrix per joint, from the bind pose to world space: the joint's inverse bind, its posed
        // transform in the model, then the entity's.
        skin.resize(model.joints.size()); // grows once, then keeps its capacity
        for (usize joint = 0; joint < skin.size(); ++joint) {
            skin[joint] = global.matrix * skeleton.joints[joint] * model.joints[joint].inverseBind;
        }

        Color flash = mesh.flash;
        flash.a *= flashShare;
        const std::array<u8, 4> flashBytes = renderer::unorm8(flash);
        const YSort* const ySort = context.tryGet<const YSort>(entity);
        const f32 sortDepth =
            ySort != nullptr ? ySortDepth(global.matrix[3].y + ySort->offset) : mesh.sortDepth;
        const usize firstMesh = packet.meshes.size();
        const usize firstVertex = packet.meshVertices.size();
        const usize firstIndex = packet.meshIndices.size();
        constexpr f32 kMax = std::numeric_limits<f32>::max();
        Aabb bounds{.min = Vec3{kMax}, .max = Vec3{-kMax}};
        for (usize index = 0; index < model.parts.size(); ++index) {
            const GltfPart& part = model.parts[index];
            if (index >= mesh.textures.size() || !mesh.textures[index].isReady() || part.indices.size() < 3) {
                continue;
            }
            const std::array<u8, 4> color = renderer::unorm8(multiply(part.color, mesh.tint));
            const auto partVertex = static_cast<u32>(packet.meshVertices.size());
            for (const GltfVertex& vertex : part.vertices) {
                const Vec3 position = skinned(vertex, skin);
                grow(bounds, position);
                packet.meshVertices.push_back(
                    SpriteVertex{.position = position, .uv = vertex.uv, .color = color, .flash = flashBytes});
            }
            const auto partIndex = static_cast<u32>(packet.meshIndices.size());
            packet.meshIndices.insert(packet.meshIndices.end(), part.indices.begin(), part.indices.end());
            packet.meshes.push_back({
                .firstVertex = partVertex,
                .vertexCount = static_cast<u32>(part.vertices.size()),
                .firstIndex = partIndex,
                .indexCount = static_cast<u32>(part.indices.size()),
                .texture = mesh.textures[index].get().handle(),
                .blend = mesh.blend,
                .layer = mesh.layer,
                .sortDepth = sortDepth,
            });
        }
        if (packet.meshes.size() == firstMesh) {
            continue;
        }
        const bool seen = std::ranges::any_of(
            extraction.viewBounds, [&](const Aabb& view) { return math::intersects(bounds, view); });
        if (!seen) {
            // Outside every view: take its parts back out, keeping the storage.
            packet.meshes.resize(firstMesh);
            packet.meshVertices.resize(firstVertex);
            packet.meshIndices.resize(firstIndex);
            ++extraction.culledMeshes;
        }
    }
}

} // namespace teserra::scene
