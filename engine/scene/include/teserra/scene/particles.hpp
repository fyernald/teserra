#pragma once

// Particles (#408): a ParticleEmitter component spawns small sprites that move, grow or shrink and fade over
// their lifetime: sparks, smoke, dust, magic. The particle system simulates them on the CPU in PostUpdate,
// after the transforms, and render extraction draws each live particle as a sprite item, so they sort with
// sprites by layer. Steady state allocates nothing: an emitter's storage is reserved to its cap on its first
// update. Particles can turn, swing from side to side and drift with the scene's Wind (#457): leaves, rain,
// blown dust. ParticleAttractor entities pull them in or push them away (#595): a vortex, a magnet, a blast.
// Size, color and speed can follow keyed curves over a particle's life (#595): smoke that swells and then
// thins, a spark that flares white, then orange, then out.
// Sub-emitters (#595) make another emitter emit where a particle is born, dies or hits something: a rocket
// that bursts into sparks, a spark that leaves a puff of smoke. ParticleCollision (#595) stops particles on
// solid tiles and colliders, where they bounce, slide and lose life: sparks on a floor, rain on a roof. An
// emitter with `simulation = ParticleSimulation::Gpu` keeps its particles on the GPU instead (ADR-0043): a
// million sparks for the CPU cost of one emitter, with the features the GPU path has.
//
//   const ecs::Entity torch = level.spawn();
//   level.add<Transform>(torch, Transform{.position = {2.0F, 0.0F, 0.0F}});
//   level.add<ParticleEmitter>(torch, ParticleEmitter{.texture = glow,
//                                                     .rate = 40.0F,
//                                                     .speed = 1.5F,
//                                                     .direction = math::radians(90.0F), // up
//                                                     .spread = 0.6F,
//                                                     .startColor = {1.0F, 0.7F, 0.2F, 1.0F},
//                                                     .endColor = {1.0F, 0.2F, 0.0F, 0.0F}});
//   ...
//   ctx.tryGet<ParticleEmitter>(enemy)->burst(30); // a one-off burst, on the next update
//
//   emitter.sizeOverLife = {{.time = 0.0F, .value = 0.1F, .ease = Ease::QuadOut}, // grows fast,
//                           {.time = 0.4F, .value = 0.6F},                        // then shrinks away
//                           {.time = 1.0F, .value = 0.0F}};
//   rocket.subEmitters = {{.emitter = sparks, .trigger = SubEmitterTrigger::Death, .count = 40}};
//   sparks.collision = {.tilemap = level, .layer = "walls", .bounce = 0.5F};

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/curve.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/scene/render_enum_names.hpp>

#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// One live particle, in the emitter's space: the world, or the emitter's local space with `localSpace`.
struct Particle {
    /// Where the particle is.
    Vec2 position{};
    /// How fast it moves, in units a second.
    Vec2 velocity{};
    /// Seconds since it was born.
    f32 age = 0.0F;
    /// Seconds it lives.
    f32 lifetime = 1.0F;
    /// Radians counter-clockwise, and how fast it turns on, in radians a second.
    f32 angle = 0.0F;
    /// How fast it turns, in radians a second.
    f32 spin = 0.0F;
    /// Where in its sway the particle started, in radians.
    f32 phase = 0.0F;
};

/// Where an emitter's particles live and move (ADR-0043). Scene files write it by name, "Cpu" or "Gpu".
enum class ParticleSimulation : u8 {
    /// On the CPU, in the particle system, drawn as sprites: every feature, and the particles can be read.
    Cpu,
    /// On the GPU, stepped by compute shaders and drawn with one draw, whatever their number. It has the
    /// emission (rate, bursts), lifetime, speed, cone, spawn box, gravity, drag, rotation, the curves over
    /// life, the texture, the blend, the layer and local space. An emitter that uses another feature
    /// (gpuParticleLimit()) runs on the CPU, with a warning; so does every emitter of a scene that the App
    /// does not render (tests, headless servers). Its particles cannot be read (live() is empty), are not
    /// sorted among themselves or with the sprites of their layer, and are drawn after them.
    Gpu,
};

/// When a sub-emitter emits: as a particle of its emitter is born, as one dies (at the end of its life, or
/// swallowed by an attractor), or as one hits a tile or a collider (ParticleCollision).
enum class SubEmitterTrigger : u8 {
    Birth,
    Death,
    Collision,
};

