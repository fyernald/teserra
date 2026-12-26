#pragma once

// Render extraction: what the scene's cameras see, copied from the ECS into the renderer's FramePacket in the
// Extract phase (docs/architecture/renderer.md#inputs-render-data-not-entities).

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/renderer/camera_data.hpp>
#include <teserra/renderer/chunk_mesh_cache.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/gpu_particles.hpp>
#include <teserra/renderer/renderer.hpp>
#include <teserra/renderer/text_layout.hpp>
#include <teserra/scene/light_shadows.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/shapes.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/text_markup.hpp>
#include <teserra/scene/tilemap.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::scene {

/// A chunk of the tilemap layer being extracted (RenderExtraction::chunkOrder).
struct ExtractedChunk {
    /// Its chunk coordinate (chunkOf()).
    IVec2 coord{0};
    /// Its tiles, in the layer.
    const TilemapChunk* chunk = nullptr;
    /// Its mesh, once a view sees it; nullptr while it is culled.
    const renderer::ChunkMesh* mesh = nullptr;
    /// How many of the mesh's quads are in the packet so far.
    u32 quadsInPacket = 0;
};

/// A run of a chunk's tiles in draw order that share a row (RenderExtraction::tileRows).
struct TileRun {
    /// The run's first tile, as an index into the draw order.
    u16 first = 0;
    /// The tiles in the run.
    u16 count = 0;
};

/// A view of a tool that replaces the cameras of a scene (RenderExtraction::toolView, #1020): an editor looks
/// around in a scene through it while the scene's own cameras stay as the game set them.
struct ToolView {
    /// What the view shows: its projection, clear color and viewport. Its target is not used: the view draws
    /// into the main scene target.
    renderer::Camera camera{};
    /// Where the view is in the world: the camera's model matrix, as a GlobalTransform has it.
    Mat4 world{1.0F};
    /// Whether the scene's UI is drawn over the view, as the game would show it.
    bool showUi = false;
    /// Whether the scene is drawn with its lights and darkness (AmbientLight, PointLight2D), as the game
    /// shows it; false shows every sprite in its own colors, without touching the scene's lights.
    bool lit = true;
};

/// The render data of a scene's frame; a resource of every scene's World. The App sets targetSize before
/// Extract and renders `packet` after it. The vectors keep their capacity, so a steady-state frame allocates
/// nothing.
struct RenderExtraction {
    /// Pixels of the main scene target, which cameras without a target of their own render into, set by the
    /// App every frame. While it is zero (no device, minimized window), nothing is extracted.
    UVec2 targetSize{0U};
    /// Where the render targets of cameras (Camera::target) come from, set by the App: their sizes give the
    /// views' aspect ratios. Cameras with a target are left out without it, or when their target is gone.
    const renderer::Renderer* renderer = nullptr;
    /// A view that replaces every Camera of the scene when set, by a tool (the App's GameView::camera): it is
    /// the frame's only view, its entity in `viewCameras` is null, and the cameras and their targets are left
    /// as they are. Cleared by nothing: the one who set it resets it.
    std::optional<ToolView> toolView;
    /// Whether the scene's own effects (PostProcess: bloom, color grade, vignette, chromatic aberration and
    /// distortion) are drawn, set by the App from its console variable `render.post` (#611). Fades and color
    /// vision are drawn either way.
    bool postEffects = true;
    /// The frame's views (one per Camera with a GlobalTransform) and visible sprites, refilled by every
    /// Extract. Views with the same Camera::order render in an unspecified order.
    renderer::FramePacket packet;
    /// The world-space bounds of each view in `packet.views`, in the same order: what sprites are culled
    /// against.
    std::vector<Aabb> viewBounds;
    /// The camera entity of each view in `packet.views`, in the same order: what viewPointToWorld() and
    /// worldToViewPoint() look up.
    std::vector<ecs::Entity> viewCameras;
    /// Visible sprites left out this frame because they were outside every view.
    usize culledSprites = 0;
    /// Visible lights left out this frame because they reached no view.
    usize culledLights = 0;
    /// Visible skinned models (SkinnedMeshRenderer) left out this frame because they were outside every view.
    usize culledMeshes = 0;

    /// The GPU particle pools of the scene's emitters (ParticleSimulation::Gpu), set by the App when its
    /// renderer draws GPU particles; without it, every emitter runs on the CPU.
    renderer::GpuParticlePoolCache* gpuParticles = nullptr;

