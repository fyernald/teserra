// Physics: a playground of rigid bodies (#982, docs/architecture/physics.md). A pyramid of crates, a wrecking
// ball on a rope, a car on springs that drives over hills, a gate that counts what goes through it, and the
// mouse, which drags everything that moves.
//
//   Left mouse       drag a body
//   Right mouse      drop a crate there
//   A / D, arrows    drive the car
//   F1               what the solver sees: shapes, contacts and joints
//   R                start again
//   Esc              quit
//
//   teserra_physics_playground                              until Escape or close
//   teserra_physics_playground --autoplay --frames 600      smoke run: drives and drags by itself
//
// What it shows: RigidBody2D and Collider2D (boxes, circles, capsules and a chain for the ground), Joint2D
// (hinges for the rope, wheels with a spring and a motor, the mouse), a sensor with CollisionStarted, a query
// for the body under the mouse, and PhysicsDebug.

#include <teserra/scene/physics_debug.hpp>
#include <teserra/teserra.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace teserra::prelude;
using teserra::physics::BodyType;
using teserra::physics::JointType;
using teserra::scene::CollisionStarted;
using teserra::scene::PhysicsDebug;
using teserra::scene::PhysicsFilter;
using teserra::scene::PolygonRenderer;
using teserra::scene::RenderExtraction;
using teserra::scene::setParent;

