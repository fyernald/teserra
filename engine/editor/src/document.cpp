#include <teserra/editor/document.hpp>

#include <teserra/assets/asset_id.hpp>
#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/core/assert.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/scene_entities.hpp>

#include <algorithm>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace teserra::editor {

namespace {

// Every entity of `world` with a stable id, by that id.
std::unordered_map<u64, ecs::Entity> entitiesById(ecs::World& world) {
    std::unordered_map<u64, ecs::Entity> entities;
    world.forEachEntity([&](ecs::Entity entity) {
        if (const scene::StableId* id = world.tryGet<scene::StableId>(entity);
            id != nullptr && id->value != 0) {
            entities.emplace(id->value, entity);
        }
    });
    return entities;
}

// Destroys the entities with these ids and everything below them.
void destroyIds(ecs::World& world, std::span<const u64> ids) {
    const std::unordered_map<u64, ecs::Entity> entities = entitiesById(world);
    for (const u64 id : ids) {
        if (const auto found = entities.find(id); found != entities.end()) {
            scene::destroyTree(world, found->second); // nothing if a tree destroyed before took it
        }
    }
}

} // namespace

Document::Document(scene::Scene& scene, const scene::SceneSchema& schema, DocumentOptions options)
    : m_schema(schema), m_options(std::move(options)), m_scene(scene), m_history(m_options.historyLimit) {
    m_scene.reset();
}

Result<void> Document::open(std::string_view text, std::string path) {
    clear();
    m_path = std::move(path);
    const Result<scene::SceneLoad> loaded =
        scene::readScene(world(), m_schema, text, scene::SceneReadOptions{.assets = m_options.assets});
    if (!loaded) {
        m_scene.reset();
        return Unexpected(loaded.error());
    }
    return {};
}

void Document::clear() {
    ++m_revision;
    m_scene.reset();
    m_path.clear();
    m_history.clear();
    m_selection.clear();
}

Result<std::string> Document::save() {
    return scene::writeScene(world(), m_schema,
                             scene::SceneWriteOptions{.newId = m_options.newId, .assets = m_options.assets});
}

ecs::Entity Document::entity(u64 id) {
    if (id == 0) {
        return {};
    }
    ecs::Entity found{};
    world().forEachEntity([&](ecs::Entity entity) {
        if (const scene::StableId* stable = world().tryGet<scene::StableId>(entity);
            stable && stable->value == id) {
            found = entity;
        }
    });
    return found;
}

u64 Document::idOf(ecs::Entity entity) {
    ecs::World& entities = world();
    if (!entities.isAlive(entity)) {
        return 0;
    }
    const scene::StableId* id = entities.tryGet<scene::StableId>(entity);
    return id != nullptr ? id->value : 0;
}

std::vector<ecs::Entity> Document::selectedEntities() {
    const std::unordered_map<u64, ecs::Entity> entities = entitiesById(world());
    std::vector<ecs::Entity> selected;
    selected.reserve(m_selection.size());
    for (const u64 id : m_selection) {
        if (const auto found = entities.find(id); found != entities.end()) {
            selected.push_back(found->second);
        }
    }
    return selected;
}

void Document::select(std::span<const u64> ids) {
    m_selection.clear();
    for (const u64 id : ids) {
        if (id != 0 && !isSelected(id)) {
            m_selection.push_back(id);
        }
    }
}

void Document::select(std::span<const ecs::Entity> entities) {
    std::vector<u64> ids;
    ids.reserve(entities.size());
    for (const ecs::Entity entity : entities) {
        ids.push_back(idOf(entity));
    }
    select(std::span<const u64>(ids));
}

bool Document::isSelected(u64 id) const noexcept {
    return std::ranges::find(m_selection, id) != m_selection.end();
}

