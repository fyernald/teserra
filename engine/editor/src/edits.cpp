#include <teserra/editor/edits.hpp>

#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/scene_entities.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <unordered_set>
#include <utility>

namespace teserra::editor {

namespace {

// `roots` and everything below them, each once, parents before their children.
std::vector<ecs::Entity> trees(ecs::World& world, std::span<const ecs::Entity> roots) {
    std::vector<ecs::Entity> all;
    std::unordered_set<ecs::Entity> seen;
    for (const ecs::Entity root : roots) {
        for (const ecs::Entity entity : scene::entityTree(world, root)) {
            if (seen.insert(entity).second) {
                all.push_back(entity);
            }
        }
    }
    return all;
}

// "Delete" for one entity, "Delete 3 entities" for more.
std::string countedLabel(std::string_view verb, usize count) {
    return count == 1 ? std::string(verb) : std::format("{} {} entities", verb, count);
}

Result<const scene::SceneSchema::Entry*> schemaEntry(const Document& document, std::string_view component) {
    const scene::SceneSchema::Entry* entry = document.schema().find(component);
    if (entry == nullptr) {
        return fail(ErrorCode::NotFound, Module::Editor, "The scene has no component called '{}'", component);
    }
    return entry;
}

} // namespace

Result<ecs::Entity> createEntity(Document& document, std::string name, ecs::Entity parent) {
    ecs::World& world = document.world();
    const bool hasParent = world.isAlive(parent);
    ecs::Entity made{};
    const Result<void> changed = document.change(
        "Create entity", {},
        [&](ecs::World& entities) -> Result<void> {
            made = entities.create();
            entities.add<scene::Transform>(made);
            entities.add<scene::Name>(made, scene::Name{.value = std::move(name)});
            if (hasParent) {
                scene::setParent(entities, made, parent);
            }
            return {};
        },
        ChangeOptions{.select = SelectAfter::Made});
    if (!changed) {
        return Unexpected(changed.error());
    }
    return made;
}

Result<void> deleteEntities(Document& document, std::span<const ecs::Entity> entities) {
    ecs::World& world = document.world();
    std::vector<ecs::Entity> touched = trees(world, entities);
    if (touched.empty()) {
        return {};
    }
    const std::vector<ecs::Entity> referring = scene::entitiesReferringTo(world, document.schema(), touched);
    const usize count = touched.size();
    touched.insert(touched.end(), referring.begin(), referring.end());
    return document.change(countedLabel("Delete", count), touched, [&](ecs::World& edited) -> Result<void> {
        for (const ecs::Entity root : entities) {
            scene::destroyTree(edited, root); // nothing for one below a root destroyed before
        }
        return {};
    });
}

Result<std::string> copyEntities(Document& document, std::span<const ecs::Entity> entities) {
    const std::vector<ecs::Entity> copied = trees(document.world(), entities);
    return scene::writeEntities(
        document.world(), document.schema(), copied,
        scene::SceneWriteOptions{.newId = document.options().newId, .assets = document.options().assets});
}

Result<std::vector<ecs::Entity>> pasteEntities(Document& document, std::string_view text) {
    std::vector<ecs::Entity> copies;
    const Result<void> changed = document.change(
        "Paste", {},
        [&](ecs::World& world) -> Result<void> {
            Result<scene::SceneLoad> made = scene::copyEntities(
                world, document.schema(), text, scene::SceneReadOptions{.assets = document.options().assets},
                document.options().newId);
            if (!made) {
                return Unexpected(made.error());
            }
            copies = std::move(made->entities);
            return {};
        },
        ChangeOptions{.select = SelectAfter::Made});
    if (!changed) {
        return Unexpected(changed.error());
    }
    return copies;
}

Result<std::vector<ecs::Entity>> duplicateEntities(Document& document,
                                                   std::span<const ecs::Entity> entities) {
    const Result<std::string> text = copyEntities(document, entities);
    if (!text) {
        return Unexpected(text.error());
    }
    return pasteEntities(document, *text);
}

Result<void> setParent(Document& document, std::span<const ecs::Entity> children, ecs::Entity parent) {
    ecs::World& world = document.world();
    const bool hasParent = world.isAlive(parent);
    if (hasParent) {
        const std::vector<ecs::Entity> below = trees(world, children);
        if (std::ranges::find(below, parent) != below.end()) {
            return fail(ErrorCode::InvalidArgument, Module::Editor,
                        "An entity cannot be put below itself or below one of its children");
        }
    }
    return document.change(hasParent ? "Set parent" : "Clear parent", children,
                           [&](ecs::World& edited) -> Result<void> {
                               for (const ecs::Entity child : children) {
                                   if (!edited.isAlive(child)) {
                                       continue;
                                   }
                                   if (hasParent) {
                                       scene::setParent(edited, child, parent);
                                   } else {
                                       scene::removeParent(edited, child);
                                   }
                               }
                               return {};
                           });
}

Result<void> rename(Document& document, ecs::Entity entity, std::string name) {
    const std::array touched{entity};
    return document.change("Rename", touched, [&](ecs::World& world) -> Result<void> {
        if (name.empty()) {
            if (world.has<scene::Name>(entity)) {
                world.remove<scene::Name>(entity);
            }
        } else if (scene::Name* existing = world.tryGet<scene::Name>(entity)) {
            existing->value = std::move(name);
        } else {
            world.add<scene::Name>(entity, scene::Name{.value = std::move(name)});
        }
        return {};
    });
}

Result<void> addComponent(Document& document, ecs::Entity entity, std::string_view component) {
    const Result<const scene::SceneSchema::Entry*> entry = schemaEntry(document, component);
    if (!entry) {
        return Unexpected(entry.error());
    }
    if ((*entry)->has(document.world(), entity)) {
        return {};
    }
    const std::array touched{entity};
    return document.change(std::format("Add {}", component), touched, [&](ecs::World& world) -> Result<void> {
        (*entry)->add(world, entity);
        return {};
    });
}

Result<void> removeComponent(Document& document, ecs::Entity entity, std::string_view component) {
    const Result<const scene::SceneSchema::Entry*> entry = schemaEntry(document, component);
    if (!entry) {
        return Unexpected(entry.error());
    }
    if (!(*entry)->has(document.world(), entity)) {
        return {};
    }
    const std::array touched{entity};
    return document.change(std::format("Remove {}", component), touched,
                           [&](ecs::World& world) -> Result<void> {
                               (*entry)->remove(world, entity);
                               return {};
                           });
}

} // namespace teserra::editor
