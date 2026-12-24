#include <teserra/core/profile.hpp>
#include <teserra/physics/world2d.hpp>

#include "box2d_types.hpp"
#include <box2d/box2d.h>

#include <array>
#include <cmath>
#include <numbers>
#include <span>
#include <vector>

namespace teserra::physics {

namespace {

// What Box2D draws, as lines.
class LineDrawer {
public:
    LineDrawer(std::vector<DebugLine>& lines, f32 pointSize)
        : m_lines(lines), m_pointSize(pointSize) {}

    [[nodiscard]] b2DebugDraw callbacks() {
        b2DebugDraw draw = b2DefaultDebugDraw();
        draw.context = this;
        draw.DrawPolygonFcn = [](const b2Vec2* points, int count, b2HexColor color, void* context) {
            self(context).outline(b2Transform_identity, {points, static_cast<usize>(count)}, 0.0F, color);
        };
        draw.DrawSolidPolygonFcn = [](b2Transform at, const b2Vec2* points, int count, float radius,
                                      b2HexColor color, void* context) {
            self(context).outline(at, {points, static_cast<usize>(count)}, radius, color);
        };
        draw.DrawCircleFcn = [](b2Vec2 center, float radius, b2HexColor color, void* context) {
            self(context).arc(center, radius, 0, kCircleLines, color);
        };
        draw.DrawSolidCircleFcn = [](b2Transform at, float radius, b2HexColor color, void* context) {
            self(context).arc(at.p, radius, 0, kCircleLines, color);
            // Shows how it turns.
            self(context).line(at.p, b2MulAdd(at.p, radius, b2Rot_GetXAxis(at.q)), color);
        };
        draw.DrawSolidCapsuleFcn = [](b2Vec2 a, b2Vec2 b, float radius, b2HexColor color, void* context) {
            const std::array<b2Vec2, 2> centers{a, b};
            self(context).outline(b2Transform_identity, centers, radius, color);
        };
        draw.DrawSegmentFcn = [](b2Vec2 a, b2Vec2 b, b2HexColor color, void* context) {
            self(context).line(a, b, color);
        };
        draw.DrawTransformFcn = [](b2Transform at, void* context) {
            LineDrawer& drawer = self(context);
            drawer.line(at.p, b2MulAdd(at.p, drawer.m_pointSize, b2Rot_GetXAxis(at.q)), b2_colorRed);
            drawer.line(at.p, b2MulAdd(at.p, drawer.m_pointSize, b2Rot_GetYAxis(at.q)), b2_colorGreen);
        };
        draw.DrawPointFcn = [](b2Vec2 at, float pixels, b2HexColor color, void* context) {
            constexpr f32 kUsualPixels = 5.0F;
            LineDrawer& drawer = self(context);
            const f32 half = drawer.m_pointSize * 0.5F * (pixels / kUsualPixels);
            drawer.line({at.x - half, at.y - half}, {at.x + half, at.y + half}, color);
            drawer.line({at.x - half, at.y + half}, {at.x + half, at.y - half}, color);
        };
        draw.DrawStringFcn = [](b2Vec2 /*at*/, const char* /*text*/, b2HexColor /*color*/,
                                void* /*context*/) {};
        return draw;
    }

private:
    static constexpr u32 kCircleLines = 24;

    [[nodiscard]] static LineDrawer& self(void* context) noexcept {
        return *static_cast<LineDrawer*>(context);
    }

    void line(b2Vec2 from, b2Vec2 to, b2HexColor color) {
        // Most lines have the color of the one before.
        if (color != m_boxColor) {
            const auto channel = [&](u32 shift) {
                return linearFromSrgb((static_cast<u32>(color) >> shift) & 0xFFU);
            };
            m_boxColor = color;
            m_color = {.r = channel(16), .g = channel(8), .b = channel(0), .a = 1.0F};
        }
        m_lines.push_back({.from = fromBox(from), .to = fromBox(to), .color = m_color});
    }

    // `count` lines of a circle of kCircleLines, from the one at `first`.
    void arc(b2Vec2 center, f32 radius, u32 first, u32 count, b2HexColor color) {
        const auto at = [&](u32 index) {
            constexpr f32 kStep = 2.0F * std::numbers::pi_v<f32> / static_cast<f32>(kCircleLines);
            const f32 angle = kStep * static_cast<f32>(index);
            return b2Vec2{center.x + (radius * std::cos(angle)), center.y + (radius * std::sin(angle))};
        };
        for (u32 index = first; index < first + count; ++index) {
            line(at(index), at(index + 1), color);
        }
    }

    // Around `points`, counter-clockwise, at a distance of `radius` with round corners.
    void outline(b2Transform at, std::span<const b2Vec2> points, f32 radius, b2HexColor color) {
        constexpr u32 kCornerLines = 6;
        constexpr f32 kPi = std::numbers::pi_v<f32>;
        for (usize index = 0; index < points.size(); ++index) {
            const b2Vec2 before = b2TransformPoint(at, points[(index + points.size() - 1) % points.size()]);
            const b2Vec2 here = b2TransformPoint(at, points[index]);
            const b2Vec2 after = b2TransformPoint(at, points[(index + 1) % points.size()]);
            const b2Vec2 in = b2MulSV(radius, b2RightPerp(b2Normalize(b2Sub(here, before))));
            const b2Vec2 out = b2MulSV(radius, b2RightPerp(b2Normalize(b2Sub(after, here))));
            line(b2Add(here, out), b2Add(after, out), color);
            if (radius > 0.0F) {
                const f32 from = std::atan2(in.y, in.x);
                f32 turn = std::atan2(out.y, out.x) - from;
                turn += turn < 0.0F ? 2.0F * kPi : 0.0F;
                b2Vec2 last = b2Add(here, in);
                for (u32 step = 1; step <= kCornerLines; ++step) {
                    const f32 angle = from + (turn * static_cast<f32>(step) / static_cast<f32>(kCornerLines));
                    const b2Vec2 next{here.x + (radius * std::cos(angle)),
                                      here.y + (radius * std::sin(angle))};
                    line(last, next, color);
                    last = next;
                }
            }
        }
    }

    std::vector<DebugLine>& m_lines;
    f32 m_pointSize;
    b2HexColor m_boxColor = b2_colorBlack;
    Color m_color{}; // m_boxColor, linear
};

} // namespace

std::span<const DebugLine> World2D::debugLines(const DebugLinesDef& def) {
    TESERRA_PROFILE_SCOPE("Physics debug lines");
    m_debugLines.clear();
    LineDrawer drawer(m_debugLines, def.pointSize);
    b2DebugDraw draw = drawer.callbacks();
    draw.drawShapes = def.shapes;
    draw.drawContacts = def.contacts;
    draw.drawContactNormals = def.contacts;
    draw.drawJoints = def.joints;
    const b2WorldId world = b2LoadWorldId(m_world);
    b2World_Draw(world, &draw);
    if (def.massCenters) {
        // Only with bounds does Box2D leave out static bodies, so these are around everything.
        constexpr f32 kFar = 1.0e9F;
        b2DebugDraw centers = drawer.callbacks();
        centers.drawMass = true;
        centers.useDrawingBounds = true;
        centers.drawingBounds = {.lowerBound = {-kFar, -kFar}, .upperBound = {kFar, kFar}};
        b2World_Draw(world, &centers);
    }
    return m_debugLines;
}

} // namespace teserra::physics
