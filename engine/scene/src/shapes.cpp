#include <teserra/scene/shapes.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/polygon.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>

namespace teserra::scene {

namespace {

using renderer::SpriteVertex;

// Arcs (round joins and caps) take a segment for every eighth of a half circle or less.
constexpr f32 kArcStep = std::numbers::pi_v<f32> / 8.0F;

f32 cross(Vec2 a, Vec2 b) noexcept {
    return (a.x * b.y) - (a.y * b.x);
}

// The left normal of the direction `d`, +Y up.
Vec2 leftOf(Vec2 d) noexcept {
    return {-d.y, d.x};
}

// `v` turned by `angle` radians, counterclockwise.
Vec2 rotated(Vec2 v, f32 angle) noexcept {
    const f32 c = std::cos(angle);
    const f32 s = std::sin(angle);
    return {(v.x * c) - (v.y * s), (v.x * s) + (v.y * c)};
}

// The two vertices a segment of the stroke starts or ends on.
struct Edge {
    u32 left = 0;
    u32 right = 0;
};

// The vertices at one point of the stroke: where the segment that comes in ends and where the one that
// goes out starts.
struct Corner {
    Edge in;
    Edge out;
};

// Writes the vertices and triangles of a stroke into one mesh.
class StrokeWriter {
public:
    StrokeWriter(const StrokeStyle& style, f32 z, u32 firstVertex, std::vector<SpriteVertex>& vertices,
                 std::vector<u32>& indices)
        : m_style(style), m_z(z), m_firstVertex(firstVertex), m_vertices(vertices), m_indices(indices) {}

    // A point the stroke goes through, coming in along `in` and going out along `out` (unit directions); a
    // missing one is an end of an open stroke, which gets its cap. With `inOnly`, only the vertices the
    // incoming segment ends on are made, for the end of a closed stroke on its first point.
    Corner corner(const StrokePoint& point, std::optional<Vec2> in, std::optional<Vec2> out, bool inOnly) {
        if (in && out) {
            return join(point, *in, *out, inOnly);
        }
        if (out) {
            return startCap(point, *out);
        }
        if (in) {
            return endCap(point, *in);
        }
        TESERRA_ASSERT(false, "A point of a stroke needs a segment on one side");
        return {};
    }

    // The quad of a segment from the edge it starts on to the edge it ends on.
    void segment(Edge from, Edge to) {
        triangle(from.left, from.right, to.left);
        triangle(from.right, to.right, to.left);
    }

private:
    u32 vertex(Vec2 position, f32 v, const StrokePoint& point) {
        const auto index = static_cast<u32>(m_vertices.size()) - m_firstVertex;
        m_vertices.push_back(SpriteVertex{.position = Vec3{position, m_z},
                                          .uv = {point.u, v},
                                          .color = renderer::unorm8(point.color),
                                          .flash = {}});
        return index;
    }

    void triangle(u32 a, u32 b, u32 c) { m_indices.insert(m_indices.end(), {a, b, c}); }

    // A fan of triangles from `center` over the arc of radius `radius` around `around`, from the direction
    // `from` turning by `angle` radians (counterclockwise when positive), V going from `fromV` to `toV`.
    // Returns the arc's first vertex as `left` and its last as `right`.
    Edge arc(u32 center, Vec2 around, Vec2 from, f32 angle, f32 radius, f32 fromV, f32 toV,
             const StrokePoint& point) {
        const auto steps = std::max(1, static_cast<int>(std::ceil(std::abs(angle) / kArcStep)));
        const u32 first = vertex(around + (from * radius), fromV, point);
        u32 previous = first;
        for (int step = 1; step <= steps; ++step) {
            const f32 t = static_cast<f32>(step) / static_cast<f32>(steps);
            const u32 next =
                vertex(around + (rotated(from, angle * t) * radius), math::lerp(fromV, toV, t), point);
            triangle(center, previous, next);
            previous = next;
        }
        return {.left = first, .right = previous};
    }

    Corner startCap(const StrokePoint& point, Vec2 out) {
        const f32 half = point.width * 0.5F;
        const Vec2 normal = leftOf(out);
        Vec2 at = point.position;
        if (m_style.cap == LineCap::Square) {
            at -= out * half;
        }
        if (m_style.cap == LineCap::Round) {
            // From the left side, around the back, to the right side.
            const u32 center = vertex(at, 0.5F, point);
            const Edge edge = arc(center, at, normal, std::numbers::pi_v<f32>, half, 0.0F, 1.0F, point);
            return {edge, edge};
        }
        const Edge edge{.left = vertex(at + (normal * half), 0.0F, point),
                        .right = vertex(at - (normal * half), 1.0F, point)};
        return {edge, edge};
    }

