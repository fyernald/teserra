// Navigation (#586): 500 agents with targets of their own cross a city of blocks while five gates slide
// through its streets, as in examples/navigation. One frame is what the frame's thread does for all of them:
// their ways (PathFollower through a PathQueue, whose searches run on the job system), avoidance on the job
// system and moves against the walls. Every 24th frame the gates step, which sends every agent searching
// again. Run the Release build: `teserra_scene_bench "[navigation]"`.

#include <teserra/core/job_system.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/random.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/crowd.hpp>
#include <teserra/scene/flow_field.hpp>
#include <teserra/scene/path_follower.hpp>
#include <teserra/scene/path_queue.hpp>
#include <teserra/scene/tile_queries.hpp>
#include <teserra/scene/tilemap.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr IVec2 kMapSize{64, 36};
constexpr f32 kRadius = 0.3F;
constexpr f32 kDt = 1.0F / 60.0F;
constexpr u32 kFramesPerGateStep = 24;
// Agents going all ways do not flock.
constexpr CrowdSteering kSteering{.alignment = 0.0F, .cohesion = 0.0F};

struct Gate {
    IVec2 first{0};
    IVec2 length{1};
    IVec2 step{0};
    i32 travel = 0;
    i32 at = 0;
    bool forward = true;
};

struct Agent {
    Vec2 position{0.0F};
    PathFollower follower;
    f32 speed = 3.0F;
    Vec2 velocity{0.0F};
};

Aabb boxAt(Vec2 position) {
    return {.min = Vec3{position - Vec2{kRadius}, 0.0F}, .max = Vec3{position + Vec2{kRadius}, 0.0F}};
}

// The city of examples/navigation: a border, 7 x 4 blocks of 4 x 3 cells with streets 4 wide between them,
// and gates across every other street.
class City {
public:
    City(u32 agentCount, JobSystem* jobs)
        : m_jobs(jobs), m_grid(static_cast<u32>(kMapSize.x), static_cast<u32>(kMapSize.y)) {
        TilemapLayer& walls = m_map.addLayer("walls");
        const auto wall = [&](IVec2 cell) {
            walls.setTile(cell, 1);
            m_grid.setBlocked(cell);
        };
        for (i32 x = 0; x < kMapSize.x; ++x) {
            wall({x, 0});
            wall({x, kMapSize.y - 1});
        }
        for (i32 y = 0; y < kMapSize.y; ++y) {
            wall({0, y});
            wall({kMapSize.x - 1, y});
        }
        for (i32 row = 0; row < 4; ++row) {
            for (i32 column = 0; column < 7; ++column) {
                for (i32 y = 0; y < 3; ++y) {
                    for (i32 x = 0; x < 4; ++x) {
                        wall({6 + (8 * column) + x, 6 + (7 * row) + y});
                    }
                }
            }
        }
        for (i32 column = 0; column < 6; column += 2) {
            m_gates.push_back({.first = {10 + (8 * column), 6 + column},
                               .length = {4, 1},
                               .step = {0, 1},
                               .travel = 23,
                               .at = column});
        }
        for (i32 row = 0; row < 3; row += 2) {
            m_gates.push_back({.first = {6 + (11 * row), 9 + (7 * row)},
                               .length = {1, 4},
                               .step = {1, 0},
                               .travel = 51,
                               .at = 11 * row});
        }
        placeGates(2);
        m_agents.resize(agentCount);
        for (Agent& agent : m_agents) {
            agent.position = freePlace();
            agent.follower = PathFollower({.waypointRadius = 0.4F, .arriveRadius = 0.3F});
            agent.follower.setTarget(freePlace());
            agent.speed = m_random.range(2.5F, 4.0F);
        }
    }

