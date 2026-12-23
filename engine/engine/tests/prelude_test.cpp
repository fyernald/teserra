// teserra::prelude (#343, ADR-0028 finding 5): it only adds names. Every name is the same entity as its
// qualified one, so code that mixes prelude names with qualified ones, or with `using namespace teserra;`,
// compiles without ambiguity.

#include <teserra/teserra.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <type_traits>

namespace prelude = teserra::prelude;
using namespace teserra; // together with the prelude below: no ambiguous names
using namespace teserra::prelude;

static_assert(std::is_same_v<prelude::App, engine::App>);
static_assert(std::is_same_v<prelude::AppConfig, engine::AppConfig>);
static_assert(std::is_same_v<prelude::AppCallbacks, engine::AppCallbacks>);
static_assert(std::is_same_v<prelude::Entity, ecs::Entity>);
static_assert(std::is_same_v<prelude::SystemContext, ecs::SystemContext>);
static_assert(std::is_same_v<prelude::Phase, ecs::Phase>);
static_assert(std::is_same_v<prelude::World, ecs::World>);
static_assert(std::is_same_v<prelude::Commands, ecs::Commands>);
static_assert(std::is_same_v<prelude::Scene, scene::Scene>);
static_assert(std::is_same_v<prelude::Transform, scene::Transform>);
static_assert(std::is_same_v<prelude::GlobalTransform, scene::GlobalTransform>);
static_assert(std::is_same_v<prelude::SpriteRenderer, scene::SpriteRenderer>);
static_assert(std::is_same_v<prelude::TilemapRenderer, scene::TilemapRenderer>);
static_assert(std::is_same_v<prelude::Tilemap, scene::Tilemap>);
static_assert(std::is_same_v<prelude::Tileset, scene::Tileset>);
static_assert(std::is_same_v<prelude::Camera, renderer::Camera>);
static_assert(std::is_same_v<prelude::Orthographic, renderer::Orthographic>);
static_assert(std::is_same_v<prelude::Perspective, renderer::Perspective>);
static_assert(std::is_same_v<prelude::Collider, scene::Collider>);
static_assert(std::is_same_v<prelude::Collider2D, scene::Collider2D>);
static_assert(std::is_same_v<prelude::RigidBody2D, scene::RigidBody2D>);
static_assert(std::is_same_v<prelude::Parent, scene::Parent>);
static_assert(std::is_same_v<prelude::Children, scene::Children>);
static_assert(std::is_same_v<prelude::Time, scene::Time>);
static_assert(std::is_same_v<prelude::AudioSource, scene::AudioSource>);
static_assert(std::is_same_v<prelude::AudioListener, scene::AudioListener>);
static_assert(std::is_same_v<prelude::Key, platform::Key>);
static_assert(std::is_same_v<prelude::MouseButton, platform::MouseButton>);
static_assert(std::is_same_v<prelude::GamepadButton, platform::GamepadButton>);
static_assert(std::is_same_v<prelude::GamepadAxis, platform::GamepadAxis>);
static_assert(std::is_same_v<prelude::Input, platform::Input>);
static_assert(std::is_same_v<prelude::GameServices, platform::GameServices>);
static_assert(std::is_same_v<prelude::Presence, platform::Presence>);
static_assert(std::is_same_v<prelude::Asset<prelude::Texture>, assets::Asset<renderer::Texture>>);
static_assert(std::is_same_v<prelude::AudioClip, audio::AudioClip>);
static_assert(std::is_same_v<prelude::SpriteSheet, renderer::SpriteSheet>);
static_assert(std::is_same_v<prelude::Material, renderer::Material>);
static_assert(std::is_same_v<prelude::MaterialInstance, renderer::MaterialInstance>);
static_assert(std::is_same_v<prelude::DebugDrawList, renderer::DebugDrawList>);
static_assert(std::is_same_v<prelude::Text, scene::Text>);
static_assert(std::is_same_v<prelude::TextAlign, renderer::TextAlign>);
static_assert(std::is_same_v<prelude::PointLight2D, scene::PointLight2D>);
static_assert(std::is_same_v<prelude::AmbientLight, scene::AmbientLight>);
static_assert(std::is_same_v<prelude::PostProcess, renderer::PostProcess>);
static_assert(std::is_same_v<prelude::FlowField, scene::FlowField>);
static_assert(std::is_same_v<prelude::SubEmitter, scene::SubEmitter>);
static_assert(std::is_same_v<prelude::ParticleCollision, scene::ParticleCollision>);
static_assert(std::is_same_v<prelude::NavGrid, scene::NavGrid>);
static_assert(std::is_same_v<prelude::AsyncFlowField, scene::AsyncFlowField>);
static_assert(std::is_same_v<prelude::Font, renderer::Font>);
static_assert(std::is_same_v<prelude::Vec2, teserra::Vec2>);
static_assert(std::is_same_v<prelude::Color, teserra::Color>);
static_assert(std::is_same_v<prelude::CurveKey<f32>, teserra::CurveKey<f32>>);
static_assert(std::is_same_v<prelude::f32, teserra::f32>);
static_assert(std::is_same_v<prelude::LogCategory, teserra::LogCategory>);

TEST_CASE("prelude: unqualified names, math:: and log:: resolve to the engine's", "[engine][prelude]") {
    // Unqualified names found through both using-directives name one entity each.
    const Vec2 direction = math::normalize(Vec2{3.0F, 4.0F});
    CHECK(math::length(direction) == Catch::Approx(1.0F));
    const Transform transform{.position = {1.0F, 2.0F, 0.0F}};
    CHECK(transform.position2D() == Vec2{1.0F, 2.0F});
    CHECK(Key::Escape == platform::Key::Escape);
    log::flush();
}
