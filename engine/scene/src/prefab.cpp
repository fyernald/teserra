#include <teserra/scene/prefab.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/core/log.hpp>
#include <teserra/scene/animator_file.hpp>
#include <teserra/scene/dialogue.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/property_animation.hpp>
#include <teserra/scene/state_machine_file.hpp>
#if TESERRA_HAS_RENDERER
#include <teserra/scene/tileset_file.hpp>
#endif
#include <teserra/scene/transform.hpp>

#include "scene_file_detail.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::scene {

// ---- the asset
// ------------------------------------------------------------------------------------------------

Result<Prefab> PrefabLoader::load(assets::AssetLoadContext& /*context*/, std::span<const std::byte> bytes) {
    Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(bytes);
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A prefab is a JSON file: {}",
                    parsed.error().message);
    }
    const assets::JsonValue root = parsed->root();
    if (!root.isObject() || !root["root"].isString() || !root["entities"].isArray()) {
        return fail(
            ErrorCode::InvalidData, Module::Scene,
            "A prefab is an object with a \"root\" (the id of its root entity) and a list of \"entities\"");
    }
    return Prefab{.json = std::string(reinterpret_cast<const char*>(bytes.data()),
                                      bytes.size())}; // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

Result<void> PrefabLoader::reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                  Prefab& asset) {
    Result<Prefab> reloaded = load(context, bytes);
    if (!reloaded) {
        return Unexpected(reloaded.error()); // the asset keeps what it had
    }
    asset = std::move(*reloaded);
    return {};
}

void registerSceneAssetLoaders(assets::AssetRegistry& registry) {
    registry.registerLoader<Prefab>(std::make_unique<PrefabLoader>());
    registry.registerLoader<SceneFile>(std::make_unique<SceneFileLoader>());
    registry.registerLoader<ClipFile>(std::make_unique<ClipFileLoader>());
    registry.registerLoader<AnimatorFile>(std::make_unique<AnimatorFileLoader>());
    registry.registerLoader<StateMachineFile>(std::make_unique<StateMachineFileLoader>());
    registry.registerLoader<DialogueFile>(std::make_unique<DialogueFileLoader>());
#if TESERRA_HAS_RENDERER
    registry.registerLoader<Tileset>(std::make_unique<TilesetLoader>());
#endif
}

