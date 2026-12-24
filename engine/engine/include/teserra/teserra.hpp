#pragma once

// Everything a game usually needs, in one include (docs/architecture/public-api.md): the App, scenes, the
// ECS, components for sprites, cameras, tilemaps and collision, input, sound, assets, debug draw and math.
// Link Teserra::Engine. Lower-level headers (<teserra/rhi/...>, <teserra/renderer/...>) stay available for
// advanced use. Names keep their namespaces: engine::App, scene::Transform, ecs::SystemContext.
//
// Small games can drop the namespaces of the names they use most with the prelude (ADR-0028), which only adds
// using-declarations and never renames:
//
//   using namespace teserra::prelude;
//   App app{{.title = "Game", .args = {argc, argv}}};
//   level.add<SpriteRenderer>(hero, SpriteRenderer{.texture =
//   app.assets().load<Texture>("assets://hero.png")});

#include <teserra/assets/json_writer.hpp>
#include <teserra/assets/save_data.hpp>
#include <teserra/audio/audio_clip.hpp>
#include <teserra/audio/audio_engine.hpp>
#include <teserra/audio/mixer.hpp>
#include <teserra/audio/sound_container.hpp>
#include <teserra/core/curve.hpp>
#include <teserra/core/easing.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/schedule.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/engine/default_font.hpp>
#include <teserra/platform/gamepad.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/platform/input_actions.hpp>
#include <teserra/platform/key.hpp>
#include <teserra/platform/mouse_button.hpp>
#include <teserra/platform/services.hpp>
#include <teserra/renderer/animation_clip.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/renderer/material.hpp>
#include <teserra/renderer/sprite_sheet.hpp>
#include <teserra/scene/audio_components.hpp>
#include <teserra/scene/camera_blend.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_shake.hpp>
#include <teserra/scene/camera_transition.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/captions.hpp>
#include <teserra/scene/character_controller.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/crowd.hpp>
#include <teserra/scene/flow_field.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/lights.hpp>
#include <teserra/scene/parallax.hpp>
#include <teserra/scene/particles.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/post_process.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/sprite_animation.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/text_images.hpp>
#include <teserra/scene/tile_queries.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/tween.hpp>
#include <teserra/scene/typed_text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>
#include <teserra/scene/view_queries.hpp>

/// The names a small game uses most, without their namespaces: `using namespace teserra::prelude;`. Every
/// name is the engine's own entity (a using-declaration), so qualified and unqualified names mix freely.
/// Engine code and the examples that show the layers keep qualified names.
namespace teserra::prelude {

// Scalars, vectors and colors, log categories, and the math and log functions as math::length(),
// log::flush().
using teserra::Aabb;
using teserra::Color;
using teserra::CurveKey;
using teserra::Ease;
using teserra::f32;
using teserra::f64;
using teserra::i16;
using teserra::i32;
using teserra::i64;
using teserra::i8;
using teserra::IVec2;
using teserra::LogCategory;
using teserra::Mat3;
using teserra::Mat4;
using teserra::Quat;
using teserra::Rect;
using teserra::u16;
using teserra::u32;
using teserra::u64;
using teserra::u8;
using teserra::usize;
using teserra::UVec2;
using teserra::Vec2;
using teserra::Vec3;
using teserra::Vec4;
namespace math = teserra::math;
namespace log = teserra::log;

// The App.
using engine::App;
using engine::AppCallbacks;
using engine::AppConfig;

// The ECS.
using ecs::Commands;
using ecs::Entity;
using ecs::Phase;
using ecs::SystemContext;
using ecs::World;

// Scenes and their components.
using scene::AmbientLight;
using scene::AnimationFinished;
using scene::AnimationMode;
using scene::AsyncFlowField;
using scene::AudioListener;
using scene::AudioSource;
using scene::Bloom;
using scene::Camera;
using scene::CameraFollow;
using scene::CameraLimits;
using scene::CameraShake;
using scene::CharacterController2D;
using scene::Children;
using scene::ChromaticAberration;
using scene::Collider;
using scene::Collider2D;
using scene::ColliderShape;
using scene::ColorGrade;
using scene::CrowdBody;
using scene::CrowdCongestion;
using scene::CrowdGrid;
using scene::CrowdSteering;
using scene::Distortion;
using scene::FlowField;
using scene::GlobalTransform;
using scene::HeatHaze;
using scene::Joint2D;
using scene::JointBroken;
using scene::kMaxHeatHazes;
using scene::kMaxShockwaves;
using scene::NavGrid;
using scene::Orthographic;
using scene::Parent;
using scene::ParticleCollision;
using scene::ParticleEmitter;
using scene::Perspective;
using scene::PhysicsWorld2D;
using scene::PointLight2D;
using scene::PostProcess;
using scene::RigidBody2D;
using scene::Scene;
using scene::Shockwave;
using scene::SpriteAnimation;
using scene::SpriteRenderer;
using scene::SubEmitter;
using scene::SubEmitterTrigger;
using scene::Text;
using scene::TextAlign;
using scene::Tilemap;
using scene::TilemapCollider2D;
using scene::TilemapRenderer;
using scene::Tileset;
using scene::Time;
using scene::Transform;
using scene::Tween;
using scene::TweenFinished;
using scene::TweenMode;
using scene::TweenTarget;
using scene::TweenTrack;
using scene::UiButton;
using scene::UiClicked;
using scene::UiFocus;
using scene::UiNineSlice;
using scene::UiPointer;
using scene::UiProgressBar;
using scene::UiRect;
using scene::UiSettings;
using scene::UiSlider;
using scene::UiValueChanged;
using scene::Vignette;
using scene::Wind;

// Input.
using platform::ActionId;
using platform::ActionKind;
using platform::ActionSource;
using platform::ActionState;
using platform::Axis2DKeys;
using platform::AxisHalf;
using platform::AxisSource;
using platform::GamepadAxis;
using platform::GamepadButton;
using platform::GamepadStick;
using platform::Input;
using platform::InputActions;
using platform::InputDevice;
using platform::Key;
using platform::MouseButton;

// Platform services: achievements, stats and presence (App::services(), the GameServices resource).
using platform::GameServices;
using platform::Presence;
using platform::StatValue;

// Sound: the mix and what picks the clips (the AudioEngine is App::audio()).
using audio::AudioMixer;
using audio::MixSnapshot;
using audio::Playlist;
using audio::SoundContainer;

// Assets.
using assets::Asset;
using assets::JsonWriter;
using assets::SaveData;
using assets::SaveLoad;
using assets::SaveStatus;
using audio::AudioClip;
using renderer::AnimationClip;
using renderer::DebugDrawList;
using renderer::Font;
using renderer::Material;
using renderer::MaterialInstance;
using renderer::SpriteSheet;
using renderer::Texture;

} // namespace teserra::prelude