/// What stops the particles of an emitter (#595): the solid tiles of one tilemap layer, with their shapes
/// (Tileset::collision()), and the colliders of the last collision update whose layer meets `colliders`. A
/// particle that hits one stops on it, bounces off with `bounce` of its speed into the surface and keeps
/// `1 - friction` of its speed along it, and loses `lifeLost` of its lifetime. A particle stops at its first
/// hit in an update and moves on from there in the next. Particles in local space never collide.
struct ParticleCollision {
    /// The entity with the Tilemap (and the TilemapRenderer whose tileset gives the tiles' collision) whose
    /// tiles stop particles; none for no tiles.
    ecs::Entity tilemap{};
    /// The layer of `tilemap` whose solid tiles stop particles. A tilemap without a layer of this name
    /// asserts, since a misspelled name would let every particle through.
    std::string layer{};
    /// The collider layers (Collider::layer) that stop particles; 0 for none.
    u32 colliders = 0;
    /// The share of the speed into the surface that a particle keeps, going back out: 0 stops it on the
    /// surface, 1 bounces it as fast as it came.
    f32 bounce = 0.3F;
    /// The share of the speed along the surface that a particle loses at each hit.
    f32 friction = 0.2F;
    /// The share of its lifetime that a particle loses at each hit: 1 ends it at its first hit.
    f32 lifeLost = 0.0F;
};

/// Another ParticleEmitter that emits `count` particles where a particle of this emitter is born, dies or
/// hits something, on the next update: the burst of a firework rocket, the smoke of a dying spark. The other
/// emitter keeps its own settings, cap and random sequence; its own rate and bursts go on as before.
struct SubEmitter {
    /// The entity with the ParticleEmitter that emits; one without one (or a null entity) does nothing.
    ecs::Entity emitter{};
    /// Whether it emits as a particle is born or as one dies.
    SubEmitterTrigger trigger = SubEmitterTrigger::Death;
    /// Particles emitted for each particle born or dying.
    u32 count = 1;
};

/// Particles waiting to be emitted at a place in the world: emitAt() and sub-emitters.
struct ParticleSpawn {
    /// Where in the world, in world units.
    Vec2 position{};
    /// How many particles.
    u32 count = 0;
};

/// A sub-emitter that went off this update, waiting to reach its emitter: state of the particle system.
struct SubEmission {
    /// The entity whose ParticleEmitter emits them.
    ecs::Entity emitter{};
    /// Where and how many.
    ParticleSpawn spawn{};
};

/// The air of a scene, a resource of every Scene: carries the particles of emitters with a windInfluence.
struct Wind {
    /// Units a second.
    Vec2 velocity{};
};

/// A point at the entity's GlobalTransform that pulls the world-space particles of emitters with an
/// attractorInfluence toward it, or pushes them away: a portal that drinks sparks, a magnet, a blast wave.
/// The pull is `strength` at the center and falls off linearly to nothing at `radius`.
struct ParticleAttractor {
    /// Units a second squared toward the attractor at its center; negative pushes particles away.
    f32 strength = 10.0F;
    /// How far it reaches, in world units; 0 or less reaches nothing.
    f32 radius = 5.0F;
    /// Particles that come closer than this die, as if swallowed; 0 swallows none.
    f32 absorbRadius = 0.0F;
    /// False leaves the particles alone, as if the attractor were not there.
    bool enabled = true;
};

/// How many attractors act on the particles at once: past it, the ones later in the view are left out.
inline constexpr usize kMaxParticleAttractors = 32;

