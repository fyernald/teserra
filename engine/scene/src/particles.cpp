#include <teserra/scene/particles.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/tile_queries.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <span>

namespace teserra::scene {

namespace {

// xorshift32: fast, and the same sequence for the same seed on every platform.
f32 nextRandom(u32& state) noexcept {
    state ^= state << 13U;
    state ^= state >> 17U;
    state ^= state << 5U;
    return static_cast<f32>(state >> 8U) / static_cast<f32>(1U << 24U);
}

// A value in [center - jitter, center + jitter].
f32 jittered(u32& state, f32 center, f32 jitter) noexcept {
    return center + (((nextRandom(state) * 2.0F) - 1.0F) * jitter);
}

constexpr f32 kTau = 2.0F * std::numbers::pi_v<f32>;

void spawn(ParticleEmitter& emitter, Vec2 origin, f32 turn) {
    u32& random = emitter.random;
    const f32 angle = turn + emitter.direction + ((nextRandom(random) - 0.5F) * emitter.spread);
    const f32 speed = std::max(0.0F, jittered(random, emitter.speed, emitter.speedJitter));
    const Vec2 area{jittered(random, 0.0F, emitter.spawnArea.x), jittered(random, 0.0F, emitter.spawnArea.y)};
    // The spawn box turns with the emitter in world space, as the direction does.
    const f32 cosine = std::cos(turn);
    const f32 sine = std::sin(turn);
    const Vec2 offset{(area.x * cosine) - (area.y * sine), (area.x * sine) + (area.y * cosine)};
    const f32 lifetime = std::max(1.0e-3F, jittered(random, emitter.lifetime, emitter.lifetimeJitter));
    // Drawn only for what the emitter uses, so one without turning or sway keeps its old sequence.
    const auto varied = [&](f32 center, f32 jitter) {
        return jitter != 0.0F ? jittered(random, center, jitter) : center;
    };
    const f32 startAngle = varied(emitter.startAngle, emitter.startAngleJitter);
    const f32 spin = varied(emitter.angularVelocity, emitter.angularVelocityJitter);
    const f32 phase = emitter.swayAmplitude != 0.0F ? nextRandom(random) * kTau : 0.0F;
    emitter.particles.push_back({
        .position = origin + offset,
        .velocity = Vec2{std::cos(angle), std::sin(angle)} * speed,
        .age = 0.0F,
        .lifetime = lifetime,
        .angle = startAngle + turn,
        .spin = spin,
        .phase = phase,
    });
}

// An attractor where it is this frame.
struct PlacedAttractor {
    Vec2 position{};
    f32 strength = 0.0F;
    f32 radius = 0.0F;
    f32 absorbRadiusSquared = 0.0F;
};

struct Attractors {
    std::array<PlacedAttractor, kMaxParticleAttractors> placed{};
    usize count = 0;

    [[nodiscard]] std::span<const PlacedAttractor> active() const noexcept { return {placed.data(), count}; }
};

Attractors placeAttractors(ecs::SystemContext& context) {
    Attractors attractors;
    for (auto [entity, attractor, global] : context.view<const ParticleAttractor, const GlobalTransform>()) {
        if (attractors.count == kMaxParticleAttractors) {
            break;
        }
        const bool reaches = attractor.radius > 0.0F && attractor.strength != 0.0F;
        if (!attractor.enabled || (!reaches && attractor.absorbRadius <= 0.0F)) {
            continue;
        }
        attractors.placed[attractors.count++] = {
            .position = Vec2{global.matrix[3]},
            .strength = reaches ? attractor.strength : 0.0F,
            .radius = std::max(attractor.radius, 0.0F),
            .absorbRadiusSquared =
                attractor.absorbRadius > 0.0F ? attractor.absorbRadius * attractor.absorbRadius : 0.0F,
        };
    }
    return attractors;
}

// The pull of the attractors on a particle at `position`, in units a second squared, or nothing when one of
// them swallows it.
std::optional<Vec2> attraction(std::span<const PlacedAttractor> attractors, Vec2 position) noexcept {
    Vec2 pull{0.0F};
    for (const PlacedAttractor& attractor : attractors) {
        const Vec2 toward = attractor.position - position;
        const f32 distanceSquared = math::dot(toward, toward);
        if (distanceSquared < attractor.absorbRadiusSquared) {
            return std::nullopt;
        }
        if (distanceSquared >= attractor.radius * attractor.radius || distanceSquared <= 1.0e-12F) {
            continue;
        }
        const f32 distance = std::sqrt(distanceSquared);
        pull += toward * (attractor.strength * (1.0F - (distance / attractor.radius)) / distance);
    }
    return pull;
}

// Where an emitter's particles are, and where its sub-emitters go off.
struct EmitterSpace {
    // The emitter's world matrix, and whether its particles live in its space rather than the world's.
    const Mat4& matrix;
    bool local = false;

