#pragma once

// Lines, polygons and trails drawn as part of the game, not as debug aids (docs/architecture/ecs.md#shapes,
// part of #591): a laser or a rope (LineRenderer), a filled area (PolygonRenderer) and a ribbon that follows
// a moving entity (TrailRenderer). Each is a mesh of the sprite pass, so it sorts with the sprites by layer
// and depth, blends like them and is lit like them.
//
//   const Asset<Texture> white = renderer::whiteTexture(app.assets(), app.device());
//   level.add<LineRenderer>(laser, LineRenderer{
//       .points = {{0.0F, 0.0F}, {8.0F, 0.0F}}, .width = 0.2F, .color = red, .texture = white});
//   level.add<TrailRenderer>(comet, TrailRenderer{.lifetime = 0.4F, .width = 0.5F, .texture = white});

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/sprite_vertex.hpp>
#include <teserra/scene/render_enum_names.hpp>

#include <span>
#include <string_view>
#include <vector>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// How a line turns a corner.
enum class LineJoin : u8 {
    Miter, ///< A sharp corner, cut like Bevel where it would reach past `miterLimit` half widths.
    Bevel, ///< The corner cut straight across.
    Round, ///< The corner rounded.
};

/// How a line that is not closed ends.
enum class LineCap : u8 {
    Butt,   ///< Square, at the end point.
    Square, ///< Square, half the width past the end point.
    Round,  ///< A half circle around the end point.
};

/// How a line's texture runs along it.
enum class LineTexture : u8 {
    Stretch, ///< Once over the whole length: U from 0 at the start to 1 at the end.
    Tile,    ///< Repeated every `width` along the length, for a rope or a chain; its texture needs "wrap":
             ///< "repeat" in its import settings.
};

/// The shape of a stroke: what appendStroke() makes of its points.
struct StrokeStyle {
    /// How the stroke turns its corners.
    LineJoin join = LineJoin::Miter;
    /// How an open stroke ends.
    LineCap cap = LineCap::Butt;
    /// The last point joins the first.
    bool closed = false;
    /// How far a miter corner may reach, in half widths, before it is cut like a bevel.
    f32 miterLimit = 4.0F;
};

/// One point of a stroke: where it is, how wide the stroke is there, its color and how far along the
/// texture's U it is.
struct StrokePoint {
    /// Where the stroke goes through.
    Vec2 position{0.0F};
    /// The stroke's full width there.
    f32 width = 0.1F;
    /// The vertices' color there, in linear values.
    Color color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The texture's U there.
    f32 u = 0.0F;
};

