// What every GPU particle shader reads (ADR-0043): the Emission block of a pool's step, filled by the renderer
// from a GpuParticleDrawItem (its CPU side is GpuParticleUniforms), the pool's curves over life, and a hash for
// random values. Define TESERRA_PARTICLE_SET (the set of the pool's group) and TESERRA_PARTICLE_CURVES (the
// binding of its curves) before including it with #include <teserra/particles.glsl>.

#ifndef TESERRA_PARTICLES_GLSL
#define TESERRA_PARTICLES_GLSL

layout(set = TESERRA_PARTICLE_SET, binding = 0, std140) uniform Emission {
    // Places the particles' space in the world.
    mat4 world;
    // xy: where particles spawn; z: the turn of their direction and spawn box; w: the step's seconds.
    vec4 originTurn;
    // The lifetime and its jitter, the speed and its jitter.
    vec4 lifeSpeed;
    // The direction, the spread and the drag; w is unused.
    vec4 shape;
    // xy: half extents of the spawn box; zw: the gravity.
    vec4 areaGravity;
    // The start angle and its jitter, the angular velocity and its jitter.
    vec4 rotation;
    // The spawn count, the capacity, the alive list the step reads (the other one is drawn) and the seed.
    uvec4 counts;
} emission;

// A particle at one point of its life, as GpuParticleCurveSample: the color, then the size and the speed.
struct CurveSample {
    vec4 color;
    vec4 sizeSpeed;
};

layout(set = TESERRA_PARTICLE_SET, binding = TESERRA_PARTICLE_CURVES, std430) readonly buffer Curves {
    CurveSample samples[64];
} curves;

// The curves at `life` (0 at birth, 1 at death), between the two nearest samples.
CurveSample curvesAt(float life) {
    const float at = clamp(life, 0.0, 1.0) * 63.0;
    const int first = min(int(at), 62);
    const float blend = at - float(first);
    const CurveSample a = curves.samples[first];
    const CurveSample b = curves.samples[first + 1];
    return CurveSample(mix(a.color, b.color, blend), mix(a.sizeSpeed, b.sizeSpeed, blend));
}

// A well-mixed 32-bit hash (PCG), so neighboring particles get unrelated values.
uint particleHash(uint value) {
    const uint state = value * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// The next random value in [0, 1) of a particle's sequence.
float particleRandom(inout uint state) {
    state = particleHash(state);
    return float(state >> 8u) / 16777216.0;
}

// A value in [center - jitter, center + jitter].
float particleJittered(inout uint state, float center, float jitter) {
    return center + (particleRandom(state) * 2.0 - 1.0) * jitter;
}

#endif