    // One frame of every agent, and a step of the gates every kFramesPerGateStep frames.
    void frame() {
        if (++m_frame % kFramesPerGateStep == 0) {
            stepGates();
        }
        const TilemapLayer& walls = *m_map.findLayer("walls");
        const TilemapQuery query(m_map, Mat4{1.0F});
        constexpr AnyTileBlocks kSolid;
        m_crowd.clear();
        m_wishes.clear();
        for (Agent& agent : m_agents) {
            if (m_frame % kFramesPerGateStep == 0) {
                if (const auto out = pushOutOfTiles(query, walls, kSolid, boxAt(agent.position), 1.5F)) {
                    agent.position += *out;
                }
            }
            if (agent.follower.status() == PathStatus::Arrived ||
                agent.follower.status() == PathStatus::Unreachable) {
                agent.follower.stop();
                agent.follower.setTarget(freePlace());
            }
            const Vec2 velocity = agent.follower.update(m_queue, m_grid, agent.position, agent.speed, kDt);
            m_crowd.add({.position = agent.position, .radius = kRadius, .velocity = agent.velocity});
            m_wishes.push_back(velocity / agent.speed);
        }
        m_crowd.build(kRadius * 4.0F);
        m_headings.resize(m_agents.size());
        m_pushes.resize(m_agents.size());
        m_jobs->parallelFor(0, m_agents.size(), 128, [this](usize first, usize last) {
            for (usize i = first; i < last; ++i) {
                const auto index = static_cast<u32>(i);
                m_headings[i] = math::dot(m_wishes[i], m_wishes[i]) > 0.0F
                                    ? m_crowd.steer(index, m_wishes[i], kSteering)
                                    : Vec2{0.0F};
                m_pushes[i] = m_crowd.separation(index);
            }
        });
        for (usize i = 0; i < m_agents.size(); ++i) {
            Agent& agent = m_agents[i];
            const Vec2 delta = (m_headings[i] * agent.speed * kDt) + m_pushes[i];
            const MoveResult moved = moveAgainstTiles(query, walls, kSolid, boxAt(agent.position), delta);
            agent.velocity = moved.moved / kDt;
            agent.position += moved.moved;
        }
        m_queue.update(m_grid, m_jobs);
    }

    void finish() { m_queue.wait(); }

private:
    Vec2 freePlace() {
        while (true) {
            const IVec2 cell{m_random.range(1, kMapSize.x - 2), m_random.range(1, kMapSize.y - 2)};
            if (!m_grid.blocked(cell)) {
                return m_grid.centerOf(cell);
            }
        }
    }

    // Sets the cells of every gate where it is now to `tile` (kNoTile: clears them).
    void placeGates(TileId tile) {
        TilemapLayer& walls = *m_map.findLayer("walls");
        for (const Gate& gate : m_gates) {
            for (i32 y = 0; y < gate.length.y; ++y) {
                for (i32 x = 0; x < gate.length.x; ++x) {
                    walls.setTile(gate.first + IVec2{x, y}, tile);
                    m_grid.setBlocked(gate.first + IVec2{x, y}, tile != kNoTile);
                }
            }
        }
    }

    void stepGates() {
        placeGates(kNoTile);
        for (Gate& gate : m_gates) {
            if ((gate.forward && gate.at == gate.travel) || (!gate.forward && gate.at == 0)) {
                gate.forward = !gate.forward;
            }
            const i32 by = gate.forward ? 1 : -1;
            gate.at += by;
            gate.first += gate.step * by;
        }
        placeGates(2);
    }

    JobSystem* m_jobs;
    Tilemap m_map;
    NavGrid m_grid;
    PathQueue m_queue{{.maxBatch = 128}};
    CrowdGrid m_crowd;
    std::vector<Gate> m_gates;
    std::vector<Agent> m_agents;
    std::vector<Vec2> m_wishes;
    std::vector<Vec2> m_headings;
    std::vector<Vec2> m_pushes;
    Random m_random{586};
    u32 m_frame = 0;
};

} // namespace

TEST_CASE("Navigation: 500 agents cross a city with sliding gates", "[scene][navigation][!benchmark]") {
    JobSystem jobs;
    City city(500, &jobs);
    // The first searches, and the agents spread out on their ways.
    for (u32 i = 0; i < 120; ++i) {
        city.frame();
    }
    BENCHMARK("one frame of 500 agents") {
        city.frame();
        return 0;
    };
    city.finish();
}
