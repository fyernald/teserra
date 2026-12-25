#include <teserra/scene/scene_entities.hpp>

#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/prefab.hpp>

#include "scene_file_detail.hpp"

#include <ranges>
#include <unordered_set>

namespace teserra::scene {

namespace {

// Every entity of `world` that has a StableId, by that id.
detail::IdEntities entitiesById(ecs::World& world) {
    detail::IdEntities entities;
    world.forEachEntity([&](ecs::Entity entity) {
        if (const StableId* id = world.tryGet<StableId>(entity); id != nullptr && id->value != 0) {
            entities.emplace(id->value, entity);
        }
    });
    return entities;
}

constexpr std::string_view kWhat = "text of entities";

} // namespace

std::vector<ecs::Entity> entityTree(ecs::World& world, ecs::Entity root) {
    std::vector<ecs::Entity> tree;
    if (!world.isAlive(root)) {
        return tree;
    }
    std::vector<ecs::Entity> pending{root};
    while (!pending.empty()) {
        const ecs::Entity entity = pending.back();
        pending.pop_back();
        tree.push_back(entity);
        if (const Children* children = world.tryGet<Children>(entity)) {
            // Reversed onto the stack, so that they come out in the order they were attached.
            for (const ecs::Entity child : std::views::reverse(children->entities)) {
                if (world.isAlive(child)) {
                    pending.push_back(child);
                }
            }
        }
    }
    return tree;
}

Result<std::string> writeEntities(ecs::World& world, const SceneSchema& schema,
                                  std::span<const ecs::Entity> entities, const SceneWriteOptions& options) {
    // The whole scene gets its ids, so that a reference to an entity that is not written is still its id.
    std::vector<ecs::Entity> saved = detail::savedEntities(world, schema);
    std::unordered_set<ecs::Entity> known(saved.begin(), saved.end());
    std::unordered_set<ecs::Entity> chosen;
    std::vector<ecs::Entity> written;
    written.reserve(entities.size());
    for (const ecs::Entity entity : entities) {
        if (!world.isAlive(entity) || world.has<PrefabPart>(entity) || !chosen.insert(entity).second) {
            continue;
        }
        if (known.insert(entity).second) {
            saved.push_back(entity); // nothing saved yet, but written: an entity that was just made
        }
        written.push_back(entity);
    }
    const Result<detail::EntityIds> ids = detail::giveStableIds(world, saved, options);
    if (!ids) {
        return Unexpected(ids.error());
    }
    return detail::writeDocument(world, schema, *ids, written, options.assets);
}

std::vector<ecs::Entity> entitiesReferringTo(ecs::World& world, const SceneSchema& schema,
                                             std::span<const ecs::Entity> targets) {
    // An entity refers to a target when it is written differently once the target cannot be named. Ids that
    // are only for this comparison: the scene's own are not given out, so the world stays as it is.
    const std::vector<ecs::Entity> saved = detail::savedEntities(world, schema);
    const std::unordered_set<ecs::Entity> aimed(targets.begin(), targets.end());
    detail::EntityIds all;
    detail::EntityIds others;
    u64 next = 1;
    for (const ecs::Entity entity : saved) {
        all.emplace(entity, next);
        if (!aimed.contains(entity)) {
            others.emplace(entity, next);
        }
        ++next;
    }
    for (const ecs::Entity target : targets) {
        if (world.isAlive(target) && !all.contains(target)) {
            all.emplace(target, next++); // a target with nothing saved can still be referred to
        }
    }
    std::vector<ecs::Entity> referring;
    for (const ecs::Entity entity : saved) {
        if (aimed.contains(entity)) {
            continue;
        }
        const std::span<const ecs::Entity> one(&entity, 1);
        if (detail::writeDocument(world, schema, all, one, nullptr, false) !=
            detail::writeDocument(world, schema, others, one, nullptr, false)) {
            referring.push_back(entity);
        }
    }
    return referring;
}

Result<SceneLoad> updateEntities(ecs::World& world, const SceneSchema& schema, std::string_view json,
                                 const SceneReadOptions& options) {
    const Result<detail::PlannedScene> planned = detail::planScene(json, schema, kWhat);
    if (!planned) {
        return Unexpected(planned.error());
    }
    const std::vector<detail::EntryPlan>& plans = planned->plans;

    detail::IdEntities entities = entitiesById(world);
    SceneLoad load;
    load.fileVersion = planned->parsed.fileVersion;
    load.entities.reserve(plans.size());
    for (const detail::EntryPlan& plan : plans) {
        ecs::Entity entity;
        if (const auto found = entities.find(plan.id); found != entities.end()) {
            entity = found->second;
            detail::clearSceneEntity(world, schema, entity);
        } else {
            entity = world.create(); // gone since the text was written: made again with its id
            world.add<StableId>(entity, StableId{.value = plan.id});
            entities.emplace(plan.id, entity);
        }
        load.entities.push_back(entity);
    }
    detail::loadPlans(world, schema, options, plans, entities, load);
    return load;
}

Result<SceneLoad> copyEntities(ecs::World& world, const SceneSchema& schema, std::string_view json,
                               const SceneReadOptions& options, const std::function<u64()>& newId) {
    const Result<detail::PlannedScene> planned = detail::planScene(json, schema, kWhat);
    if (!planned) {
        return Unexpected(planned.error());
    }
    const std::vector<detail::EntryPlan>& plans = planned->plans;

    // The ids of the text name the copies; any other id names the entity of the world that has it.
    detail::IdEntities entities = entitiesById(world);
    std::unordered_set<u64> used;
    used.reserve(entities.size() + plans.size());
    for (const auto& [id, entity] : entities) {
        used.insert(id);
    }
    for (const detail::EntryPlan& plan : plans) {
        used.insert(plan.id);
    }
    const std::function<u64()> ids = newId ? newId : detail::randomIds();
    std::vector<u64> copyIds;
    copyIds.reserve(plans.size());
    for (usize index = 0; index < plans.size(); ++index) {
        const Result<u64> id = detail::unusedId(ids, used);
        if (!id) {
            return Unexpected(id.error()); // before anything is made
        }
        copyIds.push_back(*id);
    }
    SceneLoad load;
    load.fileVersion = planned->parsed.fileVersion;
    load.entities.reserve(plans.size());
    for (usize index = 0; index < plans.size(); ++index) {
        const ecs::Entity entity = world.create();
        world.add<StableId>(entity, StableId{.value = copyIds[index]});
        entities.insert_or_assign(plans[index].id, entity);
        load.entities.push_back(entity);
    }
    detail::loadPlans(world, schema, options, plans, entities, load);
    return load;
}

void destroyTree(ecs::World& world, ecs::Entity root) {
    const std::vector<ecs::Entity> tree = entityTree(world, root);
    if (tree.empty()) {
        return;
    }
    removeParent(world, root);
    // Children first, so that no entity is left with a parent that is gone.
    for (const ecs::Entity entity : std::views::reverse(tree)) {
        if (!world.isAlive(entity)) {
            continue; // a part of an instance destroyed with it
        }
        if (world.has<PrefabInstance>(entity)) {
            destroyPrefabParts(world, entity);
        }
        world.destroy(entity);
    }
}

} // namespace teserra::scene
