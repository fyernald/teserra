#include <teserra/scene/collision.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <span>

namespace teserra::scene {

namespace {

u64 keyOf(ecs::Entity entity) noexcept {
    return (u64{entity.generation()} << 32U) | entity.index();
}

bool pairLess(const std::pair<ecs::Entity, ecs::Entity>& x,
              const std::pair<ecs::Entity, ecs::Entity>& y) noexcept {
    return std::pair(keyOf(x.first), keyOf(x.second)) < std::pair(keyOf(y.first), keyOf(y.second));
}

// Overlap of the insides: boxes that only touch do not overlap.
bool overlaps(const Aabb& a, const Aabb& b) noexcept {
    return a.min.x < b.max.x && b.min.x < a.max.x && a.min.y < b.max.y && b.min.y < a.max.y;
}

bool layersMeet(const CollisionState::Box& a, const CollisionState::Box& b) noexcept {
    return (a.layer & b.mask) != 0 && (b.layer & a.mask) != 0;
}

// The grid cell of a coordinate; clamped, so huge or non-finite positions cannot overflow.
i32 cellCoord(f32 value, f32 cellSize) noexcept {
    const f32 cell = std::floor(value / cellSize);
    constexpr f32 kLimit = 1.0e8F;
    if (!(cell == cell)) { // NaN
        return 0;
    }
    return static_cast<i32>(std::clamp(cell, -kLimit, kLimit));
}

u64 sparseKey(i32 x, i32 y) noexcept {
    return (u64{static_cast<u32>(x)} << 32U) | static_cast<u32>(y);
}

// A grid cell's range of colliders: min x, min y, max x, max y.
using CellRange = std::array<i32, 4>;

CellRange cellsOf(const Aabb& box, f32 cellSize) noexcept {
    return {cellCoord(box.min.x, cellSize), cellCoord(box.min.y, cellSize), cellCoord(box.max.x, cellSize),
            cellCoord(box.max.y, cellSize)};
}

u64 cellCount(const CellRange& range) noexcept {
    return static_cast<u64>(static_cast<i64>(range[2]) - range[0] + 1) *
           static_cast<u64>(static_cast<i64>(range[3]) - range[1] + 1);
}

bool dense(const CollisionState& state) noexcept {
    return !state.cellStart.empty();
}

// The index of cell (x, y) in the dense grid; (x, y) must lie inside it.
u64 denseKey(const CollisionState& state, i32 x, i32 y) noexcept {
    return static_cast<u64>(((static_cast<i64>(y) - state.gridY) * state.gridWidth) +
                            (static_cast<i64>(x) - state.gridX));
}

// The key cell (x, y) has in `state.cells`, or nothing if it cannot hold entries.
std::optional<u64> keyFor(const CollisionState& state, i32 x, i32 y) noexcept {
    if (!dense(state)) {
        return sparseKey(x, y);
    }
    const i64 column = static_cast<i64>(x) - state.gridX;
    const i64 row = static_cast<i64>(y) - state.gridY;
    if (column < 0 || row < 0 || column >= state.gridWidth || row >= state.gridHeight) {
        return std::nullopt;
    }
    return denseKey(state, x, y);
}

std::span<const CollisionState::CellEntry> entriesOf(const CollisionState& state, i32 x, i32 y) {
    const std::optional<u64> key = keyFor(state, x, y);
    if (!key) {
        return {};
    }
    if (dense(state)) {
        return std::span(state.cells)
            .subspan(state.cellStart[*key], state.cellStart[*key + 1] - state.cellStart[*key]);
    }
    const auto first =
        static_cast<usize>(std::ranges::lower_bound(state.cells, *key, {}, &CollisionState::CellEntry::cell) -
                           state.cells.begin());
    usize last = first;
    while (last < state.cells.size() && state.cells[last].cell == *key) {
        ++last;
    }
    return std::span(state.cells).subspan(first, last - first);
}

bool isLarge(const CollisionState& state, u32 index) noexcept {
    return std::ranges::binary_search(state.large, index);
}

// Places every collider that fits the grid in its cells: a counting sort into a dense rectangle of cells when
// the colliders cover it closely enough, otherwise a sort by cell key.
void buildGrid(CollisionState& state) {
    state.cells.clear();
    state.cellStart.clear();
    i32 minX = 0;
    i32 minY = 0;
    i32 maxX = -1;
    i32 maxY = -1;
    usize entries = 0;
    bool any = false;
    for (u32 index = 0; index < state.boxes.size(); ++index) {
        if (isLarge(state, index)) {
            continue;
        }
        const CellRange& range = state.boxCells[index];
        if (!any) {
            minX = range[0];
            minY = range[1];
            maxX = range[2];
            maxY = range[3];
            any = true;
        } else {
            minX = std::min(minX, range[0]);
            minY = std::min(minY, range[1]);
            maxX = std::max(maxX, range[2]);
            maxY = std::max(maxY, range[3]);
        }
        entries += cellCount(range);
    }
    if (!any) {
        return;
    }
    const u64 width = static_cast<u64>(static_cast<i64>(maxX) - minX + 1);
    const u64 height = static_cast<u64>(static_cast<i64>(maxY) - minY + 1);
    const u64 gridCells = width * height;
    state.cells.resize(entries);
    if (gridCells <= std::max<u64>(4096, u64{entries} * 4)) {
        // Dense: count the entries per cell, then place them, in box order within a cell.
        state.gridX = minX;
        state.gridY = minY;
        state.gridWidth = static_cast<i32>(width);
        state.gridHeight = static_cast<i32>(height);
        state.cellStart.assign(gridCells + 1, 0);
        for (u32 index = 0; index < state.boxes.size(); ++index) {
            if (isLarge(state, index)) {
                continue;
            }
            const CellRange& range = state.boxCells[index];
            for (i32 y = range[1]; y <= range[3]; ++y) {
                for (i32 x = range[0]; x <= range[2]; ++x) {
                    ++state.cellStart[denseKey(state, x, y) + 1];
                }
            }
        }
        for (usize cell = 1; cell < state.cellStart.size(); ++cell) {
            state.cellStart[cell] += state.cellStart[cell - 1];
        }
        // Fill with a running cursor per cell; cellStart is restored afterwards.
        for (u32 index = 0; index < state.boxes.size(); ++index) {
            if (isLarge(state, index)) {
                continue;
            }
            const CellRange& range = state.boxCells[index];
            for (i32 y = range[1]; y <= range[3]; ++y) {
                for (i32 x = range[0]; x <= range[2]; ++x) {
                    const u64 key = denseKey(state, x, y);
                    state.cells[state.cellStart[key]++] = {.cell = key, .box = index};
                }
            }
        }
        for (usize cell = state.cellStart.size() - 1; cell > 0; --cell) {
            state.cellStart[cell] = state.cellStart[cell - 1];
        }
        state.cellStart[0] = 0;
        return;
    }
    // Sparse: keys of the coordinates, sorted.
    usize at = 0;
    for (u32 index = 0; index < state.boxes.size(); ++index) {
        if (isLarge(state, index)) {
            continue;
        }
        const CellRange& range = state.boxCells[index];
        for (i32 y = range[1]; y <= range[3]; ++y) {
            for (i32 x = range[0]; x <= range[2]; ++x) {
                state.cells[at++] = {.cell = sparseKey(x, y), .box = index};
            }
        }
    }
    std::ranges::sort(state.cells, {}, [](const CollisionState::CellEntry& entry) {
        return std::pair(entry.cell, entry.box);
    });
}

void addPair(CollisionState& state, ecs::Entity a, ecs::Entity b) {
    if (keyOf(b) < keyOf(a)) {
        std::swap(a, b);
    }
    state.overlapping.emplace_back(a, b);
}

// Every overlapping pair, once: two colliders sharing several cells are reported in the cell holding the
// lower-left corner of their intersection only.
void findPairs(CollisionState& state) {
    const f32 cellSize = state.cellSize;
    for (usize first = 0; first < state.cells.size();) {
        usize last = first + 1;
        while (last < state.cells.size() && state.cells[last].cell == state.cells[first].cell) {
            ++last;
        }
        const u64 cell = state.cells[first].cell;
        // A collider can be in a pair here only if something in the cell is on a layer of its mask. Skipping
        // the others keeps a pile of colliders that ignore one another, a horde around its target, from
        // costing its size squared.
        u32 layers = 0;
        for (usize i = first; i < last; ++i) {
            layers |= state.boxes[state.cells[i].box].layer;
        }
        for (usize i = first; i < last; ++i) {
            const CollisionState::Box& a = state.boxes[state.cells[i].box];
            if ((a.mask & layers) == 0) {
                continue;
            }
            for (usize j = i + 1; j < last; ++j) {
                const CollisionState::Box& b = state.boxes[state.cells[j].box];
                if (!layersMeet(a, b) || !overlaps(a.bounds, b.bounds)) {
                    continue;
                }
                const i32 cornerX = cellCoord(std::max(a.bounds.min.x, b.bounds.min.x), cellSize);
                const i32 cornerY = cellCoord(std::max(a.bounds.min.y, b.bounds.min.y), cellSize);
                if (keyFor(state, cornerX, cornerY) == cell) {
                    addPair(state, a.entity, b.entity);
                }
            }
        }
        first = last;
    }
    // Colliders too large for the grid against every collider (each large pair once).
    for (const u32 index : state.large) {
        const CollisionState::Box& big = state.boxes[index];
        for (u32 other = 0; other < state.boxes.size(); ++other) {
            if (other == index || (other < index && isLarge(state, other))) {
                continue; // itself, or a large pair reported from the other one
            }
            const CollisionState::Box& box = state.boxes[other];
            if (layersMeet(big, box) && overlaps(big.bounds, box.bounds)) {
                addPair(state, big.entity, box.entity);
            }
        }
    }
}

// Calls found(box) once for each collider of the last update whose layer meets `mask` and whose box overlaps
// `area`, in no particular order.
template <typename Found>
void visit(const CollisionState& state, const Aabb& area, u32 mask, Found&& found) {
    const f32 cellSize = state.cellSize;
    const auto test = [&](const CollisionState::Box& box) {
        return (box.layer & mask) != 0 && overlaps(box.bounds, area);
    };
    CellRange range = cellsOf(area, cellSize);
    if (dense(state)) {
        // Only the cells of the grid can hold colliders.
        range = {std::max(range[0], state.gridX), std::max(range[1], state.gridY),
                 std::min(range[2], state.gridX + state.gridWidth - 1),
                 std::min(range[3], state.gridY + state.gridHeight - 1)};
    }
    if (range[0] <= range[2] && range[1] <= range[3]) {
        if (cellCount(range) <= u64{CollisionSettings::kMaxCellsPerCollider} * 4) {
            for (i32 y = range[1]; y <= range[3]; ++y) {
                for (i32 x = range[0]; x <= range[2]; ++x) {
                    for (const CollisionState::CellEntry& entry : entriesOf(state, x, y)) {
                        const CollisionState::Box& box = state.boxes[entry.box];
                        // Once per collider: in the cell of the lower-left corner of its intersection with
                        // the area.
                        if (cellCoord(std::max(box.bounds.min.x, area.min.x), cellSize) == x &&
                            cellCoord(std::max(box.bounds.min.y, area.min.y), cellSize) == y && test(box)) {
                            found(box);
                        }
                    }
                }
            }
        } else {
            // An area of many cells: scanning the colliders is cheaper than visiting the cells.
            for (u32 index = 0; index < state.boxes.size(); ++index) {
                if (!isLarge(state, index) && test(state.boxes[index])) {
                    found(state.boxes[index]);
                }
            }
        }
    }
    for (const u32 index : state.large) {
        if (test(state.boxes[index])) {
            found(state.boxes[index]);
        }
    }
}

} // namespace

void collisionSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    CollisionState& state = context.resource<CollisionState>();
    const CollisionSettings* settings = context.tryResource<const CollisionSettings>();
    state.cellSize =
        settings != nullptr && settings->cellSize > 0.0F ? settings->cellSize : CollisionSettings{}.cellSize;
    state.boxes.clear();
    state.boxCells.clear();
    state.large.clear();
    for (const auto& [entity, collider, global] : context.view<const Collider, const GlobalTransform>()) {
        const auto index = static_cast<u32>(state.boxes.size());
        state.boxes.push_back({.entity = entity,
                               .bounds = colliderBounds(collider, global.translation()),
                               .layer = collider.layer,
                               .mask = collider.mask});
        state.boxCells.push_back(cellsOf(state.boxes.back().bounds, state.cellSize));
        if (cellCount(state.boxCells.back()) > CollisionSettings::kMaxCellsPerCollider) {
            state.large.push_back(index); // in index order, so binary_search finds them
        }
    }
    buildGrid(state);
    std::swap(state.previous, state.overlapping);
    state.overlapping.clear();
    findPairs(state);
    std::ranges::sort(state.overlapping, pairLess);

