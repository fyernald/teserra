#pragma once

// An editor document: one scene being edited, its file, what is selected and the history of its edits
// ([ADR-0050](docs/adr/0050-editor-documents-and-undo.md), docs/architecture/editor.md, #1021). Headless: no
// window, no GPU and no UI, so the editor's window draws it and turns clicks into edits, and tests run it
// without either.
//
//   scene::Scene& edited = app.scenes().create("Edited");  // a scene the App draws, or any other
//   editor::Document document(edited, schema);
//   document.open(text, "assets://levels/cave.tscene");
//   document.change("Move", touched, [&](ecs::World& world) -> Result<void> {
//       world.get<Transform>(crate).position.x += 1;
//       return {};
//   });
//   document.undo();                                    // the crate is back
//   if (document.modified()) { write(document.path(), *document.save()); document.markSaved(); }

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/editor/history.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/scene_file.hpp>

#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::assets {
class AssetRegistry;
class MountTable;
} // namespace teserra::assets

namespace teserra::editor {

/// How a Document reads and writes its scene.
struct DocumentOptions {
    /// Gives each new stable id, for the entities an edit makes and the copies a paste makes; empty uses
    /// random ones. A test passes its own to get the same file every time.
    std::function<u64()> newId{};
    /// Loads the assets the scene's components refer to, and knows their paths when it is written. Without
    /// one the components keep no asset, and the log says so.
    assets::AssetRegistry* assets = nullptr;
    /// Where changeFile() reads and writes the project's files (the App's mounts); without one, files are not
    /// edited.
    const assets::MountTable* files = nullptr;
    /// How many edits undo can go back over.
    usize historyLimit = History::kDefaultLimit;
};

/// What an edit does with the selection.
enum class SelectAfter : u8 {
    /// The selection stays, less the entities the edit destroyed.
    Keep,
    /// The entities the edit made are selected, the top ones of each tree (a new parent, not its children).
    Made,
};

/// How Document::change() records an edit.
struct ChangeOptions {
    /// Not 0: the gesture the edit belongs to. Edits with the same key while the gesture is open are one step
    /// of the history (a drag), until closeGesture() or another kind of edit. An edit that joins the gesture
    /// touches the same entities as its first and makes and destroys none (asserted): its text is not written
    /// until the gesture ends, so a stroke on a large map costs only the edit (#1056).
    u64 mergeKey = 0;
    /// What the edit does with the selection.
    SelectAfter select = SelectAfter::Keep;
};

/// One scene being edited. A tool changes it only through change(), so that every change can be undone; the
/// systems that run on it should only show it (#1026), not change it.
class Document {
public:
    /// An unsaved document of `scene`, which is emptied, read and written with `schema`. Both must outlive
    /// it. The scene can be one the App draws (App::scenes()), so the editor shows it in a game view.
    Document(scene::Scene& scene, const scene::SceneSchema& schema, DocumentOptions options = {});

    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;
    Document(Document&&) = delete;
    Document& operator=(Document&&) = delete;
    ~Document() = default;

    /// Replaces the scene with the one in `text`, a scene file, saved at `path`. The history and the
    /// selection start again and the document is not modified. On an error the document is empty, with that
    /// path.
    Result<void> open(std::string_view text, std::string path);
    /// Replaces the scene with an empty one that has no path yet: File > New.
    void clear();

    /// The scene as the text of its file, every entity with a stable id. Writing gives ids to entities that
    /// have none, which no edit records: they are the ones a file would have.
    [[nodiscard]] Result<std::string> save();
    /// Remembers the current state as saved, once the text of save() is written to the file.
    void markSaved() noexcept { m_history.markSaved(); }
    /// Makes the document modified until the next save, whatever its edits: a scene recovered from an
    /// autosave differs from its file without an edit.
    void markUnsaved() noexcept { m_history.forgetSavePoint(); }
    /// Whether the scene differs from its file: edits since the save, or undone edits it had. A document that
    /// was never saved is modified once it has an edit.
    [[nodiscard]] bool modified() const noexcept { return !m_history.atSavePoint(); }

    /// Where the scene is saved; empty for one that never was.
    [[nodiscard]] std::string_view path() const noexcept { return m_path; }
    /// Saves to `path` from now on: File > Save As, before the text is written.
    void setPath(std::string path) { m_path = std::move(path); }
    /// Grows with every change of the scene: an edit, an undo, a redo, an open or a clear. Equal numbers
    /// mean the same scene, so an autosave knows whether there is anything new to write.
    [[nodiscard]] u64 revision() const noexcept { return m_revision; }