/// Draws a line through points: a laser, a rope, an outline. The points are in the entity's space, so its
/// Transform moves, turns and scales the line, its width included. The width and the color go from their
/// start to their end values along the length. Fewer than two separate points draw nothing.
struct LineRenderer {
    /// The points the line goes through, in the entity's space.
    std::vector<Vec2> points{};
    /// The width at the first point, in the entity's units.
    f32 width = 0.1F;
    /// The width at the last point.
    f32 endWidth = 0.1F;
    /// The color at the first point, multiplying the texture, in linear values.
    Color color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The color at the last point.
    Color endColor{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The last point joins the first; a closed line, which needs three points, has no caps.
    bool closed = false;
    /// How the line turns its corners.
    LineJoin join = LineJoin::Miter;
    /// How an open line ends.
    LineCap cap = LineCap::Butt;
    /// See StrokeStyle::miterLimit.
    f32 miterLimit = 4.0F;
    /// U runs along the line, V across it from the left side (0) to the right (1). A texture that is not
    /// ready draws nothing; renderer::whiteTexture() gives plain colors.
    assets::Asset<renderer::Texture> texture{};
    /// How the texture runs along the line.
    LineTexture textureMode = LineTexture::Stretch;
    /// The length of each dash along the line, in the entity's units; 0 (or a `gap` of 0) draws the line
    /// whole. Each dash ends as `cap` says and keeps the width, color and U of its place on the line. A
    /// pattern of more than kMaxLineDashes dashes draws the line whole.
    f32 dash = 0.0F;
    /// The length of the gap after each dash.
    f32 gap = 0.0F;
    /// How far along the line the pattern starts: a growing offset makes the dashes march along it.
    f32 dashOffset = 0.0F;
    /// How the line blends over what is drawn below it.
    renderer::SpriteBlend blend = renderer::SpriteBlend::Alpha;
    /// Higher layers draw over lower ones, as for sprites.
    i16 layer = 0;
    /// Orders the line among the sprites of its layer: higher values draw later, on top.
    f32 sortDepth = 0.0F;
    /// Hidden lines are not drawn.
    bool visible = true;
};

/// Draws a filled polygon: an area of water, a shield, a shape made in code. The outline is in the entity's
/// space, in either winding, and must not cross itself; one that cannot be cut into triangles (no area, or no
/// ear left to cut) is logged when it changes and not drawn. The texture is stretched over the outline's box,
/// (0, 0) at its top left.
struct PolygonRenderer {
    /// The outline's corners, in the entity's space.
    std::vector<Vec2> points{};
    /// Multiplies the texture, in linear values.
    Color color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// A texture that is not ready draws nothing; renderer::whiteTexture() gives a plain color.
    assets::Asset<renderer::Texture> texture{};
    /// How the polygon blends over what is drawn below it.
    renderer::SpriteBlend blend = renderer::SpriteBlend::Alpha;
    /// Higher layers draw over lower ones, as for sprites.
    i16 layer = 0;
    /// Orders the polygon among the sprites of its layer: higher values draw later, on top.
    f32 sortDepth = 0.0F;
    /// Hidden polygons are not drawn, nor is their outline.
    bool visible = true;
    /// The full width of a line along the outline, centered on it, in the entity's units; 0 draws none. It
    /// is drawn after the fill, so over it, and also when the outline cannot be cut into triangles.
    f32 outlineWidth = 0.0F;
    /// The outline's color, multiplying its texture, in linear values.
    Color outlineColor{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    /// How the outline turns its corners.
    LineJoin outlineJoin = LineJoin::Miter;
    /// The outline's texture; without one the outline uses `texture`. U runs once around the outline, V
    /// across it from the left side (0) to the right (1).
    assets::Asset<renderer::Texture> outlineTexture{};
    /// The triangles of the outline, three indices into `points` each, which the shape system makes again
    /// when the points change.
    std::vector<u32> triangles{};
    /// The points `triangles` were made from.
    std::vector<Vec2> triangulated{};
};

/// One point a trail left: where its entity was, in the world, and how long ago.
struct TrailPoint {
    /// Where the entity was, in world units.
    Vec2 position{0.0F};
    /// Seconds of the scene's Time since then.
    f32 age = 0.0F;
};

/// Draws a ribbon behind a moving entity: a comet's tail, a sword's swing, a car's skid marks. While
/// `emitting`, the entity's world position is kept every time it has moved `minDistance`, and each point
/// fades and narrows from the entity (`width`, `color`) to its end (`endWidth`, `endColor`) over `lifetime`
/// seconds of the scene's Time. The ribbon is in world space, so it stays where the entity went.
struct TrailRenderer {
    /// Seconds a point stays.
    f32 lifetime = 0.5F;
    /// How far the entity moves from the last kept point before its position is kept, in world units; the
    /// newest point always follows the entity.
    f32 minDistance = 0.1F;
    /// The most points, the one that follows the entity included; the oldest go first.
    u32 maxPoints = 64;
    /// The width at the entity, in world units.
    f32 width = 0.2F;
    /// The width of a point at the end of its life.
    f32 endWidth = 0.0F;
    /// The color at the entity, multiplying the texture, in linear values.
    Color color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The color of a point at the end of its life.
    Color endColor{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.0F};
    /// New points are kept; without it, the points that are there fade out.
    bool emitting = true;
    /// How the ribbon turns its corners.
    LineJoin join = LineJoin::Round;
    /// U runs from the entity (0) to the oldest point (1). A texture that is not ready draws nothing.
    assets::Asset<renderer::Texture> texture{};
    /// How the ribbon blends over what is drawn below it; Additive suits glowing trails.
    renderer::SpriteBlend blend = renderer::SpriteBlend::Alpha;
    /// Higher layers draw over lower ones, as for sprites.
    i16 layer = 0;
    /// Orders the ribbon among the sprites of its layer: higher values draw later, on top.
    f32 sortDepth = 0.0F;
    /// Hidden trails are not drawn, and still keep their points.
    bool visible = true;
    /// The points, newest first. The shape system fills it; clear it to cut the trail where the entity jumps.
    std::vector<TrailPoint> points{};
};

/// Appends the triangles of a stroke through `points` to a mesh: its vertices to `vertices`, at depth `z`,
/// and three indices per triangle to `indices`, counted from `firstVertex`, the mesh's first vertex in
/// `vertices`. V is 0 on the left side of the stroke and 1 on the right. Repeated points are skipped; fewer
/// than two separate points (three for a closed stroke) append nothing. A closed stroke may end on its first
/// point again, which gives the end of the loop that point's width, color and U; otherwise the loop ends with
/// the first point's. The vertices carry no flash.
void appendStroke(std::span<const StrokePoint> points, const StrokeStyle& style, f32 z, u32 firstVertex,
                  std::vector<renderer::SpriteVertex>& vertices, std::vector<u32>& indices);

/// The most dashes a LineRenderer draws; a pattern with more draws the line whole, so a tiny dash on a long
/// line does not make a mesh of millions of vertices.
inline constexpr u32 kMaxLineDashes = 4096;

/// How a stroke is cut into dashes: `dash` long, then a gap `gap` long, the pattern starting `offset` along
/// the stroke (negative, or longer than the pattern, is fine).
struct DashPattern {
    /// The length of each dash; 0 draws the stroke whole.
    f32 dash = 0.0F;
    /// The length of the gap after each dash; 0 draws the stroke whole.
    f32 gap = 0.0F;
    /// How far along the stroke the pattern starts.
    f32 offset = 0.0F;
};

/// Like appendStroke(), with the stroke cut into dashes: each dash is an open stroke of its own, ending as
/// `style.cap` says, through the points that fall in it and a point made where it starts and where it ends
/// between two of them, which takes the width, color and U of its place. A closed `style` is drawn as the
/// open stroke `points` make, so the points of a loop end on its first point again. `scratch` holds a dash's
/// points and keeps its capacity. A pattern without dashes, or of more than kMaxLineDashes dashes, draws the
/// stroke whole.
void appendDashedStroke(std::span<const StrokePoint> points, const StrokeStyle& style,
                        const DashPattern& pattern, f32 z, u32 firstVertex,
                        std::vector<renderer::SpriteVertex>& vertices, std::vector<u32>& indices,
                        std::vector<StrokePoint>& scratch);

/// The name of shapeSystem() in the scene's schedule, for `before()` and `after()`.
inline constexpr std::string_view kShapeSystemName = "teserra.shapes";
/// The name of shapeExtractionSystem() in the scene's schedule.
inline constexpr std::string_view kShapeExtractionSystemName = "teserra.shape_extraction";

/// Keeps the shapes' own data up to date: ages the points of every TrailRenderer by the scene's Time, drops
/// the ones past their lifetime or beyond `maxPoints` and keeps the entity's GlobalTransform position while
/// `emitting`; and makes a PolygonRenderer's triangles again when its points changed. Registered by Scene in
/// PostUpdate, after the transforms.
void shapeSystem(ecs::SystemContext& context);

/// Adds every visible LineRenderer, PolygonRenderer and TrailRenderer with a ready texture, which some view
/// sees, to the frame packet of the RenderExtraction resource as a mesh; a shape outside every view counts in
/// RenderExtraction::culledMeshes. Registered by Scene in Extract, after the render extraction, which clears
/// the packet; a steady frame allocates nothing.
void shapeExtractionSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::LineRenderer, "LineRenderer");
TESERRA_COMPONENT(teserra::scene::PolygonRenderer, "PolygonRenderer");
TESERRA_COMPONENT(teserra::scene::TrailRenderer, "TrailRenderer");
TESERRA_ENUM(teserra::scene::LineJoin, Miter, Bevel, Round);
TESERRA_ENUM(teserra::scene::LineCap, Butt, Square, Round);
TESERRA_ENUM(teserra::scene::LineTexture, Stretch, Tile);
TESERRA_FIELDS(teserra::scene::LineRenderer, width, endWidth, color, endColor, closed, join, cap, miterLimit,
               dash, gap, dashOffset, textureMode, blend, layer, sortDepth, visible);
TESERRA_FIELDS(teserra::scene::PolygonRenderer, color, blend, layer, sortDepth, visible, outlineWidth,
               outlineColor, outlineJoin);
TESERRA_FIELDS(teserra::scene::TrailRenderer, emitting, lifetime, minDistance, maxPoints, width, endWidth,
               color, endColor, join, blend, layer, sortDepth, visible);