    /// Where tilemap chunks are built, set by the App (its renderer's device); without one, tilemaps are not
    /// extracted.
    renderer::ChunkMeshCache* chunkMeshes = nullptr;
    /// Tilemap chunks left out this frame because they were outside every view.
    usize culledChunks = 0;
    /// Tilemap chunks built (new, changed or evicted) this frame.
    usize builtChunks = 0;
    /// The vertices of the chunk being built; reused.
    std::vector<renderer::SpriteVertex> chunkVertices;
    /// The chunks of the layer being extracted, in draw order; reused.
    std::vector<ExtractedChunk> chunkOrder;
    /// The rows of tiles of a chunk of the tilemap being extracted, for its y-sorted layers; reused.
    std::vector<TileRun> tileRows;
    /// The layout of the text being extracted; reused.
    renderer::TextLayout textLayout;
    /// The fonts the text being extracted is laid out in (its font, the fallbacks and the variants its markup
    /// uses): what `textLayout`'s glyphs index with PositionedGlyph::font. Reused.
    std::vector<const renderer::Font*> fontChain;
    /// The data of `fontChain`, in the same order. Reused.
    std::vector<const renderer::FontData*> fontDataChain;
    /// The text being extracted without its tags, and its runs, when it has Text::markup. Reused.
    MarkupResult textMarkup;
    /// The sizes and fonts of those runs, for the layout. Reused.
    std::vector<renderer::TextRun> textRuns;
    /// The tags that are not valid and were logged, so each is logged once.
    std::vector<std::string> reportedMarkup;
    /// The joints' skin matrices of the model being skinned (skinningSystem()); reused.
    std::vector<Mat4> skinMatrices;
    /// The points of the line or trail being drawn (shapeExtractionSystem()); reused.
    std::vector<StrokePoint> strokePoints;
    /// The edges of every visible LightOccluder2D in world units, gathered once a frame with a light that
    /// casts shadows; reused.
    std::vector<OccluderEdge> occluderEdges;
    /// The edges of `occluderEdges` that reach the light being extracted; reused.
    std::vector<OccluderEdge> lightEdges;
    /// The memory of lightVisibility(); reused.
    LightVisibilityScratch visibility;
    /// The points of the dash being drawn; reused.
    std::vector<StrokePoint> dashPoints;
};

/// `world` moved so that its translation's x and y are whole multiples of 1 / pixelsPerUnit.
[[nodiscard]] Mat4 snapToPixels(Mat4 world, f32 pixelsPerUnit) noexcept;

/// `world` moved so that the bottom-left corner of `sprite`'s quad lands on a whole multiple of
/// 1 / pixelsPerUnit in x and y.
[[nodiscard]] Mat4 snapSpriteToPixels(const SpriteRenderer& sprite, Mat4 world, f32 pixelsPerUnit) noexcept;

/// The name every scene's Schedule gives renderExtractionSystem(), for before()/after() constraints.
inline constexpr std::string_view kRenderExtractionSystemName = "teserra.render_extraction";

/// The extraction system, which every Scene runs in Extract. It clears the RenderExtraction resource, adds a
/// view for every entity with a Camera and a GlobalTransform, and a SpriteDrawItem for every visible
/// SpriteRenderer with a GlobalTransform whose bounds (spriteBounds()) intersect a view's bounds
/// (viewBounds()). With a chunk mesh cache, it also adds a TilemapChunkDrawItem for every chunk with tiles of
/// a visible TilemapRenderer's Tilemap whose bounds (chunkBounds()) intersect a view, building the chunk's
/// mesh when it is dirty, missing from the cache, or placed or drawn differently than when it was built,
/// and then clearing its dirty flag. Reads Camera, GlobalTransform, SpriteRenderer and TilemapRenderer and
/// the Time resource; writes Tilemap (dirty flags) and the RenderExtraction resource. The lines of the
/// world's renderer::DebugDrawList resource go into the packet's debugLines, and the list is cleared. With a
/// PixelSnap resource, sprites, orthographic cameras and tilemaps are placed on whole art pixels
/// (snapSpriteToPixels(), snapToPixels()).
void renderExtractionSystem(ecs::SystemContext& context);

/// The world-space box around everything a view can see: the corners of its frustum (or box, for an
/// orthographic camera), from the camera's inverseViewProjection.
[[nodiscard]] Aabb viewBounds(const renderer::CameraData& camera) noexcept;

/// The world-space box around the quad of `sprite` drawn at `world`.
[[nodiscard]] Aabb spriteBounds(const SpriteRenderer& sprite, const Mat4& world) noexcept;

/// The world-space box around chunk `chunkCoord` of `map` placed at `world`: around its tiles' boxes and
/// their art (Tilemap::tileBox(), Tilemap::tileArtBox()).
[[nodiscard]] Aabb chunkBounds(IVec2 chunkCoord, const Tilemap& map, const Mat4& world) noexcept;

} // namespace teserra::scene