/// Spawns and draws particles at the entity's GlobalTransform. The settings are plain fields; the live
/// particles and the emission state belong to the particle system.
struct ParticleEmitter {
    /// The image of every particle; a texture that is not ready draws nothing (the particles still move).
    assets::Asset<renderer::Texture> texture{};
    /// Particles a second while `emitting`.
    f32 rate = 10.0F;
    /// Whether it spawns particles by `rate`; bursts and emitAt() work regardless.
    bool emitting = true;
    /// The most particles alive at once; emission beyond it is dropped. Storage for this many is reserved.
    u32 maxParticles = 256;
    /// Seconds a particle lives, plus or minus up to `lifetimeJitter`.
    f32 lifetime = 1.0F;
    /// How much the lifetime varies, in seconds, each way.
    f32 lifetimeJitter = 0.0F;
    /// Units a second at spawn, plus or minus up to `speedJitter`.
    f32 speed = 1.0F;
    /// How much the speed varies, in units a second, each way.
    f32 speedJitter = 0.0F;
    /// The direction of emission in radians in the emitter's space (0 along +x, pi/2 up), and the width of
    /// the cone around it; 2 pi emits in every direction.
    f32 direction = 0.0F;
    /// The width of the cone of emission, in radians.
    f32 spread = 2.0F * std::numbers::pi_v<f32>;
    /// Particles start anywhere in this box around the emitter (half extents); zero starts them at its
    /// origin.
    Vec2 spawnArea{0.0F};
    /// Acceleration in units a second squared, and the share of velocity lost per second (0 to 1).
    Vec2 gravity{0.0F};
    /// The share of velocity lost per second, 0 to 1.
    f32 drag = 0.0F;
    /// Size in world units and color over a particle's life, interpolated linearly from start to end, unless
    /// the curve of the same value below has keys.
    f32 startSize = 0.2F;
    /// The size at the end of a particle's life, in world units.
    f32 endSize = 0.0F;
    /// The color at the start of a particle's life.
    Color startColor{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// The color at the end of a particle's life.
    Color endColor{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.0F};
    /// The size of a particle over its life as a keyed curve, each key's time a share of the life (0 at
    /// birth, 1 at death), sorted by time. With keys it replaces startSize and endSize.
    std::vector<CurveKey<f32>> sizeOverLife{};
    /// The color of a particle over its life, keyed as sizeOverLife. With keys it replaces startColor and
    /// endColor.
    std::vector<CurveKey<Color>> colorOverLife{};
    /// How fast a particle moves along its velocity over its life, keyed as sizeOverLife: 1 is as it is, 0
    /// stops it, and gravity and drag still act on the velocity. Without keys it is 1.
    std::vector<CurveKey<f32>> speedOverLife{};
    /// How the particles combine with what is behind them.
    renderer::SpriteBlend blend = renderer::SpriteBlend::Additive;
    /// Not darkened by 2D lighting, like SpriteRenderer::emissive: sparks and embers.
    bool emissive = false;
    /// The layer the particles draw on, as SpriteRenderer::layer.
    i16 layer = 0;
    /// The depth that orders the particles among the sprites of their layer.
    f32 sortDepth = 0.0F;
    /// False (the default): particles live in the world and stay where they were emitted when the emitter
    /// moves. True: they live in the emitter's space and move, turn and scale with it.
    bool localSpace = false;
    /// The random sequence's seed; 0 derives one from the entity, so emitters differ.
    u32 seed = 0;
    /// How a particle is turned when it spawns (radians counter-clockwise) and how fast it turns on (radians
    /// a second), each plus or minus up to its jitter.
    f32 startAngle = 0.0F;
    /// How much the start angle varies, in radians, each way.
    f32 startAngleJitter = 0.0F;
    /// How fast a particle turns on, in radians a second.
    f32 angularVelocity = 0.0F;
    /// How much the angular velocity varies, in radians a second, each way.
    f32 angularVelocityJitter = 0.0F;
    /// A swing from side to side along x, up to `swayAmplitude` units each way, `swayFrequency` times a
    /// second; each particle starts elsewhere in it.
    f32 swayAmplitude = 0.0F;
    /// How many swings a second.
    f32 swayFrequency = 1.0F;
    /// How much of the scene's Wind carries world-space particles: 0 none, 1 at the wind's speed.
    f32 windInfluence = 0.0F;
    /// How much the scene's ParticleAttractors move world-space particles: 0 none, 1 at their full strength.
    /// A local-space emitter's particles are left alone, as by the wind.
    f32 attractorInfluence = 0.0F;
    /// The tiles and colliders that stop the particles; none by default.
    ParticleCollision collision{};
    /// Other emitters that emit where particles of this one are born, die or hit something (see SubEmitter).
    std::vector<SubEmitter> subEmitters{};
    /// Draws particles on the PixelSnap grid, if the scene has one, so pixel art does not shimmer.
    bool snapToPixels = false;
    /// Where the particles live and move: on the CPU (the default) or the GPU.
    ParticleSimulation simulation = ParticleSimulation::Cpu;

    /// Emits `count` particles at once on the next update, besides the rate.
    void burst(u32 count) noexcept { pendingBurst += count; }
    /// The size of a particle at `life` (0 at birth, 1 at death): sizeOverLife, or startSize to endSize.
    [[nodiscard]] f32 sizeAt(f32 life) const noexcept;
    /// The color of a particle at `life`: colorOverLife, or startColor to endColor.
    [[nodiscard]] Color colorAt(f32 life) const noexcept;
    /// The factor of a particle's speed at `life`: speedOverLife, or 1.
    [[nodiscard]] f32 speedAt(f32 life) const noexcept;
    /// The largest size a particle has over its life, for the bounds of the drawn particles: the largest key
    /// of sizeOverLife (an easing curve that overshoots, such as BackOut, can pass it by a little), or the
    /// larger of startSize and endSize.
    [[nodiscard]] f32 largestSize() const noexcept;
    /// Emits `count` particles at `position` in the world on the next update, besides the rate, as if the
    /// emitter were there: what a sub-emitter does, for a game's own hits and pickups.
    void emitAt(Vec2 position, u32 count) { pendingSpawns.push_back({.position = position, .count = count}); }
    /// The live particles.
    [[nodiscard]] std::span<const Particle> live() const noexcept { return particles; }

    // State of the particle system; games read it through live() and leave it alone.
    /// The live particles, which `live()` gives.
    std::vector<Particle> particles{};
    /// The particles of bursts that the next update emits.
    u32 pendingBurst = 0;
    /// Particles asked for at a place (emitAt() and sub-emitters), emitted on the next update; never more
    /// places than maxParticles wait from sub-emitters.
    std::vector<ParticleSpawn> pendingSpawns{};
    /// The sub-emitters of this emitter that went off during the update, handed to their emitters at its end.
    std::vector<SubEmission> fired{};
    /// The fraction of a particle that `rate` owes, carried to the next update.
    f32 emitDebt = 0.0F;
    /// The state of the random sequence.
    u32 random = 0;
    /// Whether the last update spawned on the GPU (simulation is Gpu, gpuParticleLimit() is empty and the
    /// scene is rendered); the particles of `particles` still age out on the CPU.
    bool onGpu = false;
    /// Whether the warning that the emitter runs on the CPU was logged.
    bool warnedCpu = false;
    /// The particles the last update spawns on the GPU.
    u32 gpuSpawns = 0;
    /// The seconds the last update steps the GPU particles.
    f32 gpuSeconds = 0.0F;
    /// The random seed of the last update's GPU spawns.
    u32 gpuSeed = 0;
    /// The frame (Time::frame()) of the last update on the GPU, so a frame without one spawns and steps
    /// nothing.
    u64 gpuFrame = 0;
};

/// What keeps `emitter`'s particles off the GPU path (ParticleSimulation::Gpu): the first feature it uses
/// that the path lacks, in words for a warning ("sub-emitters", "collision", "attractors", "wind", "sway",
/// "pixel snapping", "emissive", "emitAt()"), or empty when it has none.
[[nodiscard]] std::string_view gpuParticleLimit(const ParticleEmitter& emitter) noexcept;

/// The name the particle system is registered under, to order a game's systems around it.
inline constexpr std::string_view kParticleSystemName = "teserra.particles";

/// Ages, moves, turns and removes particles, then emits new ones (rate and bursts), for every ParticleEmitter
/// with a GlobalTransform; ParticleAttractors with a GlobalTransform pull and swallow world-space ones, and
/// tiles and colliders stop them (ParticleCollision). The sub-emitters that go off are handed to their
/// emitters, which emit on the next update. Registered by Scene in PostUpdate, after the transforms and the
/// collisions.
void particleSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::ParticleEmitter, "ParticleEmitter");
TESERRA_COMPONENT(teserra::scene::Wind, "Wind");
TESERRA_COMPONENT(teserra::scene::ParticleAttractor, "ParticleAttractor");
TESERRA_ENUM(teserra::scene::ParticleSimulation, Cpu, Gpu);
TESERRA_FIELDS(teserra::scene::ParticleEmitter, emitting, rate, maxParticles, lifetime, lifetimeJitter, speed,
               speedJitter, direction, spread, spawnArea, gravity, drag, startSize, endSize, startColor,
               endColor, blend, emissive, layer, sortDepth, localSpace, seed, startAngle, startAngleJitter,
               angularVelocity, angularVelocityJitter, swayAmplitude, swayFrequency, windInfluence,
               attractorInfluence, snapToPixels, simulation);
TESERRA_FIELDS(teserra::scene::ParticleAttractor, strength, radius, absorbRadius, enabled);