namespace detail {

namespace {

// The "/"-separated words of a path.
std::vector<std::string_view> segmentsOf(std::string_view path) {
    std::vector<std::string_view> segments;
    usize start = 0;
    while (start <= path.size()) {
        const usize end = path.find('/', start);
        segments.push_back(
            path.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    return segments;
}

// The entity of `instance` that the prefab calls `source`: its root, or one of the entities made under it.
ecs::Entity entityOfSource(ecs::World& world, ecs::Entity instance, u64 source) {
    const PrefabInstance* info = world.tryGet<PrefabInstance>(instance);
    if (info != nullptr && info->rootId == source) {
        return instance;
    }
    ecs::Entity found;
    world.forEachEntity([&](ecs::Entity entity) {
        const PrefabPart* part = world.tryGet<PrefabPart>(entity);
        if (part != nullptr && part->instance == instance && part->source == source) {
            found = entity;
        }
    });
    return found;
}

} // namespace

Result<void> fillInstance(const LoadEnv& outer, ecs::Entity root, std::string_view path) {
    if (outer.depth >= kMaxPrefabDepth) {
        return fail(ErrorCode::Unsupported, Module::Scene,
                    "Prefabs within prefabs go {} deep: is '{}' inside itself?", kMaxPrefabDepth, path);
    }
    if (outer.options.assets == nullptr) {
        return fail(ErrorCode::InvalidArgument, Module::Scene,
                    "There is no asset registry to load the prefab '{}' with", path);
    }
    const assets::Asset<Prefab> asset = outer.options.assets->load<Prefab>(path);
    if (!asset.isLoaded()) {
        return fail(ErrorCode::NotFound, Module::Scene, "The prefab '{}' could not be loaded", path);
    }
    const Result<ParsedScene> parsed = parseSceneDocument(asset.get().json, outer.schema, "prefab");
    if (!parsed) {
        return Unexpected(parsed.error());
    }
    const assets::JsonValue document = parsed->root();
    const std::optional<std::string_view> rootText = document["root"].asString();
    const std::optional<u64> rootId = rootText ? idFromText(*rootText) : std::nullopt;
    if (!rootId) {
        return fail(ErrorCode::InvalidData, Module::Scene,
                    "The prefab '{}' has no \"root\" of 1 to 16 hex digits", path);
    }
    const Result<std::vector<EntryPlan>> planned = planEntries(document["entities"], "prefab");
    if (!planned) {
        return Unexpected(planned.error());
    }
    const std::vector<EntryPlan>& plans = *planned;
    if (std::ranges::none_of(plans, [&](const EntryPlan& plan) { return plan.id == *rootId; })) {
        return fail(ErrorCode::InvalidData, Module::Scene,
                    "The root {} of the prefab '{}' is not one of its entities", *rootText, path);
    }

    const auto rootPlan = std::ranges::find(plans, *rootId, &EntryPlan::id);
    if (rootPlan->entry["prefab"].exists()) {
        return fail(
            ErrorCode::InvalidData, Module::Scene,
            "The root of the prefab '{}' is an instance of another prefab: put it under a root of its own",
            path);
    }

    // The entities, the root being the one given: those under it know the instance they belong to.
    IdEntities local;
    for (const EntryPlan& plan : plans) {
        ecs::Entity entity = root;
        if (plan.id != *rootId) {
            entity = outer.world.create();
            outer.world.add<PrefabPart>(entity, PrefabPart{.instance = root, .source = plan.id});
        }
        local.emplace(plan.id, entity);
    }
    if (PrefabInstance* info = outer.world.tryGet<PrefabInstance>(root)) {
        info->rootId = *rootId;
        info->version = asset.version();
    }
    const LoadEnv env{.world = outer.world,
                      .schema = outer.schema,
                      .options = outer.options,
                      .entities = local,
                      .stats = outer.stats,
                      .depth = outer.depth + 1};
    Finishing finishing;
    for (const EntryPlan& plan : plans) {
        loadEntry(env, finishing, local.at(plan.id), plan.entry, idToText(plan.id));
    }
    for (const auto& [entry, entity] : finishing) {
        entry->finish(outer.world, entity);
    }
    return {};
}

Result<void> applyOverride(const LoadEnv& env, ecs::Entity instanceRoot, const PrefabOverride& change) {
    const Result<assets::JsonDocument> value = assets::JsonDocument::parse(change.json);
    if (!value) {
        return fail(ErrorCode::InvalidData, Module::Scene, "The value of '{}' is not JSON: {}", change.path,
                    value.error().message);
    }
    const std::vector<std::string_view> segments = segmentsOf(change.path);
    ecs::Entity current = instanceRoot;
    usize at = 0;
    while (true) {
        const usize remaining = segments.size() - at;
        if (remaining < 3) {
            return fail(ErrorCode::InvalidArgument, Module::Scene,
                        "The path '{}' is not <entity id>/<Component>/<field>", change.path);
        }
        const std::optional<u64> id = idFromText(segments[at]);
        const ecs::Entity target = id ? entityOfSource(env.world, current, *id) : ecs::Entity{};
        if (target.isNull()) {
            return fail(ErrorCode::NotFound, Module::Scene, "The prefab has no entity '{}' (in '{}')",
                        segments[at], change.path);
        }
        if (remaining == 3) {
            const SceneSchema::Entry* entry = env.schema.find(segments[at + 1]);
            if (entry == nullptr || !entry->has(env.world, target) || entry->get == nullptr) {
                return fail(ErrorCode::NotFound, Module::Scene,
                            "Entity {} has no component '{}' that a scene saves", segments[at],
                            segments[at + 1]);
            }
            auto* data = static_cast<std::byte*>(entry->get(env.world, target));
            if (data == nullptr || !applyMember(env, *entry, data, segments[at + 2], value->root())) {
                return fail(ErrorCode::InvalidData, Module::Scene, "'{}' cannot take the value {}",
                            change.path, change.json);
            }
            return {};
        }
        if (!env.world.has<PrefabInstance>(target)) {
            return fail(ErrorCode::NotFound, Module::Scene,
                        "Entity {} of '{}' is not an instance of a prefab", segments[at], change.path);
        }
        current = target;
        ++at;
    }
}

} // namespace detail

// ---- spawning and overriding
// ---------------------------------------------------------------------------------

Result<ecs::Entity> spawnPrefab(ecs::World& world, const SceneSchema& schema, std::string_view path,
                                const SceneReadOptions& options, ecs::Entity parent) {
    const ecs::Entity root = world.create();
    world.add<PrefabInstance>(root).prefab = std::string(path);
    const detail::IdEntities none;
    detail::LoadStats stats;
    const detail::LoadEnv env{
        .world = world, .schema = schema, .options = options, .entities = none, .stats = stats};
    if (const Result<void> filled = detail::fillInstance(env, root, path); !filled) {
        world.destroy(root); // nothing else was made yet
        return Unexpected(filled.error());
    }
    if (!parent.isNull() && world.isAlive(parent)) {
        setParent(world, root, parent);
    }
    return root;
}

namespace {

// The entities that belong to the instance `root`, itself and, through the prefabs inside prefabs, every
// entity made under it.
std::vector<ecs::Entity> instanceMembers(ecs::World& world, ecs::Entity root) {
    std::vector<ecs::Entity> members{root};
    std::vector<ecs::Entity> parts;
    world.forEachEntity([&](ecs::Entity entity) {
        if (world.has<PrefabPart>(entity)) {
            parts.push_back(entity);
        }
    });
    bool grew = true;
    while (grew) {
        grew = false;
        for (const ecs::Entity part : parts) {
            const ecs::Entity owner = world.get<PrefabPart>(part).instance;
            if (std::ranges::find(members, part) == members.end() &&
                std::ranges::find(members, owner) != members.end()) {
                members.push_back(part);
                grew = true;
            }
        }
    }
    return members;
}

// Whether the prefab of an instance, or one inside it, has a newer version than the instance was made from.
bool needsRefresh(ecs::World& world, const SceneReadOptions& options,
                  const std::vector<ecs::Entity>& members) {
    for (const ecs::Entity member : members) {
        const PrefabInstance* info = world.tryGet<PrefabInstance>(member);
        if (info == nullptr) {
            continue;
        }
        const assets::Asset<Prefab> asset = options.assets->load<Prefab>(info->prefab);
        if (asset.isLoaded() && asset.version() != info->version) {
            return true;
        }
    }
    return false;
}

} // namespace

void destroyPrefabParts(ecs::World& world, ecs::Entity root) {
    const std::vector<ecs::Entity> members = instanceMembers(world, root);
    for (usize index = members.size(); index-- > 1;) {
        if (world.has<Parent>(members[index])) {
            removeParent(world, members[index]);
        }
        world.destroy(members[index]);
    }
}

u32 refreshPrefabInstances(ecs::World& world, const SceneSchema& schema, const SceneReadOptions& options) {
    if (options.assets == nullptr) {
        return 0;
    }
    std::vector<ecs::Entity> roots;
    world.forEachEntity([&](ecs::Entity entity) {
        if (world.has<PrefabInstance>(entity) && !world.has<PrefabPart>(entity)) {
            roots.push_back(entity);
        }
    });
    u32 rebuilt = 0;
    for (const ecs::Entity root : roots) {
        const std::vector<ecs::Entity> members = instanceMembers(world, root);
        if (!needsRefresh(world, options, members)) {
            continue;
        }
        // What stays: where the root is and what it is attached to, whether it is switched off, and what the
        // game added that the schema does not know. The rest of the root and everything under it is made
        // again.
        destroyPrefabParts(world, root);
        for (const SceneSchema::Entry& entry : schema.entries()) {
            if (entry.name != "Transform" && entry.name != "Parent" && entry.name != "Disabled" &&
                entry.has(world, root)) {
                entry.remove(world, root);
            }
        }
        const PrefabInstance info = world.get<PrefabInstance>(root);
        const detail::IdEntities none;
        detail::LoadStats stats;
        const detail::LoadEnv env{
            .world = world, .schema = schema, .options = options, .entities = none, .stats = stats};
        // The placement of the root survives the prefab's own: the root's Transform is applied after.
        const std::optional<Transform> placement =
            world.has<Transform>(root) ? std::optional<Transform>(world.get<Transform>(root)) : std::nullopt;
        if (const Result<void> filled = detail::fillInstance(env, root, info.prefab); !filled) {
            TESERRA_LOG_WARN(LogCategory::Scene, "The prefab '{}' could not be made again: {}", info.prefab,
                             filled.error().message);
            continue;
        }
        if (placement && world.has<Transform>(root)) {
            world.get<Transform>(root) = *placement;
        }
        for (const PrefabOverride& change : info.overrides) {
            if (const Result<void> applied = detail::applyOverride(env, root, change); !applied) {
                TESERRA_LOG_WARN(LogCategory::Scene, "The override '{}' was left out: {}", change.path,
                                 applied.error().message);
            }
        }
        ++rebuilt;
    }
    return rebuilt;
}

Result<void> setPrefabOverride(ecs::World& world, const SceneSchema& schema, ecs::Entity instance,
                               std::string_view path, std::string_view valueJson,
                               const SceneReadOptions& options) {
    PrefabInstance* info = world.isAlive(instance) ? world.tryGet<PrefabInstance>(instance) : nullptr;
    if (info == nullptr) {
        return fail(ErrorCode::InvalidArgument, Module::Scene, "Entity {} is not an instance of a prefab",
                    instance);
    }
    const detail::IdEntities none;
    detail::LoadStats stats;
    const detail::LoadEnv env{
        .world = world, .schema = schema, .options = options, .entities = none, .stats = stats};
    PrefabOverride change{.path = std::string(path), .json = std::string(valueJson)};
    if (const Result<void> applied = detail::applyOverride(env, instance, change); !applied) {
        return applied;
    }
    const auto same = std::ranges::find(info->overrides, change.path, &PrefabOverride::path);
    if (same != info->overrides.end()) {
        *same = std::move(change); // the same field again: the last value wins
    } else {
        info->overrides.push_back(std::move(change));
    }
    return {};
}

} // namespace teserra::scene