    /// The scene being edited. Read it freely; change it through change(), or undo misses the change.
    [[nodiscard]] scene::Scene& scene() noexcept { return m_scene; }
    /// The world of the scene being edited.
    [[nodiscard]] ecs::World& world() noexcept { return m_scene.world(); }
    /// The components the document reads and writes.
    [[nodiscard]] const scene::SceneSchema& schema() const noexcept { return m_schema; }
    /// The options the document was made with.
    [[nodiscard]] const DocumentOptions& options() const noexcept { return m_options; }

    /// The entity with the stable id `id`, or a null entity.
    [[nodiscard]] ecs::Entity entity(u64 id);
    /// The stable id of `entity`, or 0 if it has none (it is not part of the file yet).
    [[nodiscard]] u64 idOf(ecs::Entity entity);

    /// The stable ids of the selected entities, in the order they were selected.
    [[nodiscard]] std::span<const u64> selection() const noexcept { return m_selection; }
    /// The selected entities that exist, in the order they were selected.
    [[nodiscard]] std::vector<ecs::Entity> selectedEntities();
    /// Selects the entities with these stable ids, and only them. Not an edit: undo does not go back over it.
    void select(std::span<const u64> ids);
    /// Selects these entities, and only them; one without a stable id is left out.
    void select(std::span<const ecs::Entity> entities);
    /// Whether the entity with the stable id `id` is selected.
    [[nodiscard]] bool isSelected(u64 id) const noexcept;

    /// Makes a change that undo can take back. `touched` names every entity of the scene that `edit` changes
    /// or destroys; `edit` may also make entities, which are found afterwards. The entities are written
    /// before and after `edit` runs, and the history keeps the two texts. An `edit` that fails must leave the
    /// world as it was: its error is returned and nothing is recorded. Also fails, with the scene changed but
    /// nothing recorded, if the scene cannot be written.
    Result<void> change(std::string label, std::span<const ecs::Entity> touched,
                        const std::function<Result<void>(ecs::World&)>& edit,
                        const ChangeOptions& options = {});
    /// Writes `text` to the project's file `path` (DocumentOptions::files) as an edit that undo takes back,
    /// and loads the asset of the file again when it is loaded (ADR-0053): how a timeline changes a clip
    /// file. Edits of the same file with the same `mergeKey`, not 0, are one step while the gesture is open.
    /// Fails without files, when the file cannot be read (it must exist: making a file is not an edit) or
    /// written; text equal to the file's is no edit.
    Result<void> changeFile(std::string label, std::string_view path, std::string text, u64 mergeKey = 0);
    /// Ends the gesture that edits with a merge key make, so the next one is a step of its own: the mouse was
    /// let go. The gesture's text is written now, and the step keeps only what changed.
    void closeGesture();

    /// Whether there is an edit to undo.
    [[nodiscard]] bool canUndo() const noexcept { return m_history.nextUndo() != nullptr; }
    /// Whether there is an edit to redo.
    [[nodiscard]] bool canRedo() const noexcept { return m_history.nextRedo() != nullptr; }
    /// The name of the edit undo() takes back, for an "Undo Move" menu item; empty when there is none.
    [[nodiscard]] std::string_view undoLabel() const noexcept;
    /// The name of the edit redo() makes again; empty when there is none.
    [[nodiscard]] std::string_view redoLabel() const noexcept;
    /// Takes back the newest edit: what it made is destroyed and what it touched is read back as it was.
    /// False when there is nothing to undo.
    Result<bool> undo();
    /// Makes the newest undone edit again. False when there is nothing to redo.
    Result<bool> redo();

    /// The history of the edits. The newest one's `after` can still be pending while its gesture is open
    /// (Edit::afterPending), and kept edits hold only what differs (Edit::trimmed).
    [[nodiscard]] const History& history() const noexcept { return m_history; }

private:
    void restoreSelection(std::span<const u64> ids);
    // Writes the pending text of the newest edit and trims it, if it is an edit of entities not trimmed yet.
    // The world must be as that edit left it.
    Result<void> finishNewest();
    // The text of the entities with `ids` as they are now.
    Result<std::string> writeIds(std::span<const u64> ids);
    // The whole text of one side of `edit` (`before`, else `after`), made from the entities of the other side
    // as they are now: the world must be in the state of that other side.
    Result<std::string> wholeText(const Edit& edit, bool before);
    // Writes `text` to the file `path` and loads its asset again.
    Result<void> writeFile(std::string_view path, std::string_view text);

    const scene::SceneSchema& m_schema;
    DocumentOptions m_options;
    scene::Scene& m_scene;
    std::string m_path;
    History m_history;
    std::vector<u64> m_selection;
    u64 m_revision = 0;
};

} // namespace teserra::editor