Result<void> Document::change(std::string label, std::span<const ecs::Entity> touched,
                              const std::function<Result<void>(ecs::World&)>& edit,
                              const ChangeOptions& options) {
    ecs::World& entities = world();
    const scene::SceneWriteOptions writeOptions{.newId = m_options.newId, .assets = m_options.assets};

    // Writing gives every saved entity an id first, so the entities the edit makes are those with new ids.
    Result<std::string> before = scene::writeEntities(entities, m_schema, touched, writeOptions);
    if (!before) {
        return Unexpected(before.error());
    }
    std::unordered_set<u64> idsBefore;
    for (const auto& [id, entity] : entitiesById(entities)) {
        idsBefore.insert(id);
    }
    std::vector<u64> touchedIds;
    for (const ecs::Entity entity : touched) {
        if (const u64 id = idOf(entity); id != 0) {
            touchedIds.push_back(id);
        }
    }
    std::vector<u64> selectionBefore = m_selection;

    if (Result<void> edited = edit(entities); !edited) {
        return edited;
    }

    std::vector<ecs::Entity> written;
    for (const ecs::Entity entity : touched) {
        if (entities.isAlive(entity)) {
            written.push_back(entity);
        }
    }
    Result<std::string> after = scene::writeEntities(entities, m_schema, written, writeOptions);
    if (!after) {
        return Unexpected(after.error());
    }
    Edit step;
    std::unordered_set<u64> idsAfter;
    entities.forEachEntity([&](ecs::Entity entity) {
        const scene::StableId* id = entities.tryGet<scene::StableId>(entity);
        if (id == nullptr || id->value == 0) {
            return;
        }
        idsAfter.insert(id->value);
        if (!idsBefore.contains(id->value)) {
            step.made.push_back(id->value);
            written.push_back(entity);
        }
    });
    for (const u64 id : idsBefore) {
        if (!idsAfter.contains(id)) {
            TESERRA_ASSERT(std::ranges::find(touchedIds, id) != touchedIds.end(),
                           "Edit '{}' destroyed entity {:x}, which it did not name as touched", label, id);
            step.destroyed.push_back(id);
        }
    }
    std::ranges::sort(step.destroyed); // the set's order is not the same between runs
    if (!step.made.empty()) {
        after = scene::writeEntities(entities, m_schema, written, writeOptions);
        if (!after) {
            return Unexpected(after.error());
        }
    }

    if (options.select == SelectAfter::Made) {
        std::vector<u64> roots;
        // The entities made are the last of `written`, in the order of the world.
        const std::span<const ecs::Entity> madeEntities =
            std::span<const ecs::Entity>(written).last(step.made.size());
        const std::unordered_set<ecs::Entity> made(madeEntities.begin(), madeEntities.end());
        for (const ecs::Entity entity : madeEntities) {
            const scene::Parent* parent = entities.tryGet<scene::Parent>(entity);
            if (parent == nullptr || !made.contains(parent->entity)) {
                roots.push_back(idOf(entity));
            }
        }
        m_selection = std::move(roots);
    } else {
        std::erase_if(m_selection, [&](u64 id) { return !idsAfter.contains(id); });
    }

    if (Edit* open = m_history.mergeTarget(options.mergeKey); open != nullptr && open->file.empty() &&
                                                              open->made.empty() && open->destroyed.empty() &&
                                                              step.made.empty() && step.destroyed.empty()) {
        open->after = std::move(*after);
        open->selectionAfter = m_selection;
        ++m_revision;
        return {};
    }
    step.label = std::move(label);
    step.before = std::move(*before);
    step.after = std::move(*after);
    step.selectionBefore = std::move(selectionBefore);
    step.selectionAfter = m_selection;
    step.mergeKey = options.mergeKey;
    m_history.push(std::move(step));
    ++m_revision;
    return {};
}

std::string_view Document::undoLabel() const noexcept {
    const Edit* edit = m_history.nextUndo();
    return edit != nullptr ? std::string_view(edit->label) : std::string_view{};
}

std::string_view Document::redoLabel() const noexcept {
    const Edit* edit = m_history.nextRedo();
    return edit != nullptr ? std::string_view(edit->label) : std::string_view{};
}

Result<void> Document::writeFile(std::string_view path, std::string_view text) {
    if (m_options.files == nullptr) {
        return fail(ErrorCode::InvalidArgument, Module::Editor,
                    "Cannot write '{}': the document has no files", path);
    }
    const auto bytes = std::as_bytes(std::span(text));
    TESERRA_TRY(m_options.files->writeFile(path, bytes));
    if (m_options.assets != nullptr) {
        // An asset that is not loaded has nothing to load again.
        if (const Result<void> reloaded = m_options.assets->reload(assets::AssetId::fromPath(path));
            !reloaded && reloaded.error().code != ErrorCode::NotFound) {
            return reloaded;
        }
    }
    return {};
}

Result<void> Document::changeFile(std::string label, std::string_view path, std::string text, u64 mergeKey) {
    if (m_options.files == nullptr) {
        return fail(ErrorCode::InvalidArgument, Module::Editor,
                    "Cannot change '{}': the document has no files", path);
    }
    TESERRA_TRY_ASSIGN(const std::vector<std::byte> bytes, m_options.files->readFile(path));
    std::string before(reinterpret_cast<const char*>(bytes.data()), bytes.size()); // NOLINT
    if (before == text) {
        return {};
    }
    TESERRA_TRY(writeFile(path, text));
    if (Edit* open = m_history.mergeTarget(mergeKey); open != nullptr && open->file == path) {
        open->after = std::move(text);
        ++m_revision;
        return {};
    }
    Edit step;
    step.label = std::move(label);
    step.before = std::move(before);
    step.after = std::move(text);
    step.file = std::string(path);
    step.selectionBefore = m_selection;
    step.selectionAfter = m_selection;
    step.mergeKey = mergeKey;
    m_history.push(std::move(step));
    ++m_revision;
    return {};
}

Result<bool> Document::undo() {
    const Edit* edit = m_history.undo();
    if (edit == nullptr) {
        return false;
    }
    ++m_revision;
    if (!edit->file.empty()) {
        TESERRA_TRY(writeFile(edit->file, edit->before));
        restoreSelection(edit->selectionBefore);
        return true;
    }
    destroyIds(world(), edit->made);
    const Result<scene::SceneLoad> read = scene::updateEntities(
        world(), m_schema, edit->before, scene::SceneReadOptions{.assets = m_options.assets});
    if (!read) {
        return Unexpected(read.error());
    }
    restoreSelection(edit->selectionBefore);
    return true;
}

Result<bool> Document::redo() {
    const Edit* edit = m_history.redo();
    if (edit == nullptr) {
        return false;
    }
    ++m_revision;
    if (!edit->file.empty()) {
        TESERRA_TRY(writeFile(edit->file, edit->after));
        restoreSelection(edit->selectionAfter);
        return true;
    }
    destroyIds(world(), edit->destroyed);
    const Result<scene::SceneLoad> read = scene::updateEntities(
        world(), m_schema, edit->after, scene::SceneReadOptions{.assets = m_options.assets});
    if (!read) {
        return Unexpected(read.error());
    }
    restoreSelection(edit->selectionAfter);
    return true;
}

void Document::restoreSelection(std::span<const u64> ids) {
    m_selection.assign(ids.begin(), ids.end());
}

} // namespace teserra::editor