    [[nodiscard]] Vec2 toWorld(Vec2 position) const noexcept {
        return local ? Vec2{matrix * Vec4{position, 0.0F, 1.0F}} : position;
    }
    [[nodiscard]] Vec2 fromWorld(Vec2 position) const noexcept {
        return local ? Vec2{math::inverse(matrix) * Vec4{position, 0.0F, 1.0F}} : position;
    }
};

// Records the sub-emitters of `emitter` that go off on `trigger` for a particle at `position` (the emitter's
// space); they reach their emitters at the end of the update.
void fire(ParticleEmitter& emitter, SubEmitterTrigger trigger, Vec2 position, const EmitterSpace& space) {
    for (const SubEmitter& sub : emitter.subEmitters) {
        if (sub.trigger == trigger && sub.count > 0) {
            emitter.fired.push_back(
                {.emitter = sub.emitter, .spawn = {.position = space.toWorld(position), .count = sub.count}});
        }
    }
}

// Emits up to `count` particles at `origin` (the emitter's space) within the cap, each setting off its birth
// sub-emitters.
void emit(ParticleEmitter& emitter, Vec2 origin, f32 turn, usize count, const EmitterSpace& space,
          bool birthFires) {
    const usize room =
        emitter.maxParticles > emitter.particles.size() ? emitter.maxParticles - emitter.particles.size() : 0;
    const usize emitted = std::min(count, room);
    for (usize i = 0; i < emitted; ++i) {
        spawn(emitter, origin, turn);
        if (birthFires) {
            fire(emitter, SubEmitterTrigger::Birth, emitter.particles.back().position, space);
        }
    }
}

// A count of particles to emit at once, as the player's share of the particles has it.
u32 shareOf(u32 count, f32 share) noexcept {
    return share < 1.0F ? static_cast<u32>(std::lround(static_cast<f32>(count) * share)) : count;
}

bool hasTrigger(const ParticleEmitter& emitter, SubEmitterTrigger trigger) noexcept {
    return std::ranges::any_of(emitter.subEmitters,
                               [trigger](const SubEmitter& sub) { return sub.trigger == trigger; });
}

// How far off a surface a particle that hit it is left, so the next update starts it outside, not in it.
constexpr f32 kSurfaceGap = 1.0e-3F;

// Where a particle hits something: how far along its move, and the normal of the surface (out of it, of
// length 1).
struct ParticleHit {
    f32 distance = 0.0F;
    Vec2 normal{0.0F};
};

// What stops the particles of one emitter in this update (ParticleCollision): its tilemap layer, placed by
// the map's transform, and the colliders of the last collision update.
class Obstacles {
public:
    Obstacles(ecs::SystemContext& context, const ParticleEmitter& emitter) {
        const ParticleCollision& collision = emitter.collision;
        if (emitter.localSpace) {
            return;
        }
        if (collision.colliders != 0) {
            m_colliders = context.tryResource<const CollisionState>();
            m_mask = collision.colliders;
        }
        if (collision.tilemap.isNull() || !context.isAlive(collision.tilemap)) {
            return;
        }
        const Tilemap* const tilemap = context.tryGet<const Tilemap>(collision.tilemap);
        const GlobalTransform* const global = context.tryGet<const GlobalTransform>(collision.tilemap);
        const TilemapRenderer* const renderer = context.tryGet<const TilemapRenderer>(collision.tilemap);
        if (tilemap == nullptr || global == nullptr || renderer == nullptr || !renderer->tileset.isReady()) {
            return; // a map still loading, or being torn down: nothing to hit yet
        }
        m_layer = tilemap->findLayer(collision.layer);
        TESERRA_ASSERT(m_layer != nullptr, "ParticleCollision: the tilemap of entity {} has no layer '{}'",
                       collision.tilemap, collision.layer);
        if (m_layer != nullptr) {
            m_tileset = &renderer->tileset.get();
            m_tiles.emplace(*tilemap, global->matrix);
        }
    }