    // Both lists are sorted: walk them together.
    auto& started = context.resource<ecs::Events<CollisionStarted>>();
    auto& ended = context.resource<ecs::Events<CollisionEnded>>();
    usize now = 0;
    usize before = 0;
    while (now < state.overlapping.size() || before < state.previous.size()) {
        if (before == state.previous.size() ||
            (now < state.overlapping.size() && pairLess(state.overlapping[now], state.previous[before]))) {
            started.send({.a = state.overlapping[now].first, .b = state.overlapping[now].second});
            ++now;
        } else if (now == state.overlapping.size() ||
                   pairLess(state.previous[before], state.overlapping[now])) {
            ended.send({.a = state.previous[before].first, .b = state.previous[before].second});
            ++before;
        } else {
            ++now;
            ++before;
        }
    }
}

void queryBox(const CollisionState& state, const Aabb& box, u32 mask, std::vector<ecs::Entity>& out) {
    visit(state, box, mask, [&](const CollisionState::Box& found) { out.push_back(found.entity); });
}

void queryRadius(const CollisionState& state, Vec2 center, f32 radius, u32 mask,
                 std::vector<ecs::Entity>& out) {
    const Aabb area{.min = {center - Vec2{radius}, 0.0F}, .max = {center + Vec2{radius}, 0.0F}};
    const f32 radiusSquared = radius * radius;
    visit(state, area, mask, [&](const CollisionState::Box& found) {
        // The closest point of the box to the center.
        const Aabb& bounds = found.bounds;
        const f32 dx = std::max({bounds.min.x - center.x, 0.0F, center.x - bounds.max.x});
        const f32 dy = std::max({bounds.min.y - center.y, 0.0F, center.y - bounds.max.y});
        if ((dx * dx) + (dy * dy) < radiusSquared) {
            out.push_back(found.entity);
        }
    });
}

