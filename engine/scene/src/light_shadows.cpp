#include <teserra/scene/light_shadows.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace teserra::scene {

namespace {

// Rays to an edge's end go a hair to each side of it too, so that they pass the corner and reach what is
// behind it.
constexpr f32 kRayOffset = 1.0e-4F;
// Edges shorter than this, in units of the light's radius, are left out.
constexpr f32 kMinEdge = 1.0e-6F;

f32 cross(Vec2 a, Vec2 b) noexcept {
    return a.x * b.y - a.y * b.x;
}

// Clips the segment a-b to the box [-r, r]^2 (Liang and Barsky). False when nothing of it is inside.
bool clipToBox(Vec2& a, Vec2& b, f32 r) noexcept {
    const Vec2 d = b - a;
    f32 enter = 0.0F;
    f32 leave = 1.0F;
    const auto edge = [&](f32 p, f32 q) {
        if (p == 0.0F) {
            return q >= 0.0F;
        }
        const f32 t = q / p;
        if (p < 0.0F) {
            enter = std::max(enter, t);
        } else {
            leave = std::min(leave, t);
        }
        return enter <= leave;
    };
    if (!edge(-d.x, a.x + r) || !edge(d.x, r - a.x) || !edge(-d.y, a.y + r) || !edge(d.y, r - a.y)) {
        return false;
    }
    const Vec2 start = a;
    a = start + d * enter;
    b = start + d * leave;
    return true;
}

// The distance along `direction` (unit) from the origin to the nearest of `edges`, at most `far`.
f32 nearestHit(Vec2 direction, std::span<const OccluderEdge> edges, f32 far) noexcept {
    f32 nearest = far;
    for (const OccluderEdge& edge : edges) {
        const Vec2 along = edge.b - edge.a;
        const f32 denominator = cross(direction, along);
        if (denominator == 0.0F) {
            continue; // parallel: the ray passes along it, or misses it
        }
        const f32 t = cross(edge.a, along) / denominator;     // along the ray
        const f32 u = cross(edge.a, direction) / denominator; // along the edge
        if (t >= 0.0F && t < nearest && u >= 0.0F && u <= 1.0F) {
            nearest = t;
        }
    }
    return nearest;
}

} // namespace

void lightVisibility(Vec2 origin, const LightSquare& square, std::span<const OccluderEdge> edges,
                     std::vector<Vec2>& triangles, LightVisibilityScratch& scratch) {
    const f32 r = square.radius;
    if (!(r > 0.0F)) {
        return;
    }
    // In the light's own space, centered on the square, so that far from the world's origin the rays keep
    // their precision.
    const Vec2 local = origin - square.center;
    if (std::abs(local.x) > r || std::abs(local.y) > r) {
        return;
    }
    // The edges in the square, then its sides, all relative to the origin.
    scratch.edges.clear();
    const f32 minLength = kMinEdge * r;
    for (const OccluderEdge& edge : edges) {
        Vec2 a = edge.a - square.center;
        Vec2 b = edge.b - square.center;
        if (clipToBox(a, b, r) && math::length(b - a) > minLength) {
            scratch.edges.push_back({.a = a - local, .b = b - local});
        }
    }
    const usize occluders = scratch.edges.size();
    const std::array<Vec2, 4> corners{Vec2{-r, -r}, Vec2{r, -r}, Vec2{r, r}, Vec2{-r, r}};
    for (usize each = 0; each < corners.size(); ++each) {
        scratch.edges.push_back(
            {.a = corners[each] - local, .b = corners[(each + 1) % corners.size()] - local});
    }
    // Far enough to reach every side from anywhere inside.
    const f32 far = 4.0F * r;

    scratch.rays.clear();
    const auto cast = [&](f32 angle) {
        const Vec2 direction{std::cos(angle), std::sin(angle)};
        scratch.rays.emplace_back(angle, direction * nearestHit(direction, scratch.edges, far));
    };
    const auto towards = [&](Vec2 point, bool around) {
        const f32 angle = std::atan2(point.y, point.x);
        cast(angle);
        if (around) {
            cast(angle - kRayOffset);
            cast(angle + kRayOffset);
        }
    };
    for (usize each = 0; each < occluders; ++each) {
        towards(scratch.edges[each].a, true);
        towards(scratch.edges[each].b, true);
    }
    for (const Vec2 corner : corners) {
        towards(corner - local, false); // nothing is behind the square's corners
    }
    std::ranges::sort(scratch.rays, {}, &std::pair<f32, Vec2>::first);

    // A fan around the origin, closed from the last ray back to the first.
    const usize count = scratch.rays.size();
    for (usize each = 0; each < count; ++each) {
        const Vec2 from = scratch.rays[each].second;
        const Vec2 to = scratch.rays[(each + 1) % count].second;
        if (cross(from, to) <= 0.0F) {
            continue; // the same direction, or a sliver with no area
        }
        triangles.push_back(origin);
        triangles.push_back(origin + from);
        triangles.push_back(origin + to);
    }
}

Vec2 shadowSamplePoint(Vec2 center, f32 softness, u32 index, u32 count) noexcept {
    if (count <= 1 || !(softness > 0.0F)) {
        return center;
    }
    // Vogel's sunflower: equal areas per sample, turned by the golden angle.
    constexpr f32 kGoldenAngle = std::numbers::pi_v<f32> * (3.0F - 2.23606797749979F);
    const f32 distance = softness * std::sqrt((static_cast<f32>(index) + 0.5F) / static_cast<f32>(count));
    const f32 angle = kGoldenAngle * static_cast<f32>(index);
    return center + Vec2{std::cos(angle), std::sin(angle)} * distance;
}

} // namespace teserra::scene