    Corner endCap(const StrokePoint& point, Vec2 in) {
        const f32 half = point.width * 0.5F;
        const Vec2 normal = leftOf(in);
        Vec2 at = point.position;
        if (m_style.cap == LineCap::Square) {
            at += in * half;
        }
        if (m_style.cap == LineCap::Round) {
            // From the right side, around the front, to the left side.
            const u32 center = vertex(at, 0.5F, point);
            const Edge ends = arc(center, at, -normal, std::numbers::pi_v<f32>, half, 1.0F, 0.0F, point);
            const Edge edge{.left = ends.right, .right = ends.left};
            return {edge, edge};
        }
        const Edge edge{.left = vertex(at + (normal * half), 0.0F, point),
                        .right = vertex(at - (normal * half), 1.0F, point)};
        return {edge, edge};
    }

    Corner join(const StrokePoint& point, Vec2 in, Vec2 out, bool inOnly) {
        const f32 half = point.width * 0.5F;
        const Vec2 a = leftOf(in);
        const Vec2 b = leftOf(out);
        const Vec2 sum = a + b;
        const f32 sumLength = math::length(sum);
        constexpr f32 kReversed = 1.0e-4F;
        const Vec2 miter = sumLength > kReversed ? sum / sumLength : in;
        // How far the corner reaches, in half widths: 1 for a straight line.
        const f32 reach = sumLength > kReversed ? 2.0F / sumLength : std::numeric_limits<f32>::max();
        const Vec2 p = point.position;
        if (m_style.join == LineJoin::Miter && reach <= m_style.miterLimit) {
            const Edge edge{.left = vertex(p + (miter * (half * reach)), 0.0F, point),
                            .right = vertex(p - (miter * (half * reach)), 1.0F, point)};
            return {edge, edge};
        }
        // The outer side of the turn gets two vertices, one per segment, and the corner between them is
        // filled; the inner side shares one.
        const f32 outer = cross(in, out) > 0.0F ? -1.0F : 1.0F; // a left turn bends around its right side
        const f32 outerV = outer > 0.0F ? 0.0F : 1.0F;
        const f32 innerReach = sumLength > kReversed ? std::min(reach, m_style.miterLimit) : 0.0F;
        const u32 inner = vertex(p - (miter * (outer * half * innerReach)), 1.0F - outerV, point);
        const auto edgeWith = [&](u32 outerVertex) {
            return outer > 0.0F ? Edge{.left = outerVertex, .right = inner}
                                : Edge{.left = inner, .right = outerVertex};
        };
        if (m_style.join == LineJoin::Round && !inOnly) {
            const Vec2 from = a * outer;
            const Vec2 to = b * outer;
            f32 angle = std::acos(std::clamp(math::dot(from, to), -1.0F, 1.0F));
            // The short way round; a line that turns back goes round its front.
            const f32 side = cross(from, to);
            if (side < 0.0F || (side == 0.0F && math::dot(leftOf(from), in) < 0.0F)) {
                angle = -angle;
            }
            const Edge ends = arc(inner, p, from, angle, half, outerV, outerV, point);
            return {edgeWith(ends.left), edgeWith(ends.right)};
        }
        const u32 outerIn = vertex(p + (a * (outer * half)), outerV, point);
        if (inOnly) {
            const Edge edge = edgeWith(outerIn);
            return {edge, edge};
        }
        const u32 outerOut = vertex(p + (b * (outer * half)), outerV, point);
        triangle(inner, outerIn, outerOut);
        return {edgeWith(outerIn), edgeWith(outerOut)};
    }