std::optional<ColliderHit> castColliders(const CollisionState& state, Vec2 from, Vec2 delta, u32 mask) {
    const f32 length = math::length(delta);
    if (length <= 0.0F) {
        return std::nullopt;
    }
    const Vec2 to = from + delta;
    const Aabb path{.min = {std::min(from.x, to.x), std::min(from.y, to.y), 0.0F},
                    .max = {std::max(from.x, to.x), std::max(from.y, to.y), 0.0F}};
    std::optional<ColliderHit> first;
    visit(state, path, mask, [&](const CollisionState::Box& found) {
        // Where the move enters and leaves the box along each axis (slabs), as shares of the move.
        f32 enter = 0.0F;
        f32 leave = 1.0F;
        u32 enterAxis = 2; // none: the point starts inside along every axis
        for (u32 axis = 0; axis < 2; ++axis) {
            const f32 low = found.bounds.min[static_cast<i32>(axis)];
            const f32 high = found.bounds.max[static_cast<i32>(axis)];
            const f32 start = from[static_cast<i32>(axis)];
            const f32 step = delta[static_cast<i32>(axis)];
            if (step == 0.0F) {
                if (start <= low || start >= high) {
                    return; // moves beside the box, or along its face
                }
                continue;
            }
            const f32 near = ((step > 0.0F ? low : high) - start) / step;
            const f32 far = ((step > 0.0F ? high : low) - start) / step;
            if (near > enter) {
                enter = near;
                enterAxis = axis;
            }
            leave = std::min(leave, far);
        }
        // A point that starts inside, grazes a corner or stops short does not enter.
        if (enterAxis == 2 || enter >= leave || (first && enter * length >= first->distance)) {
            return;
        }
        Vec2 normal{0.0F};
        normal[static_cast<i32>(enterAxis)] = delta[static_cast<i32>(enterAxis)] > 0.0F ? -1.0F : 1.0F;
        first = ColliderHit{.entity = found.entity, .distance = enter * length, .normal = normal};
    });
    return first;
}

} // namespace teserra::scene
