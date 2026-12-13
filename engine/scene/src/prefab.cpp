#include <teserra/scene/prefab.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/core/log.hpp>
#include <teserra/scene/hierarchy.hpp>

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

void registerSceneAssetLoaders(assets::AssetRegistry& registry) {
    registry.registerLoader<Prefab>(std::make_unique<PrefabLoader>());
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