    const StrokeStyle& m_style;
    f32 m_z;
    u32 m_firstVertex;
    std::vector<SpriteVertex>& m_vertices;
    std::vector<u32>& m_indices;
};

// Appends the line's points, in its entity's space, as stroke points: the width and color along the length,
// and U by the texture mode. A closed line ends on its first point again.
void lineStroke(const LineRenderer& line, std::vector<StrokePoint>& out) {
    out.clear();
    const usize count = line.points.size();
    f32 total = 0.0F;
    for (usize i = 1; i < count; ++i) {
        total += math::length(line.points[i] - line.points[i - 1]);
    }
    if (line.closed && count > 2) {
        total += math::length(line.points.front() - line.points.back());
    }
    const auto add = [&](Vec2 position, f32 along) {
        const f32 t = total > 0.0F ? along / total : 0.0F;
        const f32 u = line.textureMode == LineTexture::Stretch ? t
                      : line.width > 0.0F                      ? along / line.width
                                                               : 0.0F;
        out.push_back({.position = position,
                       .width = math::lerp(line.width, line.endWidth, t),
                       .color = math::lerp(line.color, line.endColor, t),
                       .u = u});
    };
    f32 along = 0.0F;
    for (usize i = 0; i < count; ++i) {
        if (i > 0) {
            along += math::length(line.points[i] - line.points[i - 1]);
        }
        add(line.points[i], along);
    }
    if (line.closed && count > 2) {
        add(line.points.front(), total);
    }
}

// Appends the polygon's outline, in its entity's space, as the stroke points of a loop that ends on its first
// point again, U running once around it.
void outlineStroke(const PolygonRenderer& polygon, std::vector<StrokePoint>& out) {
    out.clear();
    const std::vector<Vec2>& points = polygon.points;
    f32 total = math::length(points.front() - points.back());
    for (usize i = 1; i < points.size(); ++i) {
        total += math::length(points[i] - points[i - 1]);
    }
    f32 along = 0.0F;
    for (usize i = 0; i <= points.size(); ++i) {
        const Vec2 point = points[i % points.size()];
        if (i > 0) {
            along += math::length(point - points[i - 1]);
        }
        out.push_back({.position = point,
                       .width = polygon.outlineWidth,
                       .color = polygon.outlineColor,
                       .u = total > 0.0F ? along / total : 0.0F});
    }
}

// The stroke point `distance` along the segment that ends at points[end], between its two points.
StrokePoint pointAlong(std::span<const StrokePoint> points, usize end, f32 distance) {
    const StrokePoint& from = points[end - 1];
    const StrokePoint& to = points[end];
    const f32 length = math::length(to.position - from.position);
    const f32 t = length > 0.0F ? std::clamp(distance / length, 0.0F, 1.0F) : 1.0F;
    return {.position = math::lerp(from.position, to.position, t),
            .width = math::lerp(from.width, to.width, t),
            .color = math::lerp(from.color, to.color, t),
            .u = math::lerp(from.u, to.u, t)};
}

// Appends the trail's points, in the world, as stroke points from the entity to the oldest.
void trailStroke(const TrailRenderer& trail, std::vector<StrokePoint>& out) {
    out.clear();
    f32 total = 0.0F;
    for (usize i = 1; i < trail.points.size(); ++i) {
        total += math::length(trail.points[i].position - trail.points[i - 1].position);
    }
    f32 along = 0.0F;
    for (usize i = 0; i < trail.points.size(); ++i) {
        const TrailPoint& point = trail.points[i];
        if (i > 0) {
            along += math::length(point.position - trail.points[i - 1].position);
        }
        const f32 life = trail.lifetime > 0.0F ? std::clamp(point.age / trail.lifetime, 0.0F, 1.0F) : 1.0F;
        out.push_back({.position = point.position,
                       .width = math::lerp(trail.width, trail.endWidth, life),
                       .color = math::lerp(trail.color, trail.endColor, life),
                       .u = total > 0.0F ? along / total : 0.0F});
    }
}

// Ages the trail and keeps where its entity is now. points[0] follows the entity and the ones after it were
// kept; the entity's position is kept again once it is minDistance from the last kept point.
void updateTrail(TrailRenderer& trail, Vec2 position, f32 deltaSeconds) {
    std::vector<TrailPoint>& points = trail.points;
    for (TrailPoint& point : points) {
        point.age += deltaSeconds;
    }
    if (trail.emitting) {
        if (points.capacity() < static_cast<usize>(trail.maxPoints) + 2) {
            points.reserve(static_cast<usize>(trail.maxPoints) + 2);
        }
        const TrailPoint here{.position = position, .age = 0.0F};
        if (points.empty()) {
            points.assign({here, here});
        } else {
            points[0] = here;
            if (points.size() < 2 || math::length(position - points[1].position) >= trail.minDistance) {
                points.insert(points.begin() + 1, here);
            }
        }
    }
    while (!points.empty() && points.back().age >= trail.lifetime) {
        points.pop_back();
    }
    if (points.size() > trail.maxPoints) {
        points.resize(trail.maxPoints);
    }
}

// Ends the mesh that starts at `first` in the packet: a MeshDrawItem on `renderLayers` for what was added, or
// nothing if no view sees it (counted as culled) or it has no triangles.
void finishMesh(RenderExtraction& extraction, usize firstVertex, usize firstIndex,
                const assets::Asset<renderer::Texture>& texture, renderer::SpriteBlend blend, i16 layer,
                f32 sortDepth, u32 renderLayers) {
    renderer::FramePacket& packet = extraction.packet;
    if (packet.meshIndices.size() == firstIndex) {
        packet.meshVertices.resize(firstVertex);
        return;
    }
    const Vec3 start = packet.meshVertices[firstVertex].position;
    Aabb bounds{.min = start, .max = start};
    for (usize i = firstVertex + 1; i < packet.meshVertices.size(); ++i) {
        const Vec3 position = packet.meshVertices[i].position;
        bounds = math::merge(bounds, Aabb{.min = position, .max = position});
    }
    const bool seen = std::ranges::any_of(extraction.viewBounds,
                                          [&](const Aabb& view) { return math::intersects(bounds, view); });
    if (!seen) {
        packet.meshVertices.resize(firstVertex);
        packet.meshIndices.resize(firstIndex);
        ++extraction.culledMeshes;
        return;
    }
    packet.meshes.push_back({
        .firstVertex = static_cast<u32>(firstVertex),
        .vertexCount = static_cast<u32>(packet.meshVertices.size() - firstVertex),
        .firstIndex = static_cast<u32>(firstIndex),
        .indexCount = static_cast<u32>(packet.meshIndices.size() - firstIndex),
        .texture = texture.get().handle(),
        .sampling = texture.get().sampling(),
        .blend = blend,
        .layer = layer,
        .renderLayers = renderLayers,
        .sortDepth = sortDepth,
    });
}

// Moves the vertices from `first` on out of the entity's space into the world.
void toWorld(std::vector<SpriteVertex>& vertices, usize first, const Mat4& world) {
    for (usize i = first; i < vertices.size(); ++i) {
        vertices[i].position = Vec3{world * Vec4{vertices[i].position, 1.0F}};
    }
}

// Adds the polygon's filled triangles, its texture stretched over the outline's box, as a mesh.
void fillPolygon(RenderExtraction& extraction, const PolygonRenderer& polygon, const Mat4& world,
                 u32 renderLayers) {
    renderer::FramePacket& packet = extraction.packet;
    const usize firstVertex = packet.meshVertices.size();
    const usize firstIndex = packet.meshIndices.size();
    Vec2 low = polygon.points.front();
    Vec2 high = low;
    for (const Vec2 point : polygon.points) {
        low = {std::min(low.x, point.x), std::min(low.y, point.y)};
        high = {std::max(high.x, point.x), std::max(high.y, point.y)};
    }
    constexpr f32 kTiny = std::numeric_limits<f32>::min();
    const Vec2 size{std::max(high.x - low.x, kTiny), std::max(high.y - low.y, kTiny)};
    const std::array<u8, 4> color = renderer::unorm8(polygon.color);
    for (const Vec2 point : polygon.points) {
        // (0, 0) at the box's top left, +Y up in the world.
        packet.meshVertices.push_back(
            SpriteVertex{.position = Vec3{point, 0.0F},
                         .uv = {(point.x - low.x) / size.x, (high.y - point.y) / size.y},
                         .color = color,
                         .flash = {}});
    }
    packet.meshIndices.insert(packet.meshIndices.end(), polygon.triangles.begin(), polygon.triangles.end());
    toWorld(packet.meshVertices, firstVertex, world);
    finishMesh(extraction, firstVertex, firstIndex, polygon.texture, polygon.blend, polygon.layer,
               polygon.sortDepth, renderLayers);
}

} // namespace

void appendStroke(std::span<const StrokePoint> points, const StrokeStyle& style, f32 z, u32 firstVertex,
                  std::vector<SpriteVertex>& vertices, std::vector<u32>& indices) {
    // The points that count: the first of each run of equal positions, and for a closed stroke none of the
    // last ones that repeat the first, except one that closes the loop with its own width, color and U.
    usize end = points.size();
    std::optional<usize> closing;
    if (style.closed) {
        while (end > 1 && points[end - 1].position == points[0].position) {
            closing = end - 1;
            --end;
        }
    }
    const auto next = [&](usize i) {
        usize j = i + 1;
        while (j < end && points[j].position == points[i].position) {
            ++j;
        }
        return j;
    };
    usize kept = 0;
    usize last = 0;
    for (usize i = 0; i < end; i = next(i)) {
        ++kept;
        last = i;
    }
    if (kept < 2 || (style.closed && kept < 3)) {
        return;
    }
    const auto direction = [&](usize from, usize to) {
        return math::normalize(points[to].position - points[from].position);
    };

    StrokeWriter writer(style, z, firstVertex, vertices, indices);
    // The loop runs at least twice (two points are kept), so the first corner is set before it is read.
    Corner previous;
    Corner first;
    bool started = false;
    usize before = last;
    for (usize i = 0; i < end; i = next(i)) {
        const usize after = next(i);
        const bool hasBefore = style.closed || i != 0;
        const bool hasAfter = style.closed || after < end;
        const std::optional<Vec2> in = hasBefore ? std::optional{direction(before, i)} : std::nullopt;
        const std::optional<Vec2> out =
            hasAfter ? std::optional{direction(i, after < end ? after : 0)} : std::nullopt;
        const Corner corner = writer.corner(points[i], in, out, false);
        if (started) {
            writer.segment(previous.out, corner.in);
        } else {
            first = corner;
            started = true;
        }
        previous = corner;
        before = i;
    }
    if (style.closed) {
        // The last segment ends on the first point: on vertices of its own when a point closes the loop.
        Edge loopEnd = first.in;
        if (closing) {
            loopEnd = writer.corner(points[*closing], direction(last, 0), direction(0, next(0)), true).in;
        }
        writer.segment(previous.out, loopEnd);
    }
}

void appendDashedStroke(std::span<const StrokePoint> points, const StrokeStyle& style,
                        const DashPattern& pattern, f32 z, u32 firstVertex,
                        std::vector<SpriteVertex>& vertices, std::vector<u32>& indices,
                        std::vector<StrokePoint>& scratch) {
    const auto segmentLength = [&](usize end) {
        return math::length(points[end].position - points[end - 1].position);
    };
    f32 total = 0.0F;
    for (usize end = 1; end < points.size(); ++end) {
        total += segmentLength(end);
    }
    const f32 period = pattern.dash + pattern.gap;
    const bool dashed = pattern.dash > 0.0F && pattern.gap > 0.0F && std::isfinite(period) && total > 0.0F &&
                        total / period < static_cast<f32>(kMaxLineDashes) - 1.0F;
    if (!dashed) {
        appendStroke(points, style, z, firstVertex, vertices, indices);
        return;
    }
    StrokeStyle open = style;
    open.closed = false;
    // The dash that starts at or before the stroke's start; each next one a period later, counted so that a
    // long line does not add up rounding errors.
    f32 first = std::fmod(pattern.offset, period);
    if (first > 0.0F) {
        first -= period;
    }
    usize end = 1;           // the segment that ends at points[end] holds the dash's start
    f32 segmentStart = 0.0F; // how far along the stroke points[end - 1] is
    for (u32 index = 0;; ++index) {
        const f32 start = first + (static_cast<f32>(index) * period);
        if (start >= total) {
            break;
        }
        const f32 from = std::max(start, 0.0F);
        const f32 to = std::min(start + pattern.dash, total);
        if (to <= from) {
            continue;
        }
        while (end + 1 < points.size() && segmentStart + segmentLength(end) < from) {
            segmentStart += segmentLength(end);
            ++end;
        }
        scratch.clear();
        scratch.push_back(pointAlong(points, end, from - segmentStart));
        usize inside = end;
        f32 insideStart = segmentStart;
        while (inside + 1 < points.size() && insideStart + segmentLength(inside) < to) {
            insideStart += segmentLength(inside);
            scratch.push_back(points[inside]);
            ++inside;
        }
        scratch.push_back(pointAlong(points, inside, to - insideStart));
        appendStroke(scratch, open, z, firstVertex, vertices, indices);
    }
}

void shapeSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    for (const auto& [entity, polygon] : context.view<PolygonRenderer>()) {
        if (polygon.points == polygon.triangulated) {
            continue;
        }
        polygon.triangles.clear();
        if (!triangulatePolygon(polygon.points, polygon.triangles) && polygon.points.size() >= 3) {
            TESERRA_LOG_WARN(LogCategory::Scene,
                             "The polygon of entity {} cannot be cut into triangles: does it cross itself?",
                             entity.index());
        }
        polygon.triangulated = polygon.points;
    }
    const f32 deltaSeconds = context.resource<const Time>().deltaSeconds();
    for (const auto& [entity, trail, global] : context.view<TrailRenderer, const GlobalTransform>()) {
        const Vec3 position = global.translation();
        updateTrail(trail, Vec2{position.x, position.y}, deltaSeconds);
    }
}

void shapeExtractionSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    RenderExtraction& extraction = context.resource<RenderExtraction>();
    if (extraction.viewBounds.empty()) {
        return; // nothing to draw into this frame
    }
    renderer::FramePacket& packet = extraction.packet;
    std::vector<StrokePoint>& stroke = extraction.strokePoints;

    for (const auto& [entity, line, global] : context.view<const LineRenderer, const GlobalTransform>()) {
        if (!line.visible || !line.texture.isReady()) {
            continue;
        }
        const usize firstVertex = packet.meshVertices.size();
        const usize firstIndex = packet.meshIndices.size();
        lineStroke(line, stroke);
        const bool closed = line.closed && line.points.size() > 2;
        appendDashedStroke(
            stroke, {.join = line.join, .cap = line.cap, .closed = closed, .miterLimit = line.miterLimit},
            {.dash = line.dash, .gap = line.gap, .offset = line.dashOffset}, 0.0F,
            static_cast<u32>(firstVertex), packet.meshVertices, packet.meshIndices, extraction.dashPoints);
        toWorld(packet.meshVertices, firstVertex, global.matrix);
        finishMesh(extraction, firstVertex, firstIndex, line.texture, line.blend, line.layer, line.sortDepth,
                   renderLayersOf(context.tryGet<const RenderLayers>(entity)));
    }

    for (const auto& [entity, polygon, global] :
         context.view<const PolygonRenderer, const GlobalTransform>()) {
        if (!polygon.visible) {
            continue;
        }
        const u32 renderLayers = renderLayersOf(context.tryGet<const RenderLayers>(entity));
        if (polygon.texture.isReady() && !polygon.triangles.empty() &&
            polygon.points == polygon.triangulated) {
            fillPolygon(extraction, polygon, global.matrix, renderLayers);
        }
        const assets::Asset<renderer::Texture>& outlineTexture =
            polygon.outlineTexture.isNull() ? polygon.texture : polygon.outlineTexture;
        if (polygon.outlineWidth > 0.0F && polygon.points.size() >= 3 && outlineTexture.isReady()) {
            const usize firstVertex = packet.meshVertices.size();
            const usize firstIndex = packet.meshIndices.size();
            outlineStroke(polygon, stroke);
            appendStroke(stroke, {.join = polygon.outlineJoin, .closed = true}, 0.0F,
                         static_cast<u32>(firstVertex), packet.meshVertices, packet.meshIndices);
            toWorld(packet.meshVertices, firstVertex, global.matrix);
            finishMesh(extraction, firstVertex, firstIndex, outlineTexture, polygon.blend, polygon.layer,
                       polygon.sortDepth, renderLayers);
        }
    }
    for (const auto& [entity, trail, global] : context.view<const TrailRenderer, const GlobalTransform>()) {
        if (!trail.visible || !trail.texture.isReady() || trail.points.size() < 2) {
            continue;
        }
        const usize firstVertex = packet.meshVertices.size();
        const usize firstIndex = packet.meshIndices.size();
        trailStroke(trail, stroke);
        appendStroke(stroke, {.join = trail.join, .cap = LineCap::Butt, .closed = false},
                     global.translation().z, static_cast<u32>(firstVertex), packet.meshVertices,
                     packet.meshIndices);
        finishMesh(extraction, firstVertex, firstIndex, trail.texture, trail.blend, trail.layer,
                   trail.sortDepth, renderLayersOf(context.tryGet<const RenderLayers>(entity)));
    }
}

} // namespace teserra::scene
