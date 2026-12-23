// Spike #968: is Box2D v3 deterministic across compilers and thread counts, and what does a step cost?
// Never merged. Prints a hash of every body's transform and velocities: the lines that start with "hash" must
// be the same for every compiler and every number of threads.
#include <teserra/core/job_system.hpp>
#include <teserra/core/types.hpp>

#include <box2d/box2d.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace teserra;

namespace {

constexpr f32 kStep = 1.0F / 60.0F;
constexpr int kSubSteps = 4;

// Box2D's task hooks on the engine's job system. Box2D waits for every task it enqueues within b2World_Step(),
// at most B2_MAX_TASKS of them, so the groups are reused from one step to the next.
struct Tasks {
    explicit Tasks(JobSystem& system) : jobs(&system) {}
    JobSystem* jobs;
    std::array<WaitGroup, 256> groups{};
    u32 used = 0;
    u32 highWater = 0;

    static void* enqueue(b2TaskCallback* task, int count, int minRange, void* taskContext, void* user) {
        auto& self = *static_cast<Tasks*>(user);
        WaitGroup& group = self.groups[self.used++];
        self.highWater = std::max(self.highWater, self.used);
        const int threads = static_cast<int>(self.jobs->workerCount()) + 1;
        const int range = std::max(minRange, (count + threads - 1) / threads);
        for (int first = 0; first < count; first += range) {
            self.jobs->submit(group, [task, taskContext, first, last = std::min(first + range, count)] {
                const std::optional<u32> worker = JobSystem::currentWorker();
                task(first, last, worker ? *worker + 1 : 0, taskContext);
            });
        }
        return &group;
    }
    static void finish(void* group, void* user) {
        static_cast<Tasks*>(user)->jobs->wait(*static_cast<WaitGroup*>(group));
    }
};

struct Scene {
    explicit Scene(JobSystem& jobs) : tasks(jobs) {
        b2WorldDef def = b2DefaultWorldDef();
        def.gravity = {0.0F, -9.81F};
        def.workerCount = static_cast<int>(jobs.workerCount()) + 1;
        def.enqueueTask = Tasks::enqueue;
        def.finishTask = Tasks::finish;
        def.userTaskContext = &tasks;
        world = b2CreateWorld(&def);
    }
    ~Scene() { b2DestroyWorld(world); }
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    // Only integers and products of them, so that the scene is the same everywhere.
    f32 next() {
        seed = (seed * 1103515245U) + 12345U;
        return static_cast<f32>((seed >> 8U) & 0xFFFFU) / 65536.0F;
    }
    void wall(b2Vec2 center, f32 halfWidth, f32 halfHeight) {
        b2BodyDef body = b2DefaultBodyDef();
        body.position = center;
        const b2ShapeDef shape = b2DefaultShapeDef();
        const b2Polygon box = b2MakeBox(halfWidth, halfHeight);
        b2CreatePolygonShape(b2CreateBody(world, &body), &shape, &box);
    }
    b2BodyId drop(b2Vec2 position, u32 kind) {
        b2BodyDef body = b2DefaultBodyDef();
        body.type = b2_dynamicBody;
        body.position = position;
        body.linearVelocity = {(next() * 4.0F) - 2.0F, 0.0F};
        body.angularVelocity = (next() * 4.0F) - 2.0F;
        const b2BodyId id = b2CreateBody(world, &body);
        b2ShapeDef shape = b2DefaultShapeDef();
        shape.material.restitution = 0.2F;
        const f32 size = 0.2F + (next() * 0.2F);
        if (kind == 0) {
            const b2Polygon box = b2MakeBox(size, size * 0.75F);
            b2CreatePolygonShape(id, &shape, &box);
        } else if (kind == 1) {
            const b2Circle circle{{0.0F, 0.0F}, size};
            b2CreateCircleShape(id, &shape, &circle);
        } else if (kind == 2) {
            const b2Capsule capsule{{-size, 0.0F}, {size, 0.0F}, size * 0.5F};
            b2CreateCapsuleShape(id, &shape, &capsule);
        } else {
            const std::array<b2Vec2, 5> points{
                {{-size, -size}, {size, -size}, {size * 1.25F, 0.0F}, {0.0F, size}, {-size * 1.25F, 0.0F}}};
            const b2Hull hull = b2ComputeHull(points.data(), 5);
            const b2Polygon polygon = b2MakePolygon(&hull, 0.0F);
            b2CreatePolygonShape(id, &shape, &polygon);
        }
        bodies.push_back(id);
        return id;
    }
    void step() {
        tasks.used = 0;
        b2World_Step(world, kStep, kSubSteps);
    }
    [[nodiscard]] u64 hash() const {
        u64 result = 14695981039346656037ULL;
        const auto add = [&result](f32 value) {
            u32 bits = 0;
            std::memcpy(&bits, &value, sizeof bits);
            result = (result ^ bits) * 1099511628211ULL;
        };
        for (const b2BodyId id : bodies) {
            const b2Transform t = b2Body_GetTransform(id);
            const b2Vec2 v = b2Body_GetLinearVelocity(id);
            for (const f32 value : {t.p.x, t.p.y, t.q.c, t.q.s, v.x, v.y, b2Body_GetAngularVelocity(id)}) {
                add(value);
            }
        }
        return result;
    }

