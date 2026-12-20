#include <teserra/scene/polygon.hpp>

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <utility>

namespace teserra::scene {

namespace {

f32 cross(Vec2 a, Vec2 b) noexcept {
    return (a.x * b.y) - (a.y * b.x);
}

} // namespace

f32 doubleSignedArea(std::span<const Vec2> points) noexcept {
    f32 sum = 0.0F;
    for (usize i = 0; i < points.size(); ++i) {
        sum += cross(points[i], points[(i + 1) % points.size()]);
    }
    return sum;
}

bool triangulateRing(std::span<const Vec2> points, std::vector<u32> ring, std::vector<u32>& triangles) {
    if (ring.size() < 3) {
        return false;
    }
    const usize firstIndex = triangles.size();
    const auto at = [&](usize i) { return points[ring[i % ring.size()]]; };
    const auto isEar = [&](usize i) {
        const usize count = ring.size();
        const Vec2 a = at(i + count - 1);
        const Vec2 b = at(i);
        const Vec2 c = at(i + 1);
        if (cross(b - a, c - b) <= 0.0F) {
            return false; // reflex or flat
        }
        for (usize k = 0; k < count; ++k) {
            const Vec2 p = at(k);
            if (p == a || p == b || p == c) {
                continue;
            }
            if (cross(b - a, p - a) >= 0.0F && cross(c - b, p - b) >= 0.0F && cross(a - c, p - c) >= 0.0F) {
                return false;
            }
        }
        return true;
    };
    usize i = 0;
    usize sinceEar = 0;
    while (ring.size() > 3) {
        const usize count = ring.size();
        i %= count;
        const Vec2 a = at(i + count - 1);
        const Vec2 b = at(i);
        const Vec2 c = at(i + 1);
        if (cross(b - a, c - b) == 0.0F && math::dot(b - a, c - b) >= 0.0F) {
            // A point on a straight edge (or a repeated point): it adds nothing to the area.
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
            sinceEar = 0;
            continue;
        }
        if (isEar(i)) {
            triangles.insert(triangles.end(),
                             {ring[(i + count - 1) % count], ring[i], ring[(i + 1) % count]});
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
            sinceEar = 0;
            continue;
        }
        ++i;
        if (++sinceEar > count) {
            triangles.resize(firstIndex);
            return false;
        }
    }
    if (cross(at(1) - at(0), at(2) - at(1)) > 0.0F) {
        triangles.insert(triangles.end(), {ring[0], ring[1], ring[2]});
    }
    return triangles.size() > firstIndex;
}

bool triangulatePolygon(std::span<const Vec2> outline, std::vector<u32>& triangles) {
    if (outline.size() < 3) {
        return false;
    }
    std::vector<u32> ring(outline.size());
    std::iota(ring.begin(), ring.end(), 0U);
    if (doubleSignedArea(outline) < 0.0F) {
        std::ranges::reverse(ring);
    }
    return triangulateRing(outline, std::move(ring), triangles);
}

} // namespace teserra::scene