    [[nodiscard]] bool any() const noexcept { return m_tiles.has_value() || m_colliders != nullptr; }

    // The nearer of the first tile and the first collider that a particle moving from `from` by `delta` hits.
    [[nodiscard]] std::optional<ParticleHit> first(Vec2 from, Vec2 delta) const {
        std::optional<ParticleHit> nearest;
        if (m_tiles) {
            const Aabb point{.min = {from, 0.0F}, .max = {from, 0.0F}};
            const auto collides = [this](TileId tile) { return m_tileset->collision(tile); };
            if (const std::optional<TileHit> hit = sweepTiles(*m_tiles, *m_layer, collides, point, delta)) {
                nearest = ParticleHit{.distance = hit->distance, .normal = hit->normal};
            }
        }
        if (m_colliders != nullptr) {
            const std::optional<ColliderHit> hit = castColliders(*m_colliders, from, delta, m_mask);
            if (hit && (!nearest || hit->distance < nearest->distance)) {
                nearest = ParticleHit{.distance = hit->distance, .normal = hit->normal};
            }
        }
        return nearest;
    }

private:
    std::optional<TilemapQuery> m_tiles;
    const TilemapLayer* m_layer = nullptr;
    const Tileset* m_tileset = nullptr;
    const CollisionState* m_colliders = nullptr;
    u32 m_mask = 0;
};

// Stops `particle`, which moved from `from`, where `hit` says, and bounces it off as `collision` says.
void bounce(Particle& particle, Vec2 from, const ParticleHit& hit,
            const ParticleCollision& collision) noexcept {
    const Vec2 moved = particle.position - from;
    particle.position = from + (moved * (hit.distance / math::length(moved))) + (hit.normal * kSurfaceGap);
    const Vec2 into = hit.normal * math::dot(particle.velocity, hit.normal);
    const Vec2 along = particle.velocity - into;
    particle.velocity = (along * (1.0F - std::clamp(collision.friction, 0.0F, 1.0F))) -
                        (into * std::max(0.0F, collision.bounce));
    particle.age += particle.lifetime * std::max(0.0F, collision.lifeLost);
}

} // namespace

f32 ParticleEmitter::sizeAt(f32 life) const noexcept {
    return sizeOverLife.empty() ? math::lerp(startSize, endSize, life) : sampleCurve<f32>(sizeOverLife, life);
}

Color ParticleEmitter::colorAt(f32 life) const noexcept {
    return colorOverLife.empty() ? math::lerp(startColor, endColor, life)
                                 : sampleCurve<Color>(colorOverLife, life);
}

f32 ParticleEmitter::speedAt(f32 life) const noexcept {
    return speedOverLife.empty() ? 1.0F : sampleCurve<f32>(speedOverLife, life);
}

f32 ParticleEmitter::largestSize() const noexcept {
    if (sizeOverLife.empty()) {
        return std::max(startSize, endSize);
    }
    return std::ranges::max(sizeOverLife, {}, &CurveKey<f32>::value).value;
}

std::string_view gpuParticleLimit(const ParticleEmitter& emitter) noexcept {
    const ParticleCollision& collision = emitter.collision;
    if (!emitter.subEmitters.empty()) {
        return "sub-emitters";
    }
    if (!emitter.localSpace && (!collision.tilemap.isNull() || collision.colliders != 0)) {
        return "collision";
    }
    if (!emitter.localSpace && emitter.attractorInfluence != 0.0F) {
        return "attractors";
    }
    if (!emitter.localSpace && emitter.windInfluence != 0.0F) {
        return "wind";
    }
    if (emitter.swayAmplitude != 0.0F) {
        return "sway";
    }
    if (emitter.snapToPixels) {
        return "pixel snapping";
    }
    if (emitter.emissive) {
        return "emissive";
    }
    if (!emitter.pendingSpawns.empty()) {
        return "emitAt()";
    }
    return {};
}

void particleSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const Time& time = context.resource<const Time>();
    const f32 dt = time.deltaSeconds();
    // Particles go to the GPU only in a scene the App renders with GPU particles (ADR-0043).
    const RenderExtraction* const extraction = context.tryResource<const RenderExtraction>();
    const bool gpu = extraction != nullptr && extraction->gpuParticles != nullptr;
    const Wind* const wind = context.tryResource<const Wind>();
    const Attractors attractors = placeAttractors(context);
    const AccessibilitySettings* const access = context.tryResource<const AccessibilitySettings>();
    // The player's share of the particles (#754): of the rate and of the bursts.
    const f32 share = access != nullptr ? std::clamp(access->particles, 0.0F, 1.0F) : 1.0F;
    for (auto [entity, emitter, global] : context.view<ParticleEmitter, const GlobalTransform>()) {
        if (emitter.random == 0) {
            const u32 seed = emitter.seed != 0 ? emitter.seed : (entity.index() * 0x9E3779B9U) ^ 0x2545F491U;
            emitter.random = seed != 0 ? seed : 1U;
        }

        // An emitter that asks for the GPU but uses a feature it lacks says so once, and runs on the CPU.
        const std::string_view limit = gpuParticleLimit(emitter);
        if (emitter.simulation == ParticleSimulation::Gpu && !limit.empty() && !emitter.warnedCpu) {
            TESERRA_LOG_WARN(LogCategory::Scene,
                             "Particle emitter {} runs on the CPU: GPU particles have no {} (ADR-0043)",
                             entity, limit);
            emitter.warnedCpu = true;
        }
        emitter.onGpu = gpu && emitter.simulation == ParticleSimulation::Gpu && limit.empty();
        // A GPU emitter keeps its particles on the GPU, so its CPU storage is reserved only if it runs here.
        if (!emitter.onGpu && emitter.particles.capacity() < emitter.maxParticles) {
            emitter.particles.reserve(emitter.maxParticles);
        }

        const EmitterSpace space{.matrix = global.matrix, .local = emitter.localSpace};
        const bool deathFires = hasTrigger(emitter, SubEmitterTrigger::Death);
        const bool birthFires = hasTrigger(emitter, SubEmitterTrigger::Birth);
        const bool hitFires = hasTrigger(emitter, SubEmitterTrigger::Collision);
        const Obstacles obstacles(context, emitter);

        // Age and move the live particles, stopping those that hit something; the dead are replaced by the
        // last one (order does not matter).
        const f32 keep = std::clamp(1.0F - (emitter.drag * dt), 0.0F, 1.0F);
        const Vec2 drift = wind != nullptr && !emitter.localSpace
                               ? wind->velocity * (emitter.windInfluence * dt)
                               : Vec2{0.0F};
        const f32 swing = emitter.swayFrequency * kTau;
        const std::span<const PlacedAttractor> pulling =
            emitter.attractorInfluence != 0.0F && !emitter.localSpace ? attractors.active()
                                                                      : std::span<const PlacedAttractor>{};
        // Ends a particle: its death sub-emitters fire, and the last particle takes its place.
        const auto end = [&](Particle& particle) {
            if (deathFires) {
                fire(emitter, SubEmitterTrigger::Death, particle.position, space);
            }
            particle = emitter.particles.back();
            emitter.particles.pop_back();
        };
        for (usize i = 0; i < emitter.particles.size();) {
            Particle& particle = emitter.particles[i];
            particle.age += dt;
            const std::optional<Vec2> pull =
                pulling.empty() ? std::optional<Vec2>{Vec2{0.0F}} : attraction(pulling, particle.position);
            if (particle.age >= particle.lifetime || !pull) {
                end(particle);
                continue;
            }
            const Vec2 acceleration = emitter.gravity + (*pull * emitter.attractorInfluence);
            particle.velocity = (particle.velocity + (acceleration * dt)) * keep;
            const Vec2 from = particle.position;
            particle.position +=
                (particle.velocity * (emitter.speedAt(particle.age / particle.lifetime) * dt)) + drift;
            if (emitter.swayAmplitude != 0.0F) {
                // The step of the swing's sine since last frame, so the position stays where the particle is.
                particle.position.x +=
                    emitter.swayAmplitude * (std::sin((swing * particle.age) + particle.phase) -
                                             std::sin((swing * (particle.age - dt)) + particle.phase));
            }
            if (obstacles.any() && particle.position != from) {
                if (const std::optional<ParticleHit> hit = obstacles.first(from, particle.position - from)) {
                    bounce(particle, from, *hit, emitter.collision);
                    if (hitFires) {
                        fire(emitter, SubEmitterTrigger::Collision, particle.position, space);
                    }
                    if (particle.age >= particle.lifetime) { // the hit took the rest of its life
                        end(particle);
                        continue;
                    }
                }
            }
            particle.angle += particle.spin * dt;
            ++i;
        }

        // Emit: the rate's share of this frame (carried over in fractions) and any burst, up to the cap.
        if (emitter.emitting) {
            emitter.emitDebt += emitter.rate * dt * share;
        }
        const auto fromRate = static_cast<u32>(std::max(0.0F, std::floor(emitter.emitDebt)));
        emitter.emitDebt -= static_cast<f32>(fromRate);
        const u32 wanted = fromRate + shareOf(emitter.pendingBurst, share);
        emitter.pendingBurst = 0;
        // World-space particles start at the emitter's position and turn with its rotation; local-space ones
        // start at the origin of its space, which the extraction places with its matrix.
        const Vec2 origin = emitter.localSpace ? Vec2{0.0F} : Vec2{global.matrix[3]};
        const f32 turn = emitter.localSpace ? 0.0F : std::atan2(global.matrix[0][1], global.matrix[0][0]);
        if (emitter.onGpu) {
            // The extraction hands them to the emitter's pool; the GPU spawns what fits.
            emitter.gpuSpawns = std::min(wanted, emitter.maxParticles);
            emitter.gpuSeconds = dt;
            nextRandom(emitter.random);
            emitter.gpuSeed = emitter.random;
            emitter.gpuFrame = time.frame();
            continue; // no emitAt() waits (gpuParticleLimit())
        }
        emit(emitter, origin, turn, wanted, space, birthFires);
        // Then the particles asked for at a place: emitAt() and the sub-emitters of the last update.
        for (const ParticleSpawn& asked : emitter.pendingSpawns) {
            emit(emitter, space.fromWorld(asked.position), turn, shareOf(asked.count, share), space,
                 birthFires);
        }
        emitter.pendingSpawns.clear();
    }

    // The sub-emitters that went off reach their emitters, which emit on the next update: an emitter earlier
    // in the view gets them as late as one later, and a chain of sub-emitters (one may name itself) moves one
    // step an update instead of looping. An emitter never waits for more places than its cap could fill, so
    // one that is switched off or has no transform does not pile them up.
    for (auto [entity, emitter] : context.view<ParticleEmitter>()) {
        for (const SubEmission& fired : emitter.fired) {
            ParticleEmitter* const target = context.tryGet<ParticleEmitter>(fired.emitter);
            if (target != nullptr && target->pendingSpawns.size() < target->maxParticles) {
                target->pendingSpawns.push_back(fired.spawn);
            }
        }
        emitter.fired.clear();
    }
}

} // namespace teserra::scene