    Tasks tasks;
    b2WorldId world{};
    std::vector<b2BodyId> bodies;
    u32 seed = 7;
};

// 600 mixed bodies and a rope fall in a box; every half second one body goes and a fast bullet comes in.
std::vector<u64> determinism(u32 threads) {
    JobSystem jobs({.workerThreads = threads - 1});
    Scene scene(jobs);
    scene.wall({0.0F, -1.0F}, 12.0F, 1.0F);
    scene.wall({-12.0F, 20.0F}, 1.0F, 22.0F);
    scene.wall({12.0F, 20.0F}, 1.0F, 22.0F);
    for (u32 i = 0; i < 600; ++i) {
        scene.drop({(static_cast<f32>(i % 20) * 1.0F) - 9.5F, 1.0F + (static_cast<f32>(i / 20) * 1.0F)}, i % 4);
    }
    for (u32 i = 0; i < 20; ++i) {
        const b2BodyId link = scene.drop({-9.5F + static_cast<f32>(i), 34.0F}, 2);
        if (i > 0) {
            b2RevoluteJointDef joint = b2DefaultRevoluteJointDef();
            joint.bodyIdA = scene.bodies[scene.bodies.size() - 2];
            joint.bodyIdB = link;
            joint.localAnchorA = {0.5F, 0.0F};
            joint.localAnchorB = {-0.5F, 0.0F};
            b2CreateRevoluteJoint(scene.world, &joint);
        }
    }
    std::vector<u64> hashes{scene.hash()}; // before the first step
    for (u32 step = 1; step <= 1800; ++step) {
        if (step % 30 == 0) {
            const usize gone = (step * 7U) % 500U;
            b2DestroyBody(scene.bodies[gone]);
            scene.bodies.erase(scene.bodies.begin() + static_cast<std::ptrdiff_t>(gone));
            const b2BodyId bullet = scene.drop({-10.0F, 15.0F}, 1);
            b2Body_SetBullet(bullet, true);
            b2Body_SetLinearVelocity(bullet, {90.0F, -40.0F});
        }
        scene.step();
        hashes.push_back(scene.hash());
    }
    return hashes;
}

// 5,000 bodies that stay awake: the time of a step, from the 60th on.
void cost(u32 threads) {
    JobSystem jobs({.workerThreads = threads - 1});
    Scene scene(jobs);
    scene.wall({0.0F, -1.0F}, 60.0F, 1.0F);
    scene.wall({-60.0F, 50.0F}, 1.0F, 52.0F);
    scene.wall({60.0F, 50.0F}, 1.0F, 52.0F);
    b2World_EnableSleeping(scene.world, false);
    for (u32 i = 0; i < 5000; ++i) {
        scene.drop({(static_cast<f32>(i % 100) * 1.1F) - 55.0F, 1.0F + (static_cast<f32>(i / 100) * 1.0F)}, i % 4);
    }
    std::vector<f64> times;
    for (u32 step = 0; step < 660; ++step) {
        const auto start = std::chrono::steady_clock::now();
        scene.step();
        const std::chrono::duration<f64, std::milli> time = std::chrono::steady_clock::now() - start;
        if (step >= 60) {
            times.push_back(time.count());
        }
    }
    std::sort(times.begin(), times.end());
    const b2Counters counters = b2World_GetCounters(scene.world);
    std::printf("cost %2u threads: median %.2f ms, 99th percentile %.2f ms, contacts %d, tasks %u\n", threads,
                times[times.size() / 2], times[times.size() * 99 / 100], counters.contactCount,
                scene.tasks.highWater);
}

} // namespace

int main(int argc, char**) {
    if (argc > 1) { // every step's hash, to find the first one that differs
        usize step = 0;
        for (const u64 value : determinism(1)) {
            std::printf("%zu %016llx\n", step++, static_cast<unsigned long long>(value));
        }
        return 0;
    }
    const std::vector<u64> reference = determinism(1);
    for (usize i = 100; i < reference.size(); i += 100) {
        std::printf("hash %4zu %016llx\n", i, static_cast<unsigned long long>(reference[i]));
    }
    bool same = true;
    for (const u32 threads : {1U, 2U, 4U, 8U}) {
        const std::vector<u64> other = determinism(threads);
        const auto [a, b] = std::mismatch(reference.begin(), reference.end(), other.begin());
        if (a != reference.end()) {
            std::printf("DRIFT with %u threads at step %td\n", threads, a - reference.begin());
            same = false;
        }
    }
    std::printf("threads 1, 2, 4, 8: %s\n", same ? "same" : "DIFFERENT");
    for (const u32 threads : {1U, 4U, 8U}) {
        cost(threads);
    }
    return same ? 0 : 1;
}