namespace {

constexpr f32 kViewHeight = 18.0F;
constexpr f32 kFloor = -7.0F;
constexpr Vec2 kGatePosition{10.5F, -4.5F};
constexpr f32 kCarSpeed = 18.0F; // of the wheels, in radians per second

constexpr Color kCrateColor{.r = 0.72F, .g = 0.42F, .b = 0.16F, .a = 1.0F};
constexpr Color kSteelColor{.r = 0.35F, .g = 0.4F, .b = 0.48F, .a = 1.0F};
constexpr Color kCarColor{.r = 0.75F, .g = 0.1F, .b = 0.12F, .a = 1.0F};
constexpr Color kGateColor{.r = 0.2F, .g = 0.8F, .b = 0.4F, .a = 0.25F};

struct Art {
    Asset<Texture> white;
    Asset<Texture> disc; // with a spoke, so that turning shows
};

// What the game keeps of the level: a resource.
struct Playground {
    Entity chassis{};
    std::array<Entity, 2> wheels{};
    Entity gate{};
    Entity counter{};
    Entity hand{}; // the Mouse joint, a child of the body that is dragged; null while none is
    u32 through = 0;
};

Asset<Texture> makeDisc(App& app) {
    constexpr u32 kSize = 64;
    std::vector<std::byte> texels;
    texels.reserve(usize{kSize} * kSize * 4);
    for (u32 y = 0; y < kSize; ++y) {
        for (u32 x = 0; x < kSize; ++x) {
            const Vec2 at = (Vec2{static_cast<f32>(x), static_cast<f32>(y)} + 0.5F) / (kSize * 0.5F) - 1.0F;
            const bool spoke = at.x > 0.0F && std::abs(at.y) < 0.12F;
            const std::byte gray{spoke ? u8{110} : u8{255}};
            texels.insert(texels.end(),
                          {gray, gray, gray, std::byte{math::length(at) <= 1.0F ? u8{255} : u8{0}}});
        }
    }
    return app.assets().load<Texture>("game://disc",
                                      [&] { return Texture::create(app.device(), {kSize, kSize}, texels); });
}

// A body with one collider, and a sprite of the same size.
Entity addBody(Scene& level, const Art& art, Vec2 position, Color color, const Collider2D& collider,
               const RigidBody2D& body = {}) {
    const Entity entity = level.spawn();
    level.add<Transform>(entity, Transform{.position = {position, 0.0F}});
    level.add<RigidBody2D>(entity, body);
    level.add<Collider2D>(entity, collider);
    level.add<SpriteRenderer>(
        entity, SpriteRenderer{.texture = collider.shape == ColliderShape::Circle ? art.disc : art.white,
                               .size = collider.size,
                               .tint = color});
    return entity;
}

// Hills on the right and walls at both ends. One chain: its lines know each other, so nothing catches on
// where they meet. A chain stops what comes from the right of its way, so ground goes from right to left.
void addGround(Scene& level, const Art& art) {
    std::vector<Vec2> surface{{16.0F, 20.0F}, {16.0F, kFloor}};
    for (int step = 0; step < 26; ++step) {
        const f32 x = 15.0F - (0.5F * static_cast<f32>(step));
        surface.emplace_back(x, kFloor + (0.5F * (1.0F - std::cos((x - 2.0F) * 1.2F))));
    }
    surface.insert(surface.end(), {{2.0F, kFloor}, {-16.0F, kFloor}, {-16.0F, 20.0F}});
    const Entity ground = level.spawn();
    level.add<Transform>(ground);
    level.add<Collider2D>(ground, Collider2D{.shape = ColliderShape::Chain, .points = surface});

    std::vector<Vec2> area(surface.begin() + 1, surface.end() - 1);
    area.insert(area.end(), {{-16.0F, -10.0F}, {16.0F, -10.0F}});
    level.add<PolygonRenderer>(ground,
                               PolygonRenderer{.points = std::move(area),
                                               .color = {.r = 0.1F, .g = 0.13F, .b = 0.18F, .a = 1.0F},
                                               .texture = art.white,
                                               .layer = -1});
}

void addPyramid(Scene& level, const Art& art) {
    constexpr int kRows = 8;
    constexpr f32 kSide = 0.8F;
    for (int row = 0; row < kRows; ++row) {
        for (int column = 0; column < kRows - row; ++column) {
            const f32 x = -6.0F + ((static_cast<f32>(column) - (static_cast<f32>(kRows - row - 1) * 0.5F)) *
                                   (kSide + 0.05F));
            const f32 shade = 1.0F - (0.12F * static_cast<f32>((row + column) % 3));
            addBody(level, art, {x, kFloor + (kSide * (static_cast<f32>(row) + 0.5F))},
                    {.r = kCrateColor.r * shade, .g = kCrateColor.g * shade, .b = kCrateColor.b * shade},
                    Collider2D{.size = Vec2{kSide}});
        }
    }
}

// A rope of capsules, each hinged to the one before, with a heavy ball at its end. It starts level, and
// swings into the pyramid.
void addWreckingBall(Scene& level, const Art& art) {
    constexpr int kLinks = 9;
    constexpr f32 kLength = 0.7F;
    constexpr Vec2 kHook{-1.0F, 4.5F};
    Entity before =
        addBody(level, art, kHook, kSteelColor, Collider2D{.size = Vec2{0.5F}}, {.type = BodyType::Static});
    Vec2 end{0.0F}; // of `before`, in its own space
    for (int link = 0; link < kLinks; ++link) {
        const Vec2 center = kHook + Vec2{kLength * (static_cast<f32>(link) + 0.5F), 0.0F};
        // On a layer of their own that touches nothing, or the crates would tangle the rope.
        const Entity capsule = addBody(level, art, center, kSteelColor,
                                       Collider2D{.shape = ColliderShape::Capsule,
                                                  .size = {kLength, 0.16F},
                                                  .density = 8.0F,
                                                  .layer = 2,
                                                  .mask = 0});
        level.add<Joint2D>(capsule, Joint2D{.type = JointType::Revolute,
                                            .other = before,
                                            .anchor = {-kLength * 0.5F, 0.0F},
                                            .otherAnchor = end});
        before = capsule;
        end = {kLength * 0.5F, 0.0F};
    }
    constexpr f32 kRadius = 0.8F;
    const Entity ball =
        addBody(level, art, kHook + Vec2{(kLength * kLinks) + kRadius, 0.0F}, kSteelColor,
                Collider2D{.shape = ColliderShape::Circle, .size = Vec2{kRadius * 2.0F}, .density = 4.0F});
    level.add<Joint2D>(ball, Joint2D{.type = JointType::Revolute,
                                     .other = before,
                                     .anchor = {-kRadius, 0.0F},
                                     .otherAnchor = end});
}

// A chassis on two wheels. A Wheel joint lets its wheel turn, and spring up and down.
void addCar(Scene& level, const Art& art, Playground& playground) {
    constexpr Vec2 kStart{3.0F, kFloor + 1.4F};
    playground.chassis =
        addBody(level, art, kStart, kCarColor, Collider2D{.size = {2.4F, 0.6F}, .density = 2.0F});
    const Entity cabin = level.spawn(); // a second shape of the same body
    level.add<Transform>(cabin, Transform{.position = {-0.2F, 0.55F, 0.0F}});
    level.add<Collider2D>(cabin, Collider2D{.size = {1.2F, 0.5F}, .density = 0.5F});
    level.add<SpriteRenderer>(
        cabin, SpriteRenderer{.texture = art.white, .size = {1.2F, 0.5F}, .tint = kSteelColor});
    setParent(level.world(), cabin, playground.chassis);
    for (usize i = 0; i < playground.wheels.size(); ++i) {
        const Vec2 mount{i == 0 ? -0.8F : 0.8F, -0.45F};
        const Entity wheel = addBody(
            level, art, kStart + mount, {.r = 0.85F, .g = 0.85F, .b = 0.9F},
            Collider2D{
                .shape = ColliderShape::Circle, .size = Vec2{0.8F}, .density = 1.5F, .friction = 1.5F});
        level.add<Joint2D>(wheel, Joint2D{.type = JointType::Wheel,
                                          .other = playground.chassis,
                                          .otherAnchor = mount,
                                          .limited = true,
                                          .lower = -0.25F,
                                          .upper = 0.25F,
                                          .motor = true,
                                          .motorForce = 10.0F,
                                          .spring = 4.0F});
        playground.wheels[i] = wheel;
    }
}

// A sensor stops nothing and says what comes in.
void addGate(Scene& level, const Art& art, Playground& playground) {
    playground.gate = level.spawn();
    level.add<Transform>(playground.gate, Transform{.position = {kGatePosition, 0.0F}});
    level.add<Collider2D>(playground.gate, Collider2D{.size = {0.6F, 5.0F}, .sensor = true});
    level.add<SpriteRenderer>(
        playground.gate,
        SpriteRenderer{.texture = art.white, .size = {0.6F, 5.0F}, .tint = kGateColor, .layer = 1});
    playground.counter = level.spawn();
    level.add<Transform>(playground.counter, Transform{.position = {kGatePosition + Vec2{0.0F, 3.1F}, 0.0F}});
    level.add<Text>(playground.counter,
                    Text{.text = "0", .size = 0.9F, .align = TextAlign::Center, .pivot = {0.5F, 0.5F}});
}

void build(Scene& level, const Art& art) {
    const Entity camera = level.spawn();
    level.add<Transform>(camera);
    level.add<Camera>(camera, Camera{.projection = Orthographic{.height = kViewHeight},
                                     .clearColor = {.r = 0.02F, .g = 0.03F, .b = 0.05F, .a = 1.0F}});
    const Entity help = level.spawn();
    level.add<Transform>(help, Transform{.position = {0.0F, 8.3F, 0.0F}});
    level.add<Text>(help,
                    Text{.text = "Mouse: drag   Right mouse: crate   A, D: drive   F1: solver   R: again",
                         .size = 0.5F,
                         .align = TextAlign::Center,
                         .pivot = {0.5F, 0.5F}});
    auto& playground = level.world().resource<Playground>();
    playground = {};
    addGround(level, art);
    addPyramid(level, art);
    addWreckingBall(level, art);
    addCar(level, art, playground);
    addGate(level, art, playground);
}

// Counts the bodies that enter the gate.
void countAtGate(SystemContext& ctx) {
    auto& playground = ctx.resource<Playground>();
    const u32 before = playground.through;
    ctx.readEvents<CollisionStarted>([&](const CollisionStarted& touch) {
        const std::optional<Entity> other = touch.other(playground.gate);
        // The ground, which the gate stands in, has no body.
        playground.through += other && ctx.has<RigidBody2D>(*other) ? 1U : 0U;
    });
    if (playground.through != before) {
        if (Text* counter = ctx.tryGet<Text>(playground.counter)) {
            counter->text = std::format("{}", playground.through);
        }
    }
}

// Where the mouse is in the world. Its pixels are those of the window, which can differ from the picture's.
std::optional<Vec2> mouseInWorld(App& app, Scene& level) {
    const auto& extraction = level.world().resource<RenderExtraction>();
    const UVec2 windowSize = app.window().windowSize();
    if (windowSize.x == 0 || windowSize.y == 0) {
        return std::nullopt;
    }
    const Vec2 pixel = app.input().mousePosition() * Vec2{extraction.targetSize} / Vec2{windowSize};
    const auto hit = viewPointToWorld(extraction, pixel);
    return hit ? std::optional(hit->world) : std::nullopt;
}

// Takes hold of the dynamic body at `point`, if there is one. The joint is on a child of the body, because
// the body may have one of its own.
void grab(Scene& level, Vec2 point) {
    World& world = level.world();
    std::vector<Entity> found;
    world.resource<PhysicsWorld2D>().overlap(teserra::physics::Circle{.radius = 0.0F}, point, found);
    for (const Entity entity : found) {
        const auto* body = world.isAlive(entity) ? world.tryGet<RigidBody2D>(entity) : nullptr;
        if (body == nullptr || body->type != BodyType::Dynamic) {
            continue;
        }
        const Mat4 toBody = math::inverse(world.get<Transform>(entity).matrix());
        const Entity hand = level.spawn();
        level.add<Transform>(hand);
        level.add<Joint2D>(hand, Joint2D{.type = JointType::Mouse,
                                         .anchor = Vec2{toBody * Vec4{point, 0.0F, 1.0F}},
                                         .otherAnchor = point,
                                         .motorForce = 1500.0F});
        setParent(world, hand, entity);
        world.resource<Playground>().hand = hand;
        return;
    }
}

void drag(Scene& level, bool held, bool pressed, Vec2 point) {
    World& world = level.world();
    Entity& hand = world.resource<Playground>().hand;
    if (!world.isAlive(hand)) {
        hand = {};
    }
    if (pressed && hand.isNull()) {
        grab(level, point);
    } else if (held && !hand.isNull()) {
        world.get<Joint2D>(hand).otherAnchor = point;
    } else if (!held && !hand.isNull()) {
        world.destroy(hand);
        hand = {};
    }
}

void drive(Scene& level, f32 direction) {
    for (const Entity wheel : level.world().resource<Playground>().wheels) {
        // Clockwise is to the right.
        level.world().get<Joint2D>(wheel).motorSpeed = -direction * kCarSpeed;
    }
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    bool autoplay = false;
    for (int i = 1; i < argc; ++i) {
        autoplay = autoplay || std::string_view(argv[i]) == "--autoplay";
    }
    App app{{.title = "Teserra: physics playground", .windowSize = {1280, 720}, .args = {argc, argv}}};
    if (!app.isInitialized()) {
        return 1;
    }
    const Art art{.white = teserra::renderer::whiteTexture(app.assets(), app.device()),
                  .disc = makeDisc(app)};
    Scene& level = app.scenes().create("playground");
    level.world().insertResource<Playground>();
    level.systems()
        .add(Phase::Update, "count_at_gate", countAtGate)
        .writes<Text>()
        .reads<RigidBody2D>()
        .writesResource<Playground>()
        .readsEvents<CollisionStarted>();
    build(level, art);

    u32 frame = 0;
    const int exitCode = app.run(
        level, {.update = [&](App& running, f32) {
            ++frame;
            const Input& input = running.input();
            if (input.wasPressed(Key::Escape)) {
                running.quit();
            }
            if (input.wasPressed(Key::R) || (autoplay && frame == 500)) {
                level.reset();
                build(level, art);
                return;
            }
            if (input.wasPressed(Key::F1) || (autoplay && frame == 300)) {
                auto& debug = level.world().resource<PhysicsDebug>();
                debug.enabled = !debug.enabled;
            }
            const f32 right = input.isDown(Key::D) || input.isDown(Key::Right) ? 1.0F : 0.0F;
            const f32 left = input.isDown(Key::A) || input.isDown(Key::Left) ? 1.0F : 0.0F;
            drive(level, autoplay ? 1.0F : right - left);

            if (autoplay) {
                // Lifts a crate of the pyramid in an arc, then lets go of it.
                constexpr u32 kGrab = 30;
                constexpr u32 kDrop = 150;
                const f32 time = static_cast<f32>(std::max(frame, kGrab) - kGrab) / 120.0F;
                const Vec2 point{-8.95F + (time * 2.0F), kFloor + 0.4F + (time * 6.0F)};
                drag(level, frame >= kGrab && frame < kDrop, frame == kGrab, point);
            } else if (const auto mouse = mouseInWorld(running, level)) {
                drag(level, input.isDown(MouseButton::Left), input.wasPressed(MouseButton::Left), *mouse);
                if (input.wasPressed(MouseButton::Right)) {
                    addBody(level, art, *mouse, kCrateColor, Collider2D{.size = Vec2{0.8F}});
                }
            }
        }});
    log::flush();
    return exitCode;
}
